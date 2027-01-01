// Volumetric Light shader for Oblivion Reloaded E3

/**
 *Credits/Sources:
 *
 *Volumetrics: https://www.alexandre-pestana.com/volumetric-lights/, https://andrew-pham.blog/2019/10/03/volumetric-lighting/
 *Dithering: https://shader-tutorial.dev/advanced/color-banding-dithering/
 *Flow Noise: https://www.shadertoy.com/view/MtcGRl
 *Downsampling: Mathieu C
 *Blur & other various mechanics: Alenet, OBGE Team, OR Codebase
**/

float4x4 TESR_WorldViewProjectionTransform;
float4x4 TESR_WorldTransform;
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
float4 TESR_FarTerrainShadowData; // x = strength, z = blend from the previous map (1 = done)
float4 TESR_WaterSettings;
float4 TESR_GameTime;
float4 TESR_Tick;

float4 TESR_VolumetricLightData1;
//x = Accum R
//y = Accum G
//z = Accum B
//w = Accum Distance

float4 TESR_VolumetricLightData2;
//x = Base R
//y = Base G
//z = Base B
//w = Base Distance

float4 TESR_VolumetricLightData3;
//x = Light shaft strength (0 where the sky has no sun or moon)
//y = Accum cutoff
//z = Blur
//w = Accum height Cutoff

float4 TESR_VolumetricLightData4;
//x = Ray-march resolution scale
//y = Animated fog toggle
//z = Screen Res X
//w = Screen Res Y 

float4 TESR_VolumetricLightData5;
//x = Wind Direction x
//y = Wind Direction y
//z = Wind Direction z
//w = Fog Power

float4 TESR_VolumetricLightData6;
//x = Sun Scatter R
//y = Sun Scatter G
//z = Sun Scatter B
//w = UNUSED

sampler2D TESR_RenderedBuffer : register(s0) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_DepthBuffer : register(s1) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_SourceBuffer : register(s2) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_ShadowMapBufferNear : register(s3) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_ShadowMapBufferFar : register(s4) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_FarTerrainShadowMap : register(s5) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = POINT;
    MINFILTER = POINT;
    MIPFILTER = POINT;
};
sampler2D TESR_ShadowMapBufferNearPrev : register(s6) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_ShadowMapBufferFarPrev : register(s7) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = LINEAR;
    MINFILTER = LINEAR;
    MIPFILTER = LINEAR;
};
sampler2D TESR_FarTerrainShadowMapPrev : register(s8) = sampler_state
{
    ADDRESSU = CLAMP;
    ADDRESSV = CLAMP;
    MAGFILTER = POINT;
    MINFILTER = POINT;
    MIPFILTER = POINT;
};

static const float4x4 DITHER_PATTERN = { 0.0f, 0.5f, 0.125f, 0.625f, 0.75f, 0.22f, 0.875f, 0.375f, 0.1875f, 0.6875f, 0.0625f, 0.5625f, 0.9375f, 0.4375f, 0.8125f, 0.3125f };
// Fraction of each screen axis the ray-march covers ([Main] VolumetricLightResolution, default
// 0.5 = quarter of the pixels). It is a uniform, so every use below folds to a CPU preshader and
// costs nothing per pixel.
static const float resPercent = TESR_VolumetricLightData4.x;

static const float nearZ = TESR_ProjectionTransform._43 / TESR_ProjectionTransform._33;
static const float farZ = (TESR_ProjectionTransform._33 * nearZ) / (TESR_ProjectionTransform._33 - 1.0f);
static const float Zmul = nearZ * farZ;
static const float Zdiff = farZ - nearZ;

// Match the deferred shadow apply (ShadowsExteriors.fx) instead of hardcoding: darkness is the
// weather-tiered INI value ([Exteriors] Darkness/Cloudy/Precipitation), biases are the deferred
// constant biases. All operands are uniforms, so these fold to CPU preshaders.
static const float darkness = TESR_ShadowData.y;
static const int MARCH_NUM = 14; // Perf: was 25. Ray-march iteration count (both marches).
static const float SCATTERING = 0.1f;
static const float SCATTERING_SKY = 0.6f;
static const float PI = 3.1415926538f;
static const float NOISE_GRANULARITY = 0.5 / 255.0;
static const float RAY_LENGTH_MAX = 20000.0f;
static const float HEIGHT = TESR_VolumetricLightData3.w;

