// Single-tap parallax for SpeedTree bark, shared by the BARK pixel shaders that BarkParallax.cpp swaps in
// for the shared SLS ones on branch draws.
//
// Same formula and shadow side channel as near land (Terrain/Includes/Parallax.hlsl). The height is the
// alpha of the bark diffuse, read through BarkHeight in every pass so that they all shift alike: the
// highlight passes bind no diffuse map of their own.
//
// BarkTexture and BarkHeight are set per tree and deliberately not named TESR_: for a batch's first tree
// the per-tree hook runs before SetCT, which would overwrite a TESR_ value.

float4 TESR_BarkParallaxData : register(c40);    // x = scale, y = -0.5 * scale, z = fade slope, w = fade bias
float4 TESR_BarkReliefData : register(c41);      // x = shadow relief (world units at height 1)
float4 BarkTexture : register(c42);              // x = width / height of the diffuse map, y = 1 when it is bound
sampler2D BarkHeight : register(s12);

// BaseUV       : un-displaced texture coordinate
// ParallaxView : xyz = tangent-space surface->eye vector (need not be normalized), w = eye distance
// Relief       : receives the height faded with eye distance, for BarkShadowDepth
// Returns the displaced texture coordinate. A height above 0.95 is an opaque or missing alpha channel,
// not a height map, and leaves the bark flat.
float2 BarkParallaxUV(float2 BaseUV, float4 ParallaxView, out float Relief) {
    float height = tex2D(BarkHeight, BaseUV).a;
    float live = (height <= 0.95 ? 1 : 0) * BarkTexture.y;
    float fade = saturate(ParallaxView.w * TESR_BarkParallaxData.z + TESR_BarkParallaxData.w) * live;
    Relief = height * fade;
    float2 dir = normalize(ParallaxView.xyz).xy * float2(1, BarkTexture.x);
    return BaseUV + (height * TESR_BarkParallaxData.x + TESR_BarkParallaxData.y) * fade * dir;
}

// Shadow side channel for COLOR1 (TESR_POMDepthBuffer): (geometric view depth, view depth of the relief
// point, 0, 1), lifted toward the eye like TerrainShadowDepth.
// ViewDepth    : interpolated clip-space w
// Relief       : from BarkParallaxUV
// ParallaxView : as for BarkParallaxUV
float4 BarkShadowDepth(float ViewDepth, float Relief, float4 ParallaxView) {
    float dist = Relief * TESR_BarkReliefData.x / max(normalize(ParallaxView.xyz).z, 0.1);
    return float4(ViewDepth, ViewDepth * (1 - min(dist / ParallaxView.w, 0.5)), 0, 1);
}
