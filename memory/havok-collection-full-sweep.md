---
name: havok-collection-full-sweep
description: "A collision mesh that is a bare hkNiTriStripsShape (no MOPP/BV tree) is swept triangle-by-triangle on EVERY query (agent statics 0x9050F0/0x905370/0x904EB0, castRay 0x915AE0, getAabb 0x9156E0); exe has no MOPP compiler but PyFFI ships mopper.exe; dense-town culprit is Corinthe temple.nif (confirmed), 1.3-1.9 ms after merging"
metadata:
  node_type: memory
  type: reference
  originSessionId: ba120313-ec60-4df0-b274-b7487b867149
  modified: 2026-11-27T22:24:51.296Z
---

From disassembly of Oblivion.exe 1.2.416 (`petool.py`) and the dense-town strip-lookup census
([[dense-town-cpu-budget]], [[havok-strip-cache]]).

- Every caller of hkNiTriStripsShape slot 10 (`getChildShape` 0x915D00) is a loop over ALL keys,
  `getFirstKey` (slot 8) to `getNextKey` (slot 9) until -1:
  - 0x9050F0, 0x905370, 0x904EB0: the shape-collection agent's three static queries (Havok timer
    string "ShapeCollection" at 0xA9BDC4). This is the agent Havok uses for a collection with NO
    BV tree, so a character proxy touching the mesh's broadphase AABB tests every triangle.
  - 0x915AE0: collection `castRay` (timer "rcShpCollect"); 0x9156E0: `hkShapeCollection::getAabb`.
- `getNextKey` 0x915C60 calls `getChildShape` for each candidate key (call at 0x915CBE) to skip
  degenerate triangles, so a sweep costs ~2 lookups per triangle.
- Dense town: one 143-strip / 407-triangle mesh took ~23.8k lookups/frame = ~30 full sweeps. The
  calls-by-strips-walked histogram matches uniform iteration over the whole mesh, not local queries.
- The exe has the MOPP query VMs (`hkMoppBvTreeShape`, `hkMopp*VirtualMachine`) but no MOPP compiler,
  so a runtime fix needs its own spatial index (e.g. filter the keys that slots 8/9 return while one
  of the five sweeps is running). Content fix: give the mesh packed strips under a MOPP (NifSkope).
- **MEASURED, shelved (kill gate < 1 ms):** `HavokStripProfile` times each sweep (slot 8 to the -1
  key, net of its recording) under `[Develop] ProfileFrame`. Dense town: 25 sweeps, **0.68 ms/frame**
  in total (agent 9050F0 0.37, agent 905370 0.21, castRay 0.09, getAabb 0.01); the 407-triangle mesh
  took 0.66 of it. A BV tree (MOPP content fix or a runtime key filter) could save at most that, or
  ~1.3 ms if the ~2x fixed-timestep feedback seen for the strip cache holds.
- Its owner search (pointer graph from each loaded reference's collision object) returns false
  matches: one shape matched several unrelated NIFs.
- **The mesh is CONFIRMED (PyFFI):** it is the root collision of `Anequina\Architecture\Corinthe\Palace\Temple.nif`. That collision is one bhkNiTriStripsShape (HAV_MAT_HEAVY_STONE) over a single NiTriStripsData with 143 strips, 407 raw / 309 non-degenerate triangles and 573 vertices.
- **Later runs exceeded the reopen bar.** After shape merging made the frame ~10.5 ms, the sweep total in ProfileFrame runs was 1.28-1.89 ms/frame, above the ~1 ms bar below.
- **A content fix needs no NifSkope.** PyFFI ships Havok's `mopper.exe` (`pyffi/utils/mopp.py`), and its `opt_packcollision` spell packs strips under a MOPP.

**How to apply:** don't build a collision BV tree for this town; reopen only if a scene's sweep total
reaches ~1 ms. Havok work belongs in ProtoPlugin ([[protoplugin-sibling]]). See
[[many-actors-havok-cost]].
