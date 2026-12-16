# Water reflection plane: visible-water pick and fallback fade

## Intent

When the player approaches a body of water, the water's reflection suddenly switches from one image
to another. Usually it switches to correctly reflected far terrain and sky, which has a different
tint from what was there before. The switch is instant and jarring. The goal is no visible pop: the
water should reflect correctly as often as possible, and when the reflection has to change, it should
fade.

## What actually happens (measured, 2026-12-16)

A `[WaterDbg]` capture taken on both sides of the switch, next to an elevated lake at z = 3500, found:

- **The shader does not change.** The lake draws with `WATER000` on both sides of the switch, and
  both sides sample the same 1024² reflection render target at `s0`.
- **The reflection plane height changes.** The engine renders exactly one reflection map per frame,
  mirrored about one water height. Before the switch the engine chose the player's cell (`0x6048`),
  whose water sits at z = 0, hidden under the land. After the switch it chose the lake's cell
  (`0x6068`, z = 3500). The switch happened when the player crossed the cell border at x = 32768,
  not at `uNearWaterRadius`.
- With the plane at 0, the lake at 3500 shows a reflection rendered from the wrong viewpoint. With
  the plane at 3500 it is correct. Any water at a height other than the plane's always shows a
  misplaced reflection. That also applies today to distant `Waterplane` geometry at 1650–5170 and to
  LOD water at 0.

Engine detail. `NiRenderer_ReflectionPass` (0x49BEF0, `this` in esi) loads the stored height
`[this+0x44]` at 0x49BFC1. It then calls `sub_65E5E0(player, uNearWaterRadius)` at 0x49BFE8. If that
returns a cell, the pass replaces the height with `TESObjectCELL_GetWaterHeight` of that cell and
stores it back to `[this+0x44]` (0x49C000). The height feeds the mirrored camera at 0x49C0D2. If the
call returns NULL, the pass keeps `[this+0x44]`. `CombinedWaterRelfectionPasses` (0x49E880) makes the
same lookup for the current water form, colours and sound. That lookup is out of scope and must stay
untouched.

## Goals

- In exteriors, render the reflection about the height of the water the player can actually see,
  instead of the engine's cell pick.
- Water whose height does not match the current reflection plane shows a stand-in reflection
  instead of a misplaced image.
- When the plane has to change, nothing pops. Water at the old height fades to the stand-in, the
  plane switches, then water at the new height fades in.

## Non-goals

- Rendering more than one reflection map per frame.
- Changing which water form, colours or sound the engine uses (the 0x49E880 lookup).
- Interiors. The engine only runs the reflection pass in exteriors (`TES+0x34 == 0`).
- Underwater views.

## Anti-goals

- No GPU readback stall: never lock or read a GPU resource synchronously (memory
  `d3d9-gpu-readback-stall`).
- No flicker. The plane must not flip back and forth between two bodies of similar visibility.
- With the feature turned off, the image must match today's. The shaders gate on the runtime
  constant (w = 0 selects the sampled reflection unchanged), so the bytecode changes but the output
  does not. No `#define` gate and no second shader set, so the menu toggle works at runtime. The one
  deliberate exception is the reflection-cull fix (section A).

## Approaches considered

1. **Visible-water plane pick.** Override the plane height with that of the water the player sees.
   This fixes the cause in the common case. Remaining switches happen only when two bodies at
   different heights compete.
2. **Crossfade old and new reflection maps.** Copy the previous map and blend it into the new one.
   This was rejected: it fades from a wrong image to a right one, and the frozen copy drifts out of
   alignment while the camera moves.
3. **Per-surface stand-in with a fade.** The shaders know the plane height. Water at another height
   uses a stand-in, and the real reflection fades in and out.

