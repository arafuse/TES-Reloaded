#include "RainMemory.h"
#include <cstdio>
#include <cmath>

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

static const double kStep = 1.0 / 120.0;	// one second at timescale 30

/// Plays the clock from one hour to another in small steps, both ends included.
static void Play(RainMemory& Rain, double From, double To, bool Raining) {
	int Steps = (int)((To - From) / kStep + 0.5);
	for (int i = 0; i <= Steps; i++) Rain.Update(From + i * kStep, Raining);
}

static void DryAtFirst() {
	RainMemory Rain;
	CHECK(Rain.Glow() == 0.0f);
	CHECK(!Rain.RainedSince(0.0));
	Play(Rain, 8.0, 9.0, false);
	CHECK(Rain.Glow() == 0.0f);
}

static void ShowersGiveLessGlow() {
	RainMemory Long, Short;
	Play(Long, 10.0, 10.5, true);
	CHECK_NEAR(Long.Glow(), 1.0, 0.001);
	Play(Short, 10.0, 10.25, true);
	CHECK_NEAR(Short.Glow(), 0.5, 0.02);
}

/// Time before the first rain that was seen is not rain, however long it was.
static void UnseenTimeIsNotRain() {
	RainMemory Rain;
	Play(Rain, 9.0, 10.0, false);
	Rain.Update(12.0, true);
	CHECK(Rain.Glow() < 0.05f);
	Rain.Update(12.25, true);
	CHECK_NEAR(Rain.Glow(), 0.5, 0.05);
}

static void GlowFadesOverTwoHours() {
	RainMemory Rain;
	Play(Rain, 10.0, 11.0, true);
	float Last = Rain.Glow();
	for (int i = 1; i <= 240; i++) {
		Rain.Update(11.0 + i * kStep, false);
		CHECK(Rain.Glow() <= Last);
		CHECK(Last - Rain.Glow() < 0.02f);
		Last = Rain.Glow();
		if (i == 120) CHECK(Last > 0.4f && Last < 0.6f);
	}
	CHECK_NEAR(Last, 0.0, 0.001);
}

/// Sleeping through the night skips the glow but not the memory of the rain.
static void WaitingCountsAsTime() {
	RainMemory Rain;
	Play(Rain, 21.0, 22.0, true);
	Play(Rain, 30.0, 30.1, false);
	CHECK(Rain.Glow() == 0.0f);
	CHECK(Rain.RainedSince(20.0));
	CHECK(!Rain.RainedSince(23.0));
}

static void NewRainNeverDimsTheGlow() {
	RainMemory Rain;
	Play(Rain, 10.0, 11.0, true);
	Play(Rain, 11.0, 12.0, false);
	float Dry = Rain.Glow();
	Rain.Update(12.0 + kStep, true);		// up to here the glow was still fading
	float Before = Rain.Glow();
	CHECK_NEAR(Before, Dry, 0.01);
	for (int i = 2; i <= 60; i++) {
		Rain.Update(12.0 + i * kStep, true);
		CHECK(Rain.Glow() >= Before - 0.0001f);
		Before = Rain.Glow();
	}
}

/// At midnight the day and the hour can change in different frames, which looks like a jump of a day.
static void MidnightIsNotADay() {
	for (int Raining = 0; Raining < 2; Raining++) {
		for (double Jump = -24.0; Jump <= 24.0; Jump += 48.0) {
			RainMemory Rain;
			Play(Rain, 22.5, 23.5, true);
			Play(Rain, 23.5, 24.0 - kStep, Raining != 0);
			float Before = Rain.Glow();
			double LastRain = Rain.Save().LastRainHours;
			Rain.Update(24.0 + Jump, Raining != 0);
			CHECK_NEAR(Rain.Glow(), Before, 0.01);
			CHECK_NEAR(Rain.Save().LastRainHours, LastRain, 0.01);
			Rain.Update(24.0, Raining != 0);
			CHECK_NEAR(Rain.Glow(), Before, 0.01);
			CHECK_NEAR(Rain.Save().LastRainHours, LastRain, 0.02);
		}
	}
}

static void AWaitedDayIsADay() {
	RainMemory Rain;
	Play(Rain, 10.0, 11.0, true);
	for (int i = 0; i < 4; i++) Rain.Update(35.0 + i * kStep, false);
	CHECK(Rain.Glow() == 0.0f);
}

static void ClockSetBackIsDry() {
	RainMemory Rain;
	Play(Rain, 10.0, 11.0, true);
	Rain.Update(6.0, false);
	CHECK(Rain.Glow() == 0.0f);
	CHECK(!Rain.RainedSince(0.0));
}

static void StateSurvivesASave() {
	RainMemory Rain, Loaded;
	Play(Rain, 10.0, 10.4, true);
	Play(Rain, 10.4, 11.0, false);
	RainState State = Rain.Save();
	Loaded.Load(&State);
	Loaded.Update(11.0, false);
	CHECK_NEAR(Loaded.Glow(), Rain.Glow(), 0.0001);
	CHECK(Loaded.RainedSince(10.3) && !Loaded.RainedSince(10.5));
	Loaded.Load(0);
	CHECK(Loaded.Glow() == 0.0f && !Loaded.RainedSince(0.0));
	Loaded.Update(3.0, false);		// an older save: its clock is not a clock set back
	CHECK(Loaded.Glow() == 0.0f);
	RainState Broken = { NAN, NAN, 0 };
	Loaded.Load(&Broken);
	CHECK(Loaded.Glow() == 0.0f && !Loaded.RainedSince(0.0));
}

static void GlowNeedsLight() {
	CHECK(LightShare(true, true, 1.0f, 0.0f, 0.5f) == 1.0f);
	CHECK(LightShare(true, true, 0.0f, 0.5f, 0.5f) == 1.0f);
	CHECK(LightShare(true, true, 0.0f, 0.0f, 0.5f) == 0.0f);
	CHECK(LightShare(true, false, 0.0f, 0.5f, 0.5f) == 0.0f);
	CHECK(LightShare(false, true, 1.0f, 0.5f, 0.5f) == 0.0f);
	CHECK(LightShare(true, true, 0.0f, 0.5f, 0.0f) == 0.0f);
	CHECK(LightShare(true, true, 0.0f, 1.0f, 0.5f) == 1.0f);
}

static void FactorIsOneWithoutGlow() {
	CHECK(GlowFactor(1.0f, 1.0f, 1.0f, 1.0f) == 1.6f);
	CHECK(GlowFactor(0.0f, 1.0f, 1.0f, 1.0f) == 1.0f);
	CHECK(GlowFactor(1.0f, 0.0f, 1.0f, 1.0f) == 1.0f);
	CHECK(GlowFactor(1.0f, 1.0f, 0.0f, 1.0f) == 1.0f);
	CHECK(GlowFactor(1.0f, 1.0f, 1.0f, 0.0f) == 1.0f);
}

int main() {
	DryAtFirst();
	ShowersGiveLessGlow();
	UnseenTimeIsNotRain();
	GlowFadesOverTwoHours();
	WaitingCountsAsTime();
	NewRainNeverDimsTheGlow();
	MidnightIsNotADay();
	AWaitedDayIsADay();
	ClockSetBackIsDry();
	StateSurvivesASave();
	GlowNeedsLight();
	FactorIsOneWithoutGlow();
	if (Failures) { std::printf("RainMemoryTest: %d failure(s)\n", Failures); return 1; }
	std::printf("RainMemoryTest: all passed\n");
	return 0;
}
