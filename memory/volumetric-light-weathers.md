---
name: volumetric-light-weathers
description: "How VolumetricLight picks settings for a weather without an INI section, which worlds have a sun or moons, and what shares the Accum colours"
metadata:
  type: project
---

`SettingManager::ResolveSettingsVolumetricLight(weather)` is the only way to read the settings of a weather:
its own INI section, else a basic section tinted with the weather's own live colours, else `[Default]`.
The rules are engine-free in `TESReloaded/Core/VolumetricLightWeatherMath.h`, tested by
`Tools/Tests/Run-VolumetricLightWeatherMathTest.ps1`.

Matching order (first that fits): type snow → Snow; type rainy → Thunderstorm if the thunder byte
(`lightningFrequency`, LOWER = more often, 255 = none) is under 215, else Rain; day fog far ≤ 13000 → Fog;
no type and thunder under 215 → Thunderstorm; sun glare 0 → Overcast; pleasant, or no type with glare over
200 → Clear; else Cloudy. Many modded weathers have NO type flag, so type alone is not enough.

**Live colours, not `colorsb`:** `UpdateExteriorLighting` rewrites the live night sunlight and ambient as
`colorsb * MoonPhaseCoeff` every frame, which is black at new moon; the tint then uses the fog colour alone.

**Worlds state their light in the climate** (`WorldSky->firstClimate`): the Oblivion realm climates use
`Sky\Void.dds` or an empty sun texture and have no moons; the Shivering Isles, Camoran's Paradise and MS14
have a sun but no moons; Tamriel has both (`phaseLength` bit 0x80 = Masser, the shadow-casting moon;
0x40 = Secunda).

**Shafts and mist share the `Accum*` colours** but only the shafts need a light: `TESR_VolumetricLightData3.x`
(0 to 1) scales the shafts alone. The mist ignores shadows and light direction, so it stays in every world.

**Moonless nightfall trap:** without Masser, `UpdateExteriorLighting` holds `dayPercent` and `ShadowLightDir.w` at
the shadow `Darkness` through late dusk, then cuts to night in one frame. `NightBlend` and `MistCompensation` turn
that into a smooth fade. A world with neither sun nor moon uses midday values at all hours, with even haze at its
daytime average (`MakeUnlit`), so the other times of day in its INI section do nothing.

**Nothing is published raw:** `EaseVolumetricLight` runs every value through `StateTransition.h`, a critically damped ease
(`[Main] VolumetricLightFadeTime`), because steps come from many places: WeatherSmoothing has two slots, so an
interrupted change restarts from the dominant weather, and a reversed one swaps weathers but not
`previousModifier`/`currentModifier`; `dayPercent` drops from `Darkness` to 0 when the moon takes over.
The Darkness tiers step with the weather too; `EaseDarkness` (ShadowManager.cpp, `[Exteriors] DarknessFadeTime`) eases
them for the shadows, the stealth light level and the lower limit of `ShadowLightDir.w`. A new wind waits until the
wisps have faded out. Worldspace changes snap. The march blends the previous near/far maps by `TESR_ShadowFadeData.x`.

**Two features build on this:** [[valley-mist]] (an effect of its own, run just before this one) and the stronger light
after rain ([[rain-memory]]). Both use `SettingManager::MatchBasicWeather` to tell which basic weather applies.

MOO's numbered weathers are blank backup records: an uncovered-weather count from plugin data must skip them.

Related: [[far-terrain-shadow-map]], [[weather-transition-engine]], [[ingame-menu-settings]],
[[shader-deployment-workflow]]
