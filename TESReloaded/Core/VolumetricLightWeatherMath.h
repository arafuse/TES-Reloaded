#pragma once

#include <cmath>
#include <cstring>

/// VolumetricLight settings of one weather: a section of VolumetricLight.ini, or worked out from a basic
/// weather by VolumetricLightWeatherMath::Derive. The defaults give no light and are safe to use.
struct SettingsVolumetricLightStruct {
	float baseSunriseR = 0.0f;
	float baseSunriseG = 0.0f;
	float baseSunriseB = 0.0f;
	float baseMiddayR = 0.0f;
	float baseMiddayG = 0.0f;
	float baseMiddayB = 0.0f;
	float baseSunsetR = 0.0f;
	float baseSunsetG = 0.0f;
	float baseSunsetB = 0.0f;
	float baseNightR = 0.0f;
	float baseNightG = 0.0f;
	float baseNightB = 0.0f;
	float baseDistance = 5000.0f;

	float accumSunriseR = 0.0f;
	float accumSunriseG = 0.0f;
	float accumSunriseB = 0.0f;
	float accumMiddayR = 0.0f;
	float accumMiddayG = 0.0f;
	float accumMiddayB = 0.0f;
	float accumSunsetR = 0.0f;
	float accumSunsetG = 0.0f;
	float accumSunsetB = 0.0f;
	float accumNightR = 0.0f;
	float accumNightG = 0.0f;
	float accumNightB = 0.0f;
	float accumDistanceMax = 2001.0f;
	float accumDistanceMin = 2000.0f;
	float accumHeightMax = 80000.0f;
	float accumHeightMin = 2500.0f;
	float accumCutOff = 8500.0f;

	float fogPower = 1.0f;
	float sunScatterR = 0.0f;
	float sunScatterB = 0.0f;
	float sunScatterG = 0.0f;

	float blurDistance = 999999.0f;
	float randomizer = 1.0f;
	float animatedFogToggle = 1.0f;
};

/// Engine-free rules for the VolumetricLight effect: which basic weather a weather without an INI section
/// borrows from, how it is tinted, and what a sky without a sun or moon leaves of the effect. Proven by
/// Tools/Tests/VolumetricLightWeatherMathTest.cpp.
namespace VolumetricLightWeatherMath {

	/// Thunder frequency bytes below this count as a thunderstorm (lower = more often, 255 = none).
	static const int kThunderLimit = 215;

	/// Day fog that ends within this distance, in game units, counts as foggy weather.
	static const float kFogLimit = 13000.0f;

	/// Brightest channel a tinted colour may have.
	static const float kColorLimit = 1.5f;

	/// Index of a colour in WeatherLook; same order as TESWeather::eTime_*.
	enum TimeOfDay { Sunrise, Midday, Sunset, Night };

	/// What the rules need to know about a weather.
	struct WeatherLook {
		unsigned char Type;				///< TESWeather::WeatherType
		unsigned char ThunderFrequency;	///< lower = more often, 255 = none
		unsigned char SunGlare;
		float FogDayFar;
		float Sunlight[4][3];			///< by TimeOfDay, any scale
		float Fog[4][3];				///< by TimeOfDay, any scale
	};

	/// Name of the INI section of the basic weather closest to Look.
	inline const char* MatchBasicWeather(const WeatherLook& Look) {
		const int TypeNone = 0, TypePleasant = 1, TypeRainy = 4, TypeSnow = 8;
		bool Thunder = Look.ThunderFrequency < kThunderLimit;

		if (Look.Type == TypeSnow) return "Snow";
		if (Look.Type == TypeRainy) return Thunder ? "Thunderstorm" : "Rain";
		if (Look.FogDayFar > 0.0f && Look.FogDayFar <= kFogLimit) return "Fog";
		if (Look.Type == TypeNone && Thunder) return "Thunderstorm";
		if (Look.SunGlare == 0) return "Overcast";
		if (Look.Type == TypePleasant || (Look.Type == TypeNone && Look.SunGlare > 200)) return "Clear";
		return "Cloudy";
	}

