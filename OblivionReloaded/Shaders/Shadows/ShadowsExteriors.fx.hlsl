// Image space shadows shader for Oblivion Reloaded

// Output is the shadow FACTOR, not the shadowed colour: RenderShadowsMidScene multiplies it into the
// scene with DESTCOLOR blending, so the pass never reads the scene and needs no copy of it first.
// The CPU looks this parameter up and keeps the old read-and-copy path when it is missing (a stale
// compiled effect that still outputs colour), so keep it declared.
bool ShadowOutputsFactor = true;
// Likewise looked up by the CPU: a compiled effect without it ignores TESR_ShadowApplyData.y and would
// shade the whole scene twice, so the blended surfaces then stay unshadowed.
bool ShadowMasksBlended = true;

// Debug view, 0 = off. 1 = tint green every pixel carrying the actor normal mark (ActorNormal.hlsl),
// i.e. the pixels that take the actor skin bias instead of the ground one.
// 2 = what the apply decided: magenta = skipped as sky (or, over the near shell, as not drawn by it),
// red = shadowed, blue = shadowed and carrying the actor mark, yellow = shadowed by the maps but
// lifted back to lit by point light, untinted = lit.
// 3 = every processed pixel tinted, so untinted means the apply never touched it: magenta = skipped,
// cyan = sun maps frozen, green = outside the near map, red = near map shadowed, blue = skin map
// shadowed, pale yellow = lit by both.
#ifndef SUN_SHADOW_DEBUG
#define SUN_SHADOW_DEBUG 0
#endif

float4x4 TESR_WorldViewProjectionTransform;
float4x4 TESR_ViewTransform;
float4x4 TESR_ProjectionTransform;
// Decodes the depth sampled below: (M, F) in the far pass, (n, M) when the apply runs over the near shell.
float4x4 TESR_DepthProjectionTransform;
float4 TESR_ShadowApplyData; // x = raw depth at or above which a pixel is skipped (sky, or no near shell geometry)
// y = 1 when only the blended surfaces drawn since TESR_DepthBuffer was resolved are shaded, 0 = every pixel
float4x4 TESR_ShadowCameraToLightTransformNear;
float4x4 TESR_ShadowCameraToLightTransformFar;
float4x4 TESR_ShadowCameraToLightTransformSkin;
float4x4 TESR_ShadowCameraToLightTransformNearPrev;
float4x4 TESR_ShadowCameraToLightTransformFarPrev;
float4 TESR_CameraPosition;
float4 TESR_ShadowData;
float4 TESR_ShadowLightDir;
float4 TESR_ReciprocalResolution;
float4 TESR_ShadowBiasDeferred; // adaptive: xy = near/far normal offset (world), zw = near/far depth bias (normalized)
// w is the SUN-ACTIVE flag: 1 while the sun shadow maps are being updated this frame, 0 otherwise
// (published every exterior frame by ShadowManager::RenderExteriorShadows, including sunless ones).
// The apply effect runs on a broader condition than the shadow pass does, so the terminator ramp
// below uses it to switch itself off when the maps are frozen. If nothing ever publishes it, 0 makes
// the ramp disable itself -- the safe failure mode.
float4 TESR_ShadowBiasAdaptive; // x = terminator width, y = max slope clamp, z = adaptive enable, w = sun active (0/1)
float4 TESR_ShadowBiasSkin; // adaptive path only: skin map depth bias (normalized) x = marked actor pixels, y = everything else (flat); z = marked actors' smooth terminator N.L width, 0 = off
float4 TESR_ShadowSkinBounds; // skin map UV rect holding every caster (xy min, zw max)
// x = static-map crossfade progress: 0 = fully on the previous bake, 1 = fully on the current one.
// 1 is the steady state and the value this shader branches on to skip the previous map set entirely.
float4 TESR_ShadowFadeData;
float4 TESR_FogData;
// Far-terrain shadow map (FarTerrainShadow.cpp): distant land as seen from the sun or moon.
float4x4 TESR_FarTerrainShadowTransform; // absolute world position to map clip space
float4x4 TESR_FarTerrainShadowTransformPrev;
float4 TESR_FarTerrainShadowData; // y = strength on distant land (0 = off), z = blend from the previous map (1 = done), w = texel size