static const float2 OffsetMaskH = float2(1.0f, 0.0f);
static const float2 OffsetMaskV = float2(0.0f, 1.0f);

static const float accumLightStrength = 3.0f; //TODO shouldnt have to use this but dont touch it for now

static const float3 eyepos = float3(TESR_CameraPosition.x, TESR_CameraPosition.y, TESR_CameraPosition.z - TESR_WaterSettings.x);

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

static const int cKernelSize = 13;

static const float BlurWeights[cKernelSize] =
{
    0.002216,
	0.008764,
	0.026995,
	0.064759,
	0.120985,
	0.176033,
	0.199471,
	0.176033,
	0.120985,
	0.064759,
	0.026995,
	0.008764,
	0.002216,
};

static const float2 BlurOffsets[cKernelSize] =
{
    float2(-1.2f * TESR_ReciprocalResolution.x, -1.2f * TESR_ReciprocalResolution.y),
	float2(-1.0f * TESR_ReciprocalResolution.x, -1.0f * TESR_ReciprocalResolution.y),
	float2(-0.8f * TESR_ReciprocalResolution.x, -0.8f * TESR_ReciprocalResolution.y),
	float2(-0.6f * TESR_ReciprocalResolution.x, -0.6f * TESR_ReciprocalResolution.y),
	float2(-0.4f * TESR_ReciprocalResolution.x, -0.4f * TESR_ReciprocalResolution.y),
	float2(-0.2f * TESR_ReciprocalResolution.x, -0.2f * TESR_ReciprocalResolution.y),
	float2(0.0f * TESR_ReciprocalResolution.x, 0.0f * TESR_ReciprocalResolution.y),
	float2(0.2f * TESR_ReciprocalResolution.x, 0.2f * TESR_ReciprocalResolution.y),
	float2(0.4f * TESR_ReciprocalResolution.x, 0.4f * TESR_ReciprocalResolution.y),
	float2(0.6f * TESR_ReciprocalResolution.x, 0.6f * TESR_ReciprocalResolution.y),
	float2(0.8f * TESR_ReciprocalResolution.x, 0.8f * TESR_ReciprocalResolution.y),
	float2(1.0f * TESR_ReciprocalResolution.x, 1.0f * TESR_ReciprocalResolution.y),
	float2(1.2f * TESR_ReciprocalResolution.x, 1.2f * TESR_ReciprocalResolution.y)
};


#include "VolumetricCommon.hlsl"

float readDepth(in float2 coord : TEXCOORD0)
{
    float posZ = tex2D(TESR_DepthBuffer, coord).x;
    return (2.0f * nearZ) / (nearZ + farZ - posZ * (farZ - nearZ));
}

// pow(g, 1.5), which fxc does not fold into g * sqrt(g) on its own.
float Pow1_5(float g)
{
	return g * sqrt(g);
}

float ComputeScatteringSky(float lightDotView)
{
    float result = 1.0f - SCATTERING_SKY * SCATTERING_SKY;
    float g = 1.0f + SCATTERING_SKY * SCATTERING_SKY - (2.0f * SCATTERING_SKY) * lightDotView;
    result /= (4.0f * PI * Pow1_5(g));
    return result;
}

// Sky and ground scattering differed only in how far the media term may raise the
// Henyey-Greenstein parameter, so they are one function taking that ceiling. The ray-march
// picks the ceiling once outside the loop; previously fxc flattened the if(isSky) and
// evaluated BOTH variants (two rsq + two rcp) on every step to discard one.
float ComputeScatteringClamped(float lightDotView, float media, float ceiling)
{
    float scatter = min(SCATTERING + media, ceiling);
    float result = 1.0f - scatter * scatter;
    float g = 1.0f + scatter * scatter - (2.0f * scatter) * lightDotView;
    result /= (4.0f * PI * Pow1_5(g));
    return result;
}

