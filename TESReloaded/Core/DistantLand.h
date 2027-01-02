#pragma once

/// The distant (LOD) landscape under Tes->LODRoot, drawn with the shadow map shaders into maps that need
/// land outside the loaded cells. The same mesh also lies under the loaded cells, up to a few hundred
/// units off the real ground. Oblivion only; all functions run on the main thread.
namespace DistantLand {

	/// Finds the landscape pieces of this moment. They stay valid until the next call in the same frame.
	const std::vector<NiGeometry*>& Collect();

	/// Changes whenever a collected piece is loaded, unloaded or replaced, or becomes drawable: right after
	/// a load, some pieces have neither buffers nor vertices yet.
	UInt32 Fingerprint();

	/// Draws the collected pieces relative to Center, lowered by Sink units, and returns how many could be
	/// drawn. The caller binds the target, the shadow map shaders and the view-projection matrix.
	UInt32 Draw(IDirect3DDevice9* Device, const float Center[3], float Sink);

}
