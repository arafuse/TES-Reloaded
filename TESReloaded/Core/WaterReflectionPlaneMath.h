#pragma once

#include <cmath>

/// Engine-free logic for choosing which water height the reflection map mirrors, and for fading the
/// reflection out and back in when that choice changes. Proven by
/// Tools/Tests/WaterReflectionPlaneMathTest.cpp.
namespace WaterReflectionPlaneMath {

	/// One near-water draw: the height of its surface and the pixels it covered.
	struct DrawSample { float Height; unsigned Pixels; };

	/// Total pixels of all draws at one height.
	struct HeightScore { float Height; unsigned Pixels; };

	/// Hysteresis settings for UpdatePick: the factor a challenger must beat the current plane's pixels
	/// by, the consecutive frames it must do so, the height difference treated as the same plane, and
	/// the pixels a height needs before it counts as visible at all (0 counts every bucket).
	struct PickParams { float Margin; int Frames; float Tolerance; unsigned MinPixels; };

	/// The chosen plane and the best rival being counted toward replacing it.
	struct PickState { bool HasPlane; float Plane; bool HasChallenger; float Challenger; int ChallengerFrames; };

	/// The plane the reflection is rendered at, and its visibility from 0 (hidden) to 1.
	struct FadeState { bool HasPlane; float Plane; float Fade; };

	/// Sums pixels per height into Out and returns the bucket count. Samples within Tolerance of a
	/// bucket's first height merge into it. Samples at or above CameraZ, with no pixels, or beyond
	/// MaxOut buckets are dropped.
	inline int ScoreHeights(const DrawSample* Samples, int Count, float CameraZ, float Tolerance, HeightScore* Out, int MaxOut) {
		int Buckets = 0;
		for (int i = 0; i < Count; i++) {
			if (Samples[i].Height >= CameraZ || Samples[i].Pixels == 0) continue;
			int Found = -1;
			for (int b = 0; b < Buckets; b++) {
				if (std::fabs(Samples[i].Height - Out[b].Height) <= Tolerance) { Found = b; break; }
			}
			if (Found >= 0) {
				Out[Found].Pixels += Samples[i].Pixels;
			} else if (Buckets < MaxOut) {
				Out[Buckets].Height = Samples[i].Height;
				Out[Buckets].Pixels = Samples[i].Pixels;
				Buckets++;
			}
		}
		return Buckets;
	}

	/// Folds one frame's scores into the pick and returns whether a plane is chosen. Buckets below
	/// MinPixels are ignored, and no remaining scores holds.
	/// The first scores adopt the best bucket. After that a different best must exceed the current
	/// plane's pixels by Margin for Frames consecutive frames; the margin is waived when the current
	/// plane has no pixels.
	inline bool UpdatePick(PickState& S, const HeightScore* Scores, int Count, const PickParams& P) {
		int Best = -1;
		for (int i = 0; i < Count; i++) {
			if (Scores[i].Pixels < P.MinPixels) continue;
			if (Best < 0 || Scores[i].Pixels > Scores[Best].Pixels) Best = i;
		}
		if (Best < 0) return S.HasPlane;
		if (!S.HasPlane) {
			S.HasPlane = true;
			S.Plane = Scores[Best].Height;
			S.HasChallenger = false;
			S.ChallengerFrames = 0;
			return true;
		}
		unsigned Current = 0;
		for (int i = 0; i < Count; i++) {
			if (Scores[i].Pixels >= P.MinPixels && std::fabs(Scores[i].Height - S.Plane) <= P.Tolerance) Current += Scores[i].Pixels;
		}
		bool Beats = std::fabs(Scores[Best].Height - S.Plane) > P.Tolerance &&
		             (Current == 0 || (float)Scores[Best].Pixels > (float)Current * P.Margin);
		if (!Beats) {
			S.HasChallenger = false;
			S.ChallengerFrames = 0;
			return true;
		}
		if (S.HasChallenger && std::fabs(Scores[Best].Height - S.Challenger) <= P.Tolerance) {
			S.ChallengerFrames++;
		} else {
			S.HasChallenger = true;
			S.Challenger = Scores[Best].Height;
			S.ChallengerFrames = 1;
		}
		if (S.ChallengerFrames >= P.Frames) {
			S.Plane = S.Challenger;
			S.HasChallenger = false;
			S.ChallengerFrames = 0;
		}
		return true;
	}

	/// Sets the plane directly at full visibility, skipping any fade.
	inline void ResetFade(FadeState& F, bool HasPlane, float Plane) {
		F.HasPlane = HasPlane;
		F.Plane = Plane;
		F.Fade = 1.0f;
	}

	/// Advances the fade by Dt. With no plane yet the pick is adopted at full visibility. A pick that
	/// differs from the plane (beyond Tolerance) fades the reflection out, switches the plane once it
	/// is hidden, and fades back in on the following steps; a matching pick fades toward 1. Fading a
	/// full range takes HalfTime seconds; HalfTime <= 0 completes both halves in one call. With no
	/// pick the plane is kept and the fade rises toward 1.
	inline void StepFade(FadeState& F, bool HasPick, float Pick, float Tolerance, float Dt, float HalfTime) {
		if (!F.HasPlane) {
			if (HasPick) ResetFade(F, true, Pick);
			return;
		}
		float Step = HalfTime > 0.0f ? Dt / HalfTime : 1.0f;
		if (HasPick && std::fabs(Pick - F.Plane) > Tolerance) {
			F.Fade -= Step;
			if (F.Fade <= 1e-4f) {
				F.Plane = Pick;
				F.Fade = HalfTime > 0.0f ? 0.0f : 1.0f;
			}
			return;
		}
		F.Fade += Step;
		if (F.Fade > 1.0f) F.Fade = 1.0f;
	}

}
