// Tree bark sun highlight, additive. Replaces SLS2039.pso on branch draws (STB2015.vso).

float4 PSLightColor[4] : register(c2);
float4 Toggles : register(c7);
float4 TESR_SpecularData : register(c101);
sampler2D NormalMap : register(s0);

#include "Includes/Bark.hlsl"
#include "Includes/BarkHighlight.hlsl"

struct VS_OUTPUT {
    float2 BaseUV : TEXCOORD0;
    float3 LightDir : TEXCOORD1_centroid;
    float3 HalfDir : TEXCOORD3_centroid;
    float4 ParallaxView : TEXCOORD9;
};

float4 main(VS_OUTPUT IN) : COLOR0 {
    float relief;
    float4 gloss = tex2D(NormalMap, BarkParallaxUV(IN.BaseUV, IN.ParallaxView, relief));
    float3 normal = normalize(gloss.xyz * 2 - 1);
    float3 light = BarkSunHighlight(normal, IN.HalfDir, dot(normal, IN.LightDir), gloss.a, Toggles.z, TESR_SpecularData.z) * PSLightColor[0].rgb;
    return float4(saturate(light), dot(light, 1));
};
