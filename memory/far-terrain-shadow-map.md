---
name: far-terrain-shadow-map
description: "FarTerrainShadow.cpp draws the 12 LandLOD quadrants into a light-space map read by the VolumetricLight march and, past the ExteriorsFar coverage, by ShadowsExteriors (LOD terrain shadows itself); map-slope bias, distant-water mark, redraw blending, the 300-unit sink, and the march's two distance fades"
metadata:
  type: project
---

The regular sun maps hold loaded-cell terrain and objects only, within `[ExteriorsFar] ShadowMapRadius`
(8192), and every lookup outside them returns lit. Distant mountains are covered by a separate map,
`FarTerrainShadow.cpp` (`[FarTerrain]` in Shadows.ini, math in `FarTerrainShadowMath.h`, test
`Tools\Tests\Run-FarTerrainShadowMathTest.ps1`). Confirmed in game. Two readers: `VolumetricLight.fx`
(`FarTerrainLight`, `Strength`) and `ShadowsExteriors.fx` (`FarTerrainTerm`, `GroundStrength`). By the user's
choice it casts nothing inside ExteriorsFar, so a valley shaded by a far mountain stays lit around the player.

- **Casters:** the NiTriShapes under `Tes->LODRoot` (LandLOD, see [[distant-lod-scene-graph]]). A quadrant
  without `BuffData` is drawn from its system-memory vertices with DrawIndexedPrimitiveUP. Right after a load
  some have neither (7 of 12 drawable at first), so the redraw fingerprint includes whether each quadrant is
  drawable: the map redraws as soon as one becomes so, with no timer.
- **Shared code:** `DistantLand.cpp` collects, fingerprints and draws the pieces, also for [[valley-mist]].
- **Sink:** casters are lowered 300 units, because the LOD mesh can lie above the real ground and would shade
  the air just over it. It also covers loaded ground past ExteriorsFar, where mesh and ground differ.
- **Join:** `StaticTerm` already fades to lit by coverage, so the apply adds `(1 - coverage) * (F - 1)`. That
  lives in the apply, not in `ShadowsExteriorsLookup.hlsl`, which the stealth probe shares. F keeps the
  `ShadowLightDir.w` dimming of lit land: without it a ring shows at the join at dawn and dusk.
- **Bias:** each PCF tap's compare depth follows the slope of the map itself (same mesh as the receiver), since
  normals rebuilt from depth were judged too noisy at that range. Mirrored in the math test.
- **Distant water:** LOD water is drawn before the apply, so `WATER012.pso` marks its pixels in
  `TESR_POMDepthBuffer` as (camera distance, 0) and the apply skips them. Needs the water shaders on.
- **Redraws** blend from the previous map over `[FarTerrain] FadeTime`, also when pieces change (they load one by
  one after a load, 8 to 14 over several frames); only a teleport or a new worldspace switches at once. The march
  and the shadow apply both read the previous map while blending.
- **Horizon:** strength fades to 0 as the light's z drops from 0.05 to 0; below the horizon the terrain would
  shade everything.
- **Distance fades in the march:** `AccumCutOff` fades the near/far shadow maps by the march STEP's distance.
  At 8500 (nearly every weather) it exceeds the maps' ~8192 reach, so they block direct light almost fully;
  lower it per weather to soften shafts. The far-terrain term is outside that fade on purpose. The mist's
  50000-unit fade still uses `cpos` (step position plus the whole camera-to-pixel vector), so it follows the
  PIXEL's distance; changing that alters the mist's look.

Related: [[near-shell-frame-order]], [[shader-pipeline-facts]].
