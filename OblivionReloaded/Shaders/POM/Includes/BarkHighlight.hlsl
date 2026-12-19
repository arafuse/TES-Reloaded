// Sun highlight of the bark passes (BARK2018, BARK2039): the tree path of SLS2018/SLS2039. The branch
// vertex shaders output no view vector for the fresnel term, so it is the constant those shaders reach.
// Normal   : unit tangent-space normal
// HalfDir  : half vector (need not be normalized)
// NdotL    : dot of the normal and the light direction
// Strength : normal map alpha
// Power    : Toggles.z
// Fresnel  : TESR_SpecularData.z
float BarkSunHighlight(float3 Normal, float3 HalfDir, float NdotL, float Strength, float Power, float Fresnel) {
    float spec = Strength * pow(saturate(dot(Normal, normalize(HalfDir))), Power);
    spec += spec * Fresnel * Fresnel;
    return 0.2 >= NdotL ? spec * max(NdotL + 0.5, 0) : spec;
}
