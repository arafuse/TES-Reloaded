---
name: occlusion-culling
description: "Occlusion culling (newest answered results up to 4 passes old) of the far pass (OcclusionCulling.cpp, [Main] OcclusionCulling, on by default) took the dense-town spot 33.8 -> 25.3 ms for 0.44 ms of its own CPU; the placement and key rules it depends on"
metadata:
  type: project
---

`OcclusionCulling.cpp` queries each cullable reference's bound as one screen rect, drawn at the
bound's nearest depth, against the far pass's opaque depth. On the next frame it sets `kFlag_AppCulled`
on the roots that came back with zero pixels, for the far pass only. It is on by default (code default
and the tracked template INI both 1). Pure math lives in `OcclusionCullMath.h`
(`Tools\Tests\Run-OcclusionCullMathTest.ps1`).

**Measured** (PresentMon, 60 s standing still, `NearShellEnabled = 1`):

| Spot | Off | On | Change |
|---|---|---|---|
| Dense mod town street | 33.84 ms (p99 39.3) | 25.26 ms (p99 28.5) | -8.58 ms (-25 %); GPU busy 9.62 -> 7.15 |
| Ordinary exterior control | 4.66 ms (p99 6.0) | 4.49 ms (p99 5.3) | -0.17 ms; no regression |

- **Hidden share:** in the town, 1255 candidates are queried and 1094 are hidden (87 %); elsewhere ~80 %.
- **Own cost (`ProfileFrame = 1`, town):** `Occ:Begin` 0.26 ms (results read plus the cell walk),
  `Occ:Issue` 0.18 ms (1255 queries), `Occ:End` 0.001 ms. About 5 % of the saving, so a CHC++-style
  re-query interval isn't worth it.
- These town numbers predate the town's shape merging ([[dense-town-cpu-budget]]); the town is still
  CPU-bound with culling on.
- **Actors** (`[Main] OcclusionCullActors`: 0 off, 1 query and count only, **2 cull, the default**;
  `OcclusionActorMargin` 48 world units added to the query bound for movement during the frame of
  lag). Dense town, `ProfileFrame` + census, same session, mode 1 vs 2: ~29 of 32 queried actors
  hidden (4-5 more inside 1024 always drawn); far-pass actor draws 718 -> 160 and 688 -> 226;
  `Pass:Far` 12.29 -> 8.56 and 11.99 -> 8.85 ms. A hidden actor costs ~6.8 us per draw (~110 us per
  actor), ~3x a static draw.
- **Visual behaviour:** nothing pops in while walking or turning normally. Objects within
  `OcclusionAlwaysDrawDistance` (1024) are never culled. A camera jump of more than
  `OcclusionCameraCutDistance` (128), a world change, or a load draws everything for one frame.

**Rules that hold it together:**
- **Pass placement:**
  - `BeginOcclusionCull` and `EndOcclusionCull` bracket only the main far pass's `RenderObject`. The AppCulled flags must never be held during the shadow maps, the reflection pass, the shell or first person; `RenderShadowMaps` logs an ERROR if they are.
  - `IssueOcclusionQueries` runs at the far pass's first sorted-list draw (`TrackRenderSortedList`, [[sorted-alpha-mid-scene]]), before any blended surface. Window glass is blended with no NiZBufferProperty, so it WRITES depth; querying after it hid everything seen through windows (Immersive Interiors, whose outside terrain and buildings are STATs in the interior cell). The call after the far pass, before the shell's depth clear, is only a fallback (latch `QueriesIssued`). After the clear, every query reads `ShellDepth.ClearDepth` and passes. See [[near-shell-frame-order]].
- **Depth row:** the query depth is computed from the far pass's [M=15, F=400000] frustum with `FarPassDepth`, not from the NiCamera matrix (it matches the device's: `_33 1.000038`, `_43 -15.0006`; debug 1 logs both once).
- **Keys, not pointers:** results are keyed by the (ref, root node) pair and applied only to references found again in this frame's cell walk. A stale pointer is never dereferenced, so a cell that unloads between frames can't crash it.
- **Query results:** read them with `GetData(..., 0)` only, and treat S_FALSE as visible. Never read them back through LockRect; see [[d3d9-gpu-readback-stall]].
- **Result age:** when the game is GPU-bound, the previous pass's queries are almost never answered by the next far pass. One 4K HDR10 session logged `ready 0, not ready 381` and culled nothing. So the culler reads the newest slot (a ring of 4) whose last query has answered, up to 4 passes old. Query bounds grow by (camera move + actor margin) × the expected age (`NextExpectedAge`: rises at once, falls by one per read). The stats line reports `waiting frames` (no slot ready yet) and the mean `result age`.
- **Candidate types:** statics, containers, doors, furniture, activators and items, plus characters and creatures by exact vtable (0xA6FC9C / 0xA710F4; the actor lists also hold spell projectiles) when `OcclusionCullActors` is set. Lights, trees, grass and the player are never candidates. Bounds that reach below the water plane are always drawn, because they show through refraction.
- **Debug modes (`[Develop] OcclusionCullDebug`, read at load):** 1 logs stats each second; 2 freezes the first non-empty hidden set after a load (save at the spot to inspect; holes show in the wrong places only when you walk away from the frozen spot); 3 measures only and never culls.
- **The water reflection pass is not culled** ([[reflection-occlusion-not-worth-it]]).