**Chosen: 1 + 3** (the user's choice). 1 removes the misplaced reflection where there is one dominant
body of water. 3 covers everything else and makes every switch a fade.

## Design

### A. Choosing the plane (CPU)

- **Measure visibility.** Wrap every water-surface draw (`WATER*` pixel shaders, excluding
  `WATERHMAP*` and `WATERDISPLACE*`) in a D3D9 occlusion query, in the main far pass and in the
  near-shell pass, but not in the reflection pass. Begin the query after the engine's
  `SetupShaderPrograms` returns (in `RenderHook::TrackSetupShaderPrograms`). End it as the first
  action at the next `TrackSetupShaderPrograms` entry, or at the end of the pass, before anything
  OR draws mid-scene. Read the results one or more frames later without waiting: read them
  non-blocking, and skip results that are not ready. Hidden water, such as the sea-level plane under
  the land in the measured case, fails the depth test and scores zero.
- **Group by height.** Key each draw by its world surface height: the geometry's world translation z,
  rounded to whole units. Sum the visible pixels per height. Only heights below the camera are
  candidates.
- **Pick with hysteresis.** The candidate with the most visible pixels wins. It replaces the current
  plane only after it has beaten the current plane's pixels by a margin for a run of consecutive
  frames. The builder picks the margin and the frame count, for example ×1.5 for 10 frames. If the
  current plane's water is no longer visible at all, the margin is waived.
- **No candidate visible (hold).** When no water is visible, because it is out of view or all of
  it is occluded, keep the current override and its fade. Do not hand the plane back to the
  engine. Turning away from the lake and back must not cause a fade.
- **Release.** Release the override and let the engine's pick stand only in these cases:
  - in an interior;
  - with the camera underwater (`ShaderManager::IsUnderwaterEffectActive`);
  - on a worldspace change;
  - on a game load.
  These are "re-engage" events. Ordinary exterior cell-border crossings are not among them.
- **Apply.** Patch the call at 0x49BFE8 so that, while an override is active, it returns NULL. Write
  the chosen height into `[this+0x44]` before the original pass body runs, from
  `RenderHook::TrackReflectionPass`, which already detours 0x49BEF0. With no override active, the
  call goes through to `sub_65E5E0` unchanged.
- **Reflection cull.** `RenderHook::TrackWaterReflectionCull` currently rejects bounds below
  `ShaderConst.Water.waterSettings.x`, the player's water height. Make it use the plane height
  actually used by the reflection pass, `[this+0x44]` after the lookup, whether the feature is on
  or off. With the feature off this normally equals today's value, because the engine also picks
  the player's cell. Where the two differ, today's value is wrong for the cull.

### B. The fade (CPU state machine)

A single scalar `ReflectionFade` runs from 0 to 1 and scales the real reflection for water that
matches the plane.

- Steady state: the plane is P and the fade is 1.
- The pick decides to switch to P′. First ramp the fade 1 → 0 while the reflection is still rendered
  about P. Then switch the plane to P′. Then ramp 0 → 1.
- If the pick changes its mind mid-ramp, the ramp continues from its current value. No jumps.
- On a re-engage event (section A: game load, worldspace change, leaving an interior, surfacing
  from underwater), there is no ramp-in. Start at fade 1, with the engine's current plane until the
  first pick, then switch to that pick through the normal fade-out, switch, fade-in sequence.
- Ramp duration: a setting (below), with a default of about 0.5 s per half. Use real frame time
  (`FrameRateManager`: memory `framerate-manager-timing`).

### C. Shaders

Add a constant `TESR_WaterReflectionPlane`:

- x = plane height (world z)
- y = `ReflectionFade`
- z = match tolerance in units
- w = enabled (0 or 1)

Map it in `ShaderManager` next to the other `TESR_Water*` constants. Each water pixel shader that
samples `ReflectionMap` for an above-water surface gets these changes:

- Compute the surface's world height as `TESR_CameraPosition.z - eyeHeight`, where eyeHeight is the
  value the shaders already derive from `IN.texcoord_1.z`. Its match is 1 within tolerance of the
  plane, falling smoothly to 0 just outside it.
- Compute the reflection as `lerp(standIn, sampled, match * fade)` and use it everywhere the
  sampled reflection feeds the result today: the Fresnel blend, sun-highlight strength and fog.
- Stand-in: the engine's `ReflectionColor` (c7) pulled toward `FogColor` by the existing eye-fog term.
  The builder may refine this with what the shaders already have. It must be a flat sky or fog
  colour, never a sample of the reflection map.
- With w = 0, the result must be today's output.

Shaders to cover: every numbered `WATER0xx.pso` the engine uses above water. That is at least
`WATER000`, `001` and `007` for near water and `WATER012` for LOD. The builder confirms the full list
from which shaders sample `ReflectionMap`, including the `WATER004/005/009/010/011` variants. Pick
free registers by checking every file. Water pixel shaders use up to c32 today.

### D. Settings

In `[Main]`, next to the existing `WaterReflection*` settings:

- `WaterReflectionPlanePick` (bool, default 1) turns A, B and C on. With 0, the engine picks the
  plane, the shader constant's w is 0, and no queries are issued.
- `WaterReflectionFadeTime` (seconds, default 0.5) is the duration of each half of the ramp.

Both settings take effect at runtime, so add them to the in-game menu (memory
`ingame-menu-settings`).

## Constraints

- **Draw order.** Near water draws after grass, and the mid-scene shadow apply fires at the first
  near-water draw (memory `grass-drawn-after-water`). A query must not bracket that apply's quad.
- **Mid-scene gating.** The reflection pass re-fires `BeginScene`. Mid-scene work must gate on
  `InMainScenePass` or `CurrentPass` (memory `water-reflection-pass-detection`).
- **Shell water.** Shell water draws get the pre-water depth swapped in (memory
  `near-shell-frame-order`). Queries there still test against the shell's own depth, which is what
  visibility needs.
- **Shader rebuilds.** HLSL edits need `[Develop] CompileShaders = 1`. Check that every edited shader
  compiles with fxc, and stays within its instruction and constant limits, before testing in game
  (memories `shader-deployment-workflow` and `fxc-verify-shader-edits`).
- **Existing occlusion queries.** OR's far-pass occlusion culling already runs D3D9 queries in a ring
  (`OcclusionCulling.cpp`). Follow its pattern: pooled queries, results read a frame late.

## Left to the builder

- Hysteresis margin and frame count, the match tolerance and the smooth-match width.
- The exact stand-in colour formula, within the "flat sky or fog colour" rule.
- Query pooling, and how to get each draw's world height. The geometry's world transform is
  available in `TrackSetupShaderPrograms`.
- Removing the temporary `[WaterDbg]` instrumentation from `RenderHook.cpp`. It can be kept while
  verifying in game, but it must not be committed.
- An optional plane-switch log line (old and new height, pixel scores) behind an existing `Develop`
  switch.

## Verification

- At the measured spot, walking across x = 32768 next to the lake shows no switch, because the lake
  is the dominant visible water on both sides.
- Where two bodies at different heights are both in view, turning between them fades out then fades
  in, with no pop. The ramp happens once and does not flip back and forth.
- With `WaterReflectionPlanePick = 0`, the game looks as it does today. With w = 0, the shaders
  select the sampled reflection unchanged.
- The frame profiler shows no measurable cost beyond the queries, with no stall on DXVK.
