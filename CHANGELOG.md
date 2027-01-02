# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/2.0.0/). Changes up to and including
1.0.0b are not listed.

Versions are numbered major.minor.patch, but do not strictly follow Semantic Versioning: a minor version can
rename or remove settings. Entries marked **Breaking:** affect existing INI files.

## [Unreleased]

## [1.1.0b] - 2027-01-02

Distant mountains now cast shadows and block light shafts, valleys fill with mist at sunrise, and more lamps can
cast shadows at once. Several settings were renamed or removed, so check the **Breaking:** entries if you keep
your old INI files. If you build from source, start the game once with `CompileShaders = 1`, because many effects
have changed.

### Added

- Distant mountains block haze and light shafts, and cast sun and moon shadows on distant land. Configure this
  under `[FarTerrain]` in `Shadows.ini`.
- Mist in valleys around sunrise, on most calm mornings without rain or snow, and thicker after a wet night. It
  needs the VolumetricLight effect. `VolumetricLightDawnMist` sets the amount.
- Haze, light shafts and sky glow are stronger after rain, fading over about two game hours.
  `VolumetricLightRainGlow` sets the amount.
- `Strength` under `[Point]` in `Shadows.ini` sets how dark the shadows of torches and other lamps are. The
  included INI uses 0.9, slightly lighter than before.
- `DarknessFadeTime` in `Shadows.ini` and `VolumetricLightFadeTime` in `OblivionReloaded.ini` set how long shadow
  darkness, and haze and light shafts, take to follow a change of weather. Both are 1 second by default.

### Changed

- **Breaking:** `LightCount` under `[Point]` in `Shadows.ini` is replaced by `LightCountInt` (indoors, default 8)
  and `LightCountExt` (outdoors, default 4). The old setting is ignored. Up to 12 lights can now cast shadows at
  once, instead of 4. Lower `LightCountInt` if interiors run slower than before.
- **Breaking:** `InteriorDimmerCoeff` is replaced by `InteriorDimmerCoeffDefault` (0.5),
  `InteriorDimmerCoeffPublic` (1.0) and `InteriorDimmerCoeffDungeon` (0.05), chosen by the interior's music type.
  The old setting is ignored. With the default values only dungeons stay as dark as before.
- Weathers without their own section in `VolumetricLight.ini`, such as those from other mods, now use the options
  of the closest basic weather with their own colors, instead of `[Default]`.
- Light shafts no longer appear by day in worlds without a sun, or at night in worlds without a moon.
- `VolumetricLight.ini` has new night colors for many Shivering Isles and Oblivion weathers. Nine weathers, such as
  `CamoranWeather` and `MS14Sky`, no longer have their own section and are matched to a basic weather instead.
- `NearShellEnabled` has a new default, 2, which draws the closest scenery separately only when the near distance
  is below 10. That is where distant surfaces flicker most. 0 (never) and 1 (always) work as before.
- HDR10 output is on by default. It still needs DXVK and HDR switched on in Windows, and now turns itself off when
  Special K is active in the game.

### Removed

- **Breaking:** The `[CameraMode]` first person camera and its settings. Use
  [Enhanced Camera Redux](https://gitlab.com/arafuse/enhanced-camera-redux) instead. An existing `[CameraMode]`
  section is ignored.

### Fixed

- Hair, thatched roof edges and other partly transparent surfaces stayed fully lit in shadow.
- Sunny weather with a few clouds used the lighter shadows meant for overcast weather.
- The shadow of one lamp also removed the light of a nearby carried torch, and ended in a hard edge.
- Trees and buildings barely cut the light shafts in front of distant land or sky.
- Nearby objects flickered in water reflections when `bUseWaterReflectionsStatics` was on.
- Bloom darkened the darker parts of the picture.
- Full-screen videos and still images were not converted for HDR10 output, and video colors were widened.
- Setting the interior dimmer back to 1 left the interior dark.
- The game could crash when `Randomizer` in `VolumetricLight.ini` was below 1, or when the minimum and maximum of
  `AccumHeight` or `AccumDistance` were equal.

[Unreleased]: https://github.com/arafuse/TES-Reloaded/compare/v1.1.0b...HEAD
[1.1.0b]: https://github.com/arafuse/TES-Reloaded/compare/v1.0.0b...v1.1.0b
