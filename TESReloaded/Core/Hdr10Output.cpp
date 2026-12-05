#include "Hdr10Output.h"

namespace {

	const UInt32 kPresentScene = 0x00769340;	// NiDX9Renderer::PresentScene: presents every display target

	/// VkColorSpaceKHR values from vulkan_core.h; DXVK takes them by value.
	enum VkColorSpace : INT32 {
		kVkColorSpaceSrgbNonlinear		= 0,
		kVkColorSpaceExtendedSrgbLinear	= 1000104002,
		kVkColorSpaceBt2020Linear		= 1000104007,
		kVkColorSpaceHdr10St2084		= 1000104008,
	};

	/// Mirrors DXVK's D3D9VkExtOutputMetadata (src/d3d9/d3d9_interfaces.h).
	struct DxvkOutputMetadata {
		float RedPrimary[2];
		float GreenPrimary[2];
		float BluePrimary[2];
		float WhitePoint[2];
		float MinLuminance;
		float MaxLuminance;
		float MaxFullFrameLuminance;
	};

	struct VkHdrMetadataEXT;

	/// DXVK's ID3D9VkExtSwapchain: HDR color space control on a D3D9 swapchain.
	MIDL_INTERFACE("13776e93-4aa9-430a-a4ec-fe9e281181d5")
	IDxvkExtSwapchain : public IUnknown {
		virtual BOOL STDMETHODCALLTYPE CheckColorSpaceSupport(VkColorSpace ColorSpace) = 0;
		virtual HRESULT STDMETHODCALLTYPE SetColorSpace(VkColorSpace ColorSpace) = 0;
		virtual HRESULT STDMETHODCALLTYPE SetHDRMetaData(const VkHdrMetadataEXT* pHDRMetadata) = 0;
		virtual HRESULT STDMETHODCALLTYPE GetCurrentOutputDesc(DxvkOutputMetadata* pOutputDesc) = 0;
		virtual void STDMETHODCALLTYPE UnlockAdditionalFormats() = 0;
	};

	/// DXVK's ID3D9VkExtInterface; only queried to tell DXVK from the native runtime.
	MIDL_INTERFACE("65b55086-e3e3-4c3e-b3a0-86815cce2c4c")
	IDxvkExtInterface : public IUnknown {
		virtual void STDMETHODCALLTYPE UnlockAdditionalFormats() = 0;
	};

	struct QuadVertex { float x, y, z; float u, v; };
	const DWORD kQuadFVF = D3DFVF_XYZ | D3DFVF_TEX1;
	const D3DFORMAT kHdr10BackBufferFormat = D3DFMT_A2R10G10B10;
	const float kFallbackPeakNits = 1000.0f;

	IDxvkExtSwapchain*		Swapchain = NULL;		// held for the device's lifetime, to fall back to sRGB
	bool					HdrActive = false;		// the swapchain is HDR10, so every frame must be encoded
	float					DisplayPeakNits = 0.0f;

	IDirect3DVertexShader9*	QuadVertexShader = NULL;
	IDirect3DPixelShader9*	EncodePixelShader = NULL;
	IDirect3DVertexBuffer9*	Quad = NULL;
	IDirect3DTexture9*		FrameCopy = NULL;
	IDirect3DSurface9*		FrameCopySurface = NULL;
	IDirect3DStateBlock9*	SavedState = NULL;
	UINT					FrameWidth = 0;			// size the quad was built for
	UINT					FrameHeight = 0;

	IDirect3DTexture9*		StandIn = NULL;			// FP16 target the engine draws into instead of the 10-bit back buffer
	IDirect3DSurface9*		StandInSurface = NULL;
	IDirect3DSurface9*		OriginalSurface = NULL;	// the engine's own back buffer surface; OR holds the engine's reference to it
	bool					StandInDisabled = false;

	bool (__fastcall* PresentScene)(void*, void*) = (bool (__fastcall*)(void*, void*))kPresentScene;

