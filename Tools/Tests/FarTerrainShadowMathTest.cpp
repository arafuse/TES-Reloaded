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

static void RedrawRule() {
	float Center[3] = { 0.0f, 0.0f, 0.0f }, Same[3] = { 100.0f, 50.0f, 0.0f }, Walked[3] = { 17000.0f, 0.0f, 0.0f };
	float Teleported[3] = { 0.0f, 70000.0f, 0.0f }, L[3], Turned[3];
	LightAt(30.0f, 90.0f, L);
	LightAt(30.4f, 90.0f, Turned);
	const bool Baked = true, Changed = true, CanBlend = true, Blending = true;
	CHECK(ChooseRedraw(!Baked, !Changed, CanBlend, !Blending, Center, L, Same, L, kRadius) == RedrawSwitch);
	CHECK(ChooseRedraw(Baked, Changed, CanBlend, !Blending, Center, L, Same, L, kRadius) == RedrawBlend);
	CHECK(ChooseRedraw(Baked, Changed, CanBlend, Blending, Center, L, Same, L, kRadius) == RedrawNone);
	CHECK(ChooseRedraw(Baked, Changed, !CanBlend, !Blending, Center, L, Same, L, kRadius) == RedrawSwitch);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, !Blending, Center, L, Teleported, L, kRadius) == RedrawSwitch);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, Blending, Center, L, Teleported, L, kRadius) == RedrawSwitch);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, !Blending, Center, L, Same, Turned, kRadius) == RedrawBlend);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, !Blending, Center, L, Walked, L, kRadius) == RedrawBlend);
	CHECK(ChooseRedraw(Baked, !Changed, !CanBlend, !Blending, Center, L, Same, Turned, kRadius) == RedrawSwitch);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, Blending, Center, L, Same, Turned, kRadius) == RedrawNone);
	CHECK(ChooseRedraw(Baked, !Changed, CanBlend, !Blending, Center, L, Same, L, kRadius) == RedrawNone);
}

// Mirror of FarTerrainLit in ShadowsExteriors.fx.hlsl, in texels and normalized depth. Keep in step.
static const float kTexelUnits = 64.0f;
static const float kFlatBias = 64.0f / (2.0f * kHalfDepth);
static const float kMaxSlope = 2000.0f / (2.0f * kHalfDepth);

static float Shorter(float A, float B) { return std::fabs(A) < std::fabs(B) ? A : B; }
static float Limit(float V) { return V < -kMaxSlope ? -kMaxSlope : (V > kMaxSlope ? kMaxSlope : V); }
static float Weight(float D) { float W = 1.5f - std::fabs(D); return W < 0.0f ? 0.0f : (W > 1.0f ? 1.0f : W); }

template <typename Map>
static float FarTerrainLit(Map Depth, float X, float Y, float Receiver) {
	float CX = std::floor(X), CY = std::floor(Y), OX = X - CX - 0.5f, OY = Y - CY - 0.5f;
	auto At = [&](int DX, int DY) { return Depth(CX + 0.5f + DX, CY + 0.5f + DY); };
	float SX = Limit(Shorter(At(0, 0) - At(-1, 0), At(1, 0) - At(0, 0)));
	float SY = Limit(Shorter(At(0, 0) - At(0, -1), At(0, 1) - At(0, 0)));
	float Lit = 0.0f;
	for (int DY = -1; DY <= 1; DY++)
		for (int DX = -1; DX <= 1; DX++) {
			float Expected = Receiver + SX * (DX - OX) + SY * (DY - OY) - kFlatBias;
			if (At(DX, DY) >= Expected) Lit += Weight(DX - OX) * Weight(DY - OY);
		}
	return Lit / 4.0f;
}

/// Sunlit slopes never shade themselves, even when the light only grazes them at 80 degrees.
static void PlainSlopesStayLit() {
	for (float Angle = 0.0f; Angle <= 80.0f; Angle += 10.0f)
		for (float Turn = 0.0f; Turn < 360.0f; Turn += 45.0f) {
			const float D2R = 3.14159265f / 180.0f;
			float Rise = std::tan(Angle * D2R) * kTexelUnits / (2.0f * kHalfDepth);
			float GX = Rise * std::cos(Turn * D2R), GY = Rise * std::sin(Turn * D2R);
			auto Slope = [=](float X, float Y) { return 0.5f + GX * X + GY * Y; };
			for (float X = 10.03f; X < 11.0f; X += 0.12f)
				for (float Y = 20.03f; Y < 21.0f; Y += 0.12f)
					CHECK_NEAR(FarTerrainLit(Slope, X, Y, Slope(X, Y)), 1.0, 1e-5);
		}
}

/// Land behind a ridge is dark, land beside its shadow is lit, and the edge between them is soft.
static void RidgeShadesLandBehindIt() {
	const float Gap = 3000.0f / (2.0f * kHalfDepth);
	auto Ground = [](float X, float) { return 0.5f + X * 0.0002f; };
	auto Map = [=](float X, float Y) { return X < 30.0f ? Ground(X, Y) - Gap : Ground(X, Y); };
	CHECK_NEAR(FarTerrainLit(Map, 20.3f, 7.6f, Ground(20.3f, 7.6f)), 0.0, 1e-5);
	CHECK_NEAR(FarTerrainLit(Map, 34.3f, 7.6f, Ground(34.3f, 7.6f)), 1.0, 1e-5);
	float Edge = FarTerrainLit(Map, 30.0f, 7.6f, Ground(30.0f, 7.6f));
	CHECK(Edge > 0.2f && Edge < 0.8f);
}

/// The shader adds (1 - Coverage) * (Far - 1) to a closer shadow already faded to lit; that must equal
/// fading to the far shadow instead.
static void JoinFadesToFarShadow() {
	for (float Coverage = 0.0f; Coverage <= 1.0f; Coverage += 0.25f)
		for (float Close = 0.5f; Close <= 1.0f; Close += 0.25f)
			for (float Far = 0.5f; Far <= 1.0f; Far += 0.25f) {
				float FadedToLit = 1.0f + (Close - 1.0f) * Coverage;
				CHECK_NEAR(FadedToLit + (1.0f - Coverage) * (Far - 1.0f), Far + (Close - Far) * Coverage, 1e-6);
			}
}

int main() {
	PeakShadesPointBehindIt();
	CoversMarchRange();
	WorldSpaceMatchesRelative();
	Staleness();
	Horizon();
	RedrawRule();
	PlainSlopesStayLit();
	RidgeShadesLandBehindIt();
	JoinFadesToFarShadow();
	if (Failures) { std::printf("FarTerrainShadowMathTest: %d failure(s)\n", Failures); return 1; }
	std::printf("FarTerrainShadowMathTest: all passed\n");
	return 0;
}
