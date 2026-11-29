---
name: havok-strip-cache
description: "hkNiTriStripsShape child lookup walks the strip array from strip 0 every call; ProtoPlugin's HavokStripCache (0x915D3F, dtor call 0x71A113) owns the cache; strips must never change after first lookup; never join collision strips; OR keeps only HavokStripProfile"
metadata:
  type: project
---

**Engine fact:** hkNiTriStripsShape's child-shape lookup (vtable slot 10 = 0x915D00) walks the
strip-length array from strip 0 on every call (loop 0x915D60-0x915D9F). A many-strip collision mesh
that NPCs stand on can take 20-28k lookups per frame (~1 ms/frame in the loop), and Havok's
fixed-timestep feedback ([[many-actors-havok-cost]]) amplifies it.

**The cache lives in ProtoPlugin** ([[protoplugin-sibling]]): `ProtoPlugin/HavokStripCache.cpp`,
`[Havok] bCacheStripLookups` (default 1) in `ProtoPlugin.ini`, with a jump at 0x915D3F and the
`~NiTriStripsData` call at 0x71A113 rewritten. Full write-up: ProtoPlugin's
`memory/module-havokstripcache.md`. Never hook 0x915D3F-0x915DA1 or 0x71A113 from OR.

**OR keeps `HavokStripProfile.cpp`** (`[Develop] ProfileFrame`): a slot-10 vtable hook that counts
lookups per mesh and call site and times whole-collection sweeps ([[havok-collection-full-sweep]]). It
reaches the engine function, so it works over ProtoPlugin's patch, and notes "strip walk patched"
when 0x915D3F holds a jump.

**How to apply:** the cache assumes a NiTriStripsData's strips never change after their first lookup.
Any OR code that rewrites +0x44/+0x48 in place after load would serve stale answers to Havok. Never
join collision strips: the NIF's MOPP tree addresses triangles by index.
