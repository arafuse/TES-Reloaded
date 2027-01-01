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

int main() {
	GridIsFixed();
	MistFillsValleys();
	DensityThickensDownwards();
	MistFadesAtTheMapEdge();
	if (Failures) { std::printf("ValleyMistMathTest: %d failure(s)\n", Failures); return 1; }
	std::printf("ValleyMistMathTest: all passed\n");
	return 0;
}
