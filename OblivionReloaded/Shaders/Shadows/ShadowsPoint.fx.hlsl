// Image-space point-light shadows for Oblivion Reloaded.
//
// Runs in interiors AND exteriors, immediately after the exterior sun-shadow apply (which may not
// run at all) and before the near-water surface draw, so water composites over the result.
//
// Each occupied slot owns a shadow cube storing radial distance from the light, normalized by that
// light's far plane. Both the cubes and TESR_ShadowLightPositionN are CAMERA-RELATIVE, and this
// shader reconstructs camera-relative positions too, so sampling needs no matrix at all - which is
// what lets a cached cube stay valid while the camera moves.

// Output is the shadow FACTOR, not the shadowed colour: RenderShadowsMidScene multiplies it into the
// scene with DESTCOLOR blending, so the pass never reads the scene and needs no copy of it first.
// The CPU looks this parameter up and keeps the old read-and-copy path when it is missing (a stale
// compiled effect that still outputs colour), so keep it declared.
bool ShadowOutputsFactor = true;
// Likewise looked up by the CPU: a compiled effect without it ignores TESR_ShadowApplyData.y and would
// shade the whole scene twice, so the blended surfaces then stay unshadowed.
bool ShadowMasksBlended = true;

// Removing one light's share is a multiply by (total - lost) / total, with the total from
// SceneLightTotal.hlsl, so a shadow is never darker than the scene without its light. The total does
// not know the sun shadow, which ran first and kept the point light: where the two overlap this point
// shadow is a little shallower than exact (by lost * base * (1 - sun) / total^2), never deeper.

float4x4 TESR_ViewTransform;
float4x4 TESR_ProjectionTransform;
// Decodes the depth sampled below: (M, F) in the far pass, (n, M) when the apply runs over the near shell.
float4x4 TESR_DepthProjectionTransform;
float4 TESR_ShadowApplyData; // x = raw depth at or above which a pixel is skipped (sky, or no near shell geometry)
// y = 1 when only the blended surfaces drawn since TESR_DepthBuffer was resolved are shaded, 0 = every pixel
float4 TESR_ShadowPointData;      // x = shadow strength scale, z = 1 / cube map size, w = depth bias
float4 TESR_ShadowLightLuminance0; // one component per slot (slots 0-3, 4-7, 8-11): luma(Diff) * Dimmer * fade
float4 TESR_ShadowLightLuminance1;
float4 TESR_ShadowLightLuminance2;
float4 TESR_ReciprocalResolution;

#include "SceneLightTotal.hlsl"
#include "../ExtraShaders/Includes/ActorNormal.hlsl"

// Not sampled any more (the pass outputs a factor), but kept: effect textures bind by ordinal, so
// removing the first sampler would shift every other one. See ShadowsExteriors.fx.hlsl.
sampler2D TESR_RenderedBuffer : register(s0) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
sampler2D TESR_DepthBufferPreWater : register(s1) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = LINEAR; MINFILTER = LINEAR; MIPFILTER = LINEAR; };
samplerCUBE TESR_ShadowCubeMapBuffer0 : register(s2) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer1 : register(s3) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer2 : register(s4) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer3 : register(s5) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
sampler2D TESR_POMDepthBuffer : register(s6) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
// The depth before the blended surfaces, sampled only when TESR_ShadowApplyData.y is set.
sampler2D TESR_DepthBuffer : register(s7) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
// The other slots' cubes. These take the last of the 16 sampler registers ps_3_0 has.
samplerCUBE TESR_ShadowCubeMapBuffer4 : register(s8) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer5 : register(s9) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer6 : register(s10) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer7 : register(s11) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer8 : register(s12) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer9 : register(s13) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer10 : register(s14) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };
samplerCUBE TESR_ShadowCubeMapBuffer11 : register(s15) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; ADDRESSW = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };

static const float nearZ = TESR_DepthProjectionTransform._43 / TESR_DepthProjectionTransform._33;
static const float farZ = (TESR_DepthProjectionTransform._33 * nearZ) / (TESR_DepthProjectionTransform._33 - 1.0f);
static const float Zmul = nearZ * farZ;
static const float Zdiff = farZ - nearZ;
static const float texelSize = TESR_ShadowPointData.z;
static const float bias = TESR_ShadowPointData.w;

