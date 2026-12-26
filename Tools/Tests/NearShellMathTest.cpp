#include "NearShellMath.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

using namespace NearShellMath;

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %.9g, %s = %.9g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

static const double D24 = 16777215.0;
static const float Boundary = 50.0f;
static const float FarPlane = 400000.0f;

static unsigned Seed = 1;
static double Rand(double Lo, double Hi) {
	Seed = Seed * 1664525u + 1013904223u;
	return Lo + (Hi - Lo) * (Seed / 4294967296.0);
}

/// A depth value as a D24 buffer stores it and a shader reads it back.
static float ThroughD24(double Depth) { return (float)(std::floor(Depth * D24 + 0.5) / D24); }

/// View depth a shader decodes, with the arithmetic of readDepth in ShadowsExteriors.fx.hlsl.
static double DecodeViewDepth(const DepthRow& R, float Depth) {
	float NearZ = R.Row43 / R.Row33;
	float FarZ = (R.Row33 * NearZ) / (R.Row33 - 1.0f);
	return (NearZ * FarZ) / ((Depth * (FarZ - NearZ)) - FarZ);
}

struct Mat { float m[4][4]; };

static Mat Mul(const Mat& A, const Mat& B) {
	Mat R;
	for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
		float s = A.m[i][0] * B.m[0][j];
		for (int k = 1; k < 4; k++) s = s + A.m[i][k] * B.m[k][j];
		R.m[i][j] = s;
	}
	return R;
}

/// One component of a vertex shader's position transform, in the GPU's 32-bit float.
static float Dp4(const float Row[4], const float P[3]) {
	float s = Row[0] * P[0];
	s = s + Row[1] * P[1];
	s = s + Row[2] * P[2];
	return s + Row[3];
}

static Mat Projection(const DepthRow& R) {
	Mat P = {};
	P.m[0][0] = 1.3f; P.m[1][1] = 2.3f; P.m[2][2] = R.Row33; P.m[2][3] = R.Row43; P.m[3][2] = 1.0f;
	return P;
}

/// Share of random land triangles crossing the boundary with a point neither pass draws. Land vertices
/// hold absolute heights, so the camera height sets the magnitude the transforms round at.
static double CrackedShare(float Near, double Height, bool ViewProjFirst) {
	ShellDepth S = ComputeShellDepth(Near, Boundary);
	float Clear = ThroughD24(S.ClearDepth);
	int Tested = 0, Cracked = 0;
	for (int t = 0; t < 400; t++) {
		double Pitch = Rand(-0.2, 1.3), Yaw = Rand(0.0, 6.283185);
		double Fw[3] = { std::cos(Pitch) * std::cos(Yaw), std::cos(Pitch) * std::sin(Yaw), -std::sin(Pitch) };
		double Rt[3] = { std::sin(Yaw), -std::cos(Yaw), 0.0 };
		double Up[3] = { Rt[1] * Fw[2] - Rt[2] * Fw[1], Rt[2] * Fw[0] - Rt[0] * Fw[2], Rt[0] * Fw[1] - Rt[1] * Fw[0] };
		double Eye[3] = { Rand(0, 4096), Rand(0, 4096), Height };
		Mat V = {}, W = {};
		for (int i = 0; i < 3; i++) {
			V.m[0][i] = (float)Rt[i]; V.m[1][i] = (float)Up[i]; V.m[2][i] = (float)Fw[i];
			W.m[i][i] = 1.0f; W.m[i][3] = (float)-Eye[i];
		}
		V.m[3][3] = W.m[3][3] = 1.0f;

		static const double Corner[3][2] = { { -70, -60 }, { 75, -50 }, { 0, 80 } };
		double Shift[2] = { Rand(-10, 10), Rand(-10, 10) };
		float P[3][3];
		for (int v = 0; v < 3; v++) {
			for (int i = 0; i < 2; i++) P[v][i] = (float)(Eye[i] + Fw[i] * Boundary + Corner[v][i] + Shift[i]);
			P[v][2] = (float)(Eye[2] + Fw[2] * Boundary + Rand(-20, 20));
		}

		double Z[2][3], Wc[2][3];
		DepthRow Rows[2] = { S.Raster, FiniteRow(Boundary, FarPlane) };
		for (int p = 0; p < 2; p++) {
			Mat Proj = Projection(Rows[p]);
			Mat MVP = ViewProjFirst ? Mul(Mul(Proj, V), W) : Mul(Proj, Mul(V, W));
			for (int v = 0; v < 3; v++) { Z[p][v] = Dp4(MVP.m[2], P[v]); Wc[p][v] = Dp4(MVP.m[3], P[v]); }
		}

		bool Crossed = false, Hole = false;
		for (int i = 0; i < 4000 && !Hole; i++) {
			double a = Rand(0, 1), b = Rand(0, 1);
			if (a + b > 1) { a = 1 - a; b = 1 - b; }
			double B[3] = { a, b, 1 - a - b };
			double Zs = 0, Ws = 0, Zf = 0;
			for (int v = 0; v < 3; v++) { Zs += B[v] * Z[0][v]; Ws += B[v] * Wc[0][v]; Zf += B[v] * Z[1][v]; }
			if (std::fabs(Ws - Boundary) > 1.0) continue;
			Crossed = true;
			bool ShellDraws = Zs <= Ws && ThroughD24(Zs / Ws) < Clear;
			Hole = Zf < 0 && !ShellDraws;
		}
		Tested += Crossed;
		Cracked += Hole;
	}
	CHECK(Tested > 100);
	return (double)Cracked / Tested;
}