float ComputeScattering(float lightDotView, float media)
{
    return ComputeScatteringClamped(lightDotView, media, 0.5f);
}

float4 VolumetricLightBaseSky(VSOUT IN) : COLOR0
{
    float3 baseFogColor = TESR_VolumetricLightData2.xyz;
    float fullBaseFogDistance = TESR_VolumetricLightData2.w;

    float3 accumLightColor = TESR_VolumetricLightData1.xyz;
    float fullAccumLightDistance = TESR_VolumetricLightData1.w;

    float accumLightDistanceCutoff = TESR_VolumetricLightData3.y;
    float sunIntensity = TESR_VolumetricLightData4.y - 1;

    float2 uv = IN.UVCoord.xy;
    // Upsample the ray-march quadrant, clamped to its last written texel centre so
    // the bilinear tap never pulls stale data in from past the quadrant edge.
    float3 color = tex2D(TESR_RenderedBuffer, min(uv * resPercent, resPercent - 0.5f * TESR_ReciprocalResolution.xy)).rgb;
    float depth = readDepth(uv);
    float shadowDepth = readDepthShadow(uv);
    float3 shadowCameraVector = toWorld(uv) * shadowDepth;
    float4 shadowWorldPosition = float4(TESR_CameraPosition.xyz + shadowCameraVector, 1.0f);

    float3 startPosition = TESR_CameraPosition.xyz;
    float3 rayVector = shadowWorldPosition.xyz - startPosition;
    float rayLength = length(rayVector);
    float3 rayDirection = rayVector / rayLength;
    float stepLength = rayLength / MARCH_NUM;
    float3 step = rayDirection * stepLength;

    // Every march step is identical here, so the sum folds to * MARCH_NUM.
    float scatter = ComputeScatteringSky(dot(rayDirection, TESR_ShadowLightDir)).xxx;
    float baseScatter = ComputeScattering(dot(rayDirection, TESR_ShadowLightDir), 0.2f).xxx;
    float3 accumLight = (scatter * ((TESR_VolumetricLightData6.xyz) * TESR_ShadowLightDir.w)) * MARCH_NUM;
    float3 baseLightScatter = (baseScatter * MARCH_NUM).xxx;

    accumLight /= (MARCH_NUM / 0.4f); //TODO eliminate the magic number here
    baseLightScatter /= (MARCH_NUM);

    float4 pos = float4(TESR_CameraPosition.xyz + shadowCameraVector, 1.0f);
    float baseFogCoeff = saturate(distance(pos, TESR_CameraPosition.xyz) / fullBaseFogDistance) + 1.0f;
    baseFogCoeff = abs(baseFogCoeff - 1.0f);

    if (depth >= 0.99)
    {
        accumLight *= accumLightStrength;
        accumLight += lerp(-NOISE_GRANULARITY, NOISE_GRANULARITY, random(uv));
        color += accumLight * lerp(0, 1, saturate(abs(shadowWorldPosition.z) / 12500));;
        color = saturate(color);
    }
    
    if (eyepos.z < 0.0f)
    {
        baseFogCoeff = 0.0f;
    }
    
    float4 colorNight = float4(color + ((baseFogColor * baseFogCoeff) * 1), 1.0f);
    float4 colorDay = float4(color + (((baseFogColor * 4) * baseFogCoeff) * baseLightScatter), 1.0f);
    return lerp(colorNight, colorDay, saturate(TESR_VolumetricLightData6.w));

}

