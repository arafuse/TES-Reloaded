#pragma once

#include <algorithm>
#include <cmath>

/// Engine-free depth encoding of the near shell (RenderManager's second main-scene pass), kept apart so
/// Tools/Tests/NearShellMathTest.cpp can prove the shell meets the far pass without a crack.
///
/// The shell rasterises with clip z = viewZ - n, so z/w stays below 1 at any distance and the depth
/// clear, not a far plane, ends it just past the boundary M. A row ending at M needs Row33 = M / (M - n):
/// z and w then round separately in the vertex shader. Land vertices hold absolute heights, so on high
/// ground (~25000) that is an error of ~1000 depth steps per vertex at M, which pushed whole triangles
/// off the far plane and left a dark line neither pass drew. With Row33 = 1 both round alike.
namespace NearShellMath {

	/// The z row of a D3D projection whose w row is (0, 0, 1, 0): clip z = Row33 * viewZ + Row43.
	struct DepthRow { float Row33, Row43; };

	/// One D24 depth step, which is also the spacing of 32-bit floats in [0.5, 1).
	static constexpr double DepthStep = 1.0 / 16777216.0;

	/// How the shell writes, clears and decodes its depth.
	struct ShellDepth {
		float		Near;		///< The shell's near plane: the camera's, snapped down to 1/64 unit.
		float		Far;		///< View depth of ClearDepth, just past the boundary.
		float		ClearDepth;	///< The depth clear. Reads back from a D24 buffer as exactly this value while Far >= 2 * Near, never below it otherwise.
		float		CoveredMax;	///< Coverage threshold of the depth flatten: 16 steps below ClearDepth.
		DepthRow	Raster;		///< Row the shell draws with.
		DepthRow	Clipped;	///< Row ending at Far, for draws without a depth test, which the clear cannot stop.
		DepthRow	Decode;		///< Finite equivalent of Raster for shaders, which derive a far plane from Row33 - 1.
		float		DecodeFar;	///< The far plane Decode encodes.
	};

	/// Depth row of the range [Near, Far], as SetupSceneCamera writes it.
	inline DepthRow FiniteRow(float Near, float Far) {
		float InvFmN = 1.0f / (Far - Near);
		return { Far * InvFmN, -(Near * Far * InvFmN) };
	}

	/// The shell's encoding for a camera near plane and the boundary M. Needs 0 < Near < Boundary.
	inline ShellDepth ComputeShellDepth(float Near, float Boundary) {
		ShellDepth S;
		// 1/64 unit is exact at any coordinate a worldspace reaches, so subtracting it never rounds.
		float Snapped = std::floor(Near * 64.0f) / 64.0f;
		S.Near = Snapped > 0.0f ? Snapped : Near;

		// The far pass clips to ~0.01 units of M, and the shell's own rounding needs up to ~100 steps.
		double n = S.Near, M = Boundary;
		double Overlap = (std::min)((std::max)(0.02, 128.0 * DepthStep * M * M / n), 0.01 * M);
		double Clear = std::floor((1.0 - n / (M + Overlap)) / DepthStep) * DepthStep;
		S.ClearDepth = (float)Clear;
		S.CoveredMax = (float)(Clear - 16.0 * DepthStep);
		S.Far = (float)(n / (1.0 - Clear));

		S.Raster = { 1.0f, -S.Near };
		S.Clipped = FiniteRow(S.Near, S.Far);
		S.DecodeFar = S.Near * 1048576.0f;
		S.Decode = FiniteRow(S.Near, S.DecodeFar);
		return S;
	}

}
