---
name: valley-mist
description: "ValleyMist.cpp: distant land drawn from above into a 128x128 map of mist top and valley floor, marched by ValleyMist.fx just before VolumetricLight.fx; rules, timing factors, the half-texel and fixed-grid traps, debug levels"
metadata:
  type: project
---

Mist fills ground lower than its surroundings around sunrise. Rules are engine-free in
`TESReloaded/Core/ValleyMistMath.h` (test `Tools\Tests\Run-ValleyMistMathTest.ps1`); the two shaders repeat the map
rules, so change both sides together.

- **Map:** the LandLOD pieces are drawn from above (512x512 heights, 80,000 units each way), then
  `ValleyMistMap.fx` reduces them to a 128x128 G16R16F map: x = height where the mist ends, y = valley floor. Top =
  the lower of (average surroundings - 500) and (smoothed lowest ground + 2000). Capping against the GROUND instead
  would make the top climb slopes.
- **Fixed world grid:** the centre snaps to whole map texels (1250 units), or the mist would swim on every redraw.
  A drawn texel holds the land at its corner, hence the half-texel shift of the window.
- **LOD land is good enough:** measured in game against `GetTerrainHeight`, the median difference is 12-20 units and
  90% are within 64. Pieces load one by one after a load, and absent land is "no land" (-60000), not a hole.
- **`DistantLand.cpp`** collects, fingerprints and draws the land pieces for this map and for
  [[far-terrain-shadow-map]]; the redraw and blend rules (`ChooseRedraw`) are shared too.
- **Strength** = time of sunrise x day value x weather x wind x sun x `[Main] VolumetricLightDawnMist`. The day value
  is a hash of the day and the TOPMOST parent world, so city gates do not change it; about one morning in four has
  none. Rain in the night (see [[rain-memory]]) raises it. Whether the night was wet only changes while no mist is
  possible, or rain starting at dawn would thicken the mist.
- **Colours:** the weather's fog colour in the shade plus sunlight. The `Accum*`/`Base*` colours of VolumetricLight
  are too dark for mist that hides the scene: it looks like smoke.
- **Noise pattern:** uses VolumetricLight's wind, and a new wind moves the whole pattern at once, so its amount follows
  `TESR_VolumetricLightData4.y`, which is 0 at the moment of the switch.
- **Cost, measured on a synthetic scene at 3072x1728:** the march took ~0.84 ms inside the mist, about half of it the
  procedural noise of VolumetricLight, so the mist reads a repeating noise tile made on the CPU instead (~0.45 ms).
  Cheaper sine maths, leaving the march early, and skipping shadow lookups past the maps' reach saved nothing.
  In game, both passes together: 0.42-0.49 ms at normal game speed with the maps settled. Blending shadow and mist maps
  cost about 1.5 times as much on the synthetic scene; 0.94 ms was seen right after a load and 1.40 ms at timescale 300,
  which blending explains only in part.
- **fxc trap:** shadow-map positions run along the ray (start + step * distance) only for the CURRENT maps. With the
  previous maps done the same way, or with `/Od`, the June 2010 fxc compiles a wrong picture without any warning. Check
  changes to the march against a picture calculated on the CPU, not only against the old shader.
- **Cost when absent:** none; the map is not drawn and the effect does not run at strength 0.
- `VolumetricCommon.hlsl` holds the shadow lookups, noise and position helpers shared with `VolumetricLight.fx`; the
  including effect must declare the uniforms and samplers first.
- `[Develop] ValleyMistDebug`: 1 logs the map error and every factor, 2 also forces full mist at any hour.

Related: [[volumetric-light-weathers]], [[shader-deployment-workflow]], [[ingame-menu-settings]]