// TESR_RenderedBuffer (s0) and TESR_SourceBuffer (s4) are NOT sampled by this effect any more -- it
// outputs a factor. They stay declared regardless, because for an
// EFFECT the runtime binds textures by ORDINAL, not by the declared register: EffectRecord::CreateCT
// passes the Nth TESR_ sampler parameter's index to TextureManager::LoadTexture, which then matches
// it against the register(sN) it parses out of this source. Deleting a sampler from the middle
// renumbers every ordinal after it while the registers here stay put, and every later sampler binds
// the wrong texture. Removing these two means renumbering the whole block contiguously; until that
// is done and tested they cost two SetTexture calls a frame and nothing else.
sampler2D TESR_RenderedBuffer : register(s0) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
// The depth before the blended surfaces, sampled only when TESR_ShadowApplyData.y is set.
sampler2D TESR_DepthBuffer : register(s1) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_ShadowMapBufferNear : register(s2) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_ShadowMapBufferFar : register(s3) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_SourceBuffer : register(s4) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_DepthBufferPreWater : register(s5) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_ShadowMapBufferSkin : register(s6) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_ShadowMapBufferNearPrev : register(s7) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_ShadowMapBufferFarPrev : register(s8) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_POMDepthBuffer : register(s9) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_FarTerrainShadowMap : register(s10) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_FarTerrainShadowMapPrev : register(s11) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };

static const float nearZ = TESR_DepthProjectionTransform._43 / TESR_DepthProjectionTransform._33;
static const float farZ = (TESR_DepthProjectionTransform._33 * nearZ) / (TESR_DepthProjectionTransform._33 - 1.0f);
static const float Zmul = nearZ * farZ;
static const float Zdiff = farZ - nearZ;
static const float darkness = TESR_ShadowData.y; // INI [Exteriors] Darkness (lower = darker shadows). Preshader.

struct VSOUT
{
	float4 vertPos : POSITION;
	float4 normal : TEXCOORD1;
	float2 UVCoord : TEXCOORD0;
};

struct VSIN
{
	float4 vertPos : POSITION0;
	float2 UVCoord : TEXCOORD0;
};

VSOUT FrameVS(VSIN IN)
{
	VSOUT OUT = (VSOUT)0.0f;
	OUT.vertPos = IN.vertPos;
	OUT.UVCoord = IN.UVCoord;
	return OUT;
}

float3 toWorld(float2 tex)
{
	float3 v = float3(TESR_ViewTransform[0][2], TESR_ViewTransform[1][2], TESR_ViewTransform[2][2]);
	v += (1 / TESR_ProjectionTransform[0][0] * (2 * tex.x - 1)).xxx * float3(TESR_ViewTransform[0][0], TESR_ViewTransform[1][0], TESR_ViewTransform[2][0]);
	v += (-1 / TESR_ProjectionTransform[1][1] * (2 * tex.y - 1)).xxx * float3(TESR_ViewTransform[0][1], TESR_ViewTransform[1][1], TESR_ViewTransform[2][1]);
	return v;
}

float readDepth(in float2 coord : TEXCOORD0)
{
	// Resolved mid-scene before the first near-water draw, so it holds every
	// receiver (land, grass, submerged floor) but no near-water surface.
	float posZ = tex2D(TESR_DepthBufferPreWater, coord).x;
	return Zmul / ((posZ * Zdiff) - farZ);
}

// View depth of a normal-reconstruction neighbour. A texel nothing drew (sky, or no near shell geometry)
// reads as very far: over the shell it decodes to just past the boundary, and that false surface would
// win the shorter-derivative test on the shell's outermost pixels.
float readNeighbourDepth(in float2 coord)
{
	float posZ = tex2D(TESR_DepthBufferPreWater, coord).x;
	return posZ >= TESR_ShadowApplyData.x ? 1000000.0f : Zmul / ((posZ * Zdiff) - farZ);
}

// POM shadow side channel: x = geometric view depth, y = view depth of the parallax relief, written
// by the PAR first-pass shaders. Used only where x still matches this pixel's depth, i.e. where that
// PAR draw is still the visible surface; anything drawn over it later fails the match. y < 0 is an
// actor normal instead (ActorNormal.hlsl), which marks the pixel for the actor skin bias.
float reliefDepth(in float2 pom, in float depth)
{
	return (pom.y > 0.0f && abs(pom.x - depth) < depth * 0.001f) ? pom.y : depth;
}

