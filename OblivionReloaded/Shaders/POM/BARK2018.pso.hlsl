// Tree bark base pass with the sun highlight: sun, ambient and fog. Replaces SLS2018.pso on branch draws
// (STB2009.vso).

float4 AmbientColor : register(c1);
float4 PSLightColor[4] : register(c2);
float4 Toggles : register(c7);
float4 TESR_SpecularData : register(c101);
sampler2D BaseMap : register(s0);
sampler2D NormalMap : register(s1);

#include "Includes/Bark.hlsl"
#include "Includes/BarkHighlight.hlsl"

struct VS_OUTPUT {
    float3 BaseUV : TEXCOORD0;                      // z = clip-space w
    float3 LightDir : TEXCOORD1_centroid;
    float3 HalfDir : TEXCOORD3_centroid;
    float4 ParallaxView : TEXCOORD9;
    float3 Color : COLOR0;
    float4 Fog : COLOR1;
};

struct PS_OUTPUT {
    float4 Color : COLOR0;
    float4 Relief : COLOR1;
};

PS_OUTPUT main(VS_OUTPUT IN) {
    PS_OUTPUT OUT;

    float relief;
    float2 uv = BarkParallaxUV(IN.BaseUV.xy, IN.ParallaxView, relief);
    float3 base = tex2D(BaseMap, uv).rgb;
    float4 gloss = tex2D(NormalMap, uv);
    float3 normal = normalize(gloss.xyz * 2 - 1);

    float nl = dot(normal, IN.LightDir);
    float3 light = max(saturate(nl) * PSLightColor[0].rgb + AmbientColor.rgb, 0);
    float3 color = light * (Toggles.x <= 0.0 ? base : (base * IN.Color));
    color += saturate(BarkSunHighlight(normal, IN.HalfDir, nl, gloss.a, Toggles.z, TESR_SpecularData.z) * PSLightColor[0].rgb);

    OUT.Color.rgb = (Toggles.y <= 0.0 ? color : lerp(color, IN.Fog.rgb, IN.Fog.a));
    OUT.Color.a = AmbientColor.a;                   // the diffuse alpha is a height, not opacity
    OUT.Relief = BarkShadowDepth(IN.BaseUV.z, relief, IN.ParallaxView);
    return OUT;
};
