#include "Hdr10Output.h"

namespace {

	const UInt32 kPresentScene = 0x00769340;	// NiDX9Renderer::PresentScene: presents every display target

	// Full-screen movies and still images run in loops of their own and call IDirect3DDevice9::Present
	// directly, so they never reach PresentScene.
	const UInt32 kMoviePresent = 0x004107B5;
	const UInt32 kMoviePresentReturn = 0x004107C8;
	const UInt32 kStillImagePresent = 0x004109DB;
	const UInt32 kStillImagePresentReturn = 0x004109EB;
	const UInt32 kCurrentMovie = 0x00B33428;	// EngineMovie*, NULL when no movie is open

	/// The engine's movie player record.
	struct EngineMovie {
		enum MovieState : UInt32 {
			kState_Closed			= 0,
			kState_FullScreen		= 1,	///< plays in its own loop
			kState_MenuBackground	= 2,	///< drawn under the menus of a normal frame
		};

		void*		Bink;
		UInt32		Unk04[7];
		MovieState	State;
	};
	static_assert(offsetof(EngineMovie, State) == 0x20, "EngineMovie layout");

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
	UINT					FrameWidth = 0;
	UINT					FrameHeight = 0;
	D3DFORMAT				FrameFormat = D3DFMT_UNKNOWN;

	bool (__fastcall* PresentScene)(void*, void*) = (bool (__fastcall*)(void*, void*))kPresentScene;

	void LogPresentParameters(const char* Label, const D3DPRESENT_PARAMETERS* Params) {

		Logger::Log("[HDR10] %s: %ux%u format %u, %u back buffers, multisample %u, windowed %u, swap effect %u",
			Label, Params->BackBufferWidth, Params->BackBufferHeight, (UInt32)Params->BackBufferFormat, Params->BackBufferCount,
			(UInt32)Params->MultiSampleType, (UInt32)Params->Windowed, (UInt32)Params->SwapEffect);

	}

	/// Returns whether the runtime is DXVK, which has the only HDR path.
	bool IsDxvkRuntime(IDirect3D9* D3DInterface) {

		IDxvkExtInterface* ExtInterface = NULL;
		const bool IsDxvk = SUCCEEDED(D3DInterface->QueryInterface(__uuidof(IDxvkExtInterface), (void**)&ExtInterface)) && ExtInterface;
		if (ExtInterface) ExtInterface->Release();
		return IsDxvk;

	}