	void LogPresentParameters(const char* Label, const D3DPRESENT_PARAMETERS* Params) {

		Logger::Log("[HDR10] %s: %ux%u format %u, %u back buffers, multisample %u, windowed %u, swap effect %u",
			Label, Params->BackBufferWidth, Params->BackBufferHeight, (UInt32)Params->BackBufferFormat, Params->BackBufferCount,
			(UInt32)Params->MultiSampleType, (UInt32)Params->Windowed, (UInt32)Params->SwapEffect);

	}

	/// Switches the requested back buffer to 10 bits. CheckDeviceType is logged but not obeyed: DXVK mirrors
	/// native D3D9's fullscreen-only answer there, while its CreateDevice accepts A2R10G10B10 windowed.
	void RequestHdr10BackBuffer(IDirect3D9* D3DInterface, UINT Adapter, D3DDEVTYPE DeviceType, D3DPRESENT_PARAMETERS* Params) {

		D3DDISPLAYMODE DisplayMode = {};
		if (SUCCEEDED(D3DInterface->GetAdapterDisplayMode(Adapter, &DisplayMode))) {
			HRESULT TypeResult = D3DInterface->CheckDeviceType(Adapter, DeviceType, DisplayMode.Format, kHdr10BackBufferFormat, Params->Windowed);
			Logger::Log("[HDR10] CheckDeviceType(display %u, back buffer A2R10G10B10, windowed %u) = %08X (informational)",
				(UInt32)DisplayMode.Format, (UInt32)Params->Windowed, (UInt32)TypeResult);
		}
		Params->BackBufferFormat = kHdr10BackBufferFormat;

	}

	/// Logs what the driver offers and switches swapchain 0 to HDR10; returns whether it switched.
	bool EnableHdr10Swapchain(IDirect3DDevice9* Device) {

		IDirect3DSwapChain9* DeviceSwapchain = NULL;
		if (FAILED(Device->GetSwapChain(0, &DeviceSwapchain)) || !DeviceSwapchain) {
			Logger::Log("[HDR10] GetSwapChain(0) failed; output stays SDR");
			return false;
		}
		HRESULT QueryResult = DeviceSwapchain->QueryInterface(__uuidof(IDxvkExtSwapchain), (void**)&Swapchain);
		DeviceSwapchain->Release();
		if (FAILED(QueryResult) || !Swapchain) {
			Logger::Log("[HDR10] swapchain has no ID3D9VkExtSwapchain (%08X); output stays SDR", (UInt32)QueryResult);
			Swapchain = NULL;
			return false;
		}

		const struct { VkColorSpace Value; const char* Name; } ColorSpaces[] = {
			{ kVkColorSpaceSrgbNonlinear,		"SRGB_NONLINEAR" },
			{ kVkColorSpaceHdr10St2084,			"HDR10_ST2084" },
			{ kVkColorSpaceExtendedSrgbLinear,	"EXTENDED_SRGB_LINEAR (scRGB)" },
			{ kVkColorSpaceBt2020Linear,		"BT2020_LINEAR" },
		};
		for (const auto& ColorSpace : ColorSpaces) {
			Logger::Log("[HDR10] CheckColorSpaceSupport(%s) = %u", ColorSpace.Name, (UInt32)Swapchain->CheckColorSpaceSupport(ColorSpace.Value));
		}

		DxvkOutputMetadata Output = {};
		if (SUCCEEDED(Swapchain->GetCurrentOutputDesc(&Output))) {
			DisplayPeakNits = Output.MaxLuminance;
			Logger::Log("[HDR10] output: min %.4f nits, max %.1f nits, max full frame %.1f nits; R (%.3f, %.3f) G (%.3f, %.3f) B (%.3f, %.3f) W (%.4f, %.4f)",
				Output.MinLuminance, Output.MaxLuminance, Output.MaxFullFrameLuminance,
				Output.RedPrimary[0], Output.RedPrimary[1], Output.GreenPrimary[0], Output.GreenPrimary[1],
				Output.BluePrimary[0], Output.BluePrimary[1], Output.WhitePoint[0], Output.WhitePoint[1]);
		}
		else {
			Logger::Log("[HDR10] GetCurrentOutputDesc failed; PeakBrightness 0 falls back to %.0f nits", kFallbackPeakNits);
		}

		HRESULT SetResult = Swapchain->SetColorSpace(kVkColorSpaceHdr10St2084);
		Logger::Log("[HDR10] SetColorSpace(HDR10_ST2084) = %08X", (UInt32)SetResult);
		return SUCCEEDED(SetResult);

	}

