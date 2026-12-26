---
name: grass-trail-map
description: CPU-written grass/shrub trail map (3 RGBA16 textures: tall, ground, shrub) plus a coarse far map (tall + shrub, no ground) out to the grass draw distance; layout, neutral encoding, signed 256 s time and sweep, per-stamp hold (stationary only), ring rule, trail clock, upload, VS sampler binding via the device path, core test command
metadata:
  type: project
---

Grass and shrub collision is a CPU-written trail map of three RGBA16 textures. Source: `TESReloaded/Core/GrassTrailMap.{h,cpp}` (pure C++, no D3D), `TESReloaded/Core/GrassTrail.{h,cpp}`
(engine side), `OblivionReloaded/Shaders/Grass/Includes/GrassTrail.hlsl`.

**Window and cells.** 512 x 512 cells, 8 world units each, 4096 units across, toroidal addressing
(cell `floor(x/8) mod 512`). The window recentres on the player only when the player is more than
512 units from its centre (`kRecentreDistance`), so at least 1536 units around the player stay covered.
Layers: `Layer_Tall` (VS sampler `TESR_GrassTrailTall`), `Layer_Ground` (PS sampler `TESR_GrassTrailGround`, s4)
and `Layer_Shrub` (VS sampler `TESR_GrassTrailShrub` in the SpeedTree and ShadowMap VS). The shrub layer uses the
tall encoding, profile and springiness curve at `TreeCollisionRadius x actor scale` (0, so unstamped, when
`TreeCollision` is off), and exists only when the tall layer does (vertex texture fetch). Shrubs share the grass
recovery and springiness. Per-tree constants and the bend are in [[speedtree-shader-variants]].

