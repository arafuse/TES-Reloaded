#pragma once

/// A bark pixel shader that stands in for a stock one on SpeedTree branch draws.
struct BarkShader {
	ShaderRecord*			Prog;
	IDirect3DPixelShader9*	Handle;
	const char*				Name;
	bool					WritesRelief;	///< Outputs the POM shadow side channel on COLOR1
};

/// Parallax and shadow relief on SpeedTree bark, from the height in the bark diffuse's alpha. The stock
/// branch passes use pixel shaders shared with actors and statics, so branch draws get their own
/// (POM/BARK*.pso) swapped in per draw. Follows the POM shader setting. Oblivion only.
namespace BarkParallax {

	/// Loads the bark pixel shaders, all or none. Call once, after any shader compilation.
	void Load();

	/// The bark shader that replaces PixelShader for this draw, or NULL to draw it unchanged.
	const BarkShader* ForDraw(const NiD3DVertexShaderEx* VertexShader, const NiD3DPixelShaderEx* PixelShader);

	/// Binds one tree's bark height map (pixel s12) and its constants (c42). Call for every tree of a
	/// batch, in every pass: the highlight passes bind no diffuse map of their own.
	void BindTree(NiGeometry* Geometry);

}