// Debug views, multiplied into the scene like the shadow (0 = off):
// 1 = cube coverage only: red where any slot's depth compare shadows the pixel, no light weighting.
// 2 = light weighting only: the factor the pass would apply if every in-reach pixel were shadowed.
// 3 = actor normals: the decoded smooth normal as colour where an actor wrote one, black elsewhere.
// 4 = side channel state: green = actor normal accepted, black = no actor normal. A rejected actor
//     normal shows its stored depth over this pixel's: yellow within 1%, orange within 10%, red more
//     than 10% farther, blue more than 10% nearer, white = the pixel's own depth is not positive.
// 5 = raw cube coverage: as 1, but without skipping pixels whose normal faces away from the light, so
//     a shadow shows its true extent independent of the receiver's triangles.
// 6 = cube face and reach: the first slot in reach colours the pixel by the cube face it samples
//     (+X red, -X dark red, +Y green, -Y dark green, +Z blue, -Z dark blue), darkened to a third where
//     its raw compare shadows it; black where no slot reaches.
#define POINT_SHADOW_DEBUG 0

// Half the PCF kernel width in texels: a 4x4 kernel, read as a 5x5 texel grid.
static const int PCF_HALF_WIDTH = 2;

// Steepest receiver tilt (tangent of the light's angle to the normal) the slope bias covers.
static const float MAX_BIAS_SLOPE = 8.0f;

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
	// Pre-water depth holds every receiver, submerged floor included, but no
	// water surface.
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
// actor normal instead (ActorNormal.hlsl).
float reliefDepth(in float2 pom, in float depth)
{
	return (pom.y > 0.0f && abs(pom.x - depth) < depth * 0.001f) ? pom.y : depth;
}

// Weight of a texel `d` texels from the kernel centre in a PCF kernel of `2 * halfWidth` taps spaced
// one texel apart, each tap's compare bilinearly interpolated between its two nearest texels. The
// overlapping tents sum to 1 across the kernel and fall to 0 over its last texel.
float PCFWeight(float d, float halfWidth)
{
	return saturate(halfWidth + 0.5f - abs(d));
}

// Depth bias for a receiver `dist` (normalized) from the light. A tilted flat receiver is nearer to the
// light at the kernel's outer taps than at its centre, so a flat bias alone lets a floor shadow itself
// in a ring around the light. The slope term covers that difference over the kernel's reach.
float ReceiverBias(float3 toLight, float dist, float3 N, float maxSlope)
{
	float ndl = clamp(dot(N, normalize(toLight)), 0.01f, 1.0f);
	float slope = min(sqrt(1.0f - ndl * ndl) / ndl, maxSlope);
	return bias + dist * slope * (PCF_HALF_WIDTH + 0.5f) * 2.0f * texelSize;
}

// Fraction of a bilinearly weighted 4x4 PCF kernel around `lookup` that passes the depth compare, so
// the shadow edge moves continuously instead of in texel steps. The kernel is laid out on the texel
// grid of the cube face `lookup` lands on, and each tap is a direction through a texel centre of that
// face. Taps that spill past the face edge land on the neighbouring face, just off its texel centres,
// which only blurs the seams slightly. The cube must be POINT-sampled: the weights do the filtering.
float CubeLitFraction(samplerCUBE cubeMap, float3 lookup, float receiverDist, float receiverBias)
{
	float3 a = abs(lookup);
	float3 major;
	float3 axisU;
	float3 axisV;
	if (a.x >= a.y && a.x >= a.z) {
		major = float3(sign(lookup.x), 0.0f, 0.0f); axisU = float3(0.0f, 1.0f, 0.0f); axisV = float3(0.0f, 0.0f, 1.0f);
	}
	else if (a.y >= a.z) {
		major = float3(0.0f, sign(lookup.y), 0.0f); axisU = float3(1.0f, 0.0f, 0.0f); axisV = float3(0.0f, 0.0f, 1.0f);
	}
	else {
		major = float3(0.0f, 0.0f, sign(lookup.z)); axisU = float3(1.0f, 0.0f, 0.0f); axisV = float3(0.0f, 1.0f, 0.0f);
	}

	float2 face = float2(dot(lookup, axisU), dot(lookup, axisV)) / dot(a, abs(major));
	float2 p = (face * 0.5f + 0.5f) / texelSize;
	float2 centre = floor(p);
	float2 offset = p - centre - 0.5f;
	float2 centreFace = (centre + 0.5f) * (2.0f * texelSize) - 1.0f;

	float lit = 0.0f;
	// A real loop: unrolled for every slot, the tap offsets overflow the 224 ps_3_0 constants.
	[loop] for (int y = -PCF_HALF_WIDTH; y <= PCF_HALF_WIDTH; y++) {
		float wy = PCFWeight(y - offset.y, PCF_HALF_WIDTH);
		[unroll] for (int x = -PCF_HALF_WIDTH; x <= PCF_HALF_WIDTH; x++) {
			float2 f = centreFace + float2(x, y) * (2.0f * texelSize);
			float occluder = texCUBElod(cubeMap, float4(major + axisU * f.x + axisV * f.y, 0.0f)).r;
			lit += (occluder < receiverDist - receiverBias) ? 0.0f : PCFWeight(x - offset.x, PCF_HALF_WIDTH) * wy;
		}
	}
	return lit / (4.0f * PCF_HALF_WIDTH * PCF_HALF_WIDTH);
}

