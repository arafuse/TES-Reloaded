#include "VolumetricLightWeatherMath.h"
#include <cstdio>
#include <cstring>
#include <cmath>

using namespace VolumetricLightWeatherMath;

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

static void CheckMatch(int Type, int Thunder, int Glare, float FogDayFar, const char* Expected) {
	WeatherLook Look = {};
	Look.Type = (unsigned char)Type;
	Look.ThunderFrequency = (unsigned char)Thunder;
	Look.SunGlare = (unsigned char)Glare;
	Look.FogDayFar = FogDayFar;
	const char* Section = MatchBasicWeather(Look);
	if (std::strcmp(Section, Expected)) {
		std::printf("type %d, thunder %d, glare %d, fog %g: got %s, expected %s\n", Type, Thunder, Glare, FogDayFar, Section, Expected);
		++Failures;
	}
}

static void CheckColor(const float Got[3], float R, float G, float B, double Eps) {
	CHECK_NEAR(Got[0], R, Eps);
	CHECK_NEAR(Got[1], G, Eps);
	CHECK_NEAR(Got[2], B, Eps);
}

/// One case per rule and both sides of each threshold.
static void MatchRules() {
	CheckMatch(8, 24, 0, 56000, "Snow");
	CheckMatch(4, 212, 0, 6000, "Thunderstorm");
	CheckMatch(4, 215, 0, 6000, "Rain");
	CheckMatch(2, 255, 21, 12900, "Fog");
	CheckMatch(2, 255, 21, 13001, "Cloudy");
	CheckMatch(0, 238, 0, 10000, "Fog");
	CheckMatch(0, 15, 0, 25000, "Thunderstorm");
	CheckMatch(2, 255, 0, 150000, "Overcast");
	CheckMatch(1, 255, 242, 170000, "Clear");
	CheckMatch(0, 255, 255, 16000, "Clear");
	CheckMatch(2, 255, 167, 150000, "Cloudy");
	CheckMatch(1, 255, 0, 0, "Overcast");
}

/// The weather's own colours land close to the values tuned by hand.
static void TintMatchesHandTuned() {
	float Out[3];
	const float ClearBasic[3] = { 0.675623f, 0.745055f, 0.883379f }, ClearSun[3] = { 255, 241, 223 }, ClearFog[3] = { 100, 146, 191 };
	TintColor(ClearBasic, ClearSun, ClearFog, Out);
	CheckColor(Out, 0.671f, 0.752f, 0.825f, 0.002);
}

/// A colour past the limit is scaled down as a whole, so its hue stays.
static void LimitKeepsHue() {
	float Out[3];
	const float FogBasic[3] = { 1.43752f, 1.40823f, 1.34894f }, RealmSun[3] = { 193, 130, 87 }, RealmFog[3] = { 47, 18, 0 };
	TintColor(FogBasic, RealmSun, RealmFog, Out);
	CheckColor(Out, 1.5f, 0.792f, 0.338f, 0.002);
}

static void BlackInputs() {
	const float Black[3] = { 0, 0, 0 }, Basic[3] = { 0.3f, 0.5f, 0.7f }, Red[3] = { 200, 50, 20 };
	float Out[3], Expected[3];
	TintColor(Basic, Red, Red, Expected);
	TintColor(Basic, Black, Red, Out);
	CheckColor(Out, Expected[0], Expected[1], Expected[2], 1e-6);
	TintColor(Basic, Red, Black, Out);
	CheckColor(Out, Expected[0], Expected[1], Expected[2], 1e-6);
	TintColor(Basic, Black, Black, Out);
	CheckColor(Out, Basic[0], Basic[1], Basic[2], 0.0);
	TintColor(Black, Red, Red, Out);
	CheckColor(Out, 0, 0, 0, 0.0);
}

