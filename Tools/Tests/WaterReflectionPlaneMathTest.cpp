#include "WaterReflectionPlaneMath.h"
#include <cstdio>
#include <cmath>

using namespace WaterReflectionPlaneMath;

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

static const PickParams Params = { 1.5f, 10, 16.0f };

static void MergesNearbyHeights() {
	DrawSample Samples[] = { { 3000, 100 }, { 3004, 50 }, { 0, 10 } };
	HeightScore Out[8];
	int N = ScoreHeights(Samples, 3, 3600.0f, 16.0f, Out, 8);
	CHECK(N == 2);
	CHECK_NEAR(Out[0].Height, 3000, 1e-6);
	CHECK(Out[0].Pixels == 150);
	CHECK_NEAR(Out[1].Height, 0, 1e-6);
	CHECK(Out[1].Pixels == 10);
}

static void IgnoresPlanesAtOrAboveCamera() {
	DrawSample Samples[] = { { 3600, 500 }, { 3700, 500 }, { 0, 5 } };
	HeightScore Out[8];
	int N = ScoreHeights(Samples, 3, 3600.0f, 16.0f, Out, 8);
	CHECK(N == 1);
	CHECK_NEAR(Out[0].Height, 0, 1e-6);
	CHECK(Out[0].Pixels == 5);
}

static void DropsZeroPixelSamples() {
	DrawSample Samples[] = { { 3000, 0 }, { 0, 7 } };
	HeightScore Out[8];
	int N = ScoreHeights(Samples, 2, 3600.0f, 16.0f, Out, 8);
	CHECK(N == 1);
	CHECK_NEAR(Out[0].Height, 0, 1e-6);
}

static void BucketKeepsFirstHeight() {
	DrawSample Samples[] = { { 3010, 10 }, { 3000, 10 }, { 3020, 10 } };
	HeightScore Out[8];
	int N = ScoreHeights(Samples, 3, 3600.0f, 16.0f, Out, 8);
	CHECK(N == 1);
	CHECK_NEAR(Out[0].Height, 3010, 1e-6);
	CHECK(Out[0].Pixels == 30);
}

static void RespectsMaxOut() {
	DrawSample Samples[] = { { 0, 1 }, { 100, 1 }, { 200, 1 } };
	HeightScore Out[2];
	int N = ScoreHeights(Samples, 3, 3600.0f, 16.0f, Out, 2);
	CHECK(N == 2);
}

static void HoldsWithoutScores() {
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 3500;
	CHECK(UpdatePick(S, nullptr, 0, Params));
	CHECK_NEAR(S.Plane, 3500, 1e-6);
}

static void EmptyStateStaysEmptyWithoutScores() {
	PickState S = {};
	CHECK(!UpdatePick(S, nullptr, 0, Params));
	CHECK(!S.HasPlane);
}

static void AdoptsFirstBest() {
	PickState S = {};
	HeightScore Scores[] = { { 0, 10 }, { 3500, 900 } };
	CHECK(UpdatePick(S, Scores, 2, Params));
	CHECK_NEAR(S.Plane, 3500, 1e-6);
}

static void SwitchNeedsMarginForFrames() {
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 0;
	HeightScore Scores[] = { { 0, 100 }, { 3500, 160 } };
	for (int i = 0; i < 9; i++) UpdatePick(S, Scores, 2, Params);
	CHECK_NEAR(S.Plane, 0, 1e-6);
	UpdatePick(S, Scores, 2, Params);
	CHECK_NEAR(S.Plane, 3500, 1e-6);

	PickState Weak = {};
	Weak.HasPlane = true;
	Weak.Plane = 0;
	HeightScore Below[] = { { 0, 100 }, { 3500, 140 } };
	for (int i = 0; i < 20; i++) UpdatePick(Weak, Below, 2, Params);
	CHECK_NEAR(Weak.Plane, 0, 1e-6);
}

static void MarginWaivedWhenCurrentHidden() {
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 0;
	HeightScore Scores[] = { { 3500, 5 } };
	for (int i = 0; i < 9; i++) UpdatePick(S, Scores, 1, Params);
	CHECK_NEAR(S.Plane, 0, 1e-6);
	UpdatePick(S, Scores, 1, Params);
	CHECK_NEAR(S.Plane, 3500, 1e-6);
}

static void NoFlipFlopBetweenEqualBodies() {
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 0;
	HeightScore A[] = { { 0, 100 }, { 3500, 200 } };
	HeightScore B[] = { { 0, 200 }, { 3500, 100 } };
	for (int i = 0; i < 100; i++) UpdatePick(S, (i & 1) ? B : A, 2, Params);
	CHECK_NEAR(S.Plane, 0, 1e-6);
}

