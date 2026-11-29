---
name: dxvk-combat-cpu-headroom
description: "DXVK combat is CPU-bound with GPU idle time; the MULTITHREADED device flag (0x76A30A) is what makes DXVK lock per call and OR must keep it (ProtoPlugin's DeviceLock may strip it); unchanged VOLATILE morph repacks are the largest engine item and ProtoPlugin's QuietGeometry owns them"
metadata:
  type: project
---

Engine CPU levers are ProtoPlugin's ([[protoplugin-sibling]]); its `memory/oblivion-cpu-levers-combat.md`
and `memory/oblivion-battle-actor-costs.md` have the long form.

**Headroom:** `placeatme` goblins in the market district (DXVK 2.7.1): PresentMon 14.71 ms between
presents, CPU busy 14.63, MsInPresentAPI 0.08, GPU busy 10.99. CPU-bound, unlike native D3D9
([[native-d3d9-gpu-bound]]), so main-thread savings show as FPS.

**`D3DCREATE_MULTITHREADED`** is what makes DXVK take its per-call device lock ([[game-runs-on-dxvk]]).
`CreateDevice` is called at 0x76A545 (IDirect3D9 at `[0xB42154]`, vtable `+0x40`); the flag is OR'd in
at 0x76A30A when renderer-create flags bit `0x20` is set. The loader thread creates textures through
D3DX while the main thread renders ([[load-screen-texture-creation]]), so OR must not strip it.
ProtoPlugin's DeviceLock can strip it and replace the protection with thunks (default off, ≤ ~0.2 ms,
refused while Special K is loaded). Otherwise the only lever on the lock is fewer D3D9 calls, and many
of those are OR's (shadow passes).

**Volatile geometry repacks** (`PackGeometryBuffers` 0x767B40; call sites 0x77A373 in `sub_77A310`
force 0, 0x7692D2 force 1):
- `NiTimeController::SetTarget` permanently marks a controller's geometry data VOLATILE (0x715D52:
  `or cx, 8000h` into `+0x2E`) when the controller's vtable `+0x60` returns true.
  `NiGeomMorpherController` is one such controller.
- The morpher marks its own changes: vtable `+0x68` = 0x6D0CF0 sets dirty bit 1 at 0x6D0D12. Render
  clears dirty bits (0x76964E, 0x7698A3), so a dirty bit at pack time means "changed since the last draw".
- FaceGen morph apply: `BSFaceGenNiNode` update 0x55D4C0 → 0x55D1B0; 0x5508F0 writes vertices and
  sets dirty bit 1 (0x550969). FaceGen is a small share; most repacked data is unchanged morph geometry
  (e.g. goblin heads), ~6.5 ms/frame in a 100-actor battle. ProtoPlugin's QuietGeometry rehomes those
  meshes ([[volatile-geometry-pack-reuse]]).

**Small items:** refcount atomics (~6,200 IAT call sites at 0xA28078 / 0xA2807C; redirecting the IAT
saves nothing); extra-data critical section ~0.2 ms.

**How to apply:** OR's share of combat CPU is its shadow passes ([[many-actors-havok-cost]]); engine
micro-patches go in ProtoPlugin.
