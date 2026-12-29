---
name: far-terrain-shadow-map
description: "FarTerrainShadow.cpp draws the 12 LandLOD quadrants into a light-space map read ONLY by the VolumetricLight march; regular sun maps never hold LOD terrain; how not-yet-drawable quadrants are handled, the 300-unit sink, and the march's two distance fades"
metadata:
  type: project
---

The regular sun maps hold loaded-cell terrain and objects only, within `[ExteriorsFar] ShadowMapRadius`
(8192), and every lookup outside them returns lit. Distant mountains are covered by a separate map,
`FarTerrainShadow.cpp` (`[FarTerrain]` in Shadows.ini, math in `FarTerrainShadowMath.h`, test
`Tools\Tests\Run-FarTerrainShadowMathTest.ps1`). Confirmed in game. Only `VolumetricLight.fx` reads it
(`FarTerrainLight`); it casts nothing on the ground.

- **Casters:** the NiTriShapes under `Tes->LODRoot` (LandLOD, see [[distant-lod-scene-graph]]). A quadrant
  without `BuffData` is drawn from its system-memory vertices with DrawIndexedPrimitiveUP. Right after a load
  some have neither (7 of 12 drawable at first), so the redraw fingerprint includes whether each quadrant is
  drawable: the map redraws as soon as one becomes so, with no timer.
- **Sink:** casters are lowered 300 units, because the LOD mesh can lie above the real ground and would shade
  the air just over it. Ground shadows from this map would meet the same mismatch.
- **Horizon:** strength fades to 0 as the light's z drops from 0.05 to 0; below the horizon the terrain would
  shade everything.
- **Distance fades in the march:** `AccumCutOff` fades the near/far shadow maps by the march STEP's distance.
  At 8500 (nearly every weather) it exceeds the maps' ~8192 reach, so they block direct light almost fully;
  lower it per weather to soften shafts. The far-terrain term is outside that fade on purpose. The mist's
  50000-unit fade still uses `cpos` (step position plus the whole camera-to-pixel vector), so it follows the
  PIXEL's distance; changing that alters the mist's look.

Related: [[near-shell-frame-order]], [[shader-pipeline-facts]].
