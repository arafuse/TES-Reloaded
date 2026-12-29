#pragma once

#include <cmath>

/// Engine-free math for the far-terrain shadow map (FarTerrainShadow.cpp): its projection, when it has
/// to be drawn again, and how it fades at the horizon. Proven by Tools/Tests/FarTerrainShadowMathTest.cpp.
namespace FarTerrainShadowMath {

	/// Half the depth range along the light, in game units. Large, because a mountain far outside the
	/// map's sides-on reach still shades it when the light is low.
	static const float kHalfDepth = 200000.0f;

	/// How far the map's centre may trail the player, as a share of its radius.
	static const float kDriftShare = 0.25f;

	/// Cosine of the angle the light may turn before the map is drawn again (0.25 degrees).
	static const float kLightTurnCos = 0.9999905f;

	/// Light height (z of its direction) at which terrain shadows reach full strength.
	static const float kFullStrengthHeight = 0.05f;

	inline float Dot3(const float A[3], const float B[3]) { return A[0] * B[0] + A[1] * B[1] + A[2] * B[2]; }

	/// Fills Out with the row-vector (v * M) transform from positions relative to the map's centre to its
	/// clip space. ToLight is the unit direction towards the light. Covers Radius units of level ground on
	/// every side; depth grows away from the light and is 0.5 at the centre.
	inline void BuildProjection(const float ToLight[3], float Radius, float Out[4][4]) {
		float Up[3] = { 0.0f, 0.0f, 1.0f };
		if (std::fabs(ToLight[2]) > 0.999f) { Up[1] = 1.0f; Up[2] = 0.0f; }
		float X[3] = { Up[1] * ToLight[2] - Up[2] * ToLight[1], Up[2] * ToLight[0] - Up[0] * ToLight[2], Up[0] * ToLight[1] - Up[1] * ToLight[0] };
		float Length = std::sqrt(Dot3(X, X));
		for (int i = 0; i < 3; i++) X[i] /= Length;
		float Y[3] = { ToLight[1] * X[2] - ToLight[2] * X[1], ToLight[2] * X[0] - ToLight[0] * X[2], ToLight[0] * X[1] - ToLight[1] * X[0] };
		float HalfHeight = Radius * 0.5f * (1.0f + std::fabs(ToLight[2]));
		for (int i = 0; i < 3; i++) {
			Out[i][0] = X[i] / Radius;
			Out[i][1] = Y[i] / HalfHeight;
			Out[i][2] = -ToLight[i] / (2.0f * kHalfDepth);
			Out[i][3] = 0.0f;
		}
		Out[3][0] = 0.0f; Out[3][1] = 0.0f; Out[3][2] = 0.5f; Out[3][3] = 1.0f;
	}

	/// Rebases a BuildProjection matrix from centre-relative to absolute world positions.
	inline void MakeWorldSpace(const float Center[3], float M[4][4]) {
		for (int c = 0; c < 3; c++)
			M[3][c] -= Center[0] * M[0][c] + Center[1] * M[1][c] + Center[2] * M[2][c];
	}

	/// Whether a map drawn around Center for the light at BakedLight is too old for Player and Light.
	inline bool IsStale(const float Center[3], const float BakedLight[3], const float Player[3], const float Light[3], float Radius) {
		float Drift[3] = { Player[0] - Center[0], Player[1] - Center[1], Player[2] - Center[2] };
		float Limit = Radius * kDriftShare;
		return Dot3(Drift, Drift) > Limit * Limit || Dot3(BakedLight, Light) < kLightTurnCos;
	}

	/// What to do with the map this frame.
	enum RedrawKind {
		RedrawNone,		///< keep it
		RedrawBlend,	///< draw it again and blend over from the old one
		RedrawSwitch,	///< draw it again and use it at once
	};

	/// Decides on a redraw. SceneChanged: the pieces or the radius differ from the last draw, so the old map
	/// is not worth blending from; the same goes for a player more than a whole radius away. CanBlend: there
	/// is a second map to blend from. Blending: a blend is running, which an ordinary redraw waits for.
	inline RedrawKind ChooseRedraw(bool Baked, bool SceneChanged, bool CanBlend, bool Blending, const float Center[3],
		const float BakedLight[3], const float Player[3], const float Light[3], float Radius) {
		float Drift[3] = { Player[0] - Center[0], Player[1] - Center[1], Player[2] - Center[2] };
		if (!Baked || SceneChanged || Dot3(Drift, Drift) > Radius * Radius) return RedrawSwitch;
		if (Blending || !IsStale(Center, BakedLight, Player, Light, Radius)) return RedrawNone;
		return CanBlend ? RedrawBlend : RedrawSwitch;
	}

	/// Shadow strength factor for a light at height LightZ: 0 at and below the horizon, 1 from
	/// kFullStrengthHeight up. Below the horizon the terrain would otherwise shade everything.
	inline float HorizonFade(float LightZ) {
		float T = LightZ / kFullStrengthHeight;
		T = T < 0.0f ? 0.0f : (T > 1.0f ? 1.0f : T);
		return T * T * (3.0f - 2.0f * T);
	}

}