static void NoCrackAtAnyHeight() {
	static const float Nears[] = { 1.0f, 1.1f, 5.0f, 10.0f, 15.0f };
	static const double Heights[] = { 500, 8000, 25000, 45000 };
	for (float n : Nears) for (double h : Heights) for (int Order = 0; Order < 2; Order++) {
		double Share = CrackedShare(n, h, Order != 0);
		if (Share > 0) { std::printf("near %g, height %g, order %d: %.1f%% of triangles crack\n", n, h, Order, Share * 100); ++Failures; }
	}
}

static void ClearDepthSurvivesD24() {
	static const float Nears[] = { 0.5f, 1.0f, 1.1f, 5.0f, 10.0f, 15.0f, 25.0f, 30.0f, 45.0f };
	for (float n : Nears) {
		ShellDepth S = ComputeShellDepth(n, Boundary);
		// Shaders treat a sample at or above ClearDepth as untouched, so the read-back may not fall below it.
		CHECK(ThroughD24(S.ClearDepth) >= S.ClearDepth);
		CHECK(ThroughD24(S.ClearDepth - 2.0 / D24) < S.ClearDepth);
		CHECK(S.ClearDepth < 1.0f);
		CHECK(S.CoveredMax < S.ClearDepth);
	}
}

static void ShellReachesJustPastTheBoundary() {
	static const float Nears[] = { 0.5f, 1.0f, 5.0f, 15.0f };
	for (float n : Nears) {
		ShellDepth S = ComputeShellDepth(n, Boundary);
		CHECK(S.Far > Boundary && S.Far <= Boundary * 1.01f);
		// Whatever the flatten's margin leaves alone must lie past the boundary, where far depth is right.
		CHECK(DecodeViewDepth(S.Decode, S.CoveredMax) >= Boundary - 0.005);
	}
}

static void DecodesItsOwnDepth() {
	static const float Nears[] = { 1.0f, 1.1f, 5.0f, 15.0f };
	for (float n : Nears) {
		ShellDepth S = ComputeShellDepth(n, Boundary);
		for (float z = n + 1.0f; z < Boundary; z += 1.0f)
			CHECK_NEAR(DecodeViewDepth(S.Decode, ThroughD24(S.Raster.Row33 + (double)S.Raster.Row43 / z)), z, 0.01);
	}
}

static void ClippedRowEndsAtTheShellsFarPlane() {
	ShellDepth S = ComputeShellDepth(1.0f, Boundary);
	CHECK_NEAR(S.Clipped.Row33 + S.Clipped.Row43 / S.Far, 1.0, 1e-6);
	CHECK_NEAR(S.Clipped.Row33 + S.Clipped.Row43 / S.Near, 0.0, 1e-6);
}

int main() {
	NoCrackAtAnyHeight();
	ClearDepthSurvivesD24();
	ShellReachesJustPastTheBoundary();
	DecodesItsOwnDepth();
	ClippedRowEndsAtTheShellsFarPlane();
	std::printf("%d failures\n", Failures);
	return Failures ? 1 : 0;
}
