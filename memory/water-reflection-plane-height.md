---
name: water-reflection-plane-height
description: "The engine renders ONE reflection map per frame, mirrored about one water height picked from a cell lookup (in practice the player's cell); water at any other height shows a misplaced reflection; the visible 'near/far reflection flip' is this plane changing at a cell border, NOT a shader swap"
metadata:
  type: project
---

**Measured 2026-12-16** (`[WaterDbg]` capture beside an elevated lake at z = 3500):
- The lake drew with `WATER000` on both sides of the visible reflection flip, sampling the same
  1024² reflection target at `s0`. **No shader swap.**
- What changed was the plane height: 0 (the player's cell's hidden sea-level water) → 3500 (the
  lake's cell). The flip happened when the player crossed the cell border, not at
  `uNearWaterRadius`.

**Engine path:** `NiRenderer_ReflectionPass` 0x49BEF0 (`this` = esi) loads `[this+0x44]` at 0x49BFC1.
It then calls `sub_65E5E0(player, uNearWaterRadius)` at 0x49BFE8, which returns a cell or NULL. With a
cell, it takes `TESObjectCELL_GetWaterHeight` and stores it to `[this+0x44]` (0x49C000). With NULL,
it keeps `[this+0x44]`. The height feeds the mirrored camera at 0x49C0D2.

`CombinedWaterRelfectionPasses` 0x49E880 makes the same lookup separately for the current water
form, colours and sound. It caches the cell at 0xB35224 and sets the changed flag 0xB3521D; the
water form is at 0xB35220. That lookup also gates the reflection pass call at 0x49E9BF.

Distant `Waterplane` geometry (heights 1650–5170) and LOD water (`WATER012`, z = 0) all share that one
map, so any of them at a height other than the plane's shows a reflection from the wrong viewpoint.

**OR overrides the plane** (`WaterReflectionPlane.{h,cpp}`; the engine-free logic is in
`WaterReflectionPlaneMath.h`, tested with `Tools/Tests/Run-WaterReflectionPlaneMathTest.ps1`).
`[Main] WaterReflectionPlanePick` (default 1) and `WaterReflectionFadeTime` (0.5 s per half) are both
in the in-game menu.

- **Measuring visibility.** Every main-scene water-surface draw (`isWaterSurface` = `WATER` followed
  by a digit) gets an occlusion query, in the far pass and the shell, never the reflection pass.
  - Results are read two frames late, from a 3-slot ring. A slot with any result not ready is
    skipped, and the pick holds.
  - `EndQuery()` runs at every SetupShaderPrograms entry, the sorted-list draw, the end of each
    RenderObject and the reflection pass. No query ever brackets an OR full-screen draw.
- **Picking a plane.**
  - Only heights below the camera are candidates, and the height covering the most pixels wins.
  - Hysteresis: a challenger must beat the current plane ×1.5 for 10 frames; the margin is waived if
    the current plane is hidden.
  - Heights covering less than 0.1% of the screen are ignored. Before this floor, a 4-pixel sliver
    of hidden sea-level water stole the plane whenever the player turned away from a lake.
  - With nothing visible, the current plane holds.
- **Applying it.** The thunk at 0x49BFE8 returns NULL while the override is active, and
  `TrackReflectionPass` writes the plane to `[this+0x44]` beforehand.
- **Fade.** A plane change fades the old plane's water out, switches, then fades back in.
- **Releasing.** The override is released (the engine's pick stands) with the setting off, in an
  interior, with the camera underwater, on a world change, and on a game load. The fade then
  re-engages at full visibility on the engine's plane.
- **Shaders.** `WATER000/001/007/012.pso` take `TESR_CameraPosition` c33 and
  `TESR_WaterReflectionPlane` c34 (rendered plane, fade, 16-unit tolerance, enabled).
  - Surface z = `CameraPosition.z + texcoord_1.z`.
  - Water off the plane blends to a flat stand-in, `lerp(ReflectionColor, FogColor, eyeFog)`.
  - With w = 0 the reflection is unchanged.
- **Reflection cull.** `TrackWaterReflectionCull` compares against the live `[this+0x44]`, whether or
  not the feature is on.

**How to apply:** treat reflection "pops" as a plane-height problem before suspecting the shaders. The
main pass samples the map from the PREVIOUS frame's reflection pass, so shaders must match against the
plane that pass used (`[this+0x44]` after it), not the current pick.

Related: [[water-reflection-pass-detection]], [[grass-drawn-after-water]].