	template <typename T> void ReleaseAndClear(T*& Object) {

		if (Object) Object->Release();
		Object = NULL;

	}

	/// The engine's record of its back buffer surface (the default render target group's first buffer), or NULL.
	NiDX92DBufferData* EngineBackBufferData() {

		NiRenderTargetGroup* Group = TheRenderManager ? TheRenderManager->defaultRTGroup : NULL;
		return Group && Group->RenderTargets[0] ? Group->RenderTargets[0]->data : NULL;

	}

	/// Whether the engine is currently drawing its "back buffer" into the FP16 stand-in.
	bool StandInBound() {

		NiDX92DBufferData* Data = EngineBackBufferData();
		return StandInSurface && Data && Data->Surface == StandInSurface;

	}

	/// Puts the FP16 stand-in behind the engine's back buffer record, so values above 1.0 survive to the
	/// encode. The engine keeps believing in its A2R10G10B10 back buffer. Called after every present,
	/// which also rebinds the stand-in if the engine replaced its surface.
	void BindStandIn(IDirect3DDevice9* Device) {

		NiDX92DBufferData* Data = EngineBackBufferData();
		if (StandInDisabled || !Data || !Data->Surface || StandInBound()) return;
		D3DSURFACE_DESC EngineDesc, StandInDesc;
		if (FAILED(Data->Surface->GetDesc(&EngineDesc))) return;
		// Bloom + AA multisamples the back buffer and its depth; a single-sample stand-in would not match.
		if (TheRenderManager->BackBuffer || EngineDesc.MultiSampleType != D3DMULTISAMPLE_NONE) {
			Logger::Log("[HDR10] MSAA owns the back buffer surface; encoding through the copy path");
			StandInDisabled = true;
			return;
		}
		if (OriginalSurface) {
			Logger::Log("[HDR10] engine replaced its back buffer surface; rebinding the FP16 stand-in");
			ReleaseAndClear(OriginalSurface);
		}

		if (StandInSurface && SUCCEEDED(StandInSurface->GetDesc(&StandInDesc)) && (StandInDesc.Width != EngineDesc.Width || StandInDesc.Height != EngineDesc.Height)) {
			ReleaseAndClear(StandInSurface);
			ReleaseAndClear(StandIn);
		}
		if (!StandIn) {
			HRESULT Result = Device->CreateTexture(EngineDesc.Width, EngineDesc.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &StandIn, NULL);
			if (SUCCEEDED(Result)) Result = StandIn->GetSurfaceLevel(0, &StandInSurface);
			if (FAILED(Result)) {
				Logger::Log("ERROR: cannot create the HDR10 FP16 stand-in (%08X); encoding through the copy path", (UInt32)Result);
				ReleaseAndClear(StandInSurface);
				ReleaseAndClear(StandIn);
				StandInDisabled = true;
				return;
			}
			Logger::Log("[HDR10] FP16 stand-in %ux%u bound behind the engine back buffer", EngineDesc.Width, EngineDesc.Height);
		}

		OriginalSurface = Data->Surface;
		StandInSurface->AddRef();
		Data->Surface = StandInSurface;

	}

	/// Hands the engine its own back buffer surface again, so frames reach the swapchain without the encode.
	/// The frame drawn so far is copied across first, so the next present does not show a stale one.
	void UnbindStandIn() {

		if (!StandInBound()) return;
		TheRenderManager->device->StretchRect(StandInSurface, NULL, OriginalSurface, NULL, D3DTEXF_NONE);
		EngineBackBufferData()->Surface = OriginalSurface;
		OriginalSurface = NULL;
		StandInSurface->Release();

	}

