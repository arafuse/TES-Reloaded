#include "BarkParallax.h"

static const void*	VFTSpeedTreeBranchProperty	= (void*)0x00A92A94;
static const UInt32	kBarkHeightSampler			= 12;
static const UInt32	kBarkTextureRegister		= 42;

static BarkShader	Shaders[BarkPass_Count]		= {};
static bool			Available					= false;

static bool Enabled() {

	return Available && TheSettingManager->SettingsMain.Shaders.POM;

}

void BarkParallax::Load() {

	bool Loaded = true;
	for (int i = 0; i < BarkPass_Count && Loaded; i++) {
		BarkShader& Shader = Shaders[i];
		Shader.Name = BarkShaderName((BarkPass)i);
		Shader.WritesRelief = BarkPassWritesRelief((BarkPass)i);
		Shader.Prog = new ShaderRecord();
		Loaded = Shader.Prog->LoadShader(Shader.Name) &&
			SUCCEEDED(TheRenderManager->device->CreatePixelShader((const DWORD*)Shader.Prog->Function, &Shader.Handle));
	}
	Available = Loaded;
	if (Available) return;

	for (BarkShader& Shader : Shaders) {
		if (Shader.Handle) Shader.Handle->Release();
		delete Shader.Prog;
		Shader = {};
	}
	Logger::Log("WARNING: the bark parallax shaders are not all available, so tree bark stays flat. Set CompileShaders = 1 once to compile them.");

}

const BarkShader* BarkParallax::ForDraw(const NiD3DVertexShaderEx* VertexShader, const NiD3DPixelShaderEx* PixelShader) {

	if (PixelShader->Bark == BarkPass_None || VertexShader->Bark != PixelShader->Bark) return NULL;
	// Only our vertex shader override outputs the view vector the bark shaders read.
	return Enabled() && VertexShader->ShaderProg ? &Shaders[PixelShader->Bark] : NULL;

}

static NiTexture* GetBarkDiffuse(NiGeometry* Geometry) {

	BSShaderProperty* LProp = Geometry ? (BSShaderProperty*)Geometry->GetProperty(NiProperty::PropertyType::kType_Lighting) : NULL;
	if (!LProp || *(void**)LProp != VFTSpeedTreeBranchProperty) return NULL;
	NiTexture** Diffuse = ((BSShaderPPLightingProperty*)LProp)->textures[0];
	return Diffuse ? *Diffuse : NULL;

}

void BarkParallax::BindTree(NiGeometry* Geometry) {

	if (!Enabled()) return;

	IDirect3DDevice9* Device = TheRenderManager->device;
	D3DXVECTOR4 BarkTexture(0.0f, 0.0f, 0.0f, 0.0f);
	NiTexture* Diffuse = GetBarkDiffuse(Geometry);
	UInt32 Height = Diffuse ? Diffuse->GetHeight() : 0;
	if (Height && Diffuse->rendererData && Diffuse->rendererData->dTexture) {
		BarkTexture.x = (float)Diffuse->GetWidth() / Height;
		BarkTexture.y = 1.0f;
		Device->SetTexture(kBarkHeightSampler, Diffuse->rendererData->dTexture);
		TheRenderManager->SetSamplerState(kBarkHeightSampler, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
		TheRenderManager->SetSamplerState(kBarkHeightSampler, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
		TheRenderManager->SetSamplerState(kBarkHeightSampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
		// The SetSamplerState hook raises this to anisotropic when anisotropic filtering is on.
		TheRenderManager->SetSamplerState(kBarkHeightSampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
		TheRenderManager->SetSamplerState(kBarkHeightSampler, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
		int Anisotropy = TheSettingManager->SettingsMain.Main.AnisotropicFilter;
		if (Anisotropy >= 2) Device->SetSamplerState(kBarkHeightSampler, D3DSAMP_MAXANISOTROPY, Anisotropy);
	}
	Device->SetPixelShaderConstantF(kBarkTextureRegister, (const float*)&BarkTexture, 1);

}
