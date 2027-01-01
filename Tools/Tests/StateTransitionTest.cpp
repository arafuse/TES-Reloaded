#include "StateTransition.h"
#include <cstdio>
#include <cmath>

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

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

int main() {
	TransitionEasesSteps();
	TransitionIgnoresFrameRate();
	TransitionSurvivesInterruption();
	TransitionSnaps();
	if (Failures) { std::printf("StateTransitionTest: %d failure(s)\n", Failures); return 1; }
	std::printf("StateTransitionTest: all passed\n");
	return 0;
}
