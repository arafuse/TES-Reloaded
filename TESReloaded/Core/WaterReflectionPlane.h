#pragma once

/// Chooses the height the water reflection map is mirrored about. Every water-surface draw of the
/// main scene (far pass and near shell, never the reflection pass) is wrapped in an occlusion query;
/// two frames later the visible pixels are summed per water height and the most visible height below
/// the camera is picked with hysteresis (WaterReflectionPlaneMath). The pick drives a fade, and
/// TESR_WaterReflectionPlane = (rendered plane, fade, match tolerance, enabled) tells the water
/// shaders which surfaces match the reflection. Oblivion only; inert while [Main]
/// WaterReflectionPlanePick is 0. All functions run on the main thread, from RenderHook and the
/// game-load hook.
namespace WaterReflectionPlane {

/// Once per frame at main-scene start, before the far pass: evaluates the release conditions
/// (setting off, interior, camera underwater, world change), reads the query results issued two
/// frames ago (a slot with any result not ready is skipped and the pick holds), updates the pick and
/// the fade, advances the query ring and writes the shader constant.
void BeginFrame();

/// After the engine's SetupShaderPrograms for a main-scene water-surface draw: begins an occlusion
/// query for that draw, keyed by its world surface height.
void OnWaterDraw(float SurfaceHeight);

/// Ends the open query, if any. Called before anything else can draw after a water draw: at every
/// SetupShaderPrograms entry, the sorted-list draw, the end of each RenderObject and the reflection pass.
void EndQuery();

/// Releases every query, clears the pick and the rendered plane, and leaves a re-engage pending: no
/// override and w = 0 until the first BeginFrame after a reflection pass has recorded a fresh engine
/// plane, which restarts the fade at full visibility on it. For a loaded save, and internally on
/// every release-to-engaged transition (world change, leaving an interior or water, setting on).
void Reset();

/// True while the pick overrides the engine's reflection plane; never while a re-engage is pending.
/// Always false until the override exists.
bool OverrideActive();

/// The plane the override renders the reflection about; meaningful only while OverrideActive().
float OverridePlane();

/// After the engine's reflection pass: records the height it mirrored about, [Owner+0x44].
void AfterReflectionPass(void* Owner);

/// The height the current or last reflection pass mirrored about, or Fallback before any pass has run
/// since the last Reset.
float ReflectionPlaneHeight(float Fallback);

}
