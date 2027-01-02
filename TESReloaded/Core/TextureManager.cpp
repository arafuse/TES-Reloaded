#include "GrassTrail.h"
#include "FarTerrainShadow.h"
#include "ValleyMist.h"
#define WordSampler2D "sampler2D"
#define WordSampler3D "sampler3D"
#define WordSamplerCUBE "samplerCU"
#define WordSamplerDelimeter "};"
#define WordSamplerStateDelimeter ";"
#define WordRegister "register(s"
#define WordRegisterDelimeter ")"
#define WordTextureName "string ResourceName = \x22"
#define WordTextureNameDelimeter "\x22;"

TextureRecord::TextureRecord() {

	Texture = NULL;
	for (int i = 0; i < SamplerStatesMax; i++) SamplerStates[i] = 0;
	PackedStateCount = 0;

}

bool TextureRecord::LoadTexture(TextureRecordType Type, const char* Filename) {

	IDirect3DTexture9* Tex = NULL;
	IDirect3DVolumeTexture9* TexV = NULL;
	IDirect3DCubeTexture9* TexC = NULL;

	switch (Type) {
		case TextureRecordType_PlanarBuffer:
			D3DXCreateTextureFromFileA(TheRenderManager->device, Filename, &Tex);
			if (Tex == NULL) return false;
			Texture = Tex;
			break;
		case TextureRecordType_VolumeBuffer:
			D3DXCreateVolumeTextureFromFileA(TheRenderManager->device, Filename, &TexV);
			if (TexV == NULL) return false;
			Texture = TexV;
			break;
		case TextureRecordType_CubeBuffer:
			D3DXCreateCubeTextureFromFileA(TheRenderManager->device, Filename, &TexC);
			if (TexC == NULL) return false;
			Texture = TexC;
			break;
		case TextureRecordType_SourceBuffer:
			Texture = TheShaderManager->SourceTexture;
			break;
		case TextureRecordType_RenderedBuffer:
			Texture = TheShaderManager->RenderedTexture;
			break;
		case TextureRecordType_TAABuffer:
			Texture = TheShaderManager->TAATexture;
			break;
		case TextureRecordType_DepthBuffer:
			Texture = TheRenderManager->DepthTexture;
			break;
		case TextureRecordType_DepthBufferPreWater:
			Texture = TheRenderManager->DepthTexturePreWater;
			break;
		case TextureRecordType_ShadowMapBufferNear:
			Texture = TheShadowManager->ShadowMapTexture[ShadowManager::ShadowMapTypeEnum::MapNear];
			break;
		case TextureRecordType_ShadowMapBufferFar:
			Texture = TheShadowManager->ShadowMapTexture[ShadowManager::ShadowMapTypeEnum::MapFar];
			break;
		case TextureRecordType_FarTerrainShadowMap:
			Texture = FarTerrainShadow::Texture();
			break;
		case TextureRecordType_FarTerrainShadowMapPrev:
			Texture = FarTerrainShadow::PreviousTexture();
			break;
		case TextureRecordType_ValleyMistMap:
			Texture = ValleyMist::Texture();
			break;
		case TextureRecordType_ValleyMistMapPrev:
			Texture = ValleyMist::PreviousTexture();
			break;
		case TextureRecordType_ValleyMistNoise:
			Texture = ValleyMist::NoiseTexture();
			break;
		case TextureRecordType_OrthoMapBuffer:
			Texture = TheShadowManager->ShadowMapTexture[ShadowManager::ShadowMapTypeEnum::MapOrtho];
			break;
		case TextureRecordType_ShadowMapBufferSkin:
			Texture = TheShadowManager->ShadowMapTexture[ShadowManager::ShadowMapTypeEnum::MapSkin];
			break;
		case TextureRecordType_ShadowMapBufferNearPrev:
			Texture = TheShadowManager->ShadowMapTexturePrev[0];
			break;
		case TextureRecordType_ShadowMapBufferFarPrev:
			Texture = TheShadowManager->ShadowMapTexturePrev[1];
			break;
		case TextureRecordType_POMDepthBuffer:
			Texture = TheShaderManager->POMDepthTexture;
			break;
		case TextureRecordType_GrassTrailTall:
			Texture = GrassTrail::TallTexture();
			break;
		case TextureRecordType_GrassTrailGround:
			Texture = GrassTrail::GroundTexture();
			break;
		case TextureRecordType_GrassTrailShrub:
			Texture = GrassTrail::ShrubTexture();
			break;
		case TextureRecordType_GrassTrailFarTall:
			Texture = GrassTrail::FarTallTexture();
			break;
		case TextureRecordType_GrassTrailFarShrub:
			Texture = GrassTrail::FarShrubTexture();
			break;
		default:
			if (Type >= TextureRecordType_ShadowCubeMapBuffer0 && Type <= TextureRecordType_ShadowCubeMapBufferLast)
				Texture = TheShadowManager->ShadowCubeMapTexture[Type - TextureRecordType_ShadowCubeMapBuffer0];
			break;
	}	
	return true;

}