// toWorld is affine in the UV, so the view ray one texel over is this pixel's ray plus a constant
// step. Preshaders: evaluated once per draw, not per pixel.
static const float3 rayStepX = (2.0f * TESR_ReciprocalResolution.x / TESR_ProjectionTransform[0][0]) *
	float3(TESR_ViewTransform[0][0], TESR_ViewTransform[1][0], TESR_ViewTransform[2][0]);
static const float3 rayStepY = (-2.0f * TESR_ReciprocalResolution.y / TESR_ProjectionTransform[1][1]) *
	float3(TESR_ViewTransform[0][1], TESR_ViewTransform[1][1], TESR_ViewTransform[2][1]);

// Screen-space normal reconstruction: the world-space cross of the depth derivatives. The SIGN is
// deliberately left unresolved -- the cross product's orientation depends on tap winding, and the two
// bias paths disambiguate it differently (the adaptive path flips toward the camera, the legacy path
// mirrors z and encodes). Both derive from this single result so the depth taps happen only once.
// Positions are camera-relative: only their differences matter, and absolute coordinates would spend
// float precision on the worldspace offset.
float3 getRawNormal(float2 UVCoord)
{
	float2 texelX = float2(TESR_ReciprocalResolution.x, 0.0f);
	float2 texelY = float2(0.0f, TESR_ReciprocalResolution.y);
	float3 ray = toWorld(UVCoord);
	float3 pos = ray * readDepth(UVCoord);

	float3 left = pos - (ray - rayStepX) * readNeighbourDepth(UVCoord - texelX);
	float3 right = (ray + rayStepX) * readNeighbourDepth(UVCoord + texelX) - pos;
	float3 up = pos - (ray - rayStepY) * readNeighbourDepth(UVCoord - texelY);
	float3 down = (ray + rayStepY) * readNeighbourDepth(UVCoord + texelY) - pos;
	// Shorter derivative wins: at a silhouette the far side spans a depth jump.
	float3 dx = dot(left, left) < dot(right, right) ? left : right;
	float3 dy = dot(up, up) < dot(down, down) ? up : down;

	return normalize(cross(dx, dy));
}


float AddProximityLight(float4 WorldPos, float4 ExternalLightPos) {

	if (ExternalLightPos.w) {
		float distToExternalLight = distance(WorldPos.xyz, ExternalLightPos.xyz);
		return (saturate(1.000f - (distToExternalLight / (ExternalLightPos.w))));
	}
	return 0.0f;
}

#include "ShadowsExteriorsLookup.hlsl"
#include "SceneLightTotal.hlsl"
#include "../ExtraShaders/Includes/ActorNormal.hlsl"

// Whether the visible surface is distant water, which WATER012.pso marks in TESR_POMDepthBuffer. Land drawn
// over the water later fails the distance match.
bool isDistantWater(float2 pom, float dist) {
	return pom.x > 0.0f && pom.y == 0.0f && abs(pom.x - dist) < dist * 0.003f;
}

// Normalized depths of the far-terrain map, which spans 400000 units (FarTerrainShadowMath::kHalfDepth).
static const float farTerrainBias = 64.0f / 400000.0f;
static const float farTerrainMaxSlope = 2000.0f / 400000.0f;

float shorter(float a, float b) { return abs(a) < abs(b) ? a : b; }

// Lit fraction of a distant point in one far-terrain map, from a 2x2 kernel weighted like LitFraction.
// Depth normals are too noisy this far away, so each tap's compare depth follows the slope of the map
// itself, which holds the same mesh. Mirrored in Tools/Tests/FarTerrainShadowMathTest.cpp.
float FarTerrainLit(sampler2D map, float4x4 toMap, float3 worldPos) {
	float texelSize = TESR_FarTerrainShadowData.w;
	float3 pos = mul(float4(worldPos, 1.0f), toMap).xyz;
	float2 p = (pos.xy * float2(0.5f, -0.5f) + 0.5f) / texelSize;
	float2 centre = floor(p);
	float2 offset = p - centre - 0.5f;
	float2 centreUV = (centre + 0.5f) * texelSize;

	float depths[9];
	[unroll] for (int i = 0; i < 9; i++)
		depths[i] = tex2Dlod(map, float4(centreUV + float2(i % 3 - 1, i / 3 - 1) * texelSize, 0, 0)).r;
	float2 slope = float2(shorter(depths[4] - depths[3], depths[5] - depths[4]),
	                      shorter(depths[4] - depths[1], depths[7] - depths[4]));
	slope = clamp(slope, -farTerrainMaxSlope, farTerrainMaxSlope);

	float lit = 0.0f;
	[unroll] for (int j = 0; j < 9; j++) {
		float2 tap = float2(j % 3 - 1, j / 3 - 1) - offset;
		lit += (depths[j] < pos.z + dot(slope, tap) - farTerrainBias) ? 0.0f : PCFWeight(tap.x, 1.0f) * PCFWeight(tap.y, 1.0f);
	}
	return lerp(1.0f, lit / 4.0f, CascadeCoverage(float4(pos, 1.0f)));
}