/// Every time of day takes its own colours, and nothing but colours changes.
static void DeriveTintsEachTimeOfDay() {
	SettingsVolumetricLightStruct B;
	B.baseSunriseR = 0.11f; B.baseSunriseG = 0.12f; B.baseSunriseB = 0.13f;
	B.baseMiddayR = 0.21f; B.baseMiddayG = 0.22f; B.baseMiddayB = 0.23f;
	B.baseSunsetR = 0.31f; B.baseSunsetG = 0.32f; B.baseSunsetB = 0.33f;
	B.baseNightR = 0.05f; B.baseNightG = 0.06f; B.baseNightB = 0.07f;
	B.accumSunriseR = 0.51f; B.accumSunriseG = 0.52f; B.accumSunriseB = 0.53f;
	B.accumMiddayR = 0.61f; B.accumMiddayG = 0.62f; B.accumMiddayB = 0.63f;
	B.accumSunsetR = 0.71f; B.accumSunsetG = 0.72f; B.accumSunsetB = 0.73f;
	B.accumNightR = 0.15f; B.accumNightG = 0.16f; B.accumNightB = 0.17f;
	B.sunScatterR = 0.2f; B.sunScatterG = 0.25f; B.sunScatterB = 0.3f;
	B.baseDistance = 1; B.accumDistanceMin = 2; B.accumDistanceMax = 3; B.accumHeightMin = 4; B.accumHeightMax = 5;
	B.accumCutOff = 6; B.fogPower = 7; B.blurDistance = 8; B.randomizer = 9; B.animatedFogToggle = 0;

	WeatherLook Look = {};
	const float Sun[4][3] = { { 255, 160, 85 }, { 255, 240, 220 }, { 247, 98, 9 }, { 75, 94, 137 } };
	const float Fog[4][3] = { { 86, 99, 126 }, { 100, 146, 191 }, { 73, 75, 97 }, { 4, 16, 28 } };
	std::memcpy(Look.Sunlight, Sun, sizeof(Sun));
	std::memcpy(Look.Fog, Fog, sizeof(Fog));
	SettingsVolumetricLightStruct D = Derive(B, Look);

	#define CHECK_TINT(Name, Time) do { \
		const float In_[3] = { B.Name##R, B.Name##G, B.Name##B }, Got_[3] = { D.Name##R, D.Name##G, D.Name##B }; float E_[3]; \
		TintColor(In_, Sun[Time], Fog[Time], E_); \
		CheckColor(Got_, E_[0], E_[1], E_[2], 1e-6); } while (0)
	CHECK_TINT(baseSunrise, Sunrise); CHECK_TINT(baseMidday, Midday); CHECK_TINT(baseSunset, Sunset); CHECK_TINT(baseNight, Night);
	CHECK_TINT(accumSunrise, Sunrise); CHECK_TINT(accumMidday, Midday); CHECK_TINT(accumSunset, Sunset); CHECK_TINT(accumNight, Night);
	CHECK_TINT(sunScatter, Midday);
	#undef CHECK_TINT

	CHECK(D.baseDistance == 1 && D.accumDistanceMin == 2 && D.accumDistanceMax == 3 && D.accumHeightMin == 4 && D.accumHeightMax == 5);
	CHECK(D.accumCutOff == 6 && D.fogPower == 7 && D.blurDistance == 8 && D.randomizer == 9 && D.animatedFogToggle == 0);
}

/// SetVolumetricLightModifiers takes remainders by these, so none may be zero.
static void DefaultsAreSafe() {
	SettingsVolumetricLightStruct S;
	CHECK(S.randomizer >= 1.0f);
	CHECK(S.accumHeightMax > S.accumHeightMin);
	CHECK(S.accumDistanceMax > S.accumDistanceMin);
	CHECK(S.baseDistance > 0.0f);
	CHECK(S.accumMiddayR == 0.0f && S.baseNightB == 0.0f && S.sunScatterG == 0.0f);
}

static void SunTextures() {
	CHECK(!HasSun(nullptr));
	CHECK(!HasSun(""));
	CHECK(!HasSun("Sky\\Void.dds"));
	CHECK(!HasSun("SKY\\VOID.DDS"));
	CHECK(!HasSun("textures/sky/void.dds"));
	CHECK(!HasSun("void.dds"));
	CHECK(HasSun("Sky\\Sun.dds"));
	CHECK(HasSun("Sky\\NoVoid.dds"));
}