void TextureRecord::SetSamplerState(D3DSAMPLERSTATETYPE SamplerType, DWORD Value) {

	SamplerStates[0] = 1;
	SamplerStates[SamplerType] = Value;

}

// Compacts SamplerStates into PackedStates for the per-bind loop.
//
// Zero-VALUED states are skipped, which preserves the existing behaviour exactly rather than tidying
// it: SamplerStates uses 0 for "not set", so a shader declaring MIPFILTER = NONE (D3DTEXF_NONE == 0)
// or SRGBTEXTURE = FALSE has never actually had that state applied. Packing those in would start
// applying them and change how those shaders sample. That may well be a real bug, but it is a
// rendering change and not this one's to make.
void TextureRecord::PackSamplerStates() {

	PackedStateCount = 0;
	if (!SamplerStates[0]) return;	// slot 0 is the "any states at all" flag, not a sampler state
	for (int t = 1; t < SamplerStatesMax; t++) {
		if (!SamplerStates[t]) continue;
		PackedStates[PackedStateCount].Type = (D3DSAMPLERSTATETYPE)t;
		PackedStates[PackedStateCount].Value = SamplerStates[t];
		PackedStateCount++;
	}

}

TextureManager::TextureManager() {

	Logger::Log("Starting the textures manager...");
	TheTextureManager = this;

}

