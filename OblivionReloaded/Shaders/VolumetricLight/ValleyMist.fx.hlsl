// Valley mist for Oblivion Reloaded: mist that fills ground lower than its surroundings, lit by the sun or moon.
// The height of the mist comes from a map made by ValleyMist.cpp and ValleyMistMap.fx.hlsl. Runs just before
// VolumetricLight.fx, and only while there is mist.

float4x4 TESR_WorldViewProjectionTransform;
float4x4 TESR_ShadowCameraToLightTransformNear;
float4x4 TESR_ShadowCameraToLightTransformFar;
float4x4 TESR_ShadowCameraToLightTransformNearPrev;
float4x4 TESR_ShadowCameraToLightTransformFarPrev;
float4x4 TESR_FarTerrainShadowTransform;
float4x4 TESR_FarTerrainShadowTransformPrev;
float4x4 TESR_ProjectionTransform;
float4x4 TESR_ViewTransform;
float4 TESR_ReciprocalResolution;
float4 TESR_CameraPosition;
float4 TESR_ShadowData;
float4 TESR_ShadowFadeData; // x = blend from the previous near and far maps (1 = done)
float4 TESR_ShadowBiasDeferred;
float4 TESR_ShadowLightDir;
float4 TESR_FarTerrainShadowData; // x = strength, 0 while the light is below the horizon; z = blend from the previous map (1 = done)
float4 TESR_Tick;
float4 TESR_VolumetricLightData4; // x = ray-march resolution scale, y = 0 while the wind changes, zw = screen size
float4 TESR_VolumetricLightData5; // xyz = wind
float4 TESR_ValleyMistData; // x = strength, y = blend from the previous map (1 = done)
float4 TESR_ValleyMistWindow; // xy = world position of the map's centre, z = 1 / its side
float4 TESR_ValleyMistWindowPrev;
float4 TESR_ValleyMistShade; // rgb = mist in the shade
float4 TESR_ValleyMistLight; // rgb = sun or moon light, 0 below the horizon

sampler2D TESR_RenderedBuffer : register(s0) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_DepthBuffer : register(s1) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_SourceBuffer : register(s2) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_ShadowMapBufferNear : register(s3) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_ShadowMapBufferFar : register(s4) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_FarTerrainShadowMap : register(s5) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = POINT; };
sampler2D TESR_ShadowMapBufferNearPrev : register(s6) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_ShadowMapBufferFarPrev : register(s7) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_FarTerrainShadowMapPrev : register(s8) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = POINT; };
sampler2D TESR_ValleyMistMap : register(s9) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = NONE; };
sampler2D TESR_ValleyMistMapPrev : register(s10) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = NONE; };
sampler2D TESR_ValleyMistNoise : register(s11) = sampler_state { ADDRESSU = WRAP; ADDRESSV = WRAP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = NONE; };

static const float4x4 DITHER_PATTERN = { 0.0f, 0.5f, 0.125f, 0.625f, 0.75f, 0.22f, 0.875f, 0.375f, 0.1875f, 0.6875f, 0.0625f, 0.5625f, 0.9375f, 0.4375f, 0.8125f, 0.3125f };
static const float resPercent = TESR_VolumetricLightData4.x;
static const float nearZ = TESR_ProjectionTransform._43 / TESR_ProjectionTransform._33;
static const float farZ = (TESR_ProjectionTransform._33 * nearZ) / (TESR_ProjectionTransform._33 - 1.0f);
static const float Zmul = nearZ * farZ;
static const float Zdiff = farZ - nearZ;
static const float darkness = TESR_ShadowData.y;

static const int MARCH_NUM = 16;
static const float RADIUS = 80000.0f;           // ValleyMistMath::kRadius
static const float EXTINCTION = 0.000115525f;   // ln(2) / 6000: full mist hides half of what is 6000 units away
static const float NOISE_SIZE = 3000.0f;
static const float NOISE_CELLS = 32.0f;         // ValleyMistMath::kNoiseCells
static const float NOISE_AMOUNT = 0.4f;
static const float SUN_GAIN = 0.35f;

