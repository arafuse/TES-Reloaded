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

**How to apply:** treat reflection "pops" as a plane-height problem before suspecting the shaders. To
change the plane, write `[this+0x44]` and make the 0x49BFE8 lookup return NULL. The OR reflection cull
(`TrackWaterReflectionCull`) must compare against this plane, not the player's water height.

Related: [[water-reflection-pass-detection]], [[grass-drawn-after-water]].
