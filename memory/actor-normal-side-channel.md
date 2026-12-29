---
name: actor-normal-side-channel
description: Actor base passes write their smooth vertex normal into TESR_POMDepthBuffer (y < 0, octahedral) — the point-shadow pass uses it to stop faceting, the sun apply uses its presence as the actor mark for the skin bias; writer list, per-draw gate, register packing, coverage gaps, and why a normal offset brings the facets back
metadata:
  type: project
---

**Why it exists:** `ShadowsPoint.fx` rebuilds N from depth, which is flat per triangle, but the engine
lights actors with smooth vertex normals. Weighting the shadow (PointGeometry, BaseLightAt,
FillLightAt, facing skip) by the flat N stepped the shadow at every triangle edge; `[Point] Bias` only
moved the facets. Actor pixels now use the normal their base pass wrote.

**Second consumer, the sun apply** (`ShadowsExteriors.fx`): a pixel carrying the mark takes the
actor skin bias with a slope and terminator ramp from the decoded smooth normal, every other pixel the
flat ground bias — see [[shadow-bias-world-units]].
`SUN_SHADOW_DEBUG 1` tints marked pixels green (0 is byte-identical to no debug code).

**Encoding** (`ExtraShaders/Includes/ActorNormal.hlsl`): `TESR_POMDepthBuffer` (G32R32F, RT1)
`x` = clip.w of the writer, `y` > 0 POM relief depth, 0 empty (or distant water when `x` > 0, then the
camera distance; [[far-terrain-shadow-map]]), < 0 actor normal packed as
`-(1 + a*4096 + b)` with 12-bit octahedral a, b (exact in fp32, worst error ~0.06°).
`DecodeActorNormal` accepts it only when `abs(x - depth) < depth*0.001`, with the GEOMETRIC depth.
The sun pass and `reliefDepth` only take `y > 0` as relief.

**Writers** (`ActorNormalPixelShaders` in ShaderIOHook.cpp, flag `isActorNormalWriter`):
- Daylight base passes (most NPC pixels outdoors): `SLS2003` (ExtraShaders + ExtraShadersDialog) ←
  VS `SLS2003` rigid / `SLS2005` skinned; `SKIN2001` (Skin, SkinDialog, SkinVanilla,
  SkinVanillaDialog) ← VS `SKIN2002` rigid / `SKIN2003` skinned (both Skin folders). These VS had a
  free output, so the mark is its own `TEXCOORD2`.
- Point-lit variants: `SLS2012` ← VS SLS2009 / SLS2010, `SKIN2003` (Skin, SkinDialog, SkinVanilla,
  SkinVanillaDialog) ← VS SKIN2006 / SKIN2007. These VS use all 11 outputs, so the normal is PACKED
  into the spare `.w` of the three float3 direction outputs (SLS: T1/T2/T3; Skin: T1/T2/T5;
  SkinVanilla: T1/T2/T6) and clip.w into `TEXCOORD0.z` (`.w` = 0). No register moves.
- Creatures and horses: `SLS2018` (ExtraShaders + ExtraShadersDialog) ← VS `SLS2013` rigid / `SLS2014`
  skinned, `SLS2019` (eyes) ← VS SLS2013. SLS2014 uses all 11 outputs and SLS2013 feeds the same PS,
  so BOTH pack: T1/T3/T4 `.w` + `TEXCOORD0.z`.
- Interior multipass (actors touched by several lights): `SLS2031` ← VS SLS2023 / SLS2024, `SKIN2006` ←
  VS SKIN2012 / SKIN2013: `TEXCOORD6`.
- Interior single-pass (ambient + directional + one point light; the COMMON interior actor path):
  `SLS2009` ← VS SLS2007 / SLS2008 (`TEXCOORD3`), `SLS2021` ← VS SLS2015 / SLS2016 (hands, helmets,
  weapons, teeth; `TEXCOORD6`, the 11th output), `SKIN2002` (Skin, SkinVanilla) ← VS SKIN2004 /
  SKIN2005 (`TEXCOORD3`). The SLS ones are the `InteriorActorShaders` set (ShaderManager.cpp), loaded
  in EVERY interior cell including BehaveLikeExterior ones; `InteriorShadowShaders` unloads in those,
  which is why they once drew stock and faceted. Play-tested: no new `[ShaderPairs]` mismatch there.
- World normal in a VS: `mul(mul(ModelViewProj or SkinModelViewProj, float4(n, 0)), InvViewProj).xyz`.

