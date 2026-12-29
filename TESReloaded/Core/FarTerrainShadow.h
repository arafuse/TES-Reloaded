#pragma once

/// Far-terrain shadow map: the distant (LOD) landscape as seen from the sun or moon, so that mountains
/// outside the loaded cells block the light. The other sun maps hold only loaded objects and reach about
/// two cells. Read by the VolumetricLight effect through TESR_FarTerrainShadowMap,
/// TESR_FarTerrainShadowTransform and TESR_FarTerrainShadowData. Configured by [FarTerrain] in
/// Shadows.ini. Oblivion only; all functions run on the main thread.
namespace FarTerrainShadow {

	/// Creates the map unless [FarTerrain] ShadowMapSize is 0, and publishes "no shadow". From the
	/// ShadowManager constructor, before any effect resolves its samplers.
	void Create(IDirect3DDevice9* Device);

	/// The map, or NULL when it is off.
	IDirect3DTexture9* Texture();

	/// Draws the map again if the light, the player or the loaded landscape has changed enough, and
	/// publishes its constants. Leaves the map bound as the render target, like the other shadow passes.
	void Update(IDirect3DDevice9* Device);

	/// Publishes "no shadow" for frames in which the sun maps are not drawn.
	void Disable();

}
