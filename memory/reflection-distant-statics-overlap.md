---
name: reflection-distant-statics-overlap
description: "The reflection pass un-hides the distant (_far) statics of ALL loaded cells via 0x483CD0 but hides real cells only in the outer ring, so inner cells z-fought when bUseWaterReflectionsStatics=1; OR re-hides them at call site 0x49C75A"
metadata:
  type: project
---

How `NiRenderer_ReflectionPass` 0x49BEF0 mixes loaded and distant cells (disassembled, and confirmed
with a LogShaders capture):

- **Real cells:** the loop at 0x49C3A0 sets AppCulled on the node (`TESObjectCELL+0x54`) of every cell
  in the outer ring, `ceil(uGridsToLoad / uNumDepthGrids)` cells wide (1 with 5 and 3). The loop at
  0x49C8C5 restores them.
- **Distant statics:** `0x483CD0(GridDistantArray*, hide)` is called with 0 at 0x49C75A and with 1 at
  0x49C7B8. It covers the whole loaded grid, not just the ring. These two are its only callers.
- **LOD land:** 0x4EA010 flips `LODLandFlags` (VS c47) to (1, 0), so `SLS2001` clips LOD land inside
  0.6 x the loaded range (the inner 3x3) instead of lowering it by 2048. Land never overlaps.
  `SLS2000` (distant statics) has no such clip.

With `bUseWaterReflectionsStatics` (0xB07078) at its default of 0 only the distant statics reflect, so
the overlap is invisible in the stock game. With it on, both versions drew in the inner cells and the
reflection flickered with tiny camera movements. `TrackShowDistantStatics` (RenderHook.cpp) replaces
the call at 0x49C75A and re-hides the distant node wherever the real cell node is not culled.

**How to apply:** a flicker seen only in reflections is likely two versions of one object. In a
LogShaders capture, look for `_far` passes before the first `WATERHMAP` pass (the reflection pass opens
the capture) and compare their `c8` world matrices with the real objects' positions. One `Pass` line
can cover many distant statics.

Related: [[water-reflection-pass-detection]], [[water-reflection-plane-height]],
[[distant-lod-scene-graph]].
