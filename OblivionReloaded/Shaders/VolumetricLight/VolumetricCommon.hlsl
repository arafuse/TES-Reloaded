// Shared by VolumetricLight.fx.hlsl and ValleyMist.fx.hlsl: pixel positions, drifting noise, and how much sun or
// moon reaches a point. The including effect declares the TESR_ uniforms and samplers, because the plugin
// looks for them only there, and the constants nearZ, farZ, Zmul, Zdiff and darkness.

// Combined world->shadow transforms. Both operands are uniforms, so D3DX folds these to
// once-per-draw CPU preshaders, removing a mat4 mul per ray-march step (see main loop).
static const float4x4 ShadowNearCombined = mul(TESR_WorldViewProjectionTransform, TESR_ShadowCameraToLightTransformNear);
static const float4x4 ShadowFarCombined = mul(TESR_WorldViewProjectionTransform, TESR_ShadowCameraToLightTransformFar);
static const float4x4 ShadowNearPrevCombined = mul(TESR_WorldViewProjectionTransform, TESR_ShadowCameraToLightTransformNearPrev);
static const float4x4 ShadowFarPrevCombined = mul(TESR_WorldViewProjectionTransform, TESR_ShadowCameraToLightTransformFarPrev);

float random(float2 coords)
{
    return frac(sin(dot(coords.xy, float2(12.9898, 78.233))) * 43758.5453);
}

float2 GetGradient(float2 pos, float t)
{
    //also can do texture based rand, may be faster according to author
    float rand = random(pos);
    
    // Rotate gradient: random starting rotation, random rotation rate
    float angle = 6.283185 * rand + 4.0 * t * rand;
    return float2(cos(angle), sin(angle));
}


float noise(float3 pos)
{
    float2 i = floor(pos.xy);
    float2 f = pos.xy - i;
    float2 blend = f * f * (3.0 - 2.0 * f);
    float noiseVal =
        lerp(
            lerp(
                dot(GetGradient(i + float2(0, 0), pos.z), f - float2(0, 0)),
                dot(GetGradient(i + float2(1, 0), pos.z), f - float2(1, 0)),
                blend.x),
            lerp(
                dot(GetGradient(i + float2(0, 1), pos.z), f - float2(0, 1)),
                dot(GetGradient(i + float2(1, 1), pos.z), f - float2(1, 1)),
                blend.x),
        blend.y
    );
    return noiseVal / 0.7; // normalize to about [-1..1]
}

float3 toWorld(float2 tex)
{
    float3 v = float3(TESR_ViewTransform[0][2], TESR_ViewTransform[1][2], TESR_ViewTransform[2][2]);
    v += (1 / TESR_ProjectionTransform[0][0] * (2 * tex.x - 1)).xxx * float3(TESR_ViewTransform[0][0], TESR_ViewTransform[1][0], TESR_ViewTransform[2][0]);
    v += (-1 / TESR_ProjectionTransform[1][1] * (2 * tex.y - 1)).xxx * float3(TESR_ViewTransform[0][1], TESR_ViewTransform[1][1], TESR_ViewTransform[2][1]);
    return v;
}

float readDepthShadow(in float2 coord : TEXCOORD0)
{
    float posZ = tex2D(TESR_DepthBuffer, coord).x;
    posZ = Zmul / ((posZ * Zdiff) - farZ);
    return posZ;
}

float LookupFar(float4 ShadowPos, float2 OffSet)
{
    float Shadow = tex2D(TESR_ShadowMapBufferFar, ShadowPos.xy + float2(OffSet.x * TESR_ShadowData.w, OffSet.y * TESR_ShadowData.w)).r;
    if (Shadow < ShadowPos.z - TESR_ShadowBiasDeferred.w)
        return darkness;
    return 1.0f;
}

// Perf: the six-compare bounds test folds to one max-of-abs. |x| > 1 is exactly x < -1 || x > 1,
// and |2z - 1| > 1 is exactly z < 0 || z > 1; abs is a free source modifier in ps_3_0.
bool OutsideShadowMap(float3 ShadowPos)
{
    return max(max(abs(ShadowPos.x), abs(ShadowPos.y)), abs(ShadowPos.z * 2.0f - 1.0f)) > 1.0f;
}

