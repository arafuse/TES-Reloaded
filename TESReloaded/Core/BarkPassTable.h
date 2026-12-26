#pragma once
#include <cstring>

/// SpeedTree branch passes whose shared pixel shader is replaced by a bark parallax one. Engine-free, so
/// Tools/Tests can build it.
enum BarkPass {
	BarkPass_None = -1,
	BarkPass_SunBase,
	BarkPass_PointBase,
	BarkPass_SpecBase,
	BarkPass_SunHighlight,
	BarkPass_PointHighlight,
	BarkPass_Count,
};

/// One replaced pass: the stock shader pair that identifies it and the pixel shader that replaces it.
struct BarkPassEntry {
	const char*	VertexShader;
	const char*	PixelShader;
	const char*	BarkShader;
	bool		WritesRelief;	///< A base pass, whose COLOR1 goes to TESR_POMDepthBuffer
};

/// Indexed by BarkPass.
static const BarkPassEntry BarkPassTable[BarkPass_Count] = {
	{ "STB2005.vso", "SLS2003.pso", "BARK2003.pso", true },
	{ "STB2007.vso", "SLS2012.pso", "BARK2012.pso", true },
	{ "STB2009.vso", "SLS2018.pso", "BARK2018.pso", true },
	{ "STB2015.vso", "SLS2039.pso", "BARK2039.pso", false },
	{ "STB2016.vso", "SLS2041.pso", "BARK2041.pso", false },
};

/// The pass a stock vertex or pixel shader belongs to. The pixel shaders are shared with other objects,
/// so a draw is a bark pass only when both of its shaders give the same one.
inline BarkPass BarkPassForShader(const char* Name) {
	if (!Name) return BarkPass_None;
	for (int i = 0; i < BarkPass_Count; i++)
		if (!std::strcmp(Name, BarkPassTable[i].VertexShader) || !std::strcmp(Name, BarkPassTable[i].PixelShader)) return (BarkPass)i;
	return BarkPass_None;
}

/// File name of the replacement pixel shader. Pass must not be BarkPass_None.
inline const char* BarkShaderName(BarkPass Pass) { return BarkPassTable[Pass].BarkShader; }

/// True if the replacement writes the shadow relief side channel on COLOR1.
inline bool BarkPassWritesRelief(BarkPass Pass) { return Pass != BarkPass_None && BarkPassTable[Pass].WritesRelief; }
