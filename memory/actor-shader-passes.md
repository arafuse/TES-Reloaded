---
name: actor-shader-passes
description: MEASURED actor draw passes outdoors (base, sun spec SLS2039, rim SLS2075, hair SM3LL*); spec pass only within fSpecularLOD2; NiSkinInstance::RootParent is NOT the actor root; multipass lighting/texture/highlight path; outdoor + dialog shader swaps
metadata:
  type: project
---

Captured with the `[ActorDraws]` diagnostic (Develop.LogShaders key, RenderHook.cpp), outdoors in rain, ~40 loaded actors.

**Pass order per actor part (main scene), each pass a separate draw:**
- Base (opaque): PS `SLS2003` (VS SLS2003 rigid / SLS2005 skinned; also SpeedTree branches via VS STB2005), `SLS2012`/`SLS2013` (VS 2009/2010, when point lights touch it), `SLS2018`/`SLS2019` (VS 2013/2014: horses, most creatures, creature eyes, the player's mouth/teeth), exposed skin `SKIN2001` (VS SKIN2002 rigid / SKIN2003 skinned) / `SKIN2003` (point-lit).
- Hair (re-captured 2026-12-04, daylight Corinthe): VS `SM3006` → PS `SM3LL013`, ALPHA-BLENDED (SRCALPHA/INVSRCALPHA). Tongue `SM3004/3005` → `SM3LL011`, blended. Horse mane/forelock (`SM3005`) and tail (`SM3007`) → `SM3LL011`, blended. `SM3LL001`/`SM3LL003` with `SM3000` drew statics in that capture; the earlier hair attribution to them was wrong.
- Sun specular, additive: VS SLS2033/2034 → PS `SLS2039` (OR). Stock math: `pow(N·H, Toggles.z) * normalAlpha * PSLightColor[0]` × shadow. Point-light spec is `SLS2041` (stock, attenuation map).
- Rim/fill, additive, EVERY actor at every distance: VS SLS2071/2072 → stock `SLS2075` (hair: SM3028/29 → SM3035/36). Not lighting from lights; leave alone.
- Others: `SLS2043` = env-cube reflection (env-mapped parts only); `SLS1030`/`SLS1031` = vertex-color output passes.

**The spec pass is distance-LOD'd** by Oblivion.ini `fSpecularLOD2` (800 on this setup): only the player and near NPCs get SLS2039 at all. Anything that must show at range (e.g. wet darkening) has to live in the base pass.

**`NiSkinInstance::RootParent` never equals the actor's `GetNode()` root** (0 of ~800 draws). Map a draw to its actor by walking `m_parent` up to the ref root (or the player's `firstPersonNiNode`).

**Outdoor swaps:** `InteriorShadowShaders` (ShaderManager.cpp) revert to stock outdoors, including `SLS2041` and `SM3LL001`; `SM3LL003` loads from `ExtraShadersExterior`. In exterior dialogue, `ExteriorDialogShaders` (SLS2003/2018/2039, SKIN2001/2003/2007) load from `ExtraShadersDialog`/`SkinDialog` — any actor material change must be made in those copies too. Interiors (captured 2026-12-06, BehaveLikeExterior Leyawiin room): an actor touched by one point light draws single-pass `SLS2009` (VS SLS2007 rigid / SLS2008 skinned; body, eyes), `SLS2021` (VS SLS2015 / SLS2016; hands, feet, helmet, weapon, mouth, teeth) and skin `SKIN2002` (VS SKIN2004 / SKIN2005), then blended `SLS2037` + `SLS2041` per light; actors under more lights take the multipass path below.

**Multipass path** (measured in a "behave like exterior" inn, so OR's exterior set was loaded): every part is lighting `SLS2031` (opaque, ambient + 3 lights, NO texture) [+ `SLS2035` 2 more lights] → texture `SLS1003`/`SLS1005` (multiplies the lighting) → highlight `SLS2037` (main light) → `SLS2041` once per point light. Skin lighting is OR `SKIN2006`/`SKIN2008`. Passes are sorted by TYPE across objects, so constants a pass doesn't set are another object's leftovers. Overriding a stock PS means overriding every VS it pairs with (OR compiles model 3 only): pairs are 2023/2024→2031, 2023→2032 (glow), 2027/2028→2035, 2031/2032→2037/2038 (2038 = anisotropic highlight), 2035/2036→2041/2042. All of these have OR rewrites for [[wet-actors]] (loaded in every cell). Regular (unflagged) interiors were not captured.

**How to apply:** per-actor material effects go in the base and spec shaders above, in every folder variant (exterior, dialog, interior-shadow), and in the multipass set. See [[wet-actors]], [[shader-pipeline-facts]].
