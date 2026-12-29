#include "FarTerrainShadowMath.h"
#include <cstdio>
#include <cmath>

using namespace FarTerrainShadowMath;

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)
#define CHECK_NEAR(a, b, eps) do { double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (eps))) { std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, va_, #b, vb_); ++Failures; } } while (0)

static const float kRadius = 65536.0f;

struct Projected { float X, Y, Z; };

static void LightAt(float ElevationDeg, float AzimuthDeg, float Out[3]) {
	const float D2R = 3.14159265f / 180.0f;
	Out[0] = std::cos(ElevationDeg * D2R) * std::cos(AzimuthDeg * D2R);
	Out[1] = std::cos(ElevationDeg * D2R) * std::sin(AzimuthDeg * D2R);
	Out[2] = std::sin(ElevationDeg * D2R);
}

static Projected Apply(const float M[4][4], float X, float Y, float Z) {
	Projected P;
	P.X = X * M[0][0] + Y * M[1][0] + Z * M[2][0] + M[3][0];
	P.Y = X * M[0][1] + Y * M[1][1] + Z * M[2][1] + M[3][1];
	P.Z = X * M[0][2] + Y * M[1][2] + Z * M[2][2] + M[3][2];
	return P;
}

/// A peak up-light of an air point lands on the same texel, nearer the light.
static void PeakShadesPointBehindIt() {
	for (float Elevation = 3.0f; Elevation <= 90.0f; Elevation += 14.5f) {
		float L[3], M[4][4];
		LightAt(Elevation, 37.0f, L);
		BuildProjection(L, kRadius, M);
		float Air[3] = { 9000.0f, -4000.0f, 1500.0f };
		Projected A = Apply(M, Air[0], Air[1], Air[2]);
		Projected Peak = Apply(M, Air[0] + L[0] * 60000.0f, Air[1] + L[1] * 60000.0f, Air[2] + L[2] * 60000.0f);
		CHECK_NEAR(A.X, Peak.X, 1e-4);
		CHECK_NEAR(A.Y, Peak.Y, 1e-4);
		CHECK(Peak.Z < A.Z);
		CHECK(Peak.Z > 0.0f && A.Z < 1.0f);
	}
}

/// The light march's 20000-unit reach plus the allowed drift, at camera heights up to mountain tops,
/// stays inside the map at every light height.
static void CoversMarchRange() {
	const float Reach = 20000.0f + kRadius * kDriftShare;
	for (float Elevation = 0.5f; Elevation <= 90.0f; Elevation += 5.0f)
		for (float Azimuth = 0.0f; Azimuth < 360.0f; Azimuth += 45.0f)
			for (float Around = 0.0f; Around < 360.0f; Around += 30.0f)
				for (float Height = -20000.0f; Height <= 20000.0f; Height += 10000.0f) {
					float L[3], Dir[3], M[4][4];
					LightAt(Elevation, Azimuth, L);
					LightAt(0.0f, Around, Dir);
					BuildProjection(L, kRadius, M);
					Projected P = Apply(M, Dir[0] * Reach, Dir[1] * Reach, Height);
					CHECK(std::fabs(P.X) <= 1.0f && std::fabs(P.Y) <= 1.0f && P.Z >= 0.0f && P.Z <= 1.0f);
				}
}

static void WorldSpaceMatchesRelative() {
	float L[3], Relative[4][4], World[4][4];
	float Center[3] = { -183250.0f, 212000.0f, 9000.0f };
	LightAt(20.0f, 200.0f, L);
	BuildProjection(L, kRadius, Relative);
	BuildProjection(L, kRadius, World);
	MakeWorldSpace(Center, World);
	Projected A = Apply(Relative, 12000.0f, -7000.0f, 800.0f);
	Projected B = Apply(World, Center[0] + 12000.0f, Center[1] - 7000.0f, Center[2] + 800.0f);
	const double Texel = 2.0 / 2048.0;
	CHECK_NEAR(A.X, B.X, Texel * 0.05);
	CHECK_NEAR(A.Y, B.Y, Texel * 0.05);
	CHECK_NEAR(A.Z, B.Z, 5.0 / (2.0 * kHalfDepth));
}

static void Staleness() {
	float Center[3] = { 0.0f, 0.0f, 0.0f }, Same[3] = { 100.0f, 50.0f, 0.0f }, Away[3] = { 17000.0f, 0.0f, 0.0f };
	float L[3], Nudged[3], Turned[3];
	LightAt(30.0f, 90.0f, L);
	LightAt(30.1f, 90.0f, Nudged);
	LightAt(30.4f, 90.0f, Turned);
	CHECK(!IsStale(Center, L, Same, L, kRadius));
	CHECK(!IsStale(Center, L, Same, Nudged, kRadius));
	CHECK(IsStale(Center, L, Same, Turned, kRadius));
	CHECK(IsStale(Center, L, Away, L, kRadius));
}

static void Horizon() {
	CHECK_NEAR(HorizonFade(-0.5f), 0.0, 0.0);
	CHECK_NEAR(HorizonFade(0.0f), 0.0, 0.0);
	CHECK_NEAR(HorizonFade(0.025f), 0.5, 1e-5);
	CHECK_NEAR(HorizonFade(0.05f), 1.0, 1e-5);
	CHECK_NEAR(HorizonFade(1.0f), 1.0, 0.0);
}

int main() {
	PeakShadesPointBehindIt();
	CoversMarchRange();
	WorldSpaceMatchesRelative();
	Staleness();
	Horizon();
	if (Failures) { std::printf("FarTerrainShadowMathTest: %d failure(s)\n", Failures); return 1; }
	std::printf("FarTerrainShadowMathTest: all passed\n");
	return 0;
}