float4 VolumetricLight(VSOUT IN) : COLOR0
{
    float3 accumLightColor = TESR_VolumetricLightData1.xyz;
    float fullAccumLightDistance = TESR_VolumetricLightData1.w;

    float accumLightDistanceCutoff = TESR_VolumetricLightData3.y;
    float fogPower = TESR_VolumetricLightData5.w;
    float3 fogDirection = TESR_VolumetricLightData5.xyz;

    float2 uv = IN.UVCoord.xy;
    clip((IN.UVCoord.x < resPercent && IN.UVCoord.y < resPercent) - 1);
    uv *= 1 / resPercent;

    float depth = readDepth(uv);
    float shadowDepth = readDepthShadow(uv);
    float3 shadowCameraVector = toWorld(uv) * shadowDepth;
    float4 shadowWorldPosition = float4(TESR_CameraPosition.xyz + shadowCameraVector, 1.0f);
    float Shadow = 0.0f;

    bool inFog = TESR_CameraPosition.z < HEIGHT;
    float stepHeight = 2500.0f;
    
    float3 startPosition = TESR_CameraPosition.xyz;
    float3 noiseStartPosition = startPosition;
    float3 endPosition = shadowWorldPosition.xyz;
    float3 rayVector = endPosition - startPosition;
    
    float rayLength = length(rayVector);
    float noiseRayLength = rayLength;
    float3 rayDirection = rayVector / rayLength;
    rayLength = min(rayLength, lerp(RAY_LENGTH_MAX, rayLength, smoothstep(HEIGHT - (stepHeight - 600), HEIGHT, TESR_CameraPosition.z)));
    noiseRayLength = min(noiseRayLength, RAY_LENGTH_MAX);
    float nearModifier = 0.0f;
    bool isSky = depth > .99f;
    if (isSky) //Could potentially eliminate this if you also eliminate the matching isSky check below
    {
        nearModifier = 3.5f; //this is useful for horizons only maybe lerp to 0 based on height;
    }
    float noiseStepLength = noiseRayLength / MARCH_NUM;
    float stepLength = rayLength / MARCH_NUM;
    float3 noiseStep = rayDirection * noiseStepLength;
    float3 step = rayDirection * stepLength;

    float3 currentPosition = startPosition;
    float3 noiseCurrentPosition = startPosition;
    
    if (!inFog)
    {
        currentPosition = startPosition + (step * MARCH_NUM);
        noiseCurrentPosition = startPosition + (noiseStep * MARCH_NUM);
        startPosition = currentPosition;
        noiseStartPosition = noiseCurrentPosition;
        step *= -1;
        noiseStep *= -1;
    }
    currentPosition += step * DITHER_PATTERN[int(abs(uv.x) * (TESR_VolumetricLightData4.z * resPercent)) % 4][int(abs(uv.y) * (TESR_VolumetricLightData4.w * resPercent)) % 4];
    noiseCurrentPosition += noiseStep * DITHER_PATTERN[int(abs(uv.x) * (TESR_VolumetricLightData4.z * resPercent)) % 4][int(abs(uv.y) * (TESR_VolumetricLightData4.w * resPercent)) % 4];
    float3 accumLight = 0.0f.xxx;
    fogDirection *= (TESR_Tick.y / 10000.0f).xxx;

    // Loop-invariant for the ray; inside the loop only the distance falloff that
    // shadowedScatter is multiplied by varies.
    float lightDotView = dot(rayDirection, TESR_ShadowLightDir.xyz);
    float3 lightColor = accumLightColor * (TESR_ShadowLightDir.w * TESR_VolumetricLightData3.x);
    float scatterCeiling = isSky ? 1.0f : 0.5f;
    float3 shadowedScatter = ComputeScatteringClamped(lightDotView, 0.0f, 0.5f).xxx * lightColor;

    for (int i = 0; i < MARCH_NUM; i++)
    {
        float4 ShadowNear = mul(float4(currentPosition, 1.0f), ShadowNearCombined);
        float4 ShadowFar = mul(float4(currentPosition, 1.0f), ShadowFarCombined);
        float4 cpos = float4(currentPosition + shadowCameraVector, 1.0f);
        Shadow = GetLightAmount(ShadowNear, ShadowFar);
        float terrainLight = FarTerrainLight(currentPosition, TESR_FarTerrainShadowData.x);

        float3 noisePosition = (noiseCurrentPosition.xyz / 1500.0f);
        noisePosition -= fogDirection;
         
        //50000 is the cutoff for rendering animated fog
        float fog = lerp(saturate(flowNoise(noisePosition)), 0.1f, saturate((distance(cpos, TESR_CameraPosition.xyz) / 50000.0f) + abs(1 - TESR_VolumetricLightData4.y)));
        fog *= fogPower;
    
        float scatterFog = fog;
        fog = fog * (accumLightColor * 2);
        fog = fog * max(nearModifier, 1);
        fog = (fog / 6.0f) * TESR_ShadowLightDir.w;
        
        float heightTransition = lerp(1, 0, smoothstep(HEIGHT - stepHeight, HEIGHT, currentPosition.z));

        float lit = Shadow >= 1.0f ? 1.0f : 0.0f;
        [branch] if (TESR_ShadowFadeData.x < 1.0f)
            lit = lerp(WasLit(currentPosition), lit, TESR_ShadowFadeData.x);

        float3 litScatter = ComputeScatteringClamped(lightDotView, scatterFog.x, scatterCeiling).xxx * lightColor;
        float3 blockedScatter = shadowedScatter * (1 - saturate(accumLightDistanceCutoff / distance(currentPosition, TESR_CameraPosition.xyz)));
        accumLight += (lerp(blockedScatter, litScatter, lit) * terrainLight + fog) * heightTransition;

        currentPosition += step;
        noiseCurrentPosition += noiseStep;
        
        if (currentPosition.z > HEIGHT && startPosition.z < HEIGHT)
        {
            //recalculate based off this position
            float3 vec = inFog ? currentPosition.xyz - startPosition.xyz : startPosition.xyz - currentPosition.xyz;
            float rLength = length(vec);
            float nrLength = min(rLength, RAY_LENGTH_MAX);
            float3 rDir = vec / rLength;
            float3 nrDir = vec / nrLength;
            float newStepLength = rLength / (MARCH_NUM - i);
            float noiseNewStepLength = nrLength / (MARCH_NUM - i);
            float3 newStep = rDir * newStepLength;
            float3 newNoiseStep = rDir * noiseNewStepLength;
            step = newStep;
            noiseStep = newNoiseStep;
            if (!inFog)
            {
                step *= -1;
                noiseStep *= -1;
            }
            currentPosition = startPosition;
            noiseCurrentPosition = noiseStartPosition;
            currentPosition += step;
            noiseCurrentPosition += noiseStep;
        }
        nearModifier -= 0.2f;
    }
    
    //Could potentially eliminate this if you also eliminate the near modifier
    //Then artiscally must decide if accumLight /= MARCH_NUM; fits better than accumLight /= lerp(MARCH_NUM * 1.10, MARCH_NUM * .85f, saturate(rayLength / RAY_LENGTH_MAX));
    if (isSky)
    {
        accumLight /= MARCH_NUM;
    }
    else
    {
        accumLight /= lerp(MARCH_NUM * 1.10, MARCH_NUM * .85f, saturate(rayLength / RAY_LENGTH_MAX));
    }

    float4 pos = float4(TESR_CameraPosition.xyz + shadowCameraVector, 1.0f);
    float fogCoeff = saturate(distance(pos, TESR_CameraPosition.xyz) / fullAccumLightDistance) + 1.0f;

    fogCoeff = abs(fogCoeff - 1.0f);

    accumLight *= accumLightStrength;
    accumLight *= fogCoeff;
    accumLight += lerp(-NOISE_GRANULARITY, NOISE_GRANULARITY, random(uv));
    
    if (eyepos.z < 0.0f)
    {
        accumLight *= 0.3f;
    }

    return float4(accumLight, 1.0f);
}

float4 CombineLight(VSOUT IN) : COLOR0
{
    float3 Color = tex2D(TESR_SourceBuffer, IN.UVCoord).rgb;
    float3 VolumeLight = tex2D(TESR_RenderedBuffer, IN.UVCoord);
    return float4(Color * (1 - VolumeLight) + VolumeLight, 1.0f);
}

technique
{
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 VolumetricLight();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 VolumetricLightBaseSky();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 CombineLight();
    }
}

//Gfp