**Not covered (unmarked, flat-normal fallback, ground bias in the sun apply):** hair (`SM3006` →
`SM3LL013`) and horse manes, forelocks and tails (`SM3005/3007` → `SM3LL011`), all BLENDED, cannot
write (play-tested: no acne);
SLS2013/2032 glow, SLS2005-PS and other actor passes. **Not every VS feeding a writer emits the mark:**
`STB2005` (SpeedTree branches) feeds `SLS2003.pso` without TEXCOORD2, and `STB2009` feeds `SLS2018.pso`
without the packing; harmless because tree draws are batched and never under an actor root, and the
depth match rejects undefined input. Statics drawn with SLS2003/SLS2018 stay unmarked by the gate.
`[ShaderPairs]` only flags OR↔stock mismatches, never an OR VS missing a semantic its OR PS reads.

**vs_3_0 has 11 `o#` registers, not 12** (fxc X5622; 12 only when `psize` is declared). Position and
both COLOR outputs count. ps_3_0 has 10 inputs, but only USED inputs count (unread declared ones are
dropped), so check the compiled `dcl_` lines, not the struct.

**Per-draw gate** (RenderHook `TrackSetupShaderPrograms`): RT1 is bound for a writer only in the main
scene (far pass `InMainScenePass` OR the near shell `CurrentPass == PassNear`; without the shell
case, actors nearer than M lost the mark and with it their sun terminator darkening), only while its override is loaded (`ShaderProg`; the writer flags are NAME-only so menu
loads/unloads are picked up), on an opaque first pass (ZWrite on, no blend), and when `ShadowManager::IsActorNormalDraw` finds
the geometry's `m_parent` chain (≤32 hops) reaching `ActorNormalRoots`: one set, cleared at the start
of `RenderShadowMaps`, filled with every actor ref root collected into MapSkin (sun) and then by
`AddPointActorRoots` (`CubeMapActorMap[0..3]` ∪ the player's third- and first-person nodes). An actor
near the skin map's edge drops in and out of the set as the camera moves — harmless, it then has no
skin shadow. Rigid statics also draw with `SLS2003`, so the walk runs on roughly half the main-pass
draws (cost unmeasured). The buffer is ALWAYS created (the menu can enable POM, Terrain or sun shadows
later); its per-frame clear runs only while `ShaderManager::POMDepthNeeded()`.

**`[Shaders] Skin = 0`** loads no SKIN overrides, so faces draw with the stock shaders, carry no mark and
facet; deliberate (keeps shader-package skin mods). `Skin = 1` + `UseVanillaShaders = 1` (`SkinVanilla`,
stock decompile + mark) is the vanilla look with the mark.

**Do not offset the lookup along the smooth normal.** A normal offset (tried at 1.5 cube texels) steps
the cube lookup sideways onto the actor's own silhouette in the cube map, which is the faceted mesh,
so the facets return near the terminator. At 0 every scene was smooth; Bias covers acne.

**Curved statics still facet (accepted, 2026-12-06):** statics are never marked, so a rounded low-poly
static inside a REAL point shadow (seen: a bedroll, `SleepingMat01`) is weighted by the flat depth normal
and steps per triangle. Not bias (no `[Point] Bias` value removes it); `POINT_SHADOW_DEBUG 5` (raw cube
coverage, no facing skip) shows one smooth shadow. Fix options if ever wanted: mark statics too (writer
outputs in every static shader, a way for the sun apply to tell them from actors) or screen-space
smoothing of the rebuilt normal. Mode 1's facing skip paints ANY shadow on a curved mesh per triangle,
so read mode 5 before blaming the cube or bias.

**Diagnosing a faceted actor:** `POINT_SHADOW_DEBUG 4` colours the side channel (green accepted, black
nothing written, yellow/orange/red/blue = written but depth-rejected by ratio); black on an actor means
an uncovered pass. Then a `Develop.LogShaders` capture: `[ActorDraws]` lines carry `normalWriter`,
`normalRoot`, `zwrite` per draw, and the header the root-set size and per-slot actor casters.

**How to apply:** a new actor pass gets its writer by adding the PS to `ActorNormalPixelShaders` and
emitting the normal from EVERY VS feeding it (find them with an `[ActorDraws]` capture) without moving
existing outputs (follow-up passes are ZFUNC EQUAL, and stock PS share these VS). Debug:
`POINT_SHADOW_DEBUG 3` in ShadowsPoint.fx shows the decoded normals; `SUN_SHADOW_DEBUG 1` shows the
mark. See [[par-shader-interpolator-layout]], [[point-shadow-light-ratio]], [[actor-shader-passes]],
[[fxc-verify-shader-edits]].