	/// Returns the swapchain to sRGB so a frame the pass cannot encode is not shown as PQ.
	void FallBackToSdr(const char* Reason) {

		UnbindStandIn();
		HdrActive = false;
		HRESULT Result = Swapchain ? Swapchain->SetColorSpace(kVkColorSpaceSrgbNonlinear) : E_FAIL;
		Logger::Log("ERROR: HDR10 output disabled (%s); swapchain back to SRGB_NONLINEAR = %08X", Reason, (UInt32)Result);

	}

	bool LoadShaders(IDirect3DDevice9* Device) {

		ShaderRecord* Record = new ShaderRecord();
		if (Record->LoadShader("Hdr10Output.vso")) Device->CreateVertexShader((const DWORD*)Record->Function, &QuadVertexShader);
		delete Record;
		Record = new ShaderRecord();
		if (Record->LoadShader("Hdr10Output.pso")) Device->CreatePixelShader((const DWORD*)Record->Function, &EncodePixelShader);
		delete Record;
		return QuadVertexShader && EncodePixelShader;

	}

	/// Builds the full-screen quad for the back buffer's size; the UVs carry the half-texel offset D3D9
	/// needs to sample texel centres.
	bool CreateQuad(IDirect3DDevice9* Device, const D3DSURFACE_DESC& Desc) {

		ReleaseAndClear(Quad);
		if (FAILED(Device->CreateVertexBuffer(4 * sizeof(QuadVertex), D3DUSAGE_WRITEONLY, kQuadFVF, D3DPOOL_DEFAULT, &Quad, NULL))) return false;

		const float UAdj = 0.5f / (float)Desc.Width;
		const float VAdj = 0.5f / (float)Desc.Height;
		const QuadVertex Vertices[] = {
			{ -1.0f,  1.0f, 1.0f, 0.0f + UAdj, 0.0f + VAdj },
			{ -1.0f, -1.0f, 1.0f, 0.0f + UAdj, 1.0f + VAdj },
			{  1.0f,  1.0f, 1.0f, 1.0f + UAdj, 0.0f + VAdj },
			{  1.0f, -1.0f, 1.0f, 1.0f + UAdj, 1.0f + VAdj },
		};
		void* Data = NULL;
		if (FAILED(Quad->Lock(0, 0, &Data, 0))) return false;
		memcpy(Data, Vertices, sizeof(Vertices));
		Quad->Unlock();

		FrameWidth = Desc.Width;
		FrameHeight = Desc.Height;
		Logger::Log("[HDR10] encoding %ux%u frames (format %u)", Desc.Width, Desc.Height, (UInt32)Desc.Format);
		return true;

	}

	bool EnsureResources(IDirect3DDevice9* Device, const D3DSURFACE_DESC& Desc) {

		if (!QuadVertexShader || !EncodePixelShader) {
			if (!LoadShaders(Device)) {
				FallBackToSdr("Hdr10Output shaders not loaded - enable CompileShaders once to build them");
				return false;
			}
		}
		if (!Quad || Desc.Width != FrameWidth || Desc.Height != FrameHeight) {
			if (!CreateQuad(Device, Desc)) {
				FallBackToSdr("cannot create the encode quad");
				return false;
			}
		}
		return true;

	}

