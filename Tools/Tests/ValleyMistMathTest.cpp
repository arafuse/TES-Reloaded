#include "ValleyMistMath.h"
#include <cstdio>
#include <cmath>

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)

using namespace ValleyMistMath;

/// Map points stay on one world grid, so drawing the map around a new centre does not move the mist.
static void GridIsFixed() {
	CHECK(kTexel == 2.0f * kRadius / kMapSize);
	CHECK(SnapToGrid(0.0f) == 0.0f);
	CHECK(SnapToGrid(-1900.0f) == -2500.0f);
	CHECK(SnapToGrid(SnapToGrid(98765.0f)) == SnapToGrid(98765.0f));
}

/// Mist fills ground lower than its surroundings, and nothing else.
static void MistFillsValleys() {
	CHECK(MistTop(5000.0f, 1000.0f) == 3000.0f);									// deep valley: capped above its floor
	CHECK(MistTop(2000.0f, 1000.0f) == 1500.0f);									// shallow valley: below its surroundings
	CHECK(LayerDensity(1000.0f, MistTop(1000.0f, 1000.0f), 1000.0f) == 0.0f);		// plain
	CHECK(LayerDensity(6000.0f, MistTop(5000.0f, 1000.0f), 1000.0f) == 0.0f);		// ridge, or a hill standing out of it
	CHECK(LayerDensity(0.0f, MistTop(1500.0f, 0.0f), 0.0f) == 1.0f);				// lake between hills
}

static void DensityThickensDownwards() {
	CHECK(LayerDensity(2000.0f, 3000.0f, 1000.0f) == 0.5f);
	CHECK(LayerDensity(3000.0f, 3000.0f, 1000.0f) == 0.0f);
	CHECK(LayerDensity(-500.0f, 3000.0f, 1000.0f) == 1.0f);
	CHECK(LayerDensity(900.0f, 1000.0f, 1000.0f) == 0.0f);							// no layer, no division by zero
	CHECK(LayerDensity(-70000.0f, kNoLand, kNoLand) == 0.0f);						// land not loaded yet
}

static void MistFadesAtTheMapEdge() {
	CHECK(EdgeFade(0.0f) == 1.0f && EdgeFade(0.8f) > 0.999f);
	CHECK(EdgeFade(0.9f) > 0.0f && EdgeFade(0.9f) < 1.0f);
	CHECK(EdgeFade(1.0f) == 0.0f && EdgeFade(2.0f) == 0.0f);
}

/// Mist builds in the two hours before sunrise and is gone an hour after it.
static void MistBelongsToSunrise() {
	CHECK(TimeFactor(4.0f, 6.0f, 8.0f) == 0.0f && TimeFactor(6.0f, 6.0f, 8.0f) == 1.0f);
	CHECK(TimeFactor(7.0f, 6.0f, 8.0f) == 1.0f && TimeFactor(9.0f, 6.0f, 8.0f) == 0.0f);
	CHECK(TimeFactor(5.0f, 6.0f, 8.0f) > 0.0f && TimeFactor(8.0f, 6.0f, 8.0f) > 0.0f);
	CHECK(TimeFactor(0.0f, 6.0f, 8.0f) == 0.0f && TimeFactor(23.9f, 6.0f, 8.0f) == 0.0f);
	CHECK(TimeFactor(6.0f, 6.0f, 6.0f) == 1.0f);									// sunrise without length
	CHECK(std::isfinite(TimeFactor(0.0f, 1.0f, 1.0f)));
}

static void WindAndWeatherClearTheMist() {
	CHECK(WindFactor(0.0f) == 1.0f && WindFactor(0.3f) == 1.0f && WindFactor(0.7f) == 0.0f && WindFactor(1.0f) == 0.0f);
	CHECK(WindFactor(0.5f) > 0.0f && WindFactor(0.5f) < 1.0f);
	CHECK(WeatherFactor("Clear") == 1.0f && WeatherFactor("Cloudy") == 1.0f && WeatherFactor("Fog") == 1.0f);
	CHECK(WeatherFactor("Overcast") == 0.0f && WeatherFactor("Rain") == 0.0f && WeatherFactor("Snow") == 0.0f);
	CHECK(WeatherFactor("Thunderstorm") == 0.0f && WeatherFactor("Default") == 0.0f);
}