static void ChangingChallengerRestartsCount() {
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 0;
	HeightScore X[] = { { 0, 100 }, { 3500, 400 } };
	HeightScore Y[] = { { 0, 100 }, { 2000, 400 } };
	for (int i = 0; i < 9; i++) UpdatePick(S, X, 2, Params);
	UpdatePick(S, Y, 2, Params);
	CHECK_NEAR(S.Plane, 0, 1e-6);
	for (int i = 0; i < 9; i++) UpdatePick(S, Y, 2, Params);
	CHECK_NEAR(S.Plane, 2000, 1e-6);
}

static void IgnoresSliversBelowFloor() {
	PickParams Floor = { 1.5f, 10, 16.0f, 100 };
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 3500;
	HeightScore Sliver[] = { { 0, 4 } };
	for (int i = 0; i < 20; i++) UpdatePick(S, Sliver, 1, Floor);
	CHECK_NEAR(S.Plane, 3500, 1e-6);
	PickState Empty = {};
	CHECK(!UpdatePick(Empty, Sliver, 1, Floor));
}

static void SliverCurrentCountsAsHidden() {
	PickParams Floor = { 1.5f, 10, 16.0f, 100 };
	PickState S = {};
	S.HasPlane = true;
	S.Plane = 3500;
	HeightScore Scores[] = { { 3500, 50 }, { 0, 120 } };
	for (int i = 0; i < 9; i++) UpdatePick(S, Scores, 2, Floor);
	CHECK_NEAR(S.Plane, 3500, 1e-6);
	UpdatePick(S, Scores, 2, Floor);
	CHECK_NEAR(S.Plane, 0, 1e-6);
}

static void FadeOutSwitchFadeIn() {
	FadeState F = {};
	ResetFade(F, true, 0);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	CHECK_NEAR(F.Fade, 0.8, 1e-5);
	CHECK_NEAR(F.Plane, 0, 1e-6);
	for (int i = 1; i < 5; i++) StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	CHECK_NEAR(F.Fade, 0.0, 1e-5);
	CHECK_NEAR(F.Plane, 3500, 1e-6);
	for (int i = 5; i < 10; i++) StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	CHECK_NEAR(F.Fade, 1.0, 1e-5);
	CHECK_NEAR(F.Plane, 3500, 1e-6);
}

static void ReversalMidFadeRampsBack() {
	FadeState F = {};
	ResetFade(F, true, 0);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	CHECK_NEAR(F.Fade, 0.6, 1e-5);
	StepFade(F, true, 0, 16.0f, 0.1f, 0.5f);
	CHECK_NEAR(F.Fade, 0.8, 1e-5);
	CHECK_NEAR(F.Plane, 0, 1e-6);
}

static void InstantWhenHalfTimeZero() {
	FadeState F = {};
	ResetFade(F, true, 0);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.0f);
	CHECK_NEAR(F.Plane, 3500, 1e-6);
	CHECK_NEAR(F.Fade, 1.0, 1e-6);
}

static void ResetSkipsRamp() {
	FadeState F = {};
	ResetFade(F, true, 0);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	ResetFade(F, true, 0);
	CHECK_NEAR(F.Fade, 1.0, 1e-6);
	CHECK_NEAR(F.Plane, 0, 1e-6);
}

static void AdoptsFirstPickWithoutPlane() {
	FadeState F = {};
	ResetFade(F, false, 0);
	StepFade(F, true, 3500, 16.0f, 0.1f, 0.5f);
	CHECK(F.HasPlane);
	CHECK_NEAR(F.Plane, 3500, 1e-6);
	CHECK_NEAR(F.Fade, 1.0, 1e-6);
}

int main() {
	MergesNearbyHeights();
	IgnoresPlanesAtOrAboveCamera();
	DropsZeroPixelSamples();
	BucketKeepsFirstHeight();
	RespectsMaxOut();
	HoldsWithoutScores();
	EmptyStateStaysEmptyWithoutScores();
	AdoptsFirstBest();
	SwitchNeedsMarginForFrames();
	MarginWaivedWhenCurrentHidden();
	NoFlipFlopBetweenEqualBodies();
	ChangingChallengerRestartsCount();
	IgnoresSliversBelowFloor();
	SliverCurrentCountsAsHidden();
	FadeOutSwitchFadeIn();
	ReversalMidFadeRampsBack();
	InstantWhenHalfTimeZero();
	ResetSkipsRamp();
	AdoptsFirstPickWithoutPlane();
	if (Failures == 0) {
		std::printf("WaterReflectionPlaneMath: all tests passed\n");
		return 0;
	}
	return 1;
}