#include "VolumetricCommon.hlsl"

struct VSOUT
{
    float4 vertPos : POSITION;
    float2 UVCoord : TEXCOORD0;
};

struct VSIN
{
    float4 vertPos : POSITION0;
    float2 UVCoord : TEXCOORD0;
};

VSOUT FrameVS(VSIN IN)
{
    VSOUT OUT = (VSOUT) 0.0f;
    OUT.vertPos = IN.vertPos;
    OUT.UVCoord = IN.UVCoord;
    return OUT;
}

// x = height at which the mist ends, y = valley floor, z = strength, which fades towards the map's edge.
float3 MistLayerIn(sampler2D map, float4 window, float2 position)
{
    float2 offset = (position - window.xy) * window.z;
    float2 heights = tex2Dlod(map, float4(offset * float2(1.0f, -1.0f) + 0.5f, 0.0f, 0.0f)).xy;
    return float3(heights, saturate((1.0f - 2.0f * length(offset)) * 5.0f));
}

float LayerDensity(float3 layer, float height)
{
    return layer.x > layer.y ? saturate((layer.x - height) / max(layer.x - layer.y, 1.0f)) * layer.z : 0.0f;
}

// Mist density at a world position, before noise.
float MistDensity(float3 position)
{
    float density = LayerDensity(MistLayerIn(TESR_ValleyMistMap, TESR_ValleyMistWindow, position.xy), position.z);
    [branch] if (TESR_ValleyMistData.y < 1.0f)
        density = lerp(LayerDensity(MistLayerIn(TESR_ValleyMistMapPrev, TESR_ValleyMistWindowPrev, position.xy), position.z), density, TESR_ValleyMistData.y);
    return density;
}

// Height above which there is no mist, in either map.
float HighestMist(float2 position)
{
    float top = MistLayerIn(TESR_ValleyMistMap, TESR_ValleyMistWindow, position).x;
    [branch] if (TESR_ValleyMistData.y < 1.0f)
        top = max(top, MistLayerIn(TESR_ValleyMistMapPrev, TESR_ValleyMistWindowPrev, position).x);
    return top;
}

// Noise of about -1 to 1. Height shifts the pattern sideways, so that it differs between layers.
float MistNoise(float3 cell)
{
    return tex2Dlod(TESR_ValleyMistNoise, float4((cell.xy + cell.z * float2(0.6f, 0.45f)) / NOISE_CELLS, 0.0f, 0.0f)).r;
}

// Where a ray lies in the current shadow maps. Places along it are start + step * distance, which saves three
// matrix products per march step.
struct ShadowRay
{
    float3 nearStart, nearStep, farStart, farStep, terrainStart, terrainStep;
};

ShadowRay ToShadowMaps(float3 origin, float3 direction)
{
    ShadowRay ray;
    ray.nearStart = mul(float4(origin, 1.0f), ShadowNearCombined).xyz;
    ray.nearStep = mul(float4(direction, 0.0f), ShadowNearCombined).xyz;
    ray.farStart = mul(float4(origin, 1.0f), ShadowFarCombined).xyz;
    ray.farStep = mul(float4(direction, 0.0f), ShadowFarCombined).xyz;
    ray.terrainStart = mul(float4(origin, 1.0f), TESR_FarTerrainShadowTransform).xyz;
    ray.terrainStep = mul(float4(direction, 0.0f), TESR_FarTerrainShadowTransform).xyz;
    return ray;
}

// Share of the sun or moon that reaches a position on the ray. Mountains always block it fully here. The maps being
// blended away from keep their matrix products: with them on the ray too, fxc compiles a wrong picture.
float LightVisible(ShadowRay ray, float distance, float3 position)
{
    float lit = LitAt(TESR_ShadowMapBufferNear, TESR_ShadowMapBufferFar, ray.nearStart + ray.nearStep * distance, ray.farStart + ray.farStep * distance);
    [branch] if (TESR_ShadowFadeData.x < 1.0f)
        lit = lerp(WasLit(position), lit, TESR_ShadowFadeData.x);
    float strength = TESR_FarTerrainShadowData.x > 0.0f ? 1.0f : 0.0f;
    float terrain = FarTerrainLightAt(TESR_FarTerrainShadowMap, ray.terrainStart + ray.terrainStep * distance, strength);
    [branch] if (TESR_FarTerrainShadowData.z < 1.0f)
        terrain = lerp(FarTerrainLightIn(TESR_FarTerrainShadowMapPrev, TESR_FarTerrainShadowTransformPrev, position, strength), terrain, TESR_FarTerrainShadowData.z);
    return lit * terrain;
}

