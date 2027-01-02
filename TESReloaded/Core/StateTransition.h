#pragma once

#include <cmath>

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
