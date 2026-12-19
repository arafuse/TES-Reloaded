// Vertex side of the tree bark parallax (POM/Includes/Bark.hlsl): the branch vertex shaders output
// BarkParallaxView on TEXCOORD9 and the clip-space w on TEXCOORD0.z.

#include "../Terrain/Includes/Parallax.hlsl"

// The eye comes from ModelViewProj because the engine uploads EyePosition (c25) for some of the branch
// passes only, and all of them must agree on the shift.
// MVP      : ModelViewProj
// Position : model-space vertex after TreeBranchPosition
// TanSpace : rows are the vertex tangent, binormal and normal
// Returns xyz = tangent-space vertex->eye vector (not normalized), w = eye distance.
float4 BarkParallaxView(row_major float4x4 MVP, float3 Position, float3x3 TanSpace) {
    float3 eyeVec = TerrainEyePosition(MVP) - Position;
    return float4(mul(TanSpace, eyeVec), length(eyeVec));
}