float GetLightAmountFar(float4 ShadowPos)
{
    ShadowPos.xyz /= ShadowPos.w;
    if (OutsideShadowMap(ShadowPos.xyz))
        return 1.0f;

    ShadowPos.x = ShadowPos.x * 0.5f + 0.5f;
    ShadowPos.y = ShadowPos.y * -0.5f + 0.5f;

    return LookupFar(ShadowPos, float2(0, 0));
}

float Lookup(float4 ShadowPos, float2 OffSet)
{
    float Shadow = tex2D(TESR_ShadowMapBufferNear, ShadowPos.xy + float2(OffSet.x * TESR_ShadowData.z, OffSet.y * TESR_ShadowData.z)).r;
    if (Shadow < ShadowPos.z - TESR_ShadowBiasDeferred.z)
        return darkness;
    return 1.0f;
}

float GetLightAmount(float4 ShadowPos, float4 ShadowPosFar)
{

    float Shadow = 0.0f;
    ShadowPos.xyz /= ShadowPos.w;
    if (OutsideShadowMap(ShadowPos.xyz))
        return GetLightAmountFar(ShadowPosFar);

    ShadowPos.x = ShadowPos.x * 0.5f + 0.5f;
    ShadowPos.y = ShadowPos.y * -0.5f + 0.5f;

    return Lookup(ShadowPos, float2(0, 0));
}

// 1 where a pair of near and far maps leaves the position lit, else 0. Same rules as GetLightAmount; tex2Dlod
// allows the lookups inside a branch.
float LitIn(sampler2D nearMap, sampler2D farMap, float4x4 nearTransform, float4x4 farTransform, float3 position)
{
    float3 nearPos = mul(float4(position, 1.0f), nearTransform).xyz;
    float3 farPos = mul(float4(position, 1.0f), farTransform).xyz;
    bool useFar = OutsideShadowMap(nearPos);
    float3 mapPos = useFar ? farPos : nearPos;
    float4 mapUV = float4(mapPos.xy * float2(0.5f, -0.5f) + 0.5f, 0.0f, 0.0f);
    float occluder = useFar ? tex2Dlod(farMap, mapUV).r : tex2Dlod(nearMap, mapUV).r;
    float bias = useFar ? TESR_ShadowBiasDeferred.w : TESR_ShadowBiasDeferred.z;
    bool shadowed = occluder < mapPos.z - bias && !OutsideShadowMap(mapPos);
    return shadowed && darkness < 1.0f ? 0.0f : 1.0f;
}

float IsLit(float3 position)
{
    return LitIn(TESR_ShadowMapBufferNear, TESR_ShadowMapBufferFar, ShadowNearCombined, ShadowFarCombined, position);
}

// The same for the maps that are being blended away from.
float WasLit(float3 position)
{
    return LitIn(TESR_ShadowMapBufferNearPrev, TESR_ShadowMapBufferFarPrev, ShadowNearPrevCombined, ShadowFarPrevCombined, position);
}

// Share of the sun or moon that distant mountains leave at an absolute world position, in one of the maps.
float FarTerrainLightIn(sampler2D map, float4x4 transform, float3 position, float strength)
{
    float3 mapPos = mul(float4(position, 1.0f), transform).xyz;
    float occluder = tex2Dlod(map, float4(mapPos.xy * float2(0.5f, -0.5f) + 0.5f, 0.0f, 0.0f)).r;
    if (OutsideShadowMap(mapPos))
        return 1.0f;
    return occluder < mapPos.z ? 1.0f - strength : 1.0f;
}

// Kept apart from GetLightAmount because the AccumCutOff fade must not apply to it.
float FarTerrainLight(float3 position, float strength)
{
    float light = FarTerrainLightIn(TESR_FarTerrainShadowMap, TESR_FarTerrainShadowTransform, position, strength);
    [branch] if (TESR_FarTerrainShadowData.z < 1.0f)
        light = lerp(FarTerrainLightIn(TESR_FarTerrainShadowMapPrev, TESR_FarTerrainShadowTransformPrev, position, strength), light, TESR_FarTerrainShadowData.z);
    return light;
}

float flowNoise(float3 uvw)
{
    float blended = noise(uvw * 4.0);
    //blended += noise(uvw * 8.0) * 0.5;
    //blended /= 3.5;
    blended /= 3.0f;
    return blended;
}

// pow(g, 1.5), which fxc does not fold into g * sqrt(g) on its own.
float Pow1_5(float g)
{
	return g * sqrt(g);
}
