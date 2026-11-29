---
name: havok-collection-full-sweep
description: "A bare hkNiTriStripsShape (no MOPP) is swept triangle-by-triangle per query (agent statics 0x9050F0/0x905370/0x904EB0, castRay 0x915AE0, getAabb 0x9156E0); the remedy is content: ProtoPlugin nifmopp.py puts the collision under a MOPP; find the mesh with HavokStripProfile"
metadata:
  type: project
---

From disassembly of Oblivion.exe 1.2.416 (`petool.py`).

- Every caller of hkNiTriStripsShape slot 10 (`getChildShape` 0x915D00) is a loop over ALL keys,
  `getFirstKey` (slot 8) to `getNextKey` (slot 9) until -1:
  - 0x9050F0, 0x905370, 0x904EB0: the shape-collection agent's three static queries (Havok timer
    string "ShapeCollection" at 0xA9BDC4). This is the agent Havok uses for a collection with NO
    BV tree, so a character proxy touching the mesh's broadphase AABB tests every triangle.
  - 0x915AE0: collection `castRay` (timer "rcShpCollect"); 0x9156E0: `hkShapeCollection::getAabb`.
- `getNextKey` 0x915C60 calls `getChildShape` for each candidate key (call at 0x915CBE) to skip
  degenerate triangles, so a sweep costs ~2 lookups per triangle.
- The exe has the MOPP query VMs (`hkMoppBvTreeShape`, `hkMopp*VirtualMachine`) but no MOPP compiler.

**Remedy: content, via ProtoPlugin `tools/nifmopp.py`** ([[protoplugin-sibling]]). It repacks static
strip collision under a MOPP built by Havok's `mopper.exe` (ships with PyFFI). Corinthe's
`Palace\Temple.nif` (one bhkNiTriStripsShape, 143 strips, 309 non-degenerate triangles) is done: its
sweeps went from 1.3-1.9 ms/frame to 0.012, the PresentMon median dropped ~1.2 ms and frames over
12 ms nearly vanished. Two tiny shapes still sweep there (16 and 20 triangles); 27 Anequina files have
static strip collision in all.

**Measuring:** `HavokStripProfile` ([[havok-strip-cache]]) times each sweep (slot 8 to the -1 key, net
of its recording) under `[Develop] ProfileFrame`. Its owner search (pointer graph from each loaded
reference's collision object) can return false matches, so confirm the NIF with PyFFI. ProfileFrame
understates the win: Havok's fixed-timestep feedback ([[many-actors-havok-cost]]) amplifies it, and the
tail improves more than the median.

**How to apply:** when a scene's sweep total is high, identify the mesh and run `nifmopp.py` on it
rather than building a runtime BV tree. Havok work belongs in ProtoPlugin. See [[dense-town-cpu-budget]].
