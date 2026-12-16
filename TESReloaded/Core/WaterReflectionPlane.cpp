#include "WaterReflectionPlane.h"
#include "WaterReflectionPlaneMath.h"

using namespace WaterReflectionPlaneMath;

namespace WaterReflectionPlane {

static const int	kRingSize			= 3;
static const UInt32	kMaxQueries			= 256;
static const int	kMaxHeights			= 16;
static const UInt32	kReflectionPlane	= 0x44;
static const float	kPickMargin			= 1.5f;
static const int	kPickFrames			= 10;
static const float	kHeightTolerance	= 16.0f;
static const float	kMinScreenShare		= 0.001f;	///< share of the screen a height must cover to count as visible
static const UInt32	kNearWaterCellLookup = 0x0065E5E0;

/// One frame's water queries: the query pool (grown on demand, kept across frames) and the surface
/// height of each query issued in the slot's current use.
struct Slot {
	std::vector<IDirect3DQuery9*>	Queries;
	std::vector<float>				Heights;
};

static Slot						Ring[kRingSize];
static UInt32					Serial = 0;
static IDirect3DQuery9*			OpenQuery = NULL;
static bool						Engaged = false;
static bool						WasReleased = true;
static bool						ReengagePending = false;
static const void*				LastWorldKey = NULL;
static PickState				Pick = {};
static FadeState				Ramp = {};
static bool						HasRenderedPlane = false;
static float					LastRenderedPlane = 0.0f;
static std::vector<DrawSample>	Samples;
static void*					PassOwner = NULL;

static const void* CurrentWorldKey() {
	TESWorldSpace* World = Player->GetWorldSpace();
	return World ? (const void*)World : (const void*)Player->parentCell;
}

static bool HoldsQueries() {
	for (const Slot& S : Ring) {
		if (!S.Queries.empty()) return true;
	}
	return false;
}

static void ReleaseQueries() {
	OpenQuery = NULL;
	for (Slot& S : Ring) {
		for (IDirect3DQuery9* Query : S.Queries) Query->Release();
		S.Queries.clear();
		S.Heights.clear();
	}
}

/// Turns a slot's queries into Samples without waiting. False when any query is not ready or failed:
/// the last-issued queries are the likeliest to lag, so a partial frame would under-count that water.
static bool ReadSlot(const Slot& S) {
	Samples.clear();
	for (size_t i = 0; i < S.Heights.size(); i++) {
		DWORD Pixels = 0;
		if (S.Queries[i]->GetData(&Pixels, sizeof(DWORD), 0) != S_OK) return false;
		Samples.push_back({ S.Heights[i], (unsigned)Pixels });
	}
	return true;
}

static void LogPick(bool HadPlane, float OldPlane, const HeightScore* Scores, int Count) {
	char Text[512] = "";
	size_t Length = 0;
	for (int i = 0; i < Count; i++) {
		int Written = snprintf(Text + Length, sizeof(Text) - Length, " %.0f:%u", Scores[i].Height, Scores[i].Pixels);
		if (Written < 0 || (size_t)Written >= sizeof(Text) - Length) break;
		Length += Written;
	}
	if (HadPlane)
		Logger::Log("[WaterPlane] pick %.0f -> %.0f (scores%s)", OldPlane, Pick.Plane, Text);
	else
		Logger::Log("[WaterPlane] pick none -> %.0f (scores%s)", Pick.Plane, Text);
}

/// Folds a slot's results into the pick and advances the fade toward it.
static void UpdateFromResults(const Slot& Source) {
	HeightScore Scores[kMaxHeights];
	int Count = ReadSlot(Source) ?
		ScoreHeights(Samples.data(), (int)Samples.size(), TheRenderManager->CameraPosition.z, kHeightTolerance, Scores, kMaxHeights) : 0;
	const PickParams Params = { kPickMargin, kPickFrames, kHeightTolerance,
		(unsigned)(kMinScreenShare * TheRenderManager->width * TheRenderManager->height) };
	bool HadPlane = Pick.HasPlane;
	float OldPlane = Pick.Plane;
	UpdatePick(Pick, Scores, Count, Params);
	if (TheSettingManager->SettingsMain.Develop.NearShellDebug && Pick.HasPlane && (!HadPlane || Pick.Plane != OldPlane))
		LogPick(HadPlane, OldPlane, Scores, Count);
	StepFade(Ramp, Pick.HasPlane, Pick.Plane, kHeightTolerance, (float)TheFrameRateManager->ElapsedTime,
		TheSettingManager->SettingsMain.Main.WaterReflectionFadeTime);
}

void BeginFrame() {

	bool Enabled = TheSettingManager->SettingsMain.Main.WaterReflectionPlanePick;
	bool Released = !Enabled || !Player || !Tes || !Player->GetWorldSpace() ||
		TheShaderManager->IsUnderwaterEffectActive(TheRenderManager->CameraPosition.z);
	const void* WorldKey = Player ? CurrentWorldKey() : NULL;

	if (!Enabled && HoldsQueries()) ReleaseQueries();
	// Interiors bind a static reflection texture instead of running the pass, so an exterior plane
	// recorded before the door must not drive the shaders there (w = 0, as on a fresh load).
	if (Player && Tes && !Player->GetWorldSpace()) HasRenderedPlane = false;
	if (!Released && (WasReleased || WorldKey != LastWorldKey)) Reset();
	WasReleased = Released;
	LastWorldKey = WorldKey;
	Engaged = !Released;
	if (ReengagePending && HasRenderedPlane) {
		ResetFade(Ramp, true, LastRenderedPlane);
		ReengagePending = false;
	}

	// The oldest slot, issued two frames ago, is read and then reissued as this frame's slot.
	Slot& Oldest = Ring[(Serial + kRingSize - 2) % kRingSize];
	if (Engaged && !ReengagePending) UpdateFromResults(Oldest);
	Serial++;
	Ring[Serial % kRingSize].Heights.clear();

	TheShaderManager->ShaderConst.Water.reflectionPlane = D3DXVECTOR4(LastRenderedPlane, Engaged ? Ramp.Fade : 1.0f,
		kHeightTolerance, Enabled && HasRenderedPlane && !ReengagePending ? 1.0f : 0.0f);

}

void OnWaterDraw(float SurfaceHeight) {

	if (!Engaged) return;
	IDirect3DDevice9* Device = TheRenderManager->device;
	EndQuery();
	Slot& Current = Ring[Serial % kRingSize];
	UInt32 Index = (UInt32)Current.Heights.size();
	if (!Device || Index >= kMaxQueries) return;
	if (Index == Current.Queries.size()) {
		IDirect3DQuery9* Query = NULL;
		if (FAILED(Device->CreateQuery(D3DQUERYTYPE_OCCLUSION, &Query)) || !Query) return;
		Current.Queries.push_back(Query);
	}
	OpenQuery = Current.Queries[Index];
	OpenQuery->Issue(D3DISSUE_BEGIN);
	Current.Heights.push_back(std::floor(SurfaceHeight + 0.5f));

}

void EndQuery() {
	if (!OpenQuery) return;
	OpenQuery->Issue(D3DISSUE_END);
	OpenQuery = NULL;
}

void Reset() {
	ReleaseQueries();
	Pick = {};
	HasRenderedPlane = false;
	ReengagePending = true;
}

bool OverrideActive() {
	return Engaged && !ReengagePending && Ramp.HasPlane;
}

float OverridePlane() {
	return Ramp.Plane;
}

void BeginReflectionPass(void* Owner) {
	PassOwner = Owner;
	if (OverrideActive()) *(float*)((UInt8*)Owner + kReflectionPlane) = OverridePlane();
}

UInt32 __fastcall TrackNearWaterCellLookup(void* PlayerRef, void* Edx, float Radius) {
	if (OverrideActive()) return 0;
	return ThisCall(kNearWaterCellLookup, PlayerRef, Radius);
}

void AfterReflectionPass(void* Owner) {
	PassOwner = NULL;
	float Plane = *(float*)((UInt8*)Owner + kReflectionPlane);
	if (TheSettingManager->SettingsMain.Develop.NearShellDebug && (!HasRenderedPlane || Plane != LastRenderedPlane)) {
		if (HasRenderedPlane)
			Logger::Log("[WaterPlane] rendered %.0f -> %.0f", LastRenderedPlane, Plane);
		else
			Logger::Log("[WaterPlane] rendered none -> %.0f", Plane);
	}
	LastRenderedPlane = Plane;
	HasRenderedPlane = true;
}

float ReflectionPlaneHeight(float Fallback) {
	if (PassOwner) return *(float*)((UInt8*)PassOwner + kReflectionPlane);
	return HasRenderedPlane ? LastRenderedPlane : Fallback;
}

}
