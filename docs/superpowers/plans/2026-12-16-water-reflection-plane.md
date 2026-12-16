# Water Reflection Plane Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Render the water reflection about the height of the water the player can actually see. Water at any other height shows a flat stand-in. Every change of plane is a fade instead of a pop.

**Architecture:** An engine-free header holds the pick and fade logic and is unit-tested standalone. An Oblivion-only module does the rest:
- wraps water draws in D3D9 occlusion queries;
- feeds the results to that logic once a frame;
- overrides the reflection pass's plane height (`[this+0x44]` plus a NULL-returning thunk on the cell lookup at 0x49BFE8);
- publishes `TESR_WaterReflectionPlane` for the water pixel shaders.

The four OR water shaders that sample `ReflectionMap` blend between the sampled reflection and a stand-in, weighted by plane match × fade.

**Tech Stack:** C++ (MSVC v145, x86), Direct3D 9 occlusion queries, Detours/`WriteRelCall`, HLSL ps_3_0.

**Spec:** `docs/superpowers/specs/2026-12-16-water-reflection-plane-design.md`

## Global Constraints

- Oblivion only. All engine code sits inside `#if defined(OBLIVION)` or Oblivion-only files.
- Never read a GPU result synchronously. Query results are read one or more frames late, without waiting (`GetData(..., 0)`, use only `S_OK`).
- Settings go in `[Main]`:
  - `WaterReflectionPlanePick` (bool, default 1);
  - `WaterReflectionFadeTime` (float seconds, default 0.5, clamp ≥ 0; this is each half of the fade).
  Both are runtime settings and both go into the in-game menu (memory `ingame-menu-settings`).
- With `WaterReflectionPlanePick = 0`:
  - no queries are issued;
  - the engine's cell lookup runs unchanged;
  - `TESR_WaterReflectionPlane.w = 0`;
  - the image matches today's.
