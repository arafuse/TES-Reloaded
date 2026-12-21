---
name: obng-sibling
description: "OBNG.dll (source in ../OBNG) loads right after OR; which of its routes stand down because of OR, which engine functions it rebuilds wholesale, and how to check a site before hooking"
metadata:
  node_type: memory
  type: reference
  originSessionId: 55d5019a-03a0-40cc-9129-85f560b14556
  modified: 2026-12-20T22:26:15.963Z
---

`C:\Users\Adam\Code\Oblivion\OBNG` is the source of OBNG.dll, a third-party OBSE performance plugin
that the user runs alongside OR. Its log `OBNG.log` in the game folder lists every route with its
address. OBSE loads plugins alphabetically, so OR loads first, then OBNG, then ProtoEngine*.

**Coexistence rules it follows (verified in its source and log, 2026-12-20):**
- Its `InstallEntryDetour` refuses any site whose bytes are not the game's own. With OR loaded,
  three routes stand down: the occlusion node cull (0x7C78D0, OR's LightMerge),
  AlphaGeometryIndex (0x7ACF40, OR's sorted-list hook), and ActorShadowRest (0x40C91B, which
  falls inside OR's 5-byte jump at 0x40C919).
- `ShaderReplacer.cpp` detects `OblivionReloaded.dll` by name and turns off DrawInstancing and
  Lighting30Kinds, because OR's pixel shaders read interpolators that OBNG's shaders never write.
- Its occlusion culler only acts with OBVR eye data, or with `[Route] OcclusionCullFlat=1`. On a
  flat screen the detours at 0x7AE070, 0x7A9820 and 0x7693E0 just pass the call through.
  OcclusionCullFlat has never been tested with OR's far pass + near shell split
  ([[near-shell-frame-order]]), and it would decide on the same draws as OR's
  [[occlusion-culling]].
- `[Fix] GrassFade` replaces device vtable slots 91/92 (CreateVertexShader/SetVertexShader). With
  `Develop.LogShaders` on, that vtable is OR's `TESRDirect3DDevice9` proxy. It swaps in a twin of
  each grass VS that it recognises; the twin uses two free temp registers and no constants.

**It rebuilds whole engine functions** (log lines "on at XXXXXXXX"), including NiDX9Renderer
DrawPrimitive/DrawSkinnedPrimitive/DrawShapeDirect/DrawTriStripsDirect, NiAVObject::Update
0x707370, Actor::Update 0x603CA0, and the volatile pack 0x763130. An OR patch placed *inside* one of
those functions is silently bypassed whenever the rebuild runs instead of the original.
EquipReloadOnce's detours on 0x473200 and 0x5F3140 call the original, so OR's MountedCombat patches
inside those functions still run.

**How to apply:** before OR hooks or patches any engine address, grep OBNG.log and `../OBNG/plugin/src`
for it, just as [[protoplugin-sibling]] says to check ProtoPlugin.