static void SourceFactors() {
	CHECK(HasMasser(0x83));
	CHECK(!HasMasser(0x43));
	CHECK(ShaftFactor(true, true, 0.0f) == 1.0f);
	CHECK(ShaftFactor(true, true, 0.3f) == 1.0f);
	CHECK(ShaftFactor(true, true, 1.0f) == 1.0f);
	CHECK(ShaftFactor(true, false, 0.0f) == 0.0f);
	CHECK(ShaftFactor(true, false, 1.0f) == 1.0f);
	CHECK(ShaftFactor(false, true, 0.0f) == 1.0f);
	CHECK(ShaftFactor(false, false, 0.3f) == 0.0f);
	CHECK(NightMistFactor(true, 0.0f) == 0.0f);
	CHECK(NightMistFactor(true, 0.25f) == 1.0f);
	CHECK(NightMistFactor(false, 0.0f) == 1.0f);
}

/// With a moon the night blend is the engine's. Without one it must reach 0 before the engine cuts to night.
static void NightBlendHasNoStep() {
	CHECK(NightBlend(true, 0.5f, 0.5f) == 0.5f);
	CHECK(NightBlend(true, 1.0f, 0.5f) == 1.0f);
	CHECK(NightBlend(false, 1.0f, 0.5f) == 1.0f);
	CHECK_NEAR(NightBlend(false, 0.75f, 0.5f), 0.5, 1e-6);
	CHECK(NightBlend(false, 0.5f, 0.5f) == 0.0f);
	CHECK(NightBlend(false, 0.0f, 0.5f) == 0.0f);
	CHECK(NightBlend(false, 1.0f, 1.0f) == 1.0f);
	CHECK(NightBlend(false, 0.0f, 1.0f) == 0.0f);
}

/// A world without any light looks the same at all hours: midday colours, and haze at its daytime average.
static void UnlitWorldIsConstant() {
	SettingsVolumetricLightStruct S;
	S.accumSunriseR = 0.1f; S.accumMiddayR = 0.2f; S.accumSunsetR = 0.3f; S.accumNightR = 0.4f;
	S.accumMiddayG = 0.6f; S.accumMiddayB = 0.7f;
	S.baseSunriseG = 0.1f; S.baseMiddayG = 0.2f; S.baseSunsetG = 0.3f; S.baseNightG = 0.4f;
	S.baseMiddayR = 0.5f; S.baseMiddayB = 0.8f;
	S.sunScatterR = S.sunScatterG = S.sunScatterB = 0.9f;
	S.randomizer = 4;
	MakeUnlit(S);
	CHECK(S.accumSunriseR == 0.2f && S.accumMiddayR == 0.2f && S.accumSunsetR == 0.2f && S.accumNightR == 0.2f);
	CHECK(S.accumNightG == 0.6f && S.accumNightB == 0.7f && S.accumSunriseG == 0.6f && S.accumSunsetB == 0.7f);
	CHECK_NEAR(S.baseNightG, 0.2 / 3.14159265, 1e-6);
	CHECK(S.baseSunriseG == S.baseNightG && S.baseMiddayG == S.baseNightG && S.baseSunsetG == S.baseNightG);
	CHECK_NEAR(S.baseNightR, 0.5 / 3.14159265, 1e-6);
	CHECK_NEAR(S.baseSunriseB, 0.8 / 3.14159265, 1e-6);
	CHECK(S.sunScatterR == 0.0f && S.sunScatterG == 0.0f && S.sunScatterB == 0.0f);
	CHECK(S.randomizer == 4);
}

/// Zero and reversed INI values must not reach a division.
static void DivisorsArePositive() {
	CHECK(PositiveDivisor(4.0f) == 4);
	CHECK(PositiveDivisor(1.0f) == 1);
	CHECK(PositiveDivisor(0.5f) == 1);
	CHECK(PositiveDivisor(0.0f) == 1);
	CHECK(PositiveDivisor(-77500.0f) == 1);
}