	/// Copies the back buffer into a texture the encode can sample; only needed while the stand-in is not
	/// bound (the first frame, MSAA, or a failed stand-in).
	bool CopyBackBuffer(IDirect3DDevice9* Device, IDirect3DSurface9* BackBuffer, const D3DSURFACE_DESC& Desc) {

		D3DSURFACE_DESC CopyDesc;
		if (FrameCopySurface && SUCCEEDED(FrameCopySurface->GetDesc(&CopyDesc)) && (CopyDesc.Width != Desc.Width || CopyDesc.Height != Desc.Height || CopyDesc.Format != Desc.Format)) {
			ReleaseAndClear(FrameCopySurface);
			ReleaseAndClear(FrameCopy);
		}
		if (!FrameCopy) {
			if (FAILED(Device->CreateTexture(Desc.Width, Desc.Height, 1, D3DUSAGE_RENDERTARGET, Desc.Format, D3DPOOL_DEFAULT, &FrameCopy, NULL))) return false;
			if (FAILED(FrameCopy->GetSurfaceLevel(0, &FrameCopySurface))) {
				ReleaseAndClear(FrameCopy);
				return false;
			}
		}
		return SUCCEEDED(Device->StretchRect(BackBuffer, NULL, FrameCopySurface, NULL, D3DTEXF_NONE));

	}

	void SetEncodeConstants(IDirect3DDevice9* Device) {

		const SettingsMainStruct::HDR10Struct& Settings = TheSettingManager->SettingsMain.HDR10;
		const float PaperWhite = max(Settings.PaperWhite, 1.0f);
		float Peak = Settings.PeakBrightness > 0.0f ? Settings.PeakBrightness : (DisplayPeakNits > 0.0f ? DisplayPeakNits : kFallbackPeakNits);
		Peak = max(Peak, PaperWhite);
		const float HighlightStart = min(max(Settings.HighlightStart, 0.0f), 0.99f);
		const float Gamma = max(Settings.Gamma, 0.1f);
		const float GamutExpansion = min(max(Settings.GamutExpansion, 0.0f), 1.0f);
		const float ShoulderTop = Peak / PaperWhite - HighlightStart;
		const float ShoulderRange = max(powf(max(Settings.HighlightMax, 0.0f), Gamma) - HighlightStart, 0.01f);
		const float ShoulderCurvature = 1.0f / ShoulderTop - 1.0f / ShoulderRange;

		const float Constants[8] = {
			PaperWhite / 10000.0f, ShoulderCurvature, HighlightStart, Gamma,
			GamutExpansion, ShoulderRange, 0.0f, 0.0f,
		};
		Device->SetPixelShaderConstantF(0, Constants, 2);

	}

	void DrawEncodePass(IDirect3DDevice9* Device, IDirect3DSurface9* BackBuffer, IDirect3DTexture9* Source) {

		Device->SetRenderTarget(0, BackBuffer);
		for (DWORD i = 1; i < 4; i++) Device->SetRenderTarget(i, NULL);
		Device->SetDepthStencilSurface(NULL);

		Device->SetVertexShader(QuadVertexShader);
		Device->SetPixelShader(EncodePixelShader);
		Device->SetTexture(0, Source);
		Device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
		Device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
		Device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
		Device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
		Device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
		Device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
		Device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
		Device->SetRenderState(D3DRS_ZENABLE, FALSE);
		Device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
		Device->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
		Device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
		Device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
		Device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
		Device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
		Device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
		Device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
		Device->SetRenderState(D3DRS_FOGENABLE, FALSE);
		SetEncodeConstants(Device);
		Device->SetStreamSource(0, Quad, 0, sizeof(QuadVertex));
		Device->SetFVF(kQuadFVF);
		Device->DrawPrimitive(D3DPT_TRIANGLESTRIP, 0, 2);

	}

	/// Reads the finished frame (straight from the FP16 stand-in, else a copy of the back buffer) and
	/// draws it back over the back buffer PQ-encoded. The whole device state and the bound targets are
	/// restored, so the engine's render-state cache stays true.
	void EncodeFrame() {

		IDirect3DDevice9* Device = TheRenderManager ? TheRenderManager->device : NULL;
		if (!Device) return;

		IDirect3DSurface9* BackBuffer = NULL;
		if (FAILED(Device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &BackBuffer)) || !BackBuffer) return;
		D3DSURFACE_DESC Desc;
		if (FAILED(BackBuffer->GetDesc(&Desc)) || !EnsureResources(Device, Desc)) {
			BackBuffer->Release();
			return;
		}
		IDirect3DTexture9* Source = StandIn;
		if (StandInBound()) {
			ReleaseAndClear(FrameCopySurface);
			ReleaseAndClear(FrameCopy);
		}
		else if (CopyBackBuffer(Device, BackBuffer, Desc)) {
			Source = FrameCopy;
		}
		else {
			BackBuffer->Release();
			FallBackToSdr("cannot copy the back buffer");
			return;
		}