// Shadow term of distant land (1 = unchanged), in the same range as GetLightAmountFar so the two meet
// unseen, including its even dimming at dawn and dusk. Fades out with the fog, which is already in the
// scene and must not be darkened.
float FarTerrainTerm(float3 worldPos) {
	float lit = FarTerrainLit(TESR_FarTerrainShadowMap, TESR_FarTerrainShadowTransform, worldPos);
	[branch]
	if (TESR_FarTerrainShadowData.z < 1.0f)
		lit = lerp(FarTerrainLit(TESR_FarTerrainShadowMapPrev, TESR_FarTerrainShadowTransformPrev, worldPos), lit, TESR_FarTerrainShadowData.z);
	lit = lerp(1.0f, lit, smoothstep(0.0f, 0.05f, TESR_ShadowLightDir.z)); // FarTerrainShadowMath::HorizonFade
	float shadow = lerp(darkness, clamp(TESR_ShadowLightDir.w, darkness, 1.0f), lit);
	float fog = saturate((distance(worldPos, TESR_CameraPosition.xyz) - TESR_FogData.x) / max(TESR_FogData.y - TESR_FogData.x, 1.0f));
	return lerp(1.0f, shadow, TESR_FarTerrainShadowData.y * (1.0f - fog));
}

float4 Shadow(VSOUT IN) : COLOR0{
	float3 color = 1.0f;

	// Sky guard on depth, not brightness, so sun glare on receivers is shadowed.
	float rawDepth = tex2D(TESR_DepthBufferPreWater, IN.UVCoord).x;
	bool isSky = rawDepth >= TESR_ShadowApplyData.x;
	bool isMasked = TESR_ShadowApplyData.y > 0.5f && rawDepth >= tex2D(TESR_DepthBuffer, IN.UVCoord).x;
	if (isSky || isMasked) {
#if SUN_SHADOW_DEBUG >= 2
		if (!isMasked) return float4(1.0f, 0.2f, 1.0f, 1.0f);
#endif
		return float4(color, 1.0f);
	}

	// The receiver follows the parallax relief; the normal keeps geometric depth.
	float geometricDepth = readDepth(IN.UVCoord);
	float2 pom = tex2D(TESR_POMDepthBuffer, IN.UVCoord).xy;
	float depth = reliefDepth(pom, geometricDepth);
	float3 camera_vector = toWorld(IN.UVCoord) * depth;
	float4 world_pos = float4(TESR_CameraPosition.xyz + camera_vector, 1.0f);

	// Maps and matrices freeze below SunUpThreshold; sampling them then makes the
	// shadows swim. A branch, not an early return: that would put the PCF loops in
	// another dynamic branch (fxc X3570 unroll count 285 -> 497).
	bool sunMapsLive = TESR_ShadowBiasAdaptive.w >= 0.5f;
	if (sunMapsLive) {
		float fogCoeff = (saturate((distance(world_pos, TESR_CameraPosition.xyz) - ((TESR_FogData.y - 2000))) / 1000)) + 1.0f;
		float3 raw = getRawNormal(IN.UVCoord);
		// Marked actor pixels carry the smooth normal the engine lights them with (ActorNormal.hlsl).
		float3 actorN;
		bool actor = DecodeActorNormal(pom, geometricDepth, actorN);

		float4 posNear;
		float4 posFar;
		float biasNear;
		float biasFar;
		float biasSkin;
		float skinWeight = 1.0f;
		float facing;

		if (TESR_ShadowBiasAdaptive.z > 0.5f) {
			// Resolve the reconstruction's sign: a visible surface must face the camera.
			float3 viewRay = normalize(toWorld(IN.UVCoord));
			float3 N = (dot(raw, viewRay) > 0.0f) ? -raw : raw;
			// Already normalized on the CPU; normalize() would turn the zero moon
			// direction published when !MoonsExist into NaN.
			float3 toSun = TESR_ShadowLightDir.xyz;
			float ndl = dot(N, toSun);

			// Optional terminator ramp against acne, off by default: N is the per-triangle
			// geometric normal, so any ramp flat-shades smooth meshes. The depth compare
			// already shadows sun-away faces along the real silhouette.
			facing = TESR_ShadowBiasAdaptive.x > 0.0f ? smoothstep(0.0f, TESR_ShadowBiasAdaptive.x, ndl) : 1.0f;


			// Clamped tan(acos(|ndl|)). abs(), since max(ndl, ..) gave sun-away faces the
			// peak bias and thin walls stopped shadowing their own inner face.
			float ndlSafe = max(abs(ndl), 0.05f);
			float slope = min(sqrt(saturate(1.0f - ndlSafe * ndlSafe)) / ndlSafe, TESR_ShadowBiasAdaptive.y);
			biasNear = TESR_ShadowBiasDeferred.z * (1.0f + slope);
			biasFar = TESR_ShadowBiasDeferred.w * (1.0f + slope);
			// Only actors are in the skin map, so only actor pixels can shadow themselves in it; every
			// other receiver takes the flat ground bias and the shadow meets the feet.
			// Marked actors use their smooth normal: the slope stops stepping at triangle edges, and their
			// sun-away side darkens along the engine's smooth terminator instead of the faceted skin map's.
			biasSkin = TESR_ShadowBiasSkin.y;
			if (actor) {
				float ndlS = dot(actorN, toSun);
				float ndlSafeS = max(abs(ndlS), 0.05f);
				float slopeS = min(sqrt(saturate(1.0f - ndlSafeS * ndlSafeS)) / ndlSafeS, TESR_ShadowBiasAdaptive.y);
				biasSkin = TESR_ShadowBiasSkin.x * (1.0f + slopeS);
				// A moonless night publishes a zero light direction (Shadows.ini SunUpThreshold): no ramp then.
				if (TESR_ShadowBiasSkin.z > 0.0f && dot(toSun, toSun) > 0.5f) {
					facing = smoothstep(0.0f, TESR_ShadowBiasSkin.z, ndlS);
					skinWeight = facing;
				}
			}

			// World-space normal offset, growing with tilt, applied before the transforms.
			// TESR_ShadowBiasDeferred.xy arrive pre-scaled to world units per cascade.
			float sinT = sqrt(saturate(1.0f - ndl * ndl));
			posNear = mul(float4(world_pos.xyz + N * TESR_ShadowBiasDeferred.x * sinT, 1.0f), TESR_WorldViewProjectionTransform);
			posFar = mul(float4(world_pos.xyz + N * TESR_ShadowBiasDeferred.y * sinT, 1.0f), TESR_WorldViewProjectionTransform);
		}
		else {
			// Legacy path, bit-exact with the pre-adaptive shader: z-mirrored encoded
			// normal, abs()'d light dir, unclamped slope, flat far bias, and a clip-space
			// normal offset.
			float4 normal = float4((float3(raw.x, raw.y, -raw.z) + 1) / 2, 1);
			float4 lightDir = abs(TESR_ShadowLightDir);
			float3 n = normalize(normal);
			float3 l = normalize(lightDir);
			float cosTheta = clamp(dot(n, l), 0, 1);
			biasNear = TESR_ShadowBiasDeferred.z * tan(acos(cosTheta));
			biasFar = TESR_ShadowBiasDeferred.w;
			biasSkin = biasNear;

			float4 pos = mul(world_pos, TESR_WorldViewProjectionTransform);
			posNear = pos;
			posFar = pos;
			posNear.xyz = posNear.xyz + (normal.xyz * TESR_ShadowBiasDeferred.x);
			posFar.xyz = posFar.xyz + (normal.xyz * TESR_ShadowBiasDeferred.y);
			facing = 1.0f;
		}

		float4 ShadowSkin = mul(posNear, TESR_ShadowCameraToLightTransformSkin);
#if SUN_SHADOW_DEBUG == 3
		float4 probeNear = mul(posNear, TESR_ShadowCameraToLightTransformNear);
		if (!ToShadowUV(probeNear)) return float4(0.2f, 1.0f, 0.2f, 1.0f);
		float probeLit = LitFraction(TESR_ShadowMapBufferNear, probeNear.xy, TESR_ShadowData.z, probeNear.z, biasNear, 2);
		if (probeLit < 0.99f) return float4(1.0f, 0.2f, 0.2f, 1.0f);
		if (GetLightAmountSkin(ShadowSkin, biasSkin, skinWeight) < 0.99f) return float4(0.2f, 0.2f, 1.0f, 1.0f);
		return float4(1.0f, 1.0f, 0.5f, 1.0f);
#endif

		float Shadow = StaticTerm(TESR_ShadowMapBufferNear, TESR_ShadowMapBufferFar,
		                          TESR_ShadowCameraToLightTransformNear, TESR_ShadowCameraToLightTransformFar,
		                          posNear, posFar, ShadowSkin, biasNear, biasFar, biasSkin, skinWeight, facing);

		float coverage = max(CascadeCoverage(mul(posNear, TESR_ShadowCameraToLightTransformNear)),
		                     CascadeCoverage(mul(posFar, TESR_ShadowCameraToLightTransformFar)));

		// Crossfade from the previous static bake while a rebake fades in over
		// [Exteriors] FadeTime; in steady state .x is 1 and the branch is skipped.
		if (TESR_ShadowFadeData.x < 1.0f) {
			float prevShadow = StaticTerm(TESR_ShadowMapBufferNearPrev, TESR_ShadowMapBufferFarPrev,
			                              TESR_ShadowCameraToLightTransformNearPrev, TESR_ShadowCameraToLightTransformFarPrev,
			                              posNear, posFar, ShadowSkin, biasNear, biasFar, biasSkin, skinWeight, facing);
			Shadow = lerp(prevShadow, Shadow, TESR_ShadowFadeData.x);
			float prevCoverage = max(CascadeCoverage(mul(posNear, TESR_ShadowCameraToLightTransformNearPrev)),
			                         CascadeCoverage(mul(posFar, TESR_ShadowCameraToLightTransformFarPrev)));
			coverage = lerp(prevCoverage, coverage, TESR_ShadowFadeData.x);
		}

		// StaticTerm fades to lit where the maps end; fade to the far-terrain shadow instead.
		[branch]
		if (coverage < 1.0f && TESR_FarTerrainShadowData.y > 0.0f && !isDistantWater(pom, length(camera_vector)))
			Shadow += (1.0f - coverage) * (FarTerrainTerm(world_pos.xyz) - 1.0f);

		float sun = saturate(Shadow * fogCoeff);
#if SUN_SHADOW_DEBUG == 2
		float mapSun = sun;
#endif

		// The shadow scales only ambient and directional light, which Darkness was tuned on; point lights
		// keep theirs: (sun * base + points) / (base + points). Without point light this is just sun.
		[branch]
		if (sun < 1.0f && TESR_ShadowBaseLight.z > 0.0f) {
			float3 N = actor ? actorN : ((dot(raw, camera_vector) > 0.0f) ? -raw : raw);
			float base = BaseLightAt(N);
			float points = SlotLightAt(camera_vector, N) + FillLightAt(camera_vector, N);
			sun = lerp(sun, 1.0f, points / max(base + points, 0.0001f));
		}

		color.rgb *= sun;
#if SUN_SHADOW_DEBUG == 2
		if (mapSun < 0.99f && sun >= 0.99f) color = float3(1.0f, 1.0f, 0.2f);
		else color = actor ? float3(sun, sun, 1.0f) : float3(1.0f, sun, sun);
#endif
	}
#if SUN_SHADOW_DEBUG == 3
	else return float4(0.2f, 1.0f, 1.0f, 1.0f);
#endif
#if SUN_SHADOW_DEBUG == 1
	float3 debugN;
	if (DecodeActorNormal(pom, geometricDepth, debugN)) color *= float3(0.3f, 1.0f, 0.3f);
#endif
	return float4(color, 1.0f);

}

technique {

	pass {
		VertexShader = compile vs_3_0 FrameVS();
		PixelShader = compile ps_3_0 Shadow();
	}

}
