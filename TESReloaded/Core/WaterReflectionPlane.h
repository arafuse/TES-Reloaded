#pragma once

/// Chooses the height the water reflection map is mirrored about. Every water-surface draw of the
/// main scene (far pass and near shell, never the reflection pass) is wrapped in an occlusion query;
/// two frames later the visible pixels are summed per water height and the most visible height below
/// the camera is picked with hysteresis (WaterReflectionPlaneMath). The pick drives a fade whose plane
/// the reflection pass then mirrors about, in place of the engine's nearest-water-cell height, and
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

/// True while the pick overrides the engine's reflection plane: the setting is on, the frame is not
/// released and the fade has a plane. Never while a re-engage is pending.
bool OverrideActive();

/// The plane the override renders the reflection about; meaningful only while OverrideActive().
float OverridePlane();

/// Before the engine's reflection pass (NiRenderer_ReflectionPass 0x49BEF0, Owner = its this): marks
/// the pass as in progress and, while OverrideActive(), writes OverridePlane() to the stored plane
/// height [Owner+0x44] that the pass loads at 0x49BFC1.
void BeginReflectionPass(void* Owner);

/// Replaces the reflection pass's near-water cell lookup, sub_65E5E0(player, radius) called at
/// 0x49BFE8 (thiscall, one float stack argument). Returns NULL while OverrideActive(), so the pass
/// keeps the overridden [Owner+0x44] instead of the cell's water height; otherwise forwards unchanged.
UInt32 __fastcall TrackNearWaterCellLookup(void* PlayerRef, void* Edx, float Radius);

/// After the engine's reflection pass: ends the in-progress pass and records the height it mirrored
/// about, [Owner+0x44].
void AfterReflectionPass(void* Owner);

/// The height the reflection pass mirrors about: read live from [Owner+0x44] while a pass is in
/// progress, else the last pass's, or Fallback before any pass has run since the last Reset.
float ReflectionPlaneHeight(float Fallback);

}