	/// Returns whether SKIF has injected Special K into the game. The DLL is loaded well before the device is
	/// created, and it has its own SDR to HDR conversion, which must not run on top of ours.
	bool IsSpecialKInjected() {

		return GetModuleHandleA("SpecialK32.dll") != NULL;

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

	/// Returns the swapchain to sRGB so a frame the pass cannot encode is not shown as PQ.
	void FallBackToSdr(const char* Reason) {

		HdrActive = false;
		HRESULT Result = Swapchain ? Swapchain->SetColorSpace(kVkColorSpaceSrgbNonlinear) : E_FAIL;
		Logger::Log("ERROR: HDR10 output disabled (%s); swapchain back to SRGB_NONLINEAR = %08X", Reason, (UInt32)Result);

	}

	template <typename T> void ReleaseAndClear(T*& Object) {

		if (Object) Object->Release();
		Object = NULL;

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

	/// Builds the copy target and the quad for the back buffer's size; the UVs carry the half-texel
	/// offset D3D9 needs to sample texel centres.
	bool CreateFrameResources(IDirect3DDevice9* Device, const D3DSURFACE_DESC& Desc) {

		ReleaseAndClear(FrameCopySurface);
		ReleaseAndClear(FrameCopy);
		ReleaseAndClear(Quad);
		if (FAILED(Device->CreateTexture(Desc.Width, Desc.Height, 1, D3DUSAGE_RENDERTARGET, Desc.Format, D3DPOOL_DEFAULT, &FrameCopy, NULL))) return false;
		if (FAILED(FrameCopy->GetSurfaceLevel(0, &FrameCopySurface))) return false;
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
		FrameFormat = Desc.Format;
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
		if (!FrameCopy || Desc.Width != FrameWidth || Desc.Height != FrameHeight || Desc.Format != FrameFormat) {
			if (!CreateFrameResources(Device, Desc)) {
				FallBackToSdr("cannot create the frame copy");
				return false;
			}
		}
		return true;

	}

	/// Returns whether the engine draws a movie behind the menus of the current frame.
	bool IsMenuMovieShown() {

		const EngineMovie* Movie = *(EngineMovie**)kCurrentMovie;
		return Movie && Movie->Bink && Movie->State == EngineMovie::kState_MenuBackground;

	}

	void SetEncodeConstants(IDirect3DDevice9* Device, bool ExpandGamut) {

		const SettingsMainStruct::HDR10Struct& Settings = TheSettingManager->SettingsMain.HDR10;
		const float PaperWhite = max(Settings.PaperWhite, 1.0f);
		float Peak = Settings.PeakBrightness > 0.0f ? Settings.PeakBrightness : (DisplayPeakNits > 0.0f ? DisplayPeakNits : kFallbackPeakNits);
		Peak = max(Peak, PaperWhite);
		const float HighlightStart = min(max(Settings.HighlightStart, 0.0f), 0.99f);
		const float Gamma = max(Settings.Gamma, 0.1f);
		const float GamutExpansion = ExpandGamut ? min(max(Settings.GamutExpansion, 0.0f), 1.0f) : 0.0f;

		const float Constants[8] = {
			PaperWhite / 10000.0f, Peak / PaperWhite - 1.0f, HighlightStart, Gamma,
			GamutExpansion, 1.0f / (1.0f - HighlightStart), 0.0f, 0.0f,
		};
		Device->SetPixelShaderConstantF(0, Constants, 2);

	}

	void DrawEncodePass(IDirect3DDevice9* Device, IDirect3DSurface9* BackBuffer, bool ExpandGamut) {

		Device->SetRenderTarget(0, BackBuffer);
		for (DWORD i = 1; i < 4; i++) Device->SetRenderTarget(i, NULL);
		Device->SetDepthStencilSurface(NULL);

		Device->SetVertexShader(QuadVertexShader);
		Device->SetPixelShader(EncodePixelShader);
		Device->SetTexture(0, FrameCopy);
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
		SetEncodeConstants(Device, ExpandGamut);
		Device->SetStreamSource(0, Quad, 0, sizeof(QuadVertex));
		Device->SetFVF(kQuadFVF);
		Device->DrawPrimitive(D3DPT_TRIANGLESTRIP, 0, 2);

	}

	/// Copies the finished SDR frame and draws it back over the back buffer PQ-encoded. The whole
	/// device state and the bound targets are restored, so the engine's render-state cache stays true.
	/// ExpandGamut is false for video, whose colours are finished BT.709.
	void EncodeFrame(bool ExpandGamut) {

		IDirect3DDevice9* Device = TheRenderManager ? TheRenderManager->device : NULL;
		if (!Device) return;

		IDirect3DSurface9* BackBuffer = NULL;
		if (FAILED(Device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &BackBuffer)) || !BackBuffer) return;
		D3DSURFACE_DESC Desc;
		if (FAILED(BackBuffer->GetDesc(&Desc)) || !EnsureResources(Device, Desc)) {
			BackBuffer->Release();
			return;
		}
		if (FAILED(Device->StretchRect(BackBuffer, NULL, FrameCopySurface, NULL, D3DTEXF_NONE))) {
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
		DrawEncodePass(Device, BackBuffer, ExpandGamut);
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

		if (HdrActive) EncodeFrame(!IsMenuMovieShown());
		return PresentScene(This, Edx);

	}

	/// Replaces the engine's direct Present of a full-screen movie frame or still image.
	void __cdecl PresentMovieFrame() {

		if (HdrActive) EncodeFrame(false);
		TheRenderManager->device->Present(NULL, NULL, NULL, NULL);

	}

}

HRESULT CreateDeviceWithHdr10(IDirect3D9* D3DInterface, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DDevice9** ppReturnedDeviceInterface) {

	const char* SkipReason = NULL;
	if (!IsDxvkRuntime(D3DInterface)) SkipReason = "the d3d9 runtime is not DXVK, which has the only HDR path";
	else if (IsSpecialKInjected()) SkipReason = "Special K (SKIF) is active and handles HDR itself";
	if (SkipReason) {
		Logger::Log("[HDR10] %s; HDR10 output is off", SkipReason);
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

	WriteRelCall(kMoviePresent, (UInt32)PresentMovieFrame);
	WriteRelJump(kMoviePresent + 5, kMoviePresentReturn);
	WriteRelCall(kStillImagePresent, (UInt32)PresentMovieFrame);
	WriteRelJump(kStillImagePresent + 5, kStillImagePresentReturn);

}