/// A step takes the whole fade time, starts gently, never jumps and never passes its target.
static void TransitionEasesSteps() {
	StateTransition<2> T;
	float V[2] = { 0.0f, 5.0f };
	T.Advance(V, 0.016, 1.0f);
	CHECK(V[0] == 0.0f && V[1] == 5.0f);
	float Last = 0.0f;
	for (int Frame = 1; Frame <= 60; Frame++) {
		V[0] = 1.0f; V[1] = 5.0f;
		T.Advance(V, 1.0 / 60.0, 1.0f);
		CHECK(V[0] >= Last && V[0] <= 1.0f);
		CHECK(V[0] - Last < 0.05f);
		CHECK(V[1] == 5.0f);
		if (Frame == 6) CHECK(V[0] < 0.2f);
		Last = V[0];
	}
	CHECK(Last > 0.98f);
}

static void TransitionIgnoresFrameRate() {
	StateTransition<1> Slow, Fast;
	float A[1] = { 0.0f }, B[1] = { 0.0f };
	Slow.Advance(A, 0.0, 1.0f);
	Fast.Advance(B, 0.0, 1.0f);
	for (int i = 0; i < 5; i++) { A[0] = 1.0f; Slow.Advance(A, 0.08, 1.0f); }
	for (int i = 0; i < 40; i++) { B[0] = 1.0f; Fast.Advance(B, 0.01, 1.0f); }
	CHECK_NEAR(A[0], B[0], 1e-4);
}

/// A new target halfway through carries on from what is shown.
static void TransitionSurvivesInterruption() {
	StateTransition<1> T;
	float V[1] = { 1.0f };
	T.Advance(V, 0.0, 1.0f);
	float Last = 1.0f;
	const float Targets[] = { 0.0f, 0.6f, 0.1f, 1.0f };
	for (float Target : Targets)
		for (int i = 0; i < 15; i++) {
			V[0] = Target;
			T.Advance(V, 1.0 / 60.0, 1.0f);
			CHECK(std::fabs(V[0] - Last) < 0.05f);
			CHECK(V[0] >= 0.0f && V[0] <= 1.0f);
			Last = V[0];
		}
}

static void TransitionSnaps() {
	StateTransition<1> T;
	float V[1] = { 1.0f };
	T.Advance(V, 0.016, 1.0f);
	V[0] = 3.0f; T.Advance(V, 0.016, 0.0f);
	CHECK(V[0] == 3.0f);
	V[0] = 7.0f; T.Advance(V, 30.0, 1.0f);
	CHECK_NEAR(V[0], 7.0, 1e-4);
	T.Reset();
	CHECK(T.IsNew());
	V[0] = 2.0f; T.Advance(V, 0.016, 1.0f);
	CHECK(V[0] == 2.0f && !T.IsNew());
}

/// The light strength the shader multiplies by can step; the scale turns it into the eased one.
static void LightScaleHidesSteps() {
	CHECK(LightScale(true, 0.5f, 0.5f) == 1.0f);
	CHECK_NEAR(LightScale(true, 0.5f, 0.9f) * 0.9f, 0.5, 1e-6);
	CHECK(LightScale(true, 0.5f, 0.0f) == 1.0f);
	CHECK_NEAR(LightScale(false, 0.7f, 0.5f), 2.0, 1e-6);
	CHECK(std::isfinite(LightScale(false, 0.7f, 0.0f)));
}

int main() {
	MatchRules();
	TintMatchesHandTuned();
	LimitKeepsHue();
	BlackInputs();
	DeriveTintsEachTimeOfDay();
	DefaultsAreSafe();
	SunTextures();
	SourceFactors();
	NightBlendHasNoStep();
	UnlitWorldIsConstant();
	DivisorsArePositive();
	TransitionEasesSteps();
	TransitionIgnoresFrameRate();
	TransitionSurvivesInterruption();
	TransitionSnaps();
	LightScaleHidesSteps();
	if (Failures) { std::printf("VolumetricLightWeatherMathTest: %d failure(s)\n", Failures); return 1; }
	std::printf("VolumetricLightWeatherMathTest: all passed\n");
	return 0;
}
