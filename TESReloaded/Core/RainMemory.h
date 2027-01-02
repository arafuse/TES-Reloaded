#pragma once

#include <cmath>

/// Memory of the last rain as stored in the co-save record 'RAIN' v1. Change its layout only with a new
/// record version.
struct RainState {
	double LastRainHours;	///< game hours since the start of the game when it last rained
	float Wetness;			///< how much it had rained by then, 0 to 1
	unsigned int Reserved;	///< 0
};

/// Remembers in game time when and how much it last rained, so waiting and sleeping count. Engine-free;
/// proven by Tools/Tests/RainMemoryTest.cpp.
class RainMemory {
public:
	/// Records the weather at a game time in hours. Call once per frame outdoors. Time since the last call counts
	/// as rain only if it was raining then too.
	void Update(double GameHours, bool Raining) {
		if (Started && IsDayJump(GameHours)) return;
		SameJumps = 0;
		double Passed = Started ? GameHours - Now : 0.0;
		if (GameHours < LastRain) Forget();
		if (Raining) {
			float Wet = (WasRaining && Passed > 0.0 ? (float)(Passed / kSoakHours) : 0.0f) + (WasRaining ? Wetness : GlowAt(GameHours));
			Wetness = std::fmin(Wet, 1.0f);
			LastRain = GameHours;
		}
		WasRaining = Raining;
		Now = GameHours;
		Started = true;
	}

	/// How much the light still glows after the rain, 0 to 1.
	float Glow() const { return GlowAt(Now); }

	/// Whether it rained at or after a game time in hours.
	bool RainedSince(double GameHours) const { return LastRain >= GameHours && Wetness > 0.0f; }

	RainState Save() const { return { LastRain, Wetness, 0 }; }

	/// Takes over a saved memory; NULL or an unusable one means it has not rained.
	void Load(const RainState* State) {
		Forget();
		Started = WasRaining = false;
		SameJumps = 0;
		if (!State || !std::isfinite(State->LastRainHours) || !(State->Wetness > 0.0f)) return;
		LastRain = Now = State->LastRainHours;
		Wetness = std::fmin(State->Wetness, 1.0f);
	}

private:
	static constexpr double kSoakHours = 0.5;
	static constexpr double kGlowHours = 2.0;
	static constexpr double kNever = -1.0e9;

	void Forget() { LastRain = kNever; Wetness = 0.0f; }

	float GlowAt(double Hours) const {
		double Share = std::fmin(std::fmax((Hours - LastRain) / kGlowHours, 0.0), 1.0);
		return Wetness * (float)(1.0 - Share * Share * (3.0 - 2.0 * Share));
	}

	/// The day and the hour are separate values, so around midnight the clock can be a day off for a frame.
	/// A jump of a day counts only once it has lasted for three updates.
	bool IsDayJump(double GameHours) {
		if (std::fabs(std::fabs(GameHours - Now) - 24.0) >= 0.1) return false;
		return ++SameJumps < 3;
	}

	double Now = 0.0;
	double LastRain = kNever;
	float Wetness = 0.0f;
	int SameJumps = 0;
	bool Started = false;
	bool WasRaining = false;
};

/// The rain memory of the running game, kept by ShaderManager and the co-save.
RainMemory& TheRainMemory();

/// Share of the glow that the light allows, 0 to 1: full with the sun up (DayPercent 1), by the phase of the
/// moon at night, and none in a sky without either. FullMoon is the coefficient of a full moon.
inline float LightShare(bool Sun, bool Moon, float DayPercent, float MoonPhaseCoeff, float FullMoon) {
	float Day = Sun ? 1.0f : 0.0f;
	float Night = Moon && FullMoon > 0.0f ? std::fmin(std::fmax(MoonPhaseCoeff / FullMoon, 0.0f), 1.0f) : 0.0f;
	return Night + (Day - Night) * DayPercent;
}

/// Factor for the colours of haze and light shafts after rain; 1 = unchanged.
inline float GlowFactor(float Glow, float WeatherShare, float LightShare, float Setting) {
	return 1.0f + 0.6f * Glow * WeatherShare * LightShare * Setting;
}
