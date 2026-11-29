---
name: volatile-geometry-pack-reuse
description: "PackGeometryBuffers repacks VOLATILE data (+0x2E 0x8000) into a recycled shared vertex-buffer pool on every call; each draw of engine geometry needs its own pack or stray triangles appear; ProtoPlugin's QuietGeometry changes which meshes are volatile"
metadata:
  type: project
---

`NiDX9Renderer::PackGeometryBuffers` (0x767B40) reads the consistency field of the
`NiGeometryData` (`+0x2E & 0xF000`). Volatile data (`0x8000`) is marked fully dirty and repacked on
EVERY call, into a fresh chunk allocated from the renderer's shared vertex-buffer pool
(`sub_7774C0` on the manager at renderer `+0x8B0`). Later packs recycle that pool, so a chunk is
only safe to draw right after the pack that made it. (`sub_7781F0` on `+0x8B4` is the INDEX buffer
helper, not the vertex pool; see [[native-d3d9-gpu-bound]].) Static geometry returns early (cheap
check, ~0.6 µs).

ProtoPlugin's QuietGeometry ([[protoplugin-sibling]]) moves volatile meshes that stay unchanged to the
unshared group as MUTABLE, where only dirty data is repacked. So the set of volatile meshes at draw
time is smaller than the content suggests; the rule below is unchanged.

**Why:** the pack result is a property of the moment it was packed, not of the mesh. Reusing one pack
across a point-light cube's faces draws stray triangles at the light (faces flickering dark near NPCs,
whose animated faces are volatile).

**How to apply:** every draw of engine geometry keeps its own Pack*GeometryBuffer call
immediately before it. Batching or instancing schemes may share a pack only for data known to be
static (consistency not `0x8000`), and only within one uninterrupted run of draws.
See [[many-actors-havok-cost]] for the shadow-pass context.