// toWorld is affine in the UV, so the view ray one texel over is this pixel's ray plus a constant
// step. Preshaders: evaluated once per draw, not per pixel.
static const float3 rayStepX = (2.0f * TESR_ReciprocalResolution.x / TESR_ProjectionTransform[0][0]) *
	float3(TESR_ViewTransform[0][0], TESR_ViewTransform[1][0], TESR_ViewTransform[2][0]);
static const float3 rayStepY = (-2.0f * TESR_ReciprocalResolution.y / TESR_ProjectionTransform[1][1]) *
	float3(TESR_ViewTransform[0][1], TESR_ViewTransform[1][1], TESR_ViewTransform[2][1]);

// World-space geometric normal from the depth derivatives, facing the camera. Per triangle, so it
// ignores normal maps and smoothing; it only weights each light's N.L.
float3 GetNormal(float2 UVCoord)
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

	float3 N = normalize(cross(dx, dy));
	return (dot(N, ray) > 0.0f) ? -N : N;
}

// One slot's light at the pixel: x = light its shadow removes (faded), y = light it adds unshadowed.
// Brightness only -- the shadow darkens all three channels equally and never tints them.
float2 SlotLight(samplerCUBE cubeMap, float4 lightPos, float lum, float fullLum, float lightRadius, float3 pixelPos, float3 N, float maxSlope)
{
	float farPlane = lightPos.w;
	if (farPlane == 0.0f) return 0.0f;

	float3 dir = pixelPos - lightPos.xyz;
	float len = length(dir);
	// So close that the cube face lookup below would divide by zero.
	if (len < 0.001f) return 0.0f;

	float geometry = PointGeometry(-dir, lightRadius, N);
	// Out of the light's reach or facing away from it: it adds nothing here, so there is nothing to shadow.
	if (geometry <= 0.0f) return 0.0f;

	// A carried torch's light reaches past its cube (far plane 257). Out there it casts no shadow, but it
	// still counts in the total, or another light's shadow would remove the torch's light too.
	float dist = len / farPlane;
	if (dist >= 1.0f) return float2(0.0f, geometry * fullLum);
	// Fades the shadow out toward the end of the cube.
	float shadowed = min(geometry, PointGeometry(-dir, farPlane, N));

	// Negate Z to match GetCubeFaceAtUp's swapped Z faces; change both together.
	float3 lookup = float3(dir.x, dir.y, -dir.z);

#if POINT_SHADOW_DEBUG == 2
	float lit = 0.0f;
#else
	float lit = CubeLitFraction(cubeMap, lookup, dist, ReceiverBias(-dir, dist, N, maxSlope));
#endif
	return float2(shadowed * lum * (1.0f - lit), geometry * fullLum);
}

#if POINT_SHADOW_DEBUG == 1 || POINT_SHADOW_DEBUG == 5
// Raw PCF lit fraction of one slot, 1 where its shadow does not apply.
float SlotLitDebug(samplerCUBE cubeMap, float4 lightPos, float3 pixelPos, float3 N, float maxSlope)
{
	float3 dir = pixelPos - lightPos.xyz;
	float len = length(dir);
	if (lightPos.w == 0.0f || len >= lightPos.w || len < 0.001f) return 1.0f;
	if (POINT_SHADOW_DEBUG == 1 && PointGeometry(-dir, lightPos.w, N) <= 0.0f) return 1.0f;
	float dist = len / lightPos.w;
	return CubeLitFraction(cubeMap, float3(dir.x, dir.y, -dir.z), dist, ReceiverBias(-dir, dist, N, maxSlope));
}
#endif

#if POINT_SHADOW_DEBUG == 6
// Face colour of one slot's lookup, darkened where shadowed; a = 0 when the slot does not reach.
float4 SlotFaceDebug(samplerCUBE cubeMap, float4 lightPos, float3 pixelPos, float3 N, float maxSlope)
{
	float3 dir = pixelPos - lightPos.xyz;
	float len = length(dir);
	if (lightPos.w == 0.0f || len >= lightPos.w || len < 0.001f) return 0.0f;
	float3 lookup = float3(dir.x, dir.y, -dir.z);
	float3 a = abs(lookup);
	float3 face;
	if (a.x >= a.y && a.x >= a.z) face = float3(lookup.x > 0.0f ? 1.0f : 0.4f, 0.0f, 0.0f);
	else if (a.y >= a.z) face = float3(0.0f, lookup.y > 0.0f ? 1.0f : 0.4f, 0.0f);
	else face = float3(0.0f, 0.0f, lookup.z > 0.0f ? 1.0f : 0.4f);
	float dist = len / lightPos.w;
	float lit = CubeLitFraction(cubeMap, lookup, dist, ReceiverBias(-dir, dist, N, maxSlope));
	return float4(face * lerp(0.33f, 1.0f, lit), 1.0f);
}
#endif

