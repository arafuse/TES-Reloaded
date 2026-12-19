// Tree bark base pass: sun, one point light, ambient and fog. Replaces SLS2012.pso on branch draws
// (STB2007.vso).

float4 AmbientColor : register(c1);
float4 PSLightColor[4] : register(c2);
float4 Toggles : register(c7);
sampler2D BaseMap : register(s0);
sampler2D NormalMap : register(s1);
sampler2D AttenuationMap : register(s5);

#include "Includes/Bark.hlsl"

struct VS_OUTPUT {
    float3 BaseUV : TEXCOORD0;                      // z = clip-space w
    float3 LightDir : TEXCOORD1_centroid;
    float3 PointDir : TEXCOORD2_centroid;
    float4 AttUV : TEXCOORD4;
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
    float3 normal = normalize(tex2D(NormalMap, uv).xyz * 2 - 1);

    float att = saturate(1 - tex2D(AttenuationMap, IN.AttUV.xy).r - tex2D(AttenuationMap, IN.AttUV.zw).r);
    float3 sun = saturate(dot(normal, IN.LightDir)) * PSLightColor[0].rgb;
    float3 torch = att * saturate(dot(normal, normalize(IN.PointDir))) * PSLightColor[1].rgb;
    float3 light = max(sun + torch + AmbientColor.rgb, 0);
    float3 color = light * (Toggles.x <= 0.0 ? base : (base * IN.Color));

    OUT.Color.rgb = (Toggles.y <= 0.0 ? color : lerp(color, IN.Fog.rgb, IN.Fog.a));
    OUT.Color.a = AmbientColor.a;                   // the diffuse alpha is a height, not opacity
    OUT.Relief = BarkShadowDepth(IN.BaseUV.z, relief, IN.ParallaxView);
    return OUT;
};
