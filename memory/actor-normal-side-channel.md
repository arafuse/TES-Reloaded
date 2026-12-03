---
name: actor-normal-side-channel
description: Actor base passes write their smooth vertex normal into TESR_POMDepthBuffer (y < 0, octahedral) so the point-shadow pass stops faceting; writer list, per-draw actor gate, register packing, and why a normal offset brings the facets back
metadata:
  type: project
---

**Why it exists:** `ShadowsPoint.fx` rebuilds N from depth, which is flat per triangle, but the engine
lights actors with smooth vertex normals. Weighting the shadow (PointGeometry, BaseLightAt,
FillLightAt, facing skip) by the flat N stepped the shadow at every triangle edge; `[Point] Bias` only
moved the facets. Actor pixels now use the normal their base pass wrote.

**Encoding** (`ExtraShaders/Includes/ActorNormal.hlsl`): `TESR_POMDepthBuffer` (G32R32F, RT1)
`x` = clip.w of the writer, `y` > 0 POM relief depth, 0 empty, < 0 actor normal packed as
`-(1 + a*4096 + b)` with 12-bit octahedral a, b (exact in fp32, worst error ~0.06°).
`DecodeActorNormal` accepts it only when `abs(x - depth) < depth*0.001`. The sun pass and `reliefDepth`
only take `y > 0`, so actor pixels never read as relief.

**Writers** (`ActorNormalPixelShaders` in ShaderIOHook.cpp, flag `isActorNormalWriter`):
- SLS2031 (interior multipass lighting pass) ← VS SLS2023 / SLS2024: `TEXCOORD6`
- SKIN2006 (Skin, SkinVanilla) ← VS SKIN2012 / SKIN2013: `TEXCOORD6`
- SLS2012 ← VS SLS2009 / SLS2010, and SKIN2003 (Skin, SkinDialog, SkinVanilla, SkinVanillaDialog) ←
  VS SKIN2006 / SKIN2007: these VS already use all 11 outputs, so the normal is PACKED into the spare
  `.w` of the three float3 direction outputs (SLS: T1/T2/T3; Skin: T1/T2/T5; SkinVanilla: T1/T2/T6)
  and clip.w into `TEXCOORD0.z` (`.w` = 0). No register moves, no PS input added.
- World normal in a VS: `mul(mul(ModelViewProj or SkinModelViewProj, float4(n, 0)), InvViewProj).xyz`.
- Every other actor pass (SLS2003/2005, SKIN2001-2003.vso, SLS2013/2014/2018, SLS2032, creatures)
  writes nothing and falls back to the flat depth normal.

**vs_3_0 has 11 `o#` registers, not 12** (fxc X5622; 12 only when `psize` is declared). Position and
both COLOR outputs count. ps_3_0 has 10 inputs, but only USED inputs count (unread declared ones are
dropped), so check the compiled `dcl_` lines, not the struct.

**Per-draw gate** (RenderHook `TrackSetupShaderPrograms`): RT1 is bound for a writer only in the main
scene, on an opaque first pass (ZWrite on, no blend), and when `ShadowManager::IsPointShadowActorDraw`
finds the geometry's `m_parent` chain (≤32 hops) reaching `PointActorRoots` = `CubeMapActorMap[0..3]`
∪ the player's third- and first-person nodes, rebuilt every `RenderPointShadows`. `UsePOMDepth` is on
whenever point shadows are on.

**Do not offset the lookup along the smooth normal.** A normal offset (tried at 1.5 cube texels) steps
the cube lookup sideways onto the actor's own silhouette in the cube map, which is the faceted mesh,
so the facets return near the terminator. At 0 every scene was smooth; Bias covers acne.

**How to apply:** a new actor pass gets its writer by adding the PS to `ActorNormalPixelShaders` and
emitting the normal from every VS feeding it without moving existing outputs (follow-up passes are
ZFUNC EQUAL, and stock PS share these VS). Debug: `POINT_SHADOW_DEBUG 3` in ShadowsPoint.fx shows the
decoded normals (black = no actor normal); `[ShaderPairs]` in the LogShaders capture must stay at 0
mismatches. See [[par-shader-interpolator-layout]], [[point-shadow-light-ratio]], [[actor-shader-passes]],
[[fxc-verify-shader-edits]].