**Far map.** A second `GrassTrailMap::Map` of 64-unit cells (`kFarCellSize`, 32768 units across, recentring
after 64 cells = 4096 units, so at least 12288 units around the player stay covered) holds only the tall and
shrub layers (`Map(kFarCellSize, false)`: the ground layer has no storage and ignores stamps; groundcover stays
fine-map only). Every stamper is stamped into both maps; far stamps use at least 1.5 far cells of radius
(`kFarMinStampCells`) or a footprint can fall between cell centres. Shaders read it through `GrassTrailBend`
(`GrassTrail.hlsl`): fine map inside its window, handing over to the far map across the last 256 units of the
fine window (`GrassTrailHandover`, also the far window's edge fade). Samplers `TESR_GrassTrailFarTall` /
`TESR_GrassTrailFarShrub` on vertex sampler 1, window `TESR_GrassTrailFarWindow`; the clock constant is shared.
A layer's fine and far textures are created together or not at all (an unbound far sampler would read garbage).
`TallReaches`/`ShrubReaches` test the fine map's live box, then the far map's box and `Map::LiveIn` (per-row live
spans), because far actors scatter and one box would cover nearly every batch.

**Encodings** (16-bit UNORM per channel, `D3DFMT_A16B16G16R16`):
- Tall: R,G = signed push vector (`v*0.5+0.5`), B = peak influence, A = press time.
- Ground: R,G = signed pull vector divided by `kPullScale` (32), B = press peak, A = press time.
- Cleared cells: R,G = **32768 (neutral)**, never 0. Shaders decode `v*2-1`, so a raw 0 is a push
  of (-1,-1). A cleared cell's time is kept (see sweep).

**Time.** The press time is `frac((now + hold) / 256 s)` quantised to 16 bits, about 4 ms precision. Ages are
SIGNED: CPU `AgeOf` and shader `GrassTrailAge` both compute `(frac(nowN - timeN + 0.5) - 0.5) * 256`, so a held
press reads negative (full weight) until its hold ends. `NowN()` is quantised to the stored 16-bit value, so
equal-tick comparisons are exact. Recovery is clamped to `[0.05, 64]` s (a quarter period) so the sweep
neutralises an expired cell long before its signed age wraps negative and resurrects it.
Because the time wraps every 256 s, a cell with time 0 would look like it was pressed just now and
fall inside the spring window for `recovery` seconds after each wrap. Cleared cells keep their time
and neutral vectors to avoid this.

**Hold.** The hold is per stamp (`Source::Hold`), not part of the spring curve. A stationary actor (moved under
0.05 units since the previous frame) restamps every 33 ms with `kStampHold` (0.1 s), so its press stays at full
peak across the restamp gap; a `static_assert` in `GrassTrail.cpp` ties the hold to the restamp interval. A moving
actor is stamped EVERY frame with no hold: it renders at age 0, so it needs none. Never hold a moving actor's
press: a cell keeps one press, and a held press rejects the weaker stamps of an actor walking slowly away, so the
trailing bend became a 5-10 Hz staircase (hold, decay, rewrite with a fresh hold, upward jump through the
bilinear time blend). Fast walkers never hit it because their influence falls faster than the spring.

**Sweep.** Per row the map keeps a live flag and the live cell span. Each BeginFrame visits 8 rows per
layer (`kSweepRowsPerFrame`). In a live row it checks every live cell's own age and neutralises each cell
whose age is at least the recovery time (R,G = 32768, B = 0, A kept). It then re-derives the row's live
flag and span from the surviving cells. A full pass takes about 64 frames. The check is per cell because
a row can stay busy with a standing actor; a row-level rule would never sweep its old cells, and they
would resurrect after the 256 s wrap.

**Ring rule.** Stamping writes press time with zero peak into a margin of cells just beyond the
radius (`kStampMargin` = 1.5 cells, cells with zero peak and no live peak). Bilinear filtering between
a live cell and a never-pressed neighbour would otherwise blend a live press time with an unrelated
one and eat the edge of the wake. Neighbours in the ring share the press time with zero peak, so the
blend stays correct.

**Stamping.** A cell takes the new stamp only if its new peak is at least its current weight
(`peak x spring(age)`). Stampers are the player plus up to 128 living actors within the grass `MaxDistance`,
not view-culled, nearest first (collected in `ShaderManager`'s grass constant update). A stationary
stamper (see Hold) is skipped while its last stamp is under 33 ms old (per-RefId previous-frame position and
stamp time, capped at 256 entries); a moving one is stamped every frame. A teleport (over 1024 units) or a worldspace change resets both maps.
The separate view-culled `GrassCollisionSources` list (player + nearest NPCs) is read only by GrassCover
(player slot) and TreeCover (non-empty check).

**Terrain clearance.** A press is scaled by `ClearanceStrength(layer, feet z - terrain z)`, so actors on bridges,
jumping or swimming do not bend the plants below. Full/none heights: tall 16/80, ground 12/32, shrub 48/160 units.
Terrain is sampled once per stamp, at the actor's centre. Vertical movement counts as moving (no hold), or a jump
on the spot would staircase. `Tes->GetTerrainHeight` wraps engine 0x440590 (thiscall `float* pos, float* out`,
bool in `al`); outside the loaded grid the engine function falls through to a data-handler cell lookup (0x447740),
so the wrapper rejects those points, and an unknown height counts as on the ground.

**Trail clock.** The clock advances per rendered frame by the delta from `FrameRateManager::GetPerformance()`
clamped to 0.1 s, so hitches and load screens do not age the trail; menus that keep rendering the world do.
`GrassTrail::Reset()` (resets the map, the stamp cache and the clock bookkeeping) is called from the
load-game hook, so a loaded save never keeps the previous run's wake. Interiors have no grass: with a
NULL worldspace `Update` clears the trail once and returns, so a return to an exterior starts clean.

**Upload.** Dirty cells are tracked per row as 8-cell column chunks. Consecutive dirty rows merge into one
band only while their chunks overlap (within one chunk), and a band splits into one rectangle per column run,
so distant actors upload separately instead of as a near-full-width band. Rectangles are copied into one of
3 round-robin SYSTEMMEM staging textures per layer (a non-discard lock on a surface the GPU still reads
stalls on DXVK), then to the default texture with `UpdateSurface`. Stationary actors restamp at most every
33 ms, so a "stationary" scene still uploads small rectangles. `LiveBounds` (padded by half a cell for the
bilinear footprint, clipped to the window) is computed once per frame at the end of `Update` and cached;
`TallReaches` and `GroundReaches` test a batch's instance bounds against the cache, and the batch's
c253.w / c32.y flags are gated on that (the batch bounds are only read when a flag could be set).

**Ground curve.** Groundcover ignores `CollisionSpringiness`: its weight is always `(1-t) cos(0.5 pi t)`
(0 at `t >= 1`, never negative), on both the CPU (`Weight`) and the shader (`GrassTrailGroundSpring`).
Tall grass keeps the springiness curve.

**Wrap seam.** The 256 s time wrap is not handled in the encoding: a bilinear fetch between a cell stamped
just before the wrap and one just after blends the time to about 0.5 and reads as expired, leaving a one-cell
gap for the recovery time once per 256 s. Accepted and documented in `GrassTrail.hlsl`.

**Vertex sampler binding.** `ShaderRecord::SetCT` binds a vertex-shader `TESR_` sampler at
`D3DVERTEXTEXTURESAMPLER0 + RegisterIndex`. Its sampler states must go through `device->SetSamplerState`
directly. `TheRenderManager->SetSamplerState` goes through the engine's `NiDX9RenderState` cache, which
is indexed by pixel sampler, so vertex sampler index 257 or more would write past it.

**Creation.** `GrassTrail::Create` runs in the ShaderManager constructor (under `Shaders.Grass`), before
any shader record loads its samplers, because TextureRecord captures the texture pointer at load time.
The tall layer is enabled only if `D3DUSAGE_QUERY_VERTEXTEXTURE | D3DUSAGE_QUERY_FILTER` is supported
for the format; the ground layer is pixel-side only.

**Profiling.** FrameProfiler detail bucket `GrassTrail` is nested inside `UpdateConstants`.

**Constants:** see [[grass-vs-constant-budget]] for the grass VS and groundcover PS registers.

**Tests.** `powershell -File Tools\Tests\Run-GrassTrailMapTest.ps1` builds `GrassTrailMap.cpp` standalone
with `cl` (vcvars32) and runs `Tools/Tests/GrassTrailMapTest.cpp`. It prints `GrassTrailMap: all tests passed`.

**Why this design:** storing when a cell was pressed, instead of how bent it is now, makes the wake
continuous, lets recovery follow the setting, and means a scene only uploads what actors keep
restamping. A map sampled per clump covers the whole wake, which a few per-batch footprint points per
actor cannot. It is CPU-written because the frame is GPU-bound ([[gpu-frame-breakdown]]).

**How to apply:** never use 0 as a "cleared" value. Keep the neutral encoding, the time-keeping sweep,
and the ring when changing the stamp or sweep. Use the device sampler path for any new vertex-texture
sampler. Run the core test after any change to `GrassTrailMap.cpp`.

Related: [[grass-manager-generation]], [[grass-batched-per-geometry-hook]], [[d3d9-gpu-readback-stall]],
[[game-runs-on-dxvk]].
