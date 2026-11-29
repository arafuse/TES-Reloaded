---
name: dense-town-cpu-budget
description: "Dense mod-town CPU budget before and after nifmerge shape merging (draws 7,906 -> 2,218, PresentMon 25.3 -> 13.8 ms with the census on): pass spans, reflection statics, size bins, ~1.2 us per draw"
metadata:
  node_type: memory
  type: project
  originSessionId: c61ffe42-44c3-4e69-b7c6-44661f75f4b0
  modified: 2026-11-28T10:06:04.191Z
---

Dense mod-town spot (same one as [[occlusion-culling]] and [[reflection-occlusion-not-worth-it]]),
DXVK, occlusion culling on.

**PresentMon (60 s, standing still):** ~21 ms median frame with `HavokStripCache` (23.2 without it),
GPU busy ~7.0, the rest GPU wait. Fully CPU-bound: every main-thread ms is frame time down to ~7 ms.
The sampler's update phase is ~6.5 ms/frame.

**Pass spans** (`Pass:*` buckets; ProfileFrame = 1, census OFF, so ~1.2 ms profiler self-cost inside):
- `Pass:Far` 11.2 ms for ~5,100 draws (~2.2 us/draw all-in, cull + accumulate + draw). The far pass
  draws 4,313 statics after culling.
- `Pass:Reflection` **4.73 ms** for 3,258 draws (~1.45 us/draw). The census's reflection table shows
  3,242 of them are loaded-cell **statics** (547 geoData, 1,973 groups); only 13 distant LOD.
- `Pass:Shell` 0.23 ms; OR ShadowMaps 1.4 ms CPU.
- Census ON inflates the spans (Far 13.9, Reflection 5.9): read spans from a census-off run.

**Main-pass size bins (bound diameter, px of screen height, per frame):** statics <4 px 170,
4-8 px 77, 8-16 px 257 (of 4,313); actors <4 px 214, <8 px 296 of 735, but these are per GEOMETRY
(eyes, teeth, hair pieces), not per actor.

**Per-draw submission cost (sampler run, ProfileFrame off, 19.07 ms frames):** `RenderTriGeometries`
inclusive is 9.38 ms/frame for ~7,930 engine draws, about **1.2 us per draw**. That covers state, texture
stages, packing and the DIP. The census `engineMs` (nested `SetupShaderPrograms`) is only 0.23 us of that.
ProtoPlugin's RenderCount agrees (1.38 us/geom, instrumented). Statics are 4,314 far-pass draws and 3,242
reflection draws, from only 631 / 547 distinct geometry data.

**Why the statics count is so high:** the town is ElsweyrAnequina's Corinthe. Its buildings are one NiNode
holding 22-68 NiTriShapes that share only 6-10 textures (building10.nif: 68 shapes, 7 texturing properties,
3 material properties, no controllers). temple.nif has 134 strips but only 19 textures.

**Shape merging (ProtoPlugin `tools/nifmerge.py`):**
- **Census before merging:** statics were 4,315 main-pass and 3,242 reflection draws. Merging each reference's shapes per material predicted 1,047 and 638. `corinthe\building09.nif` alone was 2,997 of the 5,871 predicted saving (31 references, 57.5 shapes each).
- **Applied to all of `anequina\architecture\corinthe`** (72 NIFs, 1,971 → 435 shapes). The census then matched the prediction: statics 1,141 main-pass and 632 reflection draws, total draws 7,906 → 2,218.
- **ProfileFrame + census, same session:** Pass:Far 9.75 → 4.35 ms, Pass:Reflection 6.27 → 1.49 ms, FrameTotal 17.92 → 7.73 ms.
- **PresentMon, same session, 60 s standing still:** median 25.29 → 13.84 ms (p99 29.5 → 18.1), GPU busy 7.58 → 6.38 ms. Both captures probably ran with the census on (CPU busy matches FrameTotal + update), and the census costs per draw, so the census-off saving is likely smaller, about 7-8 ms.
- **No visual problems** were seen. With profiling off, the user reports 100+ FPS at the spot after merging.
- **What is left:** the census leaves about 170 draws to merge (mostly the vanilla `lights\ironlamphangingshort01.nif`). Statics groups are 720 / 462, so render-time instancing could now remove at most ~590 draws (~0.7 ms); see [[static-draw-instancing-not-worth-it]].
- The loose estimate (shader programs ignored) matched the strict one, so light-count shader variants never blocked merging.

**After merging and the temple MOPP** (sampler run, ProfileFrame off; 102.5 FPS with the sampler on):
- update 3.86 ms/frame, render 5.90 ms/frame
- the profile is flat: the hottest exclusive site is 0.17 ms/frame
- by module: d3d9 (DXVK) 1.39 ms, OR 0.61 ms, ntdll 0.63 ms, KERNEL32 0.43 ms, OBSE 0.13 ms
- the update phase's top sites are scene-graph update work (NiNode downward 0x70A0D0, controllers 0x47C930, bound merge 0x72A6B0)
- the sampler's inclusive view (top 40, counted per return address) can't split the update phase further

**Per-function sampler tables, same spot** (update 3.95 ms, render 5.72 ms, 103.5 FPS). Shares are heuristic and overlap; stale frames inflate them.
- **Update:**
  - AI processing ~1.5 ms: the process-manager chain 0x678510 → 0x677EC0 / 0x674200, plus the actor virtual 0x605770
  - scripts ~1.2 ms: `Script_RunSomething` 0x517330, `CommandInfo_Execute` 0x5169A0
  - animation and scene-graph update ~0.75 ms: `ApplyActorAnimData`, NiNode downward 0x70A0D0
  - Havok step ~0.6 ms
  - there's no Present wait in the update phase
  - the 3 KB stack scan misses the top-level frames on deep stacks, so `TES_OnIdle` reads only 63 %
- **Render:**
  - draw submission ~2.8 ms (`RenderTriGeometries`; ~2,200 draws at ~1.27 us)
  - cull ~0.7 ms
  - water reflection 0.97 ms
- **A trap:** OR's per-frame functions (`UpdateConstants`, wet actors, volumetric light) showed ~1.0 ms each. That's stale-frame junk; FrameProfiler measures UpdateConstants at 0.1-0.2 ms.

**Outer-ring LOD swapping: shelved (kill gate).**
- **Census rings, after merging** (statics by cell ring around the player's cell):
  - ring 0: 97 main-pass draws
  - ring 1: 774 main / 513 reflection
  - ring 2 (the outer ring at uGridsToLoad 5): 272 main / 119 reflection, about 0.47 ms at 1.2 us/draw
- Only 127 of those outer-ring draws are from models with a loose `_far` mesh.
- Nothing drawn is beyond 8k units; most draws are 2-8k away (the town itself).
- **PresentMon, profiling off, same session:** uGridsToLoad 3 vs 5 gave medians of 10.47 vs 10.63 ms, with identical GPU busy (6.35). Unloading the ring entirely, update work included, bought ~0.2 ms. Whether the 3 actually took effect wasn't verified.

**How to apply:** start any far-pass, reflection or Havok work from these numbers. Set ProfileFrame
to 0 for sampler runs ([[sampling-profiler]]). Havok strip lookups here were dominated by one mesh;
see [[havok-strip-cache]].
