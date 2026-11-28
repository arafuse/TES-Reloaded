---
name: dense-town-cpu-budget
description: "Dense mod-town CPU budget (CPU-bound ~21 ms median with HavokStripCache, GPU ~7 ms): far pass 11.2 ms, water reflection 4.7 ms (3,242 loaded-cell statics), OR shadow maps 1.4 ms; main-pass size bins"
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

**Per-model census (DrawStats "statics by model"):**
- Merging each reference's shapes per material would cut statics from 4,315 to 1,047 main-pass draws and from 3,242 to 638 reflection draws. That is 5,871 fewer draws per frame, about 7 ms at 1.2 us/draw (not yet measured).
- `corinthe\building09.nif` alone is 2,997 of that: 31 references, 57.5 shapes each. building09, 02 and 10 together are 69 %.
- The loose estimate (shader programs ignored) is the same as the strict one, so light-count shader variants don't block merging.

**How to apply:** start any far-pass, reflection or Havok work from these numbers. Set ProfileFrame
to 0 for sampler runs ([[sampling-profiler]]). Havok strip lookups here were dominated by one mesh;
see [[havok-strip-cache]].