TextureRecord* TextureManager::LoadTexture(const char* ShaderSource, UInt32 RegisterIndex) {
	
	char Path[MAX_PATH];
	char Filename[80];
	char Register[3];
	char WordSampler[10];
	char SamplerState[20];
	char SamplerType[2] = { 0 };
	const char* Sampler;
	const char* SamplerRegister;
	const char* SamplerParser;
	const char* Word;
	std::string WordSamplerType[SamplerStatesMax];
	std::string WordTextureAddress[6];
	std::string WordTextureFilterType[4];
	std::string WordSRGBType[2];
	TextureRecordType Type = TextureRecordType_None;

	WordSamplerType[0] = "";
	WordSamplerType[D3DSAMP_ADDRESSU] = "ADDRESSU";
	WordSamplerType[D3DSAMP_ADDRESSV] = "ADDRESSV";
	WordSamplerType[D3DSAMP_ADDRESSW] = "ADDRESSW";
	WordSamplerType[D3DSAMP_BORDERCOLOR] = "BORDERCOLOR";
	WordSamplerType[D3DSAMP_MAGFILTER] = "MAGFILTER";
	WordSamplerType[D3DSAMP_MINFILTER] = "MINFILTER";
	WordSamplerType[D3DSAMP_MIPFILTER] = "MIPFILTER";
	WordSamplerType[D3DSAMP_MIPMAPLODBIAS] = "MIPMAPLODBIAS";
	WordSamplerType[D3DSAMP_MAXMIPLEVEL] = "MAXMIPLEVEL";
	WordSamplerType[D3DSAMP_MAXANISOTROPY] = "MAXANISOTROPY";
	WordSamplerType[D3DSAMP_SRGBTEXTURE] = "SRGBTEXTURE";
	WordTextureAddress[0] = "";
	WordTextureAddress[D3DTADDRESS_WRAP] = "WRAP";
	WordTextureAddress[D3DTADDRESS_MIRROR] = "MIRROR";
	WordTextureAddress[D3DTADDRESS_CLAMP] = "CLAMP";
	WordTextureAddress[D3DTADDRESS_BORDER] = "BORDER";
	WordTextureAddress[D3DTADDRESS_MIRRORONCE] = "MIRRORONCE";
	WordTextureFilterType[D3DTEXF_NONE] = "NONE";
	WordTextureFilterType[D3DTEXF_POINT] = "POINT";
	WordTextureFilterType[D3DTEXF_LINEAR] = "LINEAR";
	WordTextureFilterType[D3DTEXF_ANISOTROPIC] = "ANISOTROPIC";
	WordSRGBType[0] = "FALSE";
	WordSRGBType[1] = "TRUE";

	TextureRecord* NewTextureRecord = new TextureRecord();
	for (int i = 0; i < 3; i++) {
		if (i == 0) strcpy(WordSampler, WordSampler2D);
		if (i == 1) strcpy(WordSampler, WordSampler3D);
		if (i == 2) strcpy(WordSampler, WordSamplerCUBE);
		Sampler = strstr(ShaderSource, WordSampler);
		while (Sampler) {
			SamplerRegister = strstr(Sampler, WordRegister);
			memset(Register, NULL, 3);
			strncpy(Register, SamplerRegister + strlen(WordRegister), strstr(SamplerRegister, WordRegisterDelimeter) - (SamplerRegister + strlen(WordRegister)));
			if (atoi(Register) == RegisterIndex) {
				SamplerParser = strstr(Sampler, WordSourceBuffer);
				if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
					Type = TextureRecordType_SourceBuffer;
					strcpy(Filename, WordSourceBuffer);
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordRenderedBuffer);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_RenderedBuffer;
						strcpy(Filename, WordRenderedBuffer);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordTAABuffer);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_TAABuffer;
						strcpy(Filename, WordTAABuffer);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordPOMDepthBuffer);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_POMDepthBuffer;
						strcpy(Filename, WordPOMDepthBuffer);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordGrassTrailTall);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_GrassTrailTall;
						strcpy(Filename, WordGrassTrailTall);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordGrassTrailGround);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_GrassTrailGround;
						strcpy(Filename, WordGrassTrailGround);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordGrassTrailShrub);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_GrassTrailShrub;
						strcpy(Filename, WordGrassTrailShrub);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordGrassTrailFarTall);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_GrassTrailFarTall;
						strcpy(Filename, WordGrassTrailFarTall);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordGrassTrailFarShrub);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_GrassTrailFarShrub;
						strcpy(Filename, WordGrassTrailFarShrub);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordDepthBufferPreWater);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_DepthBufferPreWater;
						strcpy(Filename, WordDepthBufferPreWater);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordDepthBuffer);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_DepthBuffer;
						strcpy(Filename, WordDepthBuffer);
					}
				}
				// Must precede the Near/Far blocks: strstr matches prefixes, so testing
				// "TESR_ShadowMapBufferNear" first would claim the Prev sampler. Same reason
				// WordDepthBufferPreWater is tested before WordDepthBuffer.
				if (!Type) {
					SamplerParser = strstr(Sampler, WordShadowMapBufferNearPrev);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ShadowMapBufferNearPrev;
						strcpy(Filename, WordShadowMapBufferNearPrev);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordShadowMapBufferFarPrev);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ShadowMapBufferFarPrev;
						strcpy(Filename, WordShadowMapBufferFarPrev);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordShadowMapBufferNear);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ShadowMapBufferNear;
						strcpy(Filename, WordShadowMapBufferNear);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordShadowMapBufferFar);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ShadowMapBufferFar;
						strcpy(Filename, WordShadowMapBufferFar);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordShadowMapBufferSkin);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ShadowMapBufferSkin;
						strcpy(Filename, WordShadowMapBufferSkin);
					}
				}
				// Before WordFarTerrainShadowMap, which is a prefix of it.
				if (!Type) {
					SamplerParser = strstr(Sampler, WordFarTerrainShadowMapPrev);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_FarTerrainShadowMapPrev;
						strcpy(Filename, WordFarTerrainShadowMapPrev);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordFarTerrainShadowMap);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_FarTerrainShadowMap;
						strcpy(Filename, WordFarTerrainShadowMap);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordValleyMistNoise);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ValleyMistNoise;
						strcpy(Filename, WordValleyMistNoise);
					}
				}
				// Before WordValleyMistMap, which is a prefix of it.
				if (!Type) {
					SamplerParser = strstr(Sampler, WordValleyMistMapPrev);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ValleyMistMapPrev;
						strcpy(Filename, WordValleyMistMapPrev);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordValleyMistMap);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_ValleyMistMap;
						strcpy(Filename, WordValleyMistMap);
					}
				}
				if (!Type) {
					SamplerParser = strstr(Sampler, WordOrthoMapBuffer);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = TextureRecordType_OrthoMapBuffer;
						strcpy(Filename, WordOrthoMapBuffer);
					}
				}
				// Highest slot first: strstr matches prefixes, so "...Buffer1" would claim "...Buffer10".
				for (int Slot = PointShadowLightMax - 1; Slot >= 0 && !Type; Slot--) {
					char WordCubeMap[40];
					sprintf_s(WordCubeMap, "%s%d", WordShadowCubeMapBuffer, Slot);
					SamplerParser = strstr(Sampler, WordCubeMap);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						Type = (TextureRecordType)(TextureRecordType_ShadowCubeMapBuffer0 + Slot);
						strcpy(Filename, WordCubeMap);
					}
				}
				if (!Type) {
					SamplerParser = strstr(SamplerRegister, WordTextureName);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						strncpy(SamplerType, Sampler + strlen(WordSampler) - 2, 1);
						if (SamplerType[0] == '2')
							Type = TextureRecordType_PlanarBuffer;
						else if (SamplerType[0] == '3')
							Type = TextureRecordType_VolumeBuffer;
						else if (SamplerType[0] == 'C')
							Type = TextureRecordType_CubeBuffer;
						memset(Filename, NULL, 80);
						strncpy(Filename, SamplerParser + strlen(WordTextureName), strstr(SamplerParser, WordTextureNameDelimeter) - (SamplerParser + strlen(WordTextureName)));
					}
				}
				SamplerParser = strstr(SamplerRegister, WordRegister);
				for (int s = 1; s < SamplerStatesMax; s++) {
					Word = WordSamplerType[s].c_str();
					SamplerParser = strstr(SamplerRegister, Word);
					if (SamplerParser && SamplerParser < strstr(Sampler, WordSamplerDelimeter)) {
						memset(SamplerState, NULL, 20);
						strncpy(SamplerState, SamplerParser + strlen(Word), strstr(SamplerParser, WordSamplerStateDelimeter) - (SamplerParser + strlen(Word)));
						for (int v = 1; v < 6; v++) {
							Word = WordTextureAddress[v].c_str();
							if (strstr(SamplerState, Word)) {
								NewTextureRecord->SetSamplerState((D3DSAMPLERSTATETYPE)s, v);
								break;
							}
						}
						for (int v = 0; v < 4; v++) {
							Word = WordTextureFilterType[v].c_str();
							if (strstr(SamplerState, Word)) {
								NewTextureRecord->SetSamplerState((D3DSAMPLERSTATETYPE)s, v);
								break;
							}
						}
						for (int v = 0; v < 2; v++) {
							Word = WordSRGBType[v].c_str();
							if (strstr(SamplerState, Word)) {
								NewTextureRecord->SetSamplerState((D3DSAMPLERSTATETYPE)s, v);
								break;
							}
						}
					}
				}
				break;
			}
			Sampler = strstr(SamplerRegister, WordSampler);
		}
		if (Type) break;
	}
	if (Type) {
		if (Type >= TextureRecordType_SourceBuffer && Type <= TextureRecordType_Max)
			strcpy(Path, Filename);
		else {
			strcpy(Path, "Data\\Textures\\");
			strcat(Path, Filename);
		}
		TextureList::iterator t = Textures.find(std::string(Path));
		if (t == Textures.end()) {
			if (NewTextureRecord->LoadTexture(Type, Path)) {
				Textures[std::string(Path)] = NewTextureRecord;
				Logger::Log("Texture loaded: %s", Path);
			}
			else 
				Logger::Log("ERROR: Cannot load texture %s", Path);
		}
		else {
			NewTextureRecord->Texture = t->second->Texture;
			Logger::Log("Texture linked: %s", Path);
		}
	}
	NewTextureRecord->PackSamplerStates();
	return NewTextureRecord;

}