float4 Shadow(VSOUT IN) : COLOR0{
	float3 color = 1.0f;

	// Sky guard on depth, not brightness, so sun glare on receivers is shadowed.
	float rawDepth = tex2D(TESR_DepthBufferPreWater, IN.UVCoord).x;
	bool isSky = rawDepth >= TESR_ShadowApplyData.x;
	bool isMasked = TESR_ShadowApplyData.y > 0.5f && rawDepth >= tex2D(TESR_DepthBuffer, IN.UVCoord).x;
	if (isSky || isMasked) {
		return float4(color, 1.0f);
	}

	float geometricDepth = readDepth(IN.UVCoord);
	float2 pom = tex2D(TESR_POMDepthBuffer, IN.UVCoord).xy;
	float depth = reliefDepth(pom, geometricDepth);
	float3 pixelPos = toWorld(IN.UVCoord) * depth; // camera-relative, like the lights

	// An actor's own smooth normal where its base pass wrote one: the engine lit it with that, so
	// weighting by it keeps the shadow from stepping at every triangle edge. Not flipped toward the
	// camera, since the engine does not flip it either.
	float3 actorN;
	bool actor = DecodeActorNormal(pom, geometricDepth, actorN);
	float3 N = actor ? actorN : GetNormal(IN.UVCoord);
	// Actors keep the flat bias: their smooth normal is not the slope of the faceted mesh in the cube.
	float maxSlope = actor ? 0.0f : MAX_BIAS_SLOPE;

#if POINT_SHADOW_DEBUG == 3
	return actor ? float4(N * 0.5f + 0.5f, 1.0f) : float4(0.0f, 0.0f, 0.0f, 1.0f);
#elif POINT_SHADOW_DEBUG == 4
	if (actor) return float4(0.0f, 1.0f, 0.0f, 1.0f);
	if (pom.y >= 0.0f) return float4(0.0f, 0.0f, 0.0f, 1.0f);
	if (geometricDepth <= 0.0f) return float4(1.0f, 1.0f, 1.0f, 1.0f);
	float ratio = pom.x / geometricDepth;
	if (abs(ratio - 1.0f) < 0.01f) return float4(1.0f, 1.0f, 0.0f, 1.0f);
	if (abs(ratio - 1.0f) < 0.1f) return float4(1.0f, 0.5f, 0.0f, 1.0f);
	return (ratio > 1.0f) ? float4(1.0f, 0.0f, 0.0f, 1.0f) : float4(0.0f, 0.0f, 1.0f, 1.0f);
#endif

#if POINT_SHADOW_DEBUG == 1 || POINT_SHADOW_DEBUG == 5
	float debugLit = 1.0f;
#define DEBUG_SLOT_LIT(slot, vec, comp) \
	debugLit = min(debugLit, SlotLitDebug(TESR_ShadowCubeMapBuffer##slot, TESR_ShadowLightPosition##slot, pixelPos, N, maxSlope));
	FOR_EACH_POINT_SLOT(DEBUG_SLOT_LIT)
	return float4(1.0f, debugLit, debugLit, 1.0f);
#elif POINT_SHADOW_DEBUG == 6
	float4 debugFace = 0.0f;
#define DEBUG_SLOT_FACE(slot, vec, comp) \
	if (debugFace.a == 0.0f) debugFace = SlotFaceDebug(TESR_ShadowCubeMapBuffer##slot, TESR_ShadowLightPosition##slot, pixelPos, N, maxSlope);
	FOR_EACH_POINT_SLOT(DEBUG_SLOT_FACE)
	return float4(debugFace.rgb, 1.0f);
#endif

	float2 slots = 0.0f;
#define ADD_SLOT(slot, vec, comp) \
	slots += SlotLight(TESR_ShadowCubeMapBuffer##slot, TESR_ShadowLightPosition##slot, TESR_ShadowLightLuminance##vec.comp, TESR_ShadowSlotLuminance##vec.comp, TESR_ShadowSlotRadius##vec.comp, pixelPos, N, maxSlope);
	FOR_EACH_POINT_SLOT(ADD_SLOT)

	float total = BaseLightAt(N) + slots.y + FillLightAt(pixelPos, N);

	// lost <= total, since every slot's faded luminance is at most its full one.
	float shadow = 1.0f - slots.x / max(total, 0.0001f);

	// Scale the combined term (lighter under volumetric fog) so overlapping lights
	// lighten together.
	color.rgb *= lerp(1.0f, saturate(shadow), TESR_ShadowPointData.x);
	return float4(color, 1.0f);

}

technique {

	pass {
		VertexShader = compile vs_3_0 FrameVS();
		PixelShader = compile ps_3_0 Shadow();
	}

}
