---
name: shadow-bias-world-units
description: "Exterior sun-shadow depth bias: authored in per-cascade TEXELS under AdaptiveBias (converted to normalized ortho depth = world / 2*FarPlane), why a world-unit bias leaks light at wall contacts, actors' separate skin bias, and why there is no far-cascade near-exclusion"
metadata:
  type: project
---

Under `AdaptiveBias = 1`, `deferredConstBias`/`deferredFarConstBias` are shadow-map TEXELS of each
cascade, like `deferred*NormBias`. `ShadowManager::PublishShadowBiasConstants` converts them:
`texels * (2R/Size) / (2 * Selected->ShadowMapFarPlane)` -> normalized depth in
`TESR_ShadowBiasDeferred.z/.w`; the shader and VolumetricLight still see normalized values. The legacy
path (`AdaptiveBias = 0`, also the CODE default) keeps raw normalized values — so code defaults stay
legacy-unit ("0.001"); only the shipped `Shadows.ini` carries texel values. 1 texel = 2 units near,
8 far. Normalized reference: 0.001 = ~16.4 world units at FarPlane 8192.

Why texels: a receiver stays lit wherever its occluder is closer along the sun ray than the bias.
On a floor beside a sun-side wall of thickness t at sun elevation e the lit band is
`x < bias_world * cos(e) - t`; wall tops show slivers. The effective bias is
`value * (1 + min(tan(acos|ndl|), BiasMaxSlope))` — `abs(ndl)`, because sun-away faces otherwise hit
the peak and leak tree shadows through thin walls.

**Actors have their own bias** (`deferredSkinConstBias`, skin-map texels, shipped 4 = ~8 units; a
missing key falls back to `deferredConstBias`) → `TESR_ShadowBiasSkin.x`, used only by the skin-map
lookup. Actors are only in MapSkin (static bakes skip them). With the 1-texel near bias, bodies a dozen
texels wide self-shadow along triangle edges near the shadow line, faceting their smooth shading. Shipped 4
assumes the terminator ramp below (without it 8 was needed, and 32 at a low sun). Don't fold it back into the near bias.

**It applies only to pixels carrying the actor mark** ([[actor-normal-side-channel]]); every other
receiver takes the FLAT `deferredSkinGroundBias` (shipped 1 texel, no slope multiplier) →
`TESR_ShadowBiasSkin.y`. The ground is not in the skin map, so it cannot self-shadow there, and the
actor bias × (1 + slope) — up to ~80 units at low sun — detached actor shadows from their feet.
Unmarked actor parts that ARE in the skin map (blended manes, tails, hair) take the ground bias; hair
play-tested clean. Legacy path (`AdaptiveBias = 0`) and `ShadowProbe.fx` keep one bias.

**Marked pixels use their smooth normal** (decoded mark): the skin slope comes from it, and over
`deferredSkinTerminatorWidth` (N.L band, default 0.3, 0 = off) → `TESR_ShadowBiasSkin.z`,
`facing = smoothstep(0, w, ndlSmooth)` darkens the sun-away side while the skin-map term fades by the
same ramp (`skinWeight` through StaticTerm → GetLightAmountSkin; the probe passes 1 and compiles
byte-identical because the fade is behind `if (weight < 1)`). Why: the skin map holds the FACETED mesh,
so at a low sun a triangle tilted slightly away from the sun is truly behind the front surface and
shadows whole, while the engine lights it smoothly: opaque black triangles. Bias alone needed ~32
texels and then lost all self-shadowing; with the ramp, 4 texels play-tested excellent (arm on torso
kept). The ramp is skipped when ShadowLightDir is zero (moonless night, see SunUpThreshold), else every
marked actor went to darkness. Inside the band actors darken slightly before the engine's N.L does
(split ramp `facing = smoothstep(-w, 0, ndl)` is the fix if that ever reads too dark).

There is deliberately no MapFar "fully inside near frustum" exclusion: it would test
far-anchor-relative centers against near-anchor-relative planes, and the two cached maps re-anchor
independently, so far bakes lose casters that receivers later need. Culling is a single
`SphereInShadowFrustum`; far bakes draw the near area's >=100-radius casters too. Don't reintroduce
the exclusion.

Ruled out as a caster filter: record flag 0x200 ("NotCastShadows" in Game.h, UESP says "Casts
shadows") is set on 1 exterior ref in Oblivion.esm; persistent exterior statics are ~1.9k of 484k,
nearly all markers.

Related: [[shader-deployment-workflow]], [[fxc-verify-shader-edits]]
