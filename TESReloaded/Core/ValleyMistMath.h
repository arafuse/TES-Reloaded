#pragma once

#include <cmath>

/// Engine-free rules for the mist in valleys (ValleyMist.cpp). ValleyMist.fx.hlsl and ValleyMistMap.fx.hlsl
/// repeat the map rules on the GPU. Proven by Tools/Tests/ValleyMistMathTest.cpp.
namespace ValleyMistMath {

	/// Half the side of the map around the player, in game units.
	static const float kRadius = 80000.0f;

	/// Side of the map of the land as drawn, in texels.
	static const int kGroundSize = 512;

	/// Side of the map of mist heights made from it, in texels.
	static const int kMapSize = 128;

	/// Size of a mist map texel in game units.
	static const float kTexel = 1250.0f;

	/// How far below its surroundings the mist ends.
	static const float kTopMargin = 500.0f;

	/// How far above the valley floor the mist may reach.
	static const float kMaxDepth = 2000.0f;

	/// Height that stands for "no land here" in the mist map.
	static const float kNoLand = -60000.0f;

	/// World coordinate moved to the nearest point of the fixed map grid.
	inline float SnapToGrid(float World) { return std::floor(World / kTexel + 0.5f) * kTexel; }

	/// Height at which the mist ends, from the average height of the wider area and its smoothed lowest ground.
	inline float MistTop(float Surroundings, float Floor) { return std::fmin(Surroundings - kTopMargin, Floor + kMaxDepth); }

	/// Mist density at height Z, 0 to 1: nothing at the top, full at the floor.
	inline float LayerDensity(float Z, float Top, float Floor) {
		if (Top <= Floor) return 0.0f;
		return std::fmin(std::fmax((Top - Z) / (Top - Floor), 0.0f), 1.0f);
	}

	/// Mist strength at a distance from the map's centre, given as a share of kRadius.
	inline float EdgeFade(float DistanceShare) {
		return std::fmin(std::fmax((1.0f - DistanceShare) / 0.2f, 0.0f), 1.0f);
	}

}
