#pragma once

#include <cmath>
#include <cstring>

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

	/// Side of the repeating noise tile, in noise cells and in texels.
	static const int kNoiseCells = 32;
	static const int kNoiseSize = 256;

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

	/// Evenly spread number from 0 to 1 for a pair of whole numbers; always the same for the same pair.
	inline float Hash01(unsigned int A, unsigned int B) {
		unsigned int Hash = A * 0x9E3779B1u ^ B * 0x85EBCA77u;
		Hash = (Hash ^ Hash >> 16) * 0x85EBCA6Bu;
		Hash = (Hash ^ Hash >> 13) * 0xC2B2AE35u;
		Hash ^= Hash >> 16;
		return (float)(Hash >> 8) / 16777216.0f;
	}

	/// Part of the noise that comes from one corner of a cell, at an offset from that corner.
	inline float CornerNoise(int CellX, int CellY, float X, float Y) {
		float Angle = 6.2831853f * Hash01((unsigned int)(CellX % kNoiseCells), (unsigned int)(CellY % kNoiseCells));
		return std::cos(Angle) * X + std::sin(Angle) * Y;
	}

	/// Gradient noise of about -1 to 1 that repeats every kNoiseCells. X and Y are in cells, from 0 up.
	inline float TileNoise(float X, float Y) {
		int CellX = (int)X, CellY = (int)Y;
		float InX = X - CellX, InY = Y - CellY;
		float BlendX = InX * InX * (3.0f - 2.0f * InX), BlendY = InY * InY * (3.0f - 2.0f * InY);
		float Low = CornerNoise(CellX, CellY, InX, InY) * (1.0f - BlendX) + CornerNoise(CellX + 1, CellY, InX - 1.0f, InY) * BlendX;
		float High = CornerNoise(CellX, CellY + 1, InX, InY - 1.0f) * (1.0f - BlendX) + CornerNoise(CellX + 1, CellY + 1, InX - 1.0f, InY - 1.0f) * BlendX;
		return (Low * (1.0f - BlendY) + High * BlendY) / 0.7f;
	}

	/// Hours before sunrise over which the mist builds.
	static const float kBuildHours = 2.0f;

	/// Hours after sunrise by which the mist is gone.
	static const float kClearHours = 1.0f;

	/// 0 at From, 1 at To, smooth in between; From must be below To.
	inline float SmoothRamp(float From, float To, float X) {
		float T = std::fmin(std::fmax((X - From) / (To - From), 0.0f), 1.0f);
		return T * T * (3.0f - 2.0f * T);
	}

	/// Share of the mist at an hour of the day: all of it from the start to the middle of sunrise.
	inline float TimeFactor(float Hour, float SunriseBegin, float SunriseEnd) {
		float Middle = (SunriseBegin + SunriseEnd) * 0.5f;
		return SmoothRamp(SunriseBegin - kBuildHours, SunriseBegin, Hour) * (1.0f - SmoothRamp(Middle, SunriseEnd + kClearHours, Hour));
	}

	/// How misty the morning of a day is in a world: none on about one in four, otherwise 0.4 to 1, and 0.9 to
	/// 1.5 after a wet night. Always the same for the same day and world.
	inline float DayFactor(int Day, unsigned int World, bool WetNight) {
		float Random = Hash01((unsigned int)Day, World);
		float Value = Random < 0.25f ? 0.0f : 0.4f + 0.6f * (Random - 0.25f) / 0.75f;
		return WetNight ? std::fmax(Value, 0.6f) * 1.5f : Value;
	}

	/// Remembers whether the night was wet. The answer changes only while no mist is possible, so that rain
	/// starting on a misty morning does not thicken the mist.
	class WetNightMemory {
	public:
		/// Takes this frame's time and weather factors and whether it has rained since the evening.
		bool Update(int Today, float Time, float Weather, bool Rained) {
			if (Today != Day || Time <= 0.0f || Weather <= 0.0f) Wet = Rained;
			Day = Today;
			return Wet;
		}

		/// Forgets the answer, for a loaded or a new game.
		void Reset() { Day = -1; }

	private:
		int Day = -1;
		bool Wet = false;
	};

	/// Share of the mist that a wind speed of 0 to 1 leaves.
	inline float WindFactor(float Speed) { return 1.0f - SmoothRamp(0.3f, 0.7f, Speed); }

	/// 1 for the basic weathers in which mist forms, else 0.
	inline float WeatherFactor(const char* BasicWeather) {
		return !std::strcmp(BasicWeather, "Clear") || !std::strcmp(BasicWeather, "Cloudy") || !std::strcmp(BasicWeather, "Fog") ? 1.0f : 0.0f;
	}

}
