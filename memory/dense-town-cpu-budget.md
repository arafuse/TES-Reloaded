---
name: dense-town-cpu-budget
description: "Dense mod town (Anequina's Corinthe, merged with nifmerge, temple MOPP): ~9-10 ms frames, flat profile; per-function update/render split; ~1.2 us per draw submission; what is left to merge; outer-ring LOD swap shelved"
metadata:
  type: project
---

Dense mod-town spot: ElsweyrAnequina's Corinthe (same spot as [[occlusion-culling]] and
[[reflection-occlusion-not-worth-it]]), DXVK, occlusion culling on. Its architecture
(`anequina\architecture\corinthe`, 72 NIFs) is shape-merged with ProtoPlugin's `nifmerge.py`
(1,971 → 435 shapes; ~2,200 draws per frame) and `Palace\Temple.nif`'s collision is under a MOPP
([[havok-collection-full-sweep]]).

**Frame:** PresentMon median ~9-10 ms with profiling off, GPU busy ~6.4 ms; ~100 FPS. Census on:
statics 1,141 main-pass and 632 reflection draws.

**Sampler split** (ProfileFrame off; [[sampling-profiler]]): update ~3.9 ms, render ~5.8 ms per frame.
The profile is flat: the hottest exclusive site is 0.17 ms/frame. By module: d3d9 (DXVK) 1.39 ms, OR
0.61, ntdll 0.63, KERNEL32 0.43, OBSE 0.13.
- **Update:** AI processing ~1.5 ms (process-manager chain 0x678510 → 0x677EC0 / 0x674200, actor
  virtual 0x605770); scripts ~1.2 ms (`Script_RunSomething` 0x517330, `CommandInfo_Execute` 0x5169A0);
  animation and scene-graph update ~0.75 ms (`ApplyActorAnimData`, NiNode downward 0x70A0D0); Havok
  step ~0.6 ms. No Present wait in the update phase.
- **Render:** draw submission ~2.8 ms (`RenderTriGeometries`, ~1.27 us per draw); cull ~0.7 ms; water
  reflection ~1 ms.
- Per-function shares are heuristic and overlap; the 3 KB stack scan misses top-level frames on deep
  stacks (`TES_OnIdle` reads only 63 %). OR's per-frame functions (`UpdateConstants`, wet actors,
  volumetric light) show ~1.0 ms each from stale frames; FrameProfiler measures UpdateConstants at
  0.1-0.2 ms.

**Per-draw submission cost:** ~1.2 us per engine draw (`RenderTriGeometries` inclusive: state, texture
stages, packing and the DIP). The census `engineMs` (nested `SetupShaderPrograms`) is only 0.23 us of
that. ProtoPlugin's RenderCount agrees (1.38 us/geom, instrumented).

**Why the content mattered:** Corinthe's buildings were one NiNode holding 22-68 NiTriShapes over only
6-10 textures, so per-material merging cut draws ~3.5x. Light-count shader variants never block
merging. Census-off draw spans also run lower than census-on ones (the census costs per draw), so read
`Pass:*` spans from a census-off run.

**What is left:** about 170 draws to merge (mostly vanilla `lights\ironlamphangingshort01.nif`).
Statics groups are 720 / 462, so render-time instancing could remove at most ~590 draws (~0.7 ms);
see [[static-draw-instancing-not-worth-it]].

**Outer-ring LOD swapping: shelved (kill gate).** Statics by cell ring around the player's cell: ring 0
97 main-pass draws; ring 1 774 main / 513 reflection; ring 2 (the outer ring at uGridsToLoad 5) 272 /
119, ~0.47 ms at 1.2 us/draw. Only 127 of those are from models with a loose `_far` mesh. uGridsToLoad
3 vs 5 measured ~0.2 ms apart (PresentMon medians 10.47 vs 10.63, same GPU busy).

**How to apply:** start any far-pass, reflection or Havok work from these numbers. Set ProfileFrame
to 0 for sampler runs. Content (merging, MOPP) beat every code lever here; check the census for
merge candidates first.