/// Some mornings have no mist and the others differ, but the same morning is always the same.
static void EveryDayHasItsOwnMist() {
	const int Days = 4000;
	int Clear = 0, SameInOtherWorld = 0;
	for (int Day = 0; Day < Days; Day++) {
		float Value = DayFactor(Day, 0x3C, false);
		if (Value == 0.0f) Clear++;
		else CHECK(Value >= 0.4f && Value <= 1.0f);
		CHECK(Value == DayFactor(Day, 0x3C, false));
		if (Value == DayFactor(Day, 0x3D, false) && Value > 0.0f) SameInOtherWorld++;
		float Wet = DayFactor(Day, 0x3C, true);
		CHECK(Wet > 0.899f && Wet < 1.501f && Wet >= Value);
	}
	CHECK(Clear > Days * 22 / 100 && Clear < Days * 28 / 100);
	CHECK(SameInOtherWorld < Days / 100);
}

/// Rain that starts on a misty morning must not thicken the mist before it has cleared it.
static void WetNightHoldsThroughTheMorning() {
	WetNightMemory Night;
	CHECK(!Night.Update(5, 0.0f, 1.0f, false));		// before the mist builds
	CHECK(!Night.Update(5, 1.0f, 1.0f, true));		// rain begins: the mist is still there
	CHECK(!Night.Update(5, 1.0f, 0.5f, true));
	CHECK(Night.Update(5, 1.0f, 0.0f, true));		// no mist left
	CHECK(Night.Update(5, 1.0f, 0.5f, true));		// it clears up again
	CHECK(!Night.Update(6, 1.0f, 1.0f, false));		// waited into the next morning
	CHECK(Night.Update(7, 1.0f, 1.0f, true));
	Night.Reset();									// a save from the same morning, before the rain
	CHECK(!Night.Update(7, 1.0f, 1.0f, false));
	WetNightMemory Loaded;
	CHECK(Loaded.Update(0, 1.0f, 1.0f, true));		// loaded in the middle of the morning, on the first day
}

/// The noise tile is repeated across the land, so its edges must meet, and it must not change the average density.
static void NoiseTileRepeatsWithoutSeams() {
	const float Cells = (float)kNoiseCells;
	float Sum = 0.0f, Least = 0.0f, Most = 0.0f;
	int Count = 0;
	for (float Y = 0.05f; Y < Cells; Y += 0.13f) {
		CHECK(std::fabs(TileNoise(0.0f, Y) - TileNoise(Cells, Y)) < 0.001f);
		CHECK(std::fabs(TileNoise(Y, 0.0f) - TileNoise(Y, Cells)) < 0.001f);
		CHECK(std::fabs(TileNoise(Cells - 0.01f, Y) - TileNoise(0.01f, Y)) < 0.1f);
		for (float X = 0.05f; X < Cells; X += 0.13f, Count++) {
			float Value = TileNoise(X, Y);
			Sum += Value;
			Least = std::fmin(Least, Value);
			Most = std::fmax(Most, Value);
		}
	}
	CHECK(std::fabs(Sum / Count) < 0.03f);
	CHECK(Least < -0.6f && Least > -1.1f && Most > 0.6f && Most < 1.1f);
}

int main() {
	GridIsFixed();
	MistFillsValleys();
	DensityThickensDownwards();
	MistFadesAtTheMapEdge();
	MistBelongsToSunrise();
	WindAndWeatherClearTheMist();
	EveryDayHasItsOwnMist();
	WetNightHoldsThroughTheMorning();
	NoiseTileRepeatsWithoutSeams();
	if (Failures) { std::printf("ValleyMistMathTest: %d failure(s)\n", Failures); return 1; }
	std::printf("ValleyMistMathTest: all passed\n");
	return 0;
}