- Release the override (the engine's pick stands) only:
  - in interiors;
  - with the camera underwater (`ShaderManager::IsUnderwaterEffectActive(CameraPosition.z)`);
  - on a worldspace change;
  - on a game load.
  If no water is visible, hold the current plane.
- Water's own height must never be confused with the plane the map being sampled was rendered about. The main pass samples the map from the previous frame's reflection pass, so `TESR_WaterReflectionPlane.x` is the height that pass actually used (`[owner+0x44]` after it ran).
- Named constants in `WaterReflectionPlane.cpp`:
  - `kPickMargin = 1.5f`
  - `kPickFrames = 10`
  - `kHeightTolerance = 16.0f` (units, also the shader match tolerance)
- Coding style (AGENTS.md): document public symbols; inline comments of 3 lines at most, only where needed.
- Code commits use `feat(Water): …` or `fix(Water): …`. Memory changes go in their own `docs:` commit.

## Review Focus

1. **A query left open across a draw OR makes mid-scene.** Examples are the shadow apply at the first near-water draw and the AO before sorted alpha (`RenderBeforeSortedAlpha`). The open query counts that full-screen quad as visible water, and the plane locks onto it. `EndQuery()` must run before any OR draw. Task 2 has an in-game log check for implausible pixel counts.
2. **Query results not ready on DXVK (`S_FALSE`).** If unready results are read as zero pixels, the plane switches or releases falsely. Unready entries must be dropped, so a frame with no ready data holds. Task 1 test `HoldsWithoutScores`.
3. **Camera at or below a water plane** (swimming at the surface, standing on a dock just above it). Planes at or above the camera are never candidates. Task 1 test `IgnoresPlanesAtOrAboveCamera`.
4. **Two bodies of similar visibility on screen.** The plane must not flip back and forth. Task 1 test `NoFlipFlopBetweenEqualBodies`.
5. **Toggling the setting or loading a save mid-fade.** The fade resets to 1 with no ramp, queries are released, and the engine's lookup is restored. Task 1 test `ResetSkipsRamp`, plus the in-game check in Task 3.

---

### Task 1: Engine-free pick and fade logic

**Files:**
- Create: `TESReloaded/Core/WaterReflectionPlaneMath.h` (header-only, like `OcclusionCullMath.h`)
- Create: `Tools/Tests/WaterReflectionPlaneMathTest.cpp` (same `CHECK` and `CHECK_NEAR` macros as `OcclusionCullMathTest.cpp`)
- Create: `Tools/Tests/Run-WaterReflectionPlaneMathTest.ps1` (copy `Run-OcclusionCullMathTest.ps1` and change the file names)

**Interfaces:**
- Produces, in `namespace WaterReflectionPlaneMath`:
  - `struct DrawSample { float Height; unsigned Pixels; };`
  - `struct HeightScore { float Height; unsigned Pixels; };`
  - `int ScoreHeights(const DrawSample* Samples, int Count, float CameraZ, float Tolerance, HeightScore* Out, int MaxOut)`
    - Sums pixels per height. Samples within `Tolerance` of an existing bucket merge into it, and the bucket keeps its first height.
    - Drops samples with `Height >= CameraZ` and samples with zero pixels.
    - Returns the number of buckets.
  - `struct PickParams { float Margin; int Frames; float Tolerance; };`
  - `struct PickState { bool HasPlane; float Plane; bool HasChallenger; float Challenger; int ChallengerFrames; };`
  - `bool UpdatePick(PickState& S, const HeightScore* Scores, int Count, const PickParams& P)`
    - Returns `S.HasPlane`.
    - Count 0 holds.
    - The first frame with scores adopts the best bucket.
    - A different best must beat the current plane's pixels by `Margin` for `Frames` consecutive frames. The margin is waived when the current plane has 0 pixels, but `Frames` still applies.
    - The challenger count resets when the best changes or the current plane wins.
  - `struct FadeState { bool HasPlane; float Plane; float Fade; };`
  - `void ResetFade(FadeState& F, bool HasPlane, float Plane)`: sets `Fade = 1`.
  - `void StepFade(FadeState& F, bool HasPick, float Pick, float Tolerance, float Dt, float HalfTime)`
    - With no plane yet: adopt the pick at fade 1.
    - Pick differs from the plane (beyond `Tolerance`): fade toward 0, and switch the plane once at 0.
    - Pick matches: fade toward 1.
    - The fade rate is `Dt / HalfTime`. `HalfTime <= 0` means instant.

- [ ] **Step 1: Write the failing tests** in `WaterReflectionPlaneMathTest.cpp`. Each is a `static void` called from `main`, which prints `WaterReflectionPlaneMath: all tests passed` when `Failures == 0`, else returns 1.
  - `MergesNearbyHeights`
    - Input: samples {3000, 100}, {3004, 50}, {0, 10}, with CameraZ 3600 and tolerance 16.
    - Expect: 2 buckets, one at 3000 with 150 pixels and one at 0 with 10.
  - `IgnoresPlanesAtOrAboveCamera`
    - Input: samples {3600, 500}, {3700, 500}, {0, 5}, with CameraZ 3600.
    - Expect: 1 bucket, at 0.
  - `HoldsWithoutScores`
    - Input: a state with a plane at 3500; `UpdatePick(S, nullptr, 0, P)`.
    - Expect: returns true, and `S.Plane == 3500`.
  - `AdoptsFirstBest`
    - Input: empty state; scores {0:10, 3500:900}.
    - Expect: `S.Plane == 3500` after one call.
  - `SwitchNeedsMarginForFrames`
    - Input: plane 0; scores {0:100, 3500:160} for 9 frames, then a 10th.
    - Expect: the plane is still 0 after 9 frames and 3500 after the 10th.
    - Also: with 3500 at 140 (below ×1.5) for 20 frames, the plane never changes.
  - `MarginWaivedWhenCurrentHidden`
    - Input: plane 0; scores {3500:5} only, for 10 frames.
    - Expect: switches on frame 10.
  - `NoFlipFlopBetweenEqualBodies`
    - Input: plane 0; alternate frames {0:100, 3500:200} and {0:200, 3500:100} for 100 frames.
    - Expect: the plane stays 0.
  - `FadeOutSwitchFadeIn`
    - Input: plane 0 at fade 1; `StepFade(F, true, 3500, 16, 0.1, 0.5)` called repeatedly.
    - Expect: fade 0.8 after one step and plane still 0. After the 5th step, fade 0 and plane 3500. After the 10th, fade 1.
  - `ReversalMidFadeRampsBack`
    - Input: plane 0 at fade 1; two steps toward 3500 (fade 0.6), then a step with pick 0.
    - Expect: fade 0.8, plane 0, and the plane never switched.
  - `InstantWhenHalfTimeZero`
    - Input: one step toward 3500 with `HalfTime` 0.
    - Expect: plane 3500, fade 1. With half-time 0, both halves complete in the same call.
  - `ResetSkipsRamp`
    - Input: `ResetFade(F, true, 0)` mid-fade.
    - Expect: fade 1, plane 0.
  - `AdoptsFirstPickWithoutPlane`
    - Input: `ResetFade(F, false, 0)`, then a step toward 3500.
    - Expect: plane 3500, fade 1.

- [ ] **Step 2: Run** `powershell -File Tools\Tests\Run-WaterReflectionPlaneMathTest.ps1`. Expected: compile error (the header is missing).

- [ ] **Step 3: Implement `WaterReflectionPlaneMath.h`** with the interfaces above. All functions `inline`, with no engine or STL container dependencies.

- [ ] **Step 4: Run** the script again. Expected: `WaterReflectionPlaneMath: all tests passed`, exit 0.

- [ ] **Step 5: Commit**
```bash
git add TESReloaded/Core/WaterReflectionPlaneMath.h Tools/Tests/WaterReflectionPlaneMathTest.cpp Tools/Tests/Run-WaterReflectionPlaneMathTest.ps1
git commit -m "feat(Water): Reflection plane pick and fade logic with tests"
```

---

### Task 2: Measure visible water, pick, and publish the constant (no engine override yet)

**Files:**
- Create: `TESReloaded/Core/WaterReflectionPlane.h`, `TESReloaded/Core/WaterReflectionPlane.cpp`
- Modify:
  - `OblivionReloaded/OblivionReloaded.vcxproj` and `.vcxproj.filters`: add both files next to `OcclusionCulling.*`, then re-run `powershell -File Tools\GenerateCompileCommands.ps1`.
  - `TESReloaded/Core/RenderManager.h`: add a `bool isWaterSurface;` field to `NiD3DPixelShaderEx`, next to `isNearWater`.
  - `TESReloaded/Core/ShaderIOHook.cpp`: set it. True when the name is `WATER` followed by a digit, at any number (this covers LOD `WATER012+` and excludes `WATERHMAP*` and `WATERDISPLACE*`).
  - `TESReloaded/Core/ShaderManager.h` and `ShaderManager.cpp`: add `D3DXVECTOR4 reflectionPlane;` to the `Water` struct after `shorelineParams`, and map `"TESR_WaterReflectionPlane"` to it beside `TESR_WaterShorelineParams`.
  - `TESReloaded/Core/SettingManager.h` and `SettingManager.cpp`: add `bool WaterReflectionPlanePick;` and `float WaterReflectionFadeTime;` to `Main`, documented like their neighbours. Wire up the INI load (next to `WaterReflectionCullMinSize`), `SaveSettings`, `GetMenuSettings` and `SetMenuSetting`, applying the loader's clamp.
  - `TESReloaded/Core/GameMenuManager.cpp`: append `WaterReflectionPlanePick` to `BoolValues`.
  - `OblivionReloaded/OblivionReloaded.ini`: add the two settings under `WaterReflectionCullMinSize`.
  - `TESReloaded/Core/RenderHook.cpp`: add the calls listed below.
  - `TESReloaded/Core/SettingManager.cpp` (`TrackLoadGame`, Oblivion block): call `WaterReflectionPlane::Reset()` beside `GrassTrail::Reset()`.

**Interfaces** (all in `namespace WaterReflectionPlane`, Oblivion only):
- Consumes: Task 1's `WaterReflectionPlaneMath`.
- Produces:
  - `void BeginFrame()`
    - Called once per frame at main-scene start in `TrackRenderObject` (the `if (MainScenePass)` block, before `RenderObject`).
    - Evaluates release conditions and the setting.
    - Reads the previous slot's ready results into `DrawSample`s, then runs `ScoreHeights`, `UpdatePick` and `StepFade` with `dt = TheFrameRateManager->ElapsedTime` and `HalfTime = WaterReflectionFadeTime`.
    - Advances the 3-slot query ring.
    - Writes `ShaderConst.Water.reflectionPlane = (LastRenderedPlane, Fade, kHeightTolerance, enabled)`.
  - `void OnWaterDraw(float SurfaceHeight)`
    - Called after the engine's `SetupShaderPrograms` returns, for `PixelShader->isWaterSurface` draws when `!*kIsRenderingReflectionPass && (InMainScenePass || CurrentPass == PassNear)`.
    - Height is `WorldTransform->pos.z`.
    - Begins a pooled `D3DQUERYTYPE_OCCLUSION` query recorded with that height.
  - `void EndQuery()`
    - Ends the open query, if any.
    - Must be called at: the first line of `TrackSetupShaderPrograms` (before the mid-scene shadow apply and the shell water prep); the entry of `AccumulatorHook::TrackRenderSortedList`; right after every `RenderObject` call returns in `TrackRenderObject`; and the entry of `TrackReflectionPass`.
  - `void Reset()`
    - Releases all queries.
    - Clears the pick and the open query.
    - Marks the next `BeginFrame` as a re-engage: `ResetFade(F, HasRenderedPlane, LastRenderedPlane)`.
  - `bool OverrideActive()` and `float OverridePlane()`: used by Task 3. In this task `OverrideActive()` always returns false.
  - `void AfterReflectionPass(void* Owner)`: records `LastRenderedPlane = *(float*)((UInt8*)Owner + 0x44)` and `HasRenderedPlane = true`. Called after the original in `TrackReflectionPass`.
  - `float ReflectionPlaneHeight(float Fallback)`: the height the current or last reflection pass used, or `Fallback` before any pass has run.
- Re-engage detection inside `BeginFrame`:
  - Remember the last world key (`Player->GetWorldSpace()`, falling back to `Player->parentCell`, as in `OcclusionCulling.cpp`'s `CurrentWorldKey`).
  - Remember whether the frame was released.
  - Any transition from released to engaged, or a key change, calls `Reset()` logic.
  - Guard `Player`/`Tes` being NULL (memory `beginscene-pre-init-window`).
- Logging: when the picked plane or the rendered plane changes, write one line, `Logger::Log("[WaterPlane] pick %.0f -> %.0f (scores ...)")`, gated on `Develop.NearShellDebug`.

- [ ] **Step 1: Remove the temporary `[WaterDbg]` diagnostic from `RenderHook.cpp`.** This covers:
  - the statics and helpers above `TrackReflectionPass`;
  - the arm/flush code in `TrackRenderObject`;
  - the flush and log in `TrackSetupShaderPrograms`;
  - the reflection-pass begin/end lines.

  `grep -n "WaterDbg" TESReloaded/Core/RenderHook.cpp` should return nothing.
- [ ] **Step 2: Implement the module and wiring as specified above.** Keep `ShaderIOHook`'s `isNearWater` as it is.
- [ ] **Step 3: Build** with the AGENTS.md MSBuild command, through the PowerShell tool. Expected: `OblivionReloaded.vcxproj -> …\OblivionReloaded.dll` and no new warnings in the new files.
- [ ] **Step 4: Re-run Task 1's test script.** Expected: all tests pass.
- [ ] **Step 5: In-game check.** Ask the user to run with `Develop.NearShellDebug = 1` and walk across x = 32768 beside the z = 3500 lake. Expected log:
  - `[WaterPlane] pick … -> 3500` while the lake dominates the view;
  - no pick change when turning away and back;
  - no picks while in an interior.
  Watch the pixel counts in the score dump. A bucket at or near the full screen (3840×2160 ≈ 8.3M) for a small lake means a query bracketed an OR full-screen draw (Review Focus 1). Fix the `EndQuery` placement before going on.
- [ ] **Step 6: Commit**
```bash
git add TESReloaded/Core/WaterReflectionPlane.h TESReloaded/Core/WaterReflectionPlane.cpp OblivionReloaded/OblivionReloaded.vcxproj OblivionReloaded/OblivionReloaded.vcxproj.filters TESReloaded/Core/RenderManager.h TESReloaded/Core/ShaderIOHook.cpp TESReloaded/Core/ShaderManager.h TESReloaded/Core/ShaderManager.cpp TESReloaded/Core/SettingManager.h TESReloaded/Core/SettingManager.cpp TESReloaded/Core/GameMenuManager.cpp OblivionReloaded/OblivionReloaded.ini TESReloaded/Core/RenderHook.cpp
git commit -m "feat(Water): Measure visible water and pick the reflection plane"
```

---

### Task 3: Apply the plane to the engine and fix the cull

**Files:**
- Modify: `TESReloaded/Core/WaterReflectionPlane.cpp` and `.h`
- Modify: `TESReloaded/Core/RenderHook.cpp`
  - the hook install block near the existing `SafeWrite32(0x0049BFAF, …)` lines;
  - `TrackReflectionPass`;
  - `TrackWaterReflectionCull`.

**Interfaces:**
- Consumes: Task 2's `OverrideActive()`, `OverridePlane()`, `AfterReflectionPass(void*)` and `ReflectionPlaneHeight(float)`.
- Produces: `UInt32 __fastcall WaterReflectionPlane::TrackNearWaterCellLookup(void* PlayerRef, void* Edx, float Radius)`. It returns 0 while `OverrideActive()`, otherwise `ThisCall(0x0065E5E0, PlayerRef, Radius)`. Install it with `WriteRelCall(0x0049BFE8, (UInt32)&TrackNearWaterCellLookup)`, inside the Oblivion hook block.

- [ ] **Step 1: Make `OverrideActive()` real.** It is true when the setting is on, the frame is not released, and `FadeState.HasPlane` is set. `OverridePlane()` returns `FadeState.Plane`.
- [ ] **Step 2: In `TrackReflectionPass`,** before calling the original, write `*(float*)((UInt8*)this + 0x44) = WaterReflectionPlane::OverridePlane()` when `OverrideActive()`. Call `EndQuery()` first. Store `this` as the current owner, so that `ReflectionPlaneHeight` can read `[owner+0x44]` live during the pass. Call `AfterReflectionPass(this)` after it returns.
- [ ] **Step 3: In `TrackWaterReflectionCull`,** replace `ShaderConst.Water.waterSettings.x` with `WaterReflectionPlane::ReflectionPlaneHeight(TheShaderManager->ShaderConst.Water.waterSettings.x)`, whether or not the setting is on.
- [ ] **Step 4: Build.** Expected: success.
- [ ] **Step 5: In-game check.** Ask the user to repeat the lake walk with `NearShellDebug = 1`. Expected:
  - the lake keeps its real reflection on both sides of x = 32768;
  - `[WaterPlane]` shows the rendered plane at 3500 on both sides;
  - toggling `WaterReflectionPlanePick` off in the menu restores today's behaviour (the flip comes back);
  - toggling it on again re-engages without a ramp;
  - loading a save mid-fade shows no ramp.
- [ ] **Step 6: Commit**
```bash
git add TESReloaded/Core/WaterReflectionPlane.cpp TESReloaded/Core/WaterReflectionPlane.h TESReloaded/Core/RenderHook.cpp
git commit -m "feat(Water): Render the reflection about the visible water's plane"
```

---

### Task 4: Shader stand-in and fade

**Files:**
- Modify: `OblivionReloaded/Shaders/Water/WATER000.pso.hlsl`, `WATER001.pso.hlsl`, `WATER007.pso.hlsl`, `WATER012.pso.hlsl`. These are the only OR water shaders that sample `ReflectionMap`. `WATER015` is a stock disassembly that was not seen in the capture, so it is out of scope.

**Interfaces:**
- Consumes: `TESR_WaterReflectionPlane` (x = plane height, y = fade, z = tolerance, w = enabled) from Task 2. `TESR_CameraPosition` is already mapped.
- Registers: declare `float4 TESR_CameraPosition : register(c33);` and `float4 TESR_WaterReflectionPlane : register(c34);` in all four files. These shaders use up to c32 today (`TESR_DepthProjectionTransform` c29–c32), and `WATER012` up to c27.

- [ ] **Step 1: Edit each shader.** Directly after `reflection = tex2D(ReflectionMap, …)`:
  - `surfaceZ = TESR_CameraPosition.z - (-IN.texcoord_1.z)`. Use the unmodified texcoord value, not `eyepos.z` after the wave `+= height`.
  - `match = 1 - smoothstep(tol, 2 * tol, abs(surfaceZ - plane))`.
  - `weight = w > 0 ? match * fade : 1`.
  - `standIn = lerp(ReflectionColor, FogColor, eyeFog)`. Compute `eyeFog` before this point; it depends only on the eye height and `UVCoord.x`. Keep the later `reflection = lerp(reflection, FogColor, eyeFog)` as it is.
  - `reflection = lerp(standIn, reflection, weight)`.

  Everything downstream (Fresnel blend, sun strength, fog) then uses the blended value.
- [ ] **Step 2: Compile each with fxc** (memory `fxc-verify-shader-edits`):
  `& 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.22621.0\x86\fxc.exe' /T ps_3_0 /E main /Fo $env:TEMP\w.pso OblivionReloaded\Shaders\Water\WATER000.pso.hlsl`
  Expected: compiles, with no errors and no new warnings compared with HEAD. Compile HEAD's copy too, to attribute any warnings.
- [ ] **Step 3: In-game check** (`[Develop] CompileShaders = 1`).
  - At the measured spot with the plane on the lake, the lake shows real reflected terrain and sky.
  - The sea-level LOD water far away shows the flat stand-in.
  - Where two bodies at different heights are both in view, turn until the pick switches. Expected: one body fades to the stand-in, then the other fades in, each over about 0.5 s, with no pop and no repeat.
  - With `WaterReflectionPlanePick = 0`, the water looks as it does today.
- [ ] **Step 4: Commit**
```bash
git add OblivionReloaded/Shaders/Water/WATER000.pso.hlsl OblivionReloaded/Shaders/Water/WATER001.pso.hlsl OblivionReloaded/Shaders/Water/WATER007.pso.hlsl OblivionReloaded/Shaders/Water/WATER012.pso.hlsl
git commit -m "feat(Water): Fade mismatched water reflections to a stand-in"
```

---

### Task 5: Memory

**Files:**
- Modify: `memory/water-reflection-plane-height.md`. Add the module, `TESR_WaterReflectionPlane` c34 / `TESR_CameraPosition` c33 in the four shaders, the release rules, and the 0x49BFE8 thunk now installed.
- Modify: `memory/MEMORY.md`. Update that line's hook.

- [ ] **Step 1: Edit both files.** Record durable facts only, with no plan or spec references.
- [ ] **Step 2: Commit**
```bash
git add memory/water-reflection-plane-height.md memory/MEMORY.md
git commit -m "docs: water reflection plane override in memory"
```
