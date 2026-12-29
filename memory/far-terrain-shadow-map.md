---
name: far-terrain-shadow-map
description: "FarTerrainShadow.cpp draws the 12 LandLOD quadrants into a light-space map read ONLY by the VolumetricLight march; regular sun maps never hold LOD terrain; how undrawn quadrants are handled, the 300-unit sink, and the AccumCutOff distance bug it bypasses"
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
  some have neither: the log showed 7 of 12 drawn, then 12 of 12 at a later redraw. A partial map is not
  retried until the next normal redraw (light turned 0.25 degrees, player drift, or changed quadrants).
- **Sink:** casters are lowered 300 units, because the LOD mesh can lie above the real ground and would shade
  the air just over it. Ground shadows from this map would meet the same mismatch.
- **Horizon:** strength fades to 0 as the light's z drops from 0.05 to 0; below the horizon the terrain would
  shade everything.
- **AccumCutOff bug, still present:** in the march, `cpos = currentPosition + shadowCameraVector` adds the whole
  camera-to-pixel vector to a position that is already absolute, so the `AccumCutOff` fade follows the PIXEL's
  distance, not the step's, and near shadows barely cut the light in front of far pixels or sky. The far-terrain
  term is applied outside that fade on purpose. Fixing `cpos` strengthens shafts in every weather.

Related: [[near-shell-frame-order]], [[shader-pipeline-facts]].
