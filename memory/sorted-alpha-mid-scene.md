---
name: sorted-alpha-mid-scene
description: "BSShaderAccumulator draws its back-to-front sorted (alpha-blended) lists LAST, via 0x7ACF40; OR hooks its first main-pass call (RenderBeforeSortedAlpha) to apply temporal AO and the interior shadow fallback before mist/particles; AO is now pre-tonemap"
metadata:
  type: project
---

**Engine order (static RE of `BSShaderAccumulator`, vtable 0xA8CC5C; confirmed in game by the mist fix):**
`FinishAccumulating` (vtable+0x50, 0x7AE070) draws pass groups 4..0x17C (vtable+0x60 = 0x7AC9A0),
the +0x7C list (pass 0x76) and +0x90 grass list (pass 0x195), pass groups 0x17C..0x198 (near water
is here), and only THEN the sorted lists. It sorts one of +0x2244 / +0x2254 (which one goes first
depends on byte 0xB42CE2) with vtable+0x5C (0x71AA00, a sort that draws nothing), draws it with
0x7ACF40, runs groups 0x198..0x19F, and draws the other list after group 0x19B. 0x7ACF40 is called
only from 0x7AEA22/0x7AEA4F/0x7AEAA1.

`RegisterObject` (vtable+0x58, 0x7AD270) routes geometry whose NiAlphaProperty has the blend bit into
those lists (with sorting on, excluding passes 0x156-0x15A and 0x160-0x164). Mist meshes and particles
land there; they write no depth, so any image-space darkening applied later outlines what is behind them.

**What OR does there:** the Detour on 0x7ACF40 calls `ShaderManager::RenderBeforeSortedAlpha` once per
main pass (`InMainScenePass`, latch `SortedAlphaReached`). It first runs the shadow fallback when no
near-water draw fired the apply (interiors), then `RenderAmbientOcclusionMidScene`. The end-of-far-pass
fallback in `TrackRenderObject` still covers frames where the hook never fires. In the near shell the same hook
runs only the shell's shadow apply (`ApplyShellShadows`).

**Blended surfaces that write depth** (nearly all vanilla hair; farmhouse `ThatchEdge.dds` fringes, which are
blend-only with no alpha test) also sit in the sorted lists, so both applies miss them. `RenderShadowedBlends`
(RenderHook.cpp) splits each list: those surfaces draw first, `RenderShadowsMidScene(Shell, Blended = true)`
shades only pixels nearer than the depth snapshot taken before them, then mist and particles draw on top.
- Picked by `IsShadowedBlend`: SRCALPHA/INVSRCALPHA, depth write, a lighting shader property at alpha 1; decals,
  refraction and fading objects are left out.
- The engine's `SetAlpha` (0x77F8B0) turns the alpha test off for blend-only meshes, so transparent texels write
  depth; the split forces ref 10, on the depth-writing pass only (the additive passes' alpha is not opacity).
- The list: +0x20 count, +0x28 items, +0x2C depths, drawn from the last index down; +0x58 count of grouped
  geometry, held back for the second half.
- Limits: a partly transparent texel darkens what shows through it by the same factor (glass in shadow), and mist
  behind a soft edge is lost there. Needs effects compiled with `ShadowMasksBlended`; stale ones skip it.

**Mid-scene AO facts:**
- Temporal AO only (`TemporalEnabled = 1`); the legacy effect still runs in the chain and still
  shows through mist. `AOMidSceneApplied` makes the chain skip AO that frame.
- It resolves depth itself and sets `DepthBufferFilled`. It unbinds the POM side channel (RT1), since
  the last opaque draw may leave it bound. Combine reads a scene copy in `EffectSurface` (free scratch
  until the chain).
- It runs BEFORE tone mapping, even with `RenderEffectsBeforeTonemap = 0`. LumThreshold therefore sees
  raw scene luminance, which is darker than the tonemapped image in dark interiors.
- With the near shell, it sees only the far pass's depth. Shell pixels got no AO before this either
  (the chain's depth is flattened at M). First-person geometry draws later and no longer receives AO.
- Its frame index is `EffectChainFrame + 1`, because it precedes this frame's chain bump
  ([[temporal-ao]]).

Related: [[grass-drawn-after-water]], [[near-shell-frame-order]], [[water-reflection-pass-detection]].
