// Scene light sums shared by ShadowsPoint.fx.hlsl and ShadowsExteriors.fx.hlsl, so each shadow darkens a
// pixel by only its own light's share. The engine shades albedo * (ambient + sum of light * N.L) with no
// clamp, so a light's share is an exact ratio and albedo cancels. Luma only: shadows never tint.
// Published by ShadowManager::PublishPointLightConstants and PublishPointBaseLight. Positions are
// camera-relative, like the pixel positions the including effects reconstruct.
// Declares constants only: samplers must stay in the including file, because
// TextureManager::LoadTexture parses only the top-level source.

float4 TESR_ShadowLightPosition0; // per point-shadow slot: xyz = camera-relative light pos, w = far plane (0 = slot empty)
float4 TESR_ShadowLightPosition1;
float4 TESR_ShadowLightPosition2;
float4 TESR_ShadowLightPosition3;
float4 TESR_ShadowLightPosition4;
float4 TESR_ShadowLightPosition5;
float4 TESR_ShadowLightPosition6;
float4 TESR_ShadowLightPosition7;
float4 TESR_ShadowLightPosition8;
float4 TESR_ShadowLightPosition9;
float4 TESR_ShadowLightPosition10;
float4 TESR_ShadowLightPosition11;
float4 TESR_ShadowSlotLuminance0; // one component per slot (slots 0-3, 4-7, 8-11): luma(Diff) * Dimmer, without the fade
float4 TESR_ShadowSlotLuminance1;
float4 TESR_ShadowSlotLuminance2;
float4 TESR_ShadowSlotRadius0;    // one component per slot: the radius the engine lights with (a carried torch's far plane is shorter)
float4 TESR_ShadowSlotRadius1;
float4 TESR_ShadowSlotRadius2;
float4 TESR_ShadowBaseLight;      // x = ambient luma, y = directional light luma, z = 1 when any point light is published
float4 TESR_ShadowDirLight;       // xyz = unit vector toward the directional light
float4x4 TESR_ShadowFillLights0;  // unslotted scene lights, one per row: xyz camera-relative, w = radius
float4x4 TESR_ShadowFillLights1;
float4 TESR_ShadowFillLuminance0; // one component per TESR_ShadowFillLights0 row (0 = empty)
float4 TESR_ShadowFillLuminance1;

// Expands SLOT(slot, luminance vector, luminance component) for every point-shadow slot. As many as
// PointShadowLightMax in SettingManager.h.
#define FOR_EACH_POINT_SLOT(SLOT) \
	SLOT(0, 0, x) SLOT(1, 0, y) SLOT(2, 0, z) SLOT(3, 0, w) \
	SLOT(4, 1, x) SLOT(5, 1, y) SLOT(6, 1, z) SLOT(7, 1, w) \
	SLOT(8, 2, x) SLOT(9, 2, y) SLOT(10, 2, z) SLOT(11, 2, w)

// A point light's falloff times N.L at a pixel: multiplied by its luminance, the light it adds there.
// The engine's own quadratic falloff over the light's radius.
float PointGeometry(float3 toLight, float radius, float3 N)
{
	float len = length(toLight);
	float dist = len / radius;
	return saturate(1.0f - dist * dist) * saturate(dot(N, toLight / max(len, 0.001f)));
}

// Ambient plus directional (sun, moon or interior) light at a surface with normal N.
float BaseLightAt(float3 N)
{
	return TESR_ShadowBaseLight.x + TESR_ShadowBaseLight.y * saturate(dot(N, TESR_ShadowDirLight.xyz));
}

float FillMatrixLight(float4x4 lights, float4 lum, float3 pixelPos, float3 N)
{
	float light = 0.0f;
	[unroll] for (int i = 0; i < 4; i++) {
		if (lum[i] > 0.0f) light += lum[i] * PointGeometry(lights[i].xyz - pixelPos, lights[i].w, N);
	}
	return light;
}

// Light the unslotted scene lights add at the pixel.
float FillLightAt(float3 pixelPos, float3 N)
{
	return FillMatrixLight(TESR_ShadowFillLights0, TESR_ShadowFillLuminance0, pixelPos, N) +
	       FillMatrixLight(TESR_ShadowFillLights1, TESR_ShadowFillLuminance1, pixelPos, N);
}

float SlotGeometry(float4 lightPos, float radius, float3 pixelPos, float3 N)
{
	return lightPos.w > 0.0f ? PointGeometry(lightPos.xyz - pixelPos, radius, N) : 0.0f;
}

// Light the shadow-slot lights add at the pixel, ignoring their own shadows.
float SlotLightAt(float3 pixelPos, float3 N)
{
	float light = 0.0f;
#define ADD_SLOT_LIGHT(slot, vec, comp) \
	light += SlotGeometry(TESR_ShadowLightPosition##slot, TESR_ShadowSlotRadius##vec.comp, pixelPos, N) * TESR_ShadowSlotLuminance##vec.comp;
	FOR_EACH_POINT_SLOT(ADD_SLOT_LIGHT)
	return light;
}