	inline float MaxChannel(const float C[3]) { return std::fmax(C[0], std::fmax(C[1], C[2])); }

	inline float Luminance(const float C[3]) { return 0.2126f * C[0] + 0.7152f * C[1] + 0.0722f * C[2]; }

	/// Gives Basic's brightness the hue halfway between Sunlight and Fog. A black one of the two is ignored;
	/// with both black, Out is Basic.
	inline void TintColor(const float Basic[3], const float Sunlight[3], const float Fog[3], float Out[3]) {
		float SunMax = MaxChannel(Sunlight), FogMax = MaxChannel(Fog);
		float Hue[3];
		for (int i = 0; i < 3; i++)
			Hue[i] = (SunMax > 0.0f ? Sunlight[i] / SunMax : 0.0f) + (FogMax > 0.0f ? Fog[i] / FogMax : 0.0f);
		float HueMax = MaxChannel(Hue);
		float Scale = HueMax > 0.0f ? std::fmin(Luminance(Basic) / Luminance(Hue), kColorLimit / HueMax) : 0.0f;
		for (int i = 0; i < 3; i++)
			Out[i] = HueMax > 0.0f ? Hue[i] * Scale : Basic[i];
	}

	/// Settings for a weather without its own section: Basic, in the weather's own colours.
	inline SettingsVolumetricLightStruct Derive(const SettingsVolumetricLightStruct& Basic, const WeatherLook& Look) {
		SettingsVolumetricLightStruct S = Basic;
		auto Tint = [&Look](float& R, float& G, float& B, TimeOfDay Time) {
			const float In[3] = { R, G, B };
			float Out[3];
			TintColor(In, Look.Sunlight[Time], Look.Fog[Time], Out);
			R = Out[0]; G = Out[1]; B = Out[2];
		};
		Tint(S.baseSunriseR, S.baseSunriseG, S.baseSunriseB, Sunrise);
		Tint(S.baseMiddayR, S.baseMiddayG, S.baseMiddayB, Midday);
		Tint(S.baseSunsetR, S.baseSunsetG, S.baseSunsetB, Sunset);
		Tint(S.baseNightR, S.baseNightG, S.baseNightB, Night);
		Tint(S.accumSunriseR, S.accumSunriseG, S.accumSunriseB, Sunrise);
		Tint(S.accumMiddayR, S.accumMiddayG, S.accumMiddayB, Midday);
		Tint(S.accumSunsetR, S.accumSunsetG, S.accumSunsetB, Sunset);
		Tint(S.accumNightR, S.accumNightG, S.accumNightB, Night);
		Tint(S.sunScatterR, S.sunScatterG, S.sunScatterB, Midday);
		return S;
	}

	/// Whether a climate's sun texture shows a sun. The Oblivion realm uses Sky\Void.dds or none at all.
	inline bool HasSun(const char* SunTexture) {
		if (!SunTexture || !*SunTexture) return false;
		const char* Name = SunTexture;
		for (const char* c = SunTexture; *c; c++)
			if (*c == '\\' || *c == '/') Name = c + 1;
		return _stricmp(Name, "Void.dds") != 0;
	}

	/// Whether a climate's moon flags (TESClimate::phaseLength) show Masser, the moon that casts shadows.
	inline bool HasMasser(unsigned char ClimateMoonFlags) { return (ClimateMoonFlags & 0x80) != 0; }

	/// Strength of the light shafts, 0 to 1: they need the sun by day (DayPercent 1) and the moon at night.
	inline float ShaftFactor(bool Sun, bool Moon, float DayPercent) {
		float Day = Sun ? 1.0f : 0.0f, Dark = Moon ? 1.0f : 0.0f;
		return Dark + (Day - Dark) * DayPercent;
	}

	/// Strength of the mist at night: gone while the moon gives no light, but untouched in a world without one.
	inline float NightMistFactor(bool Moon, float MoonPhaseCoeff) { return Moon && MoonPhaseCoeff == 0.0f ? 0.0f : 1.0f; }

