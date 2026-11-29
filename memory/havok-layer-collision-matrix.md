---
name: havok-layer-collision-matrix
description: "Havok layer matrix 0xBA7DB0 clears Biped<->CharController (why actors walk through ragdolls); ProtoPlugin's RagdollCollision owns the fix; OR must not touch rows 8/20"
metadata:
  type: reference
---

**Engine fact:** the layer matrix `UInt32[32]` at `0xBA7DB0` (row = layer, bit = other layer; layer =
`filterInfo & 0x3F`, 8 Biped, 20 CharController) is built once by `sub_8A83C0` from the `TES`
constructor, before the main loop. It clears Biped<->CharController, which is why actors walk
through ragdolls. The setter `sub_8A7F20(a, b, enable)` is only called at runtime for the
CustomPick rows 0x1C/0x1D.

**The fix lives in ProtoPlugin** ([[protoplugin-sibling]]): `ProtoPlugin/RagdollCollision.cpp`,
`[Ragdoll] bActorsPushRagdolls` (default 1) sets the pair at GameInitialized (data only, no code
patched); `bIgnoreLivingBones` adds a filter at 0xA95CDC that keeps living actors' keyframed bones out
of the proxies. Walking actors do not snag on live actors' limbs. Full write-up: ProtoPlugin's
`memory/module-ragdollcollision.md`.

**How to apply:** OR must not change rows 8 or 20 of the matrix, or hook `0x88B157`. Mind the proxy
O(n²) manifold cost in [[many-actors-havok-cost]] if actor collision grows.