		if (SavedState) SavedState->Capture();
		else if (FAILED(Device->CreateStateBlock(D3DSBT_ALL, &SavedState))) {
			SavedState = NULL;
			BackBuffer->Release();
			FallBackToSdr("cannot capture the device state");
			return;
		}
		IDirect3DSurface9* PreviousTargets[4] = {};
		IDirect3DSurface9* PreviousDepth = NULL;
		for (DWORD i = 0; i < 4; i++) Device->GetRenderTarget(i, &PreviousTargets[i]);
		Device->GetDepthStencilSurface(&PreviousDepth);

		const bool InOwnScene = SUCCEEDED(Device->BeginScene());
		DrawEncodePass(Device, BackBuffer, Source);
		if (InOwnScene) Device->EndScene();

		// Targets first: SetRenderTarget resets the viewport, which the state block restores.
		for (DWORD i = 0; i < 4; i++) {
			if (!PreviousTargets[i]) continue;
			Device->SetRenderTarget(i, PreviousTargets[i]);
			PreviousTargets[i]->Release();
		}
		Device->SetDepthStencilSurface(PreviousDepth);
		if (PreviousDepth) PreviousDepth->Release();
		SavedState->Apply();
		BackBuffer->Release();

	}

	bool __fastcall TrackPresentScene(void* This, void* Edx) {

		if (HdrActive) EncodeFrame();
		const bool Presented = PresentScene(This, Edx);
		if (HdrActive && TheRenderManager) BindStandIn(TheRenderManager->device);
		return Presented;

	}

}

HRESULT CreateDeviceWithHdr10(IDirect3D9* D3DInterface, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DDevice9** ppReturnedDeviceInterface) {

	IDxvkExtInterface* ExtInterface = NULL;
	const bool IsDxvk = SUCCEEDED(D3DInterface->QueryInterface(__uuidof(IDxvkExtInterface), (void**)&ExtInterface)) && ExtInterface;
	if (ExtInterface) ExtInterface->Release();
	if (!IsDxvk) {
		Logger::Log("[HDR10] the d3d9 runtime is not DXVK, which has the only HDR path; output stays SDR");
		return D3DInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPresentationParameters, ppReturnedDeviceInterface);
	}
	LogPresentParameters("requested", pPresentationParameters);

	const D3DFORMAT OriginalFormat = pPresentationParameters->BackBufferFormat;
	RequestHdr10BackBuffer(D3DInterface, Adapter, DeviceType, pPresentationParameters);
	HRESULT Result = D3DInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPresentationParameters, ppReturnedDeviceInterface);
	if (FAILED(Result)) {
		Logger::Log("[HDR10] CreateDevice with A2R10G10B10 failed (%08X); retrying with the original format, output stays SDR", (UInt32)Result);
		pPresentationParameters->BackBufferFormat = OriginalFormat;
		return D3DInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPresentationParameters, ppReturnedDeviceInterface);
	}
	if (!*ppReturnedDeviceInterface) return Result;

	LogPresentParameters("created", pPresentationParameters);
	HdrActive = EnableHdr10Swapchain(*ppReturnedDeviceInterface);
	Logger::Log("[HDR10] output is %s", HdrActive ? "HDR10" : "SDR on a 10-bit back buffer");
	return Result;

}

void CreateHdr10OutputHook() {

	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(&(PVOID&)PresentScene, &TrackPresentScene);
	DetourTransactionCommit();

}
