#pragma once

/// Mist that fills valleys around sunrise. The distant land is drawn from above into a small map of where
/// mist ends and where the valley floor lies; rules in ValleyMistMath.h. Oblivion only; all functions run on
/// the main thread.
namespace ValleyMist {

	/// Creates the maps. From the ShadowManager constructor, before any effect resolves its samplers. A
	/// failure is logged and leaves the mist off.
	void Create(IDirect3DDevice9* Device);

	/// The mist map: x = height at which the mist ends, y = valley floor. NULL when it could not be created.
	IDirect3DTexture9* Texture();

	/// The mist map as it was before the last redraw, for blending.
	IDirect3DTexture9* PreviousTexture();

	/// Repeating noise that breaks up the density of the mist; one channel, about -1 to 1.
	IDirect3DTexture9* NoiseTexture();

	/// Draws the map again if the player or the loaded land has changed enough; does nothing while there is no
	/// mist. During the shadow passes, in exteriors. Leaves one of its maps bound as the render target.
	void UpdateMap(IDirect3DDevice9* Device);

	/// Works out this frame's mist strength and colours and eases them like the haze. Main thread, once per
	/// frame, after the weather's fog and sun colours and ShadowLightDir are known.
	void UpdateConstants(ShaderConstants& ShaderConst);

	/// Forgets what is remembered about the current morning. When a game is loaded or started.
	void ResetMorning();

	/// Whether there is mist to draw: some strength, and a map.
	bool Visible();

}
