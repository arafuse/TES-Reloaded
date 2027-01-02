---
name: rain-memory
description: "RainMemory.h remembers in game time when and how much it last rained (co-save RAIN v1); drives the stronger VolumetricLight after rain and wet-night valley mist; midnight clock jump trap"
metadata:
  type: project
---

`TheRainMemory()` (`TESReloaded/Core/RainMemory.h`, test `Tools\Tests\Run-RainMemoryTest.ps1`) records the last game hour
with a rainy weather outdoors and a wetness that fills over half a game hour. Waiting, sleeping and fast travel count
as time. Time between two updates counts as rain only if it
was raining at the first of them, so rain that starts while the player is indoors is not seen.

- **Glow:** haze, shafts and sky glow (`VolumetricLight.data1`, `data2`, `data6` rgb) are multiplied by up to 1.6, fading over
  two game hours, only in weathers that match Clear or Cloudy, and only with a light: the sun, or the moon scaled by
  its phase. `[Main] VolumetricLightRainGlow` scales the added part. Applied before the easing.
- **Midnight trap:** `GameDaysPassed` and `GameHour` are separate values, so for a frame around midnight the clock can be
  24 hours off in either direction. A jump of a day only counts once it has lasted three updates; a waited day
  then still works.
- **Saves:** co-save record `RAIN` v1 (`RainState`). A new game, a save without the record, or a clock set back means dry.

Related: [[valley-mist]], [[volumetric-light-weathers]], [[wet-actors]]
