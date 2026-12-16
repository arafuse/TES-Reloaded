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
2. Pre-water fallback (resolve + `RenderShadowsMidScene`) if neither a near-water draw nor the first sorted-list draw ([[sorted-alpha-mid-scene]]) fired the apply.
3. `ResolveDepthBuffer()` BEFORE the shell's clear: post-processing only ever sees the far pass's [M, F] depth. Occlusion queries are issued here too ([[occlusion-culling]]).
4. Shell render. Its opaque draws write the TESR_POMDepthBuffer side channel too (actor mark, POM relief; [[actor-normal-side-channel]]), and it is unbound (`BindPOMDepth(false)`) right after the shell, before the post-shell apply samples it. At its first near-water draw `RenderShadowsMidScene(true)` shadows the shell, THEN `PrepareShellNearWater` captures TESR_RenderedBuffer (masked to shell coverage) and clamps TESR_DepthBufferPreWater. Every shell WATER draw gets pre-water depth swapped in (`BindShellWaterPreWaterDepth`). With no near water in the shell, `RenderShadowsMidScene(true)` runs right after it instead. The shell apply reads the shell's own depth (resolved into ShellMaskTexture), decodes it with `SetupShellDepthCamera` (DepthProjMatrix = (n, ShellFar), projMatrix stays (M, F) because the shadow light transforms were baked with it), skips pixels at exactly `ShellClearDepth` (`TESR_ShadowApplyData.x`; any margin leaves an unshadowed seam at small n), and only runs for effects that multiply (the copy path would overwrite the far water's TESR_RenderedBuffer).
5. `RestoreShellWaterDepthSamplers()` right after the shell, before the reflection render can inherit the swap.
6. `FlattenShellDepth()` after the LAST shell draw (shell water needs the unflattened far-pass depth) and before TrackProcessImageSpaceShaders.
7. First-person node render: must NOT re-resolve depth while the shell is active (the depth buffer now holds only the shell).

NearShellBoundary must stay at least 50: smaller values bring back far z-fighting at 4K. At n = 1, M = 50 the shell's depth near M has ~0.00015-unit steps with several steps of per-pixel rounding, so the shell's far plane is `ShellFar`, `ShellOverlapUlps` (128) D24 steps past M. A shell ending at M (or only 4 steps past) leaves a 1-px crack neither pass draws: sparkling background dots on grazing walls. `NearShellDebug = 3` paints which pass drew each pixel (red = neither) after the effect chain; use it before touching the overlap or `ShellCoveredMax`. Dropping the flatten's `ShellCoveredMax` margin instead turned the seam solid black.

Debugging a shell shadow: `SUN_SHADOW_DEBUG 3` (ShadowsExteriors.fx) tints every pixel the apply processes, so untinted means never processed; mode 2's untinted is ambiguous (lit OR untouched). Compile with fxc `/D SUN_SHADOW_DEBUG=3` into the deployed `.fx` and keep `CompileEffects = 0`.

SetCT's depth-resolve gate (`!ShellActive || InMainScenePass`) matters most on the NvAPI path, where ResolveDepthInto copies the cached main depth-stencil rather than whatever the off-screen render has bound.

Related: [[water-reflection-pass-detection]], [[grass-drawn-after-water]], [[beginscene-pre-init-window]]
