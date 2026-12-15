---
name: near-shell-frame-order
description: "Load-bearing ordering in TrackRenderObject/TrackSetupShaderPrograms for the near shell (far pass [M,F], then shell [n,M]); read before moving any resolve, clear, flatten or InMainScenePass write"
metadata:
  type: project
---

The near shell renders the main scene twice: far pass (frustum [M, F]) then the shell ([n, M]) after
a depth clear to `ShellClearDepth`. Each step below breaks something if moved.

In `TrackRenderObject` (RenderHook.cpp), after the far pass:
1. `InMainScenePass = false` BEFORE the shell render. It disarms the far pass's near-water mid-scene shadow trigger (the shell gets its own apply, step 4) and SetCT's depth resolve for the rest of the FRAME. `DepthBufferFilled` can't do this: it is per-scene and every BeginScene (water reflection included) reopens it. Do not "close" `DepthBufferFilled` by hand instead: that would also fire with the shell off, which must stay byte-identical to vanilla.
2. Pre-water fallback (resolve + `RenderShadowsMidScene`) if no near-water draw happened.
3. `ResolveDepthBuffer()` BEFORE the shell's clear: post-processing only ever sees the far pass's [M, F] depth. Occlusion queries are issued here too ([[occlusion-culling]]).
4. Shell render. At its first near-water draw `RenderShadowsMidScene(true)` shadows the shell, THEN `PrepareShellNearWater` captures TESR_RenderedBuffer (masked to shell coverage) and clamps TESR_DepthBufferPreWater. Every shell WATER draw gets pre-water depth swapped in (`BindShellWaterPreWaterDepth`). With no near water in the shell, `RenderShadowsMidScene(true)` runs right after it instead. The shell apply reads the shell's own depth (resolved into ShellMaskTexture), decodes it with `SetupShellDepthCamera` (DepthProjMatrix = (n, M), projMatrix stays (M, F) because the shadow light transforms were baked with it), skips pixels at exactly `ShellClearDepth` (`TESR_ShadowApplyData.x`; any margin leaves an unshadowed seam at small n), and only runs for effects that multiply (the copy path would overwrite the far water's TESR_RenderedBuffer).
5. `RestoreShellWaterDepthSamplers()` right after the shell, before the reflection render can inherit the swap.
6. `FlattenShellDepth()` after the LAST shell draw (shell water needs the unflattened far-pass depth) and before TrackProcessImageSpaceShaders.
7. First-person node render: must NOT re-resolve depth while the shell is active (the depth buffer now holds only the shell).

NearShellBoundary must stay at least 50: smaller values bring back far z-fighting at 4K. At n = 1, M = 50 the shell's depth near M has ~0.00015-unit ULPs, and an unexplained crack remains along the boundary (sparse background-coloured dots on grazing walls, shadows off too). Neither a 4-ULP shell overlap past M nor dropping the flatten's `ShellCoveredMax` margin fixed it; the latter turned the seam solid black.

SetCT's depth-resolve gate (`!ShellActive || InMainScenePass`) matters most on the NvAPI path, where ResolveDepthInto copies the cached main depth-stencil rather than whatever the off-screen render has bound.

Related: [[water-reflection-pass-detection]], [[grass-drawn-after-water]], [[beginscene-pre-init-window]]