	/// Share of the day values (1 = day, 0 = night). Without a moon the engine holds DayPercent at Darkness
	/// through dusk and then cuts to 0, so it is stretched to arrive there at 0.
	inline float NightBlend(bool Moon, float DayPercent, float Darkness) {
		if (Moon || Darkness >= 1.0f) return DayPercent;
		return std::fmax(DayPercent - Darkness, 0.0f) / (1.0f - Darkness);
	}

	/// Factor for the colours the shader multiplies by the light strength LightDirW, which can step when the
	/// weather or the light changes: with it, the product follows Eased instead. In a world without a moon the
	/// product ignores LightDirW altogether, because the mist has no light to follow there.
	inline float LightScale(bool Moon, float Eased, float LightDirW) {
		const float Smallest = 0.05f;
		if (!Moon) return 1.0f / std::fmax(LightDirW, Smallest);
		return LightDirW > Smallest ? Eased / LightDirW : 1.0f;
	}

	/// Eases N values towards their targets, so that no change shows as a step. Every change takes about the
	/// fade time, starts gently and carries on from what is shown if the target changes again midway.
	template <int N> class StateTransition {
	public:
		/// Whether the next Advance takes its targets at once.
		bool IsNew() const { return New; }

		/// Makes the next Advance take its targets at once, for a place that has nothing to ease from.
		void Reset() { New = true; }

		/// Replaces the targets in Values by what to show, Seconds after the last call. 99% of a change is
		/// done after FadeTime seconds; 0 = at once.
		void Advance(float (&Values)[N], double Seconds, float FadeTime) {
			const double SettleRate = 6.64;
			bool Snap = New || FadeTime <= 0.0f;
			double Rate = Snap ? 0.0 : SettleRate / FadeTime;
			double Decay = std::exp(-Rate * Seconds);
			for (int i = 0; i < N; i++) {
				double Offset = Snap ? 0.0 : Shown[i] - Values[i];
				double Push = Speed[i] + Rate * Offset;
				double Next = (Offset + Push * Seconds) * Decay;
				bool Passed = Next * Offset < 0.0;
				Speed[i] = Snap || Passed ? 0.0 : (Speed[i] - Rate * Push * Seconds) * Decay;
				Shown[i] = Snap || Passed ? Values[i] : Values[i] + Next;
				Values[i] = (float)Shown[i];
			}
			New = false;
		}

	private:
		double Shown[N] = {};
		double Speed[N] = {};
		bool New = true;
	};

	/// Makes S the same at all hours, for a world without sun and moon: midday colours, no sky glow, and the
	/// haze at the average strength it has by day (1 / pi), because there is no light to give it a direction.
	/// Use it with the night blend at 0, where the shader adds the haze evenly.
	inline void MakeUnlit(SettingsVolumetricLightStruct& S) {
		const float HazeAverage = 0.31830989f;
		S.baseSunriseR = S.baseSunsetR = S.baseNightR = S.baseMiddayR = S.baseMiddayR * HazeAverage;
		S.baseSunriseG = S.baseSunsetG = S.baseNightG = S.baseMiddayG = S.baseMiddayG * HazeAverage;
		S.baseSunriseB = S.baseSunsetB = S.baseNightB = S.baseMiddayB = S.baseMiddayB * HazeAverage;
		S.accumSunriseR = S.accumSunsetR = S.accumNightR = S.accumMiddayR;
		S.accumSunriseG = S.accumSunsetG = S.accumNightG = S.accumMiddayG;
		S.accumSunriseB = S.accumSunsetB = S.accumNightB = S.accumMiddayB;
		S.sunScatterR = S.sunScatterG = S.sunScatterB = 0.0f;
	}

	/// A whole number from the INI that is safe to divide by.
	inline int PositiveDivisor(float Value) { return Value >= 1.0f ? (int)Value : 1; }
}
