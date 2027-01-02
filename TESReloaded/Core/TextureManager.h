#pragma once
#define SamplerStatesMax 12
#define WordSourceBuffer "TESR_SourceBuffer"
#define WordRenderedBuffer "TESR_RenderedBuffer"
#define WordTAABuffer "TESR_TAABuffer"
#define WordDepthBuffer "TESR_DepthBuffer"
#define WordDepthBufferPreWater "TESR_DepthBufferPreWater"
#define WordPOMDepthBuffer "TESR_POMDepthBuffer"
#define WordGrassTrailTall "TESR_GrassTrailTall"
#define WordGrassTrailGround "TESR_GrassTrailGround"
#define WordGrassTrailShrub "TESR_GrassTrailShrub"
#define WordGrassTrailFarTall "TESR_GrassTrailFarTall"
#define WordGrassTrailFarShrub "TESR_GrassTrailFarShrub"
#define WordShadowMapBufferNear "TESR_ShadowMapBufferNear"
#define WordShadowMapBufferFar "TESR_ShadowMapBufferFar"
#define WordShadowMapBufferSkin "TESR_ShadowMapBufferSkin"
#define WordShadowMapBufferNearPrev "TESR_ShadowMapBufferNearPrev"
#define WordShadowMapBufferFarPrev "TESR_ShadowMapBufferFarPrev"
#define WordFarTerrainShadowMap "TESR_FarTerrainShadowMap"
#define WordFarTerrainShadowMapPrev "TESR_FarTerrainShadowMapPrev"
#define WordValleyMistMap "TESR_ValleyMistMap"
#define WordValleyMistMapPrev "TESR_ValleyMistMapPrev"
#define WordValleyMistNoise "TESR_ValleyMistNoise"
#define WordOrthoMapBuffer "TESR_OrthoMapBuffer"
#define WordShadowCubeMapBuffer "TESR_ShadowCubeMapBuffer"	// followed by the point-light slot number

enum TextureRecordType {
	TextureRecordType_None,
	TextureRecordType_PlanarBuffer,
	TextureRecordType_VolumeBuffer,
	TextureRecordType_CubeBuffer,
	TextureRecordType_SourceBuffer,
	TextureRecordType_RenderedBuffer,
	TextureRecordType_TAABuffer,
	TextureRecordType_DepthBuffer,
	TextureRecordType_DepthBufferPreWater,
	TextureRecordType_ShadowMapBufferNear,
	TextureRecordType_ShadowMapBufferFar,
	TextureRecordType_ShadowMapBufferSkin,
	TextureRecordType_ShadowMapBufferNearPrev,
	TextureRecordType_ShadowMapBufferFarPrev,
	TextureRecordType_FarTerrainShadowMap,
	TextureRecordType_FarTerrainShadowMapPrev,
	TextureRecordType_ValleyMistMap,
	TextureRecordType_ValleyMistMapPrev,
	TextureRecordType_ValleyMistNoise,
	TextureRecordType_OrthoMapBuffer,
	TextureRecordType_ShadowCubeMapBuffer0,	// one per point-light slot, up to ShadowCubeMapBufferLast
	TextureRecordType_ShadowCubeMapBufferLast = TextureRecordType_ShadowCubeMapBuffer0 + PointShadowLightMax - 1,
	TextureRecordType_POMDepthBuffer,
	TextureRecordType_GrassTrailTall,
	TextureRecordType_GrassTrailGround,
	TextureRecordType_GrassTrailShrub,
	TextureRecordType_GrassTrailFarTall,
	TextureRecordType_GrassTrailFarShrub,
	TextureRecordType_Max,
};

// One sampler state the shader source asked for, in the form the per-bind loop wants it.
struct SamplerStateEntry {
	D3DSAMPLERSTATETYPE		Type;
	DWORD					Value;
};

class TextureRecord
{
public:
	TextureRecord();

	bool					LoadTexture(TextureRecordType Type, const char* Filename);
	void					SetSamplerState(D3DSAMPLERSTATETYPE SamplerType, DWORD Value);
	void					PackSamplerStates();	// rebuild PackedStates from SamplerStates; call once after parsing

	IDirect3DBaseTexture9*	Texture;
	DWORD					SamplerStates[SamplerStatesMax];
	// The same states, compacted. ShaderRecord::SetCT runs on every shader-handle change and used to
	// scan all 12 sparse slots per texture to find the two or three that are set; it now walks this
	// instead. Rebuilt from the sparse array rather than appended to as states are parsed, so a state
	// the parser writes twice cannot land here twice.
	SamplerStateEntry		PackedStates[SamplerStatesMax];
	UInt32					PackedStateCount;

};

typedef std::map<std::string, TextureRecord*> TextureList;

class TextureManager // Never disposed
{
public:
	TextureManager();

	TextureRecord*			LoadTexture(const char* ShaderSource, UInt32 RegisterIndex);
	
	TextureList				Textures;
};