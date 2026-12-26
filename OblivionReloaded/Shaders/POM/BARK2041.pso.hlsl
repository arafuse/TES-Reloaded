// Tree bark point-light highlight, additive, once per light. Replaces SLS2041.pso on branch draws
// (STB2016.vso).

float4 PSLightColor[4] : register(c2);
float4 Toggles : register(c7);
sampler2D NormalMap : register(s0);
sampler2D AttenuationMap : register(s3);

#include "Includes/Bark.hlsl"

struct VS_OUTPUT {
    float2 BaseUV : TEXCOORD0;
    float3 LightDir : TEXCOORD1_centroid;
    float3 HalfDir : TEXCOORD3_centroid;
    float4 AttUV : TEXCOORD5;
    float4 ParallaxView : TEXCOORD9;
};

float4 main(VS_OUTPUT IN) : COLOR0 {
    float relief;
    float4 gloss = tex2D(NormalMap, BarkParallaxUV(IN.BaseUV, IN.ParallaxView, relief));
    float3 normal = normalize(gloss.xyz * 2 - 1);
    float nl = dot(normal, normalize(IN.LightDir));
    float spec = gloss.a * pow(saturate(dot(normal, normalize(IN.HalfDir))), Toggles.z);
    spec = 0.2 >= nl ? spec * max(nl + 0.5, 0) : spec;
    float att = saturate(1 - tex2D(AttenuationMap, IN.AttUV.xy).r - tex2D(AttenuationMap, IN.AttUV.zw).r);
    float3 light = spec * att * PSLightColor[0].rgb;
    return float4(saturate(light), dot(light, 1));
};
