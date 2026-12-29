// Actor smooth-normal side channel. Actor base passes write (clip.w, encoded world normal) into
// TESR_POMDepthBuffer on render target 1; the point-shadow pass reads it back so its weighting uses
// the smooth normal the engine lit the actor with instead of a flat normal rebuilt from depth.
// The buffer's second float is shared with the POM writers: > 0 = relief view depth, 0 = empty
// (or, with a first float above 0, distant water at that distance from the camera: WATER012.pso),
// < 0 = an actor normal, packed as -(1 + a * 4096 + b) with a, b the 12-bit octahedral coordinates.
// Every value stays below 2^24, so the packing is exact in fp32.

// VS helper: the interpolant an actor vertex shader emits for its pixel shader.
// worldNormal: the vertex normal in world orientation (unnormalized is fine); clipW: OUT.Position.w.
float4 ActorNormalData(float3 worldNormal, float clipW)
{
	return float4(normalize(worldNormal), clipW);
}

// Octahedral encoding of a unit vector to the negative packed float described above.
float EncodeActorNormal(float3 n)
{
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	float2 s = (n.xy >= 0.0f) ? 1.0f : -1.0f;
	float2 o = (n.z < 0.0f) ? (1.0f - abs(n.yx)) * s : n.xy;
	float2 q = floor((o * 0.5f + 0.5f) * 4095.0f + 0.5f);
	return -(1.0f + q.x * 4096.0f + q.y);
}

// PS helper: the COLOR1 value for TESR_POMDepthBuffer from the interpolated ActorNormalData.
float4 ActorNormalOutput(float4 actorNormalData)
{
	return float4(actorNormalData.w, EncodeActorNormal(normalize(actorNormalData.xyz)), 0.0f, 0.0f);
}

// Reads one TESR_POMDepthBuffer texel `pom` for a pixel at linear view depth `depth`. True when it
// holds an actor normal written by the surface still visible there; `n` is then that unit normal.
bool DecodeActorNormal(float2 pom, float depth, out float3 n)
{
	float v = -pom.y - 1.0f;
	float a = floor(v / 4096.0f);
	float2 o = float2(a, v - a * 4096.0f) * (2.0f / 4095.0f) - 1.0f;
	float2 s = (o >= 0.0f) ? 1.0f : -1.0f;
	float z = 1.0f - abs(o.x) - abs(o.y);
	n = normalize(float3((z < 0.0f) ? (1.0f - abs(o.yx)) * s : o, z));
	return pom.y < 0.0f && abs(pom.x - depth) < depth * 0.001f;
}