// rgb = light from the mist, a = share of the scene behind it that stays visible.
float4 MistMarch(VSOUT IN) : COLOR0
{
    float2 uv = IN.UVCoord.xy;
    clip((uv.x < resPercent && uv.y < resPercent) - 1);
    uv *= 1 / resPercent;

    float3 camera = TESR_CameraPosition.xyz;
    float3 toPixel = toWorld(uv) * readDepthShadow(uv);
    float pixelDistance = length(toPixel);
    float3 direction = toPixel / pixelDistance;
    float end = min(pixelDistance, RADIUS);

    float limit = HighestMist(camera.xy);
    for (int s = 1; s <= 3; s++)
        limit = max(limit, HighestMist(camera.xy + direction.xy * (end * s / 3.0f)));

    // Only the part of the ray below the limit can hold mist.
    float slope = abs(direction.z) < 0.00001f ? 0.00001f : direction.z;
    float crossing = (limit - camera.z) / slope;
    float start = slope < 0.0f ? max(crossing, 0.0f) : 0.0f;
    end = slope > 0.0f ? min(end, crossing) : end;
    float span = end - start;

    float2 cell = abs(uv) * TESR_VolumetricLightData4.zw * resPercent;
    float dither = DITHER_PATTERN[int(cell.x) % 4][int(cell.y) % 4];
    float3 drift = TESR_VolumetricLightData5.xyz * (TESR_Tick.y * 0.15f);
    // A new wind moves the whole pattern at once, so the pattern fades out around that moment.
    float noiseAmount = NOISE_AMOUNT * saturate(TESR_VolumetricLightData4.y);
    float phase = 0.75f / Pow1_5(1.25f - dot(direction, TESR_ShadowLightDir.xyz));
    float3 sunlight = TESR_ValleyMistLight.rgb * (1.0f - TESR_ValleyMistShade.rgb) * saturate(SUN_GAIN * phase);

    float3 mist = 0.0f;
    float remaining = 1.0f;
    [branch] if (span > 0.0f)
    {
        ShadowRay ray = ToShadowMaps(camera, direction);
        for (int i = 0; i < MARCH_NUM; i++)
        {
            // Steps grow with distance, so that nearby shadows stay sharp.
            float share = (i + dither) / MARCH_NUM;
            float distance = start + span * share * share;
            float3 position = camera + direction * distance;
            float density = MistDensity(position);
            [branch] if (density > 0.0f)
            {
                density *= 1.0f + noiseAmount * clamp(MistNoise((position - drift) / NOISE_SIZE), -1.0f, 1.0f);
                float stays = exp(-EXTINCTION * TESR_ValleyMistData.x * density * span * 2.0f * share / MARCH_NUM);
                mist += remaining * (1.0f - stays) * (TESR_ValleyMistShade.rgb + sunlight * LightVisible(ray, distance, position));
                remaining *= stays;
            }
        }
    }
    return float4(mist, remaining);
}

float4 CombineMist(VSOUT IN) : COLOR0
{
    float3 scene = tex2D(TESR_SourceBuffer, IN.UVCoord).rgb;
    // Clamped to the last written texel, like the upsample in VolumetricLight.fx.
    float4 mist = tex2D(TESR_RenderedBuffer, min(IN.UVCoord * resPercent, resPercent - 0.5f * TESR_ReciprocalResolution.xy));
    return float4(scene * mist.a + mist.rgb, 1.0f);
}

technique
{
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 MistMarch();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 CombineMist();
    }
}
