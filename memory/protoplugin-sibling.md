---
name: protoplugin-sibling
description: "../ProtoPlugin is loaded alongside OR; its memory/MEMORY.md is the authoritative list of engine sites it patches; modules that touch OR's subsystems; petool.py / livestacks.py / fixmips.py / nifmerge.py / nifmopp.py; the loader-thread lock deadlock rule"
metadata:
  type: reference
---

`C:\Users\Adam\Code\Oblivion\ProtoPlugin` builds `ProtoPlugin.dll`, an OBSE plugin loaded next to
Oblivion Reloaded (INI `Data\OBSE\Plugins\ProtoPlugin.ini`). It also vendors a patched xOBSE. Engine
CPU, IO, loading, Havok, AI and combat fixes belong there, not in OR.

**Its patch sites:** ProtoPlugin's `memory/MEMORY.md` indexes one `module-*.md` per module, each naming
its addresses (1.2.416). Check it before OR hooks any engine site; if both plugins hook one, they
collide. ProtoPlugin yields to a foreign jump already at a site and names its owner (`PatchOwner`).

**Modules that touch OR's subsystems** (each has a `module-<name>.md` there):
- GrassRetain: DrawGrass keeps off-cone grass (0x4EB7D2), skips stationary passes (0x66C162), caches
  empty sections (0x4EB8A6); see [[grass-manager-generation]].
- StripJoin: joins NiTriStripsData strips into one at NIF load (render data only, skinned not joined).
- QuietGeometry: moves unchanged VOLATILE meshes to the unshared group as MUTABLE
  ([[volatile-geometry-pack-reuse]]).
- TextureLockFastPath (renderer lock at 0x77ACB8/0x77AE23), EmptyStreamLock (NiStream lock 0xB3FC00).
- DeviceLock: optionally strips `D3DCREATE_MULTITHREADED` (default off; [[dxvk-combat-cpu-headroom]]).
- SceneGraphMath: SSE skeleton/bound math (0x53D7A0, 0x72A6B0, 0x72A820, 0x70C120, 0x725BD0).
- HavokStripCache ([[havok-strip-cache]]), RagdollCollision ([[havok-layer-collision-matrix]]),
  AnimationBlending ([[animation-transition-engine]]).

**Tools** in its `tools/` (usage in `tools/README.md`):
- `petool.py`: static disassembly and caller search on Oblivion.exe. Stack offsets it prints are
  module offsets: `4B9C93` means 0x8B9C93. An MSVC SEH prologue pushes a `.text` scope-table pointer
  that a stack scan reports as a fake frame.
- `livestacks.py`: per-thread stacks, return-address scans, critical-section owners and handles of a
  frozen game (VS Break All first; it never suspends threads). Needs a 64-bit Python (WOW64 target).
  Use it for hangs; the VS debugger shows only one thread.
- `fixmips.py`: adds mip chains to DDS files ([[load-screen-texture-creation]]).
- `nifmerge.py`: merges a static NIF's shapes that share a material, so each placed copy costs fewer
  draws (PyFFI; [[dense-town-cpu-budget]]). Pass paths with forward slashes from Git Bash. It never
  merges `Scb*` scabbard shapes (the engine finds them by name) and never removes nodes that were
  empty before the merge (bones, particle modifiers, attach points).
- `nifmopp.py`: repacks static bare strip collision (bhkNiTriStripsShape) under a MOPP from PyFFI's
  bundled Havok `mopper.exe`; shares nifmerge's backup folder ([[havok-collection-full-sweep]]).

**Loader-thread deadlock rule.** Any OR hook on a form-load or cell-link path (e.g. FormHook) runs on
a `BSTaskThread` loader thread and must not take a lock the main thread can hold across an engine
wait (e.g. on the IOManager). The tell is `IOManager` on the main stack plus a task thread blocked in
a lock. The vendored xOBSE drops its event lock around handlers for the same reason.
