#include <unordered_map>
#include <vector>
#include <algorithm>
#include "GrassTrail.h"
#include "GrassTrailMap.h"

namespace GrassTrail {

namespace {

using GrassTrailMap::Layer_Count;
using GrassTrailMap::kSize;

const double kMaxDeltaSeconds = 0.1;
const float  kTeleportDist = 1024.0f;
// An actor that moved less than this since the previous frame is stationary: it restamps every
// kStampMinInterval with a held press. A moving actor is stamped every frame with no hold.
const float  kStationaryDist = 0.05f;
const float  kStampMinInterval = 0.033f;
// At a steady frame rate a stationary actor restamps within 2 x kStampMinInterval, or once per frame
// when frames are longer; the press hold must outlast that or the bend jitters.
static_assert(GrassTrailMap::kStampHold >= 2.0f * kStampMinInterval && GrassTrailMap::kStampHold >= kMaxDeltaSeconds,
	"the press hold must cover a standing actor's restamp interval");
const size_t kMaxCachedStampers = 256;
const int    kStagingCount = 3;
// Smallest far-map stamp radius, in far cells: a smaller footprint can fall between cell centres and leave no mark.
const float  kFarMinStampCells = 1.5f;

struct LayerTextures {
	IDirect3DTexture9* Default = NULL;
	IDirect3DTexture9* Staging[kStagingCount] = {};
	IDirect3DSurface9* DefaultSurface = NULL;
	IDirect3DSurface9* StagingSurface[kStagingCount] = {};
	int NextStaging = 0;
	bool Enabled = false;
	bool HasBounds = false;
	GrassTrailMap::WorldBounds Bounds = {};
};

// One trail map and its textures. The fine map has every layer; the far map has no ground layer.
struct TrailSet {
	GrassTrailMap::Map* Map = NULL;
	LayerTextures Layers[Layer_Count];
};

// A stamper's position on the previous frame and the trail time of its last stamp.
struct StamperState { float X, Y, Z; double StampTime; };

TrailSet Fine;
TrailSet Far;
std::unordered_map<UInt32, StamperState> LastStamps;
std::vector<GrassTrailMap::Rect> DirtyRects;
const void* LastSpace = NULL;
bool HavePlayerPos = false;
float LastPlayerX = 0.0f, LastPlayerY = 0.0f;
double LastMs = -1.0;
double TrailClock = 0.0;

void ReleaseLayer(LayerTextures& L) {
	for (int I = 0; I < kStagingCount; I++) {
		if (L.StagingSurface[I]) L.StagingSurface[I]->Release();
		if (L.Staging[I]) L.Staging[I]->Release();
	}
	if (L.DefaultSurface) L.DefaultSurface->Release();
	if (L.Default) L.Default->Release();
	L = LayerTextures();
}

bool CreateLayer(IDirect3DDevice9* Device, LayerTextures& L, const char* Name) {
	bool Ok = SUCCEEDED(Device->CreateTexture(kSize, kSize, 1, 0, D3DFMT_A16B16G16R16, D3DPOOL_DEFAULT, &L.Default, NULL)) &&
		SUCCEEDED(L.Default->GetSurfaceLevel(0, &L.DefaultSurface));
	for (int I = 0; Ok && I < kStagingCount; I++) {
		Ok = SUCCEEDED(Device->CreateTexture(kSize, kSize, 1, 0, D3DFMT_A16B16G16R16, D3DPOOL_SYSTEMMEM, &L.Staging[I], NULL)) &&
			SUCCEEDED(L.Staging[I]->GetSurfaceLevel(0, &L.StagingSurface[I]));
	}
	if (!Ok) {
		Logger::Log("Grass trail map: could not create the %s texture", Name);
		ReleaseLayer(L);
	}
	return Ok;
}

// The shaders sample both maps of a vertex layer, so its fine and far textures exist together or not at all.
bool CreatePair(IDirect3DDevice9* Device, GrassTrailMap::LayerId Id, const char* FineName, const char* FarName) {
	bool Ok = CreateLayer(Device, Fine.Layers[Id], FineName) && CreateLayer(Device, Far.Layers[Id], FarName);
	if (!Ok) {
		ReleaseLayer(Fine.Layers[Id]);
		ReleaseLayer(Far.Layers[Id]);
	}
	Fine.Layers[Id].Enabled = Ok;
	Far.Layers[Id].Enabled = Ok;
	return Ok;
}

bool SupportsVertexTextures(IDirect3DDevice9* Device) {
	IDirect3D9* D3D = NULL;
	D3DDEVICE_CREATION_PARAMETERS Params;
	D3DDISPLAYMODE Mode;
	bool Supported = false;
	if (SUCCEEDED(Device->GetDirect3D(&D3D)) && SUCCEEDED(Device->GetCreationParameters(&Params)) &&
		SUCCEEDED(D3D->GetAdapterDisplayMode(Params.AdapterOrdinal, &Mode))) {
		Supported = SUCCEEDED(D3D->CheckDeviceFormat(Params.AdapterOrdinal, Params.DeviceType, Mode.Format,
			D3DUSAGE_QUERY_VERTEXTEXTURE | D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE, D3DFMT_A16B16G16R16));
	}
	if (D3D) D3D->Release();
	return Supported;
}

void ResetAll() {
	Fine.Map->Reset();
	Far.Map->Reset();
	LastStamps.clear();
}

void RefreshBounds(TrailSet& Set) {
	for (int Id = 0; Id < Layer_Count; Id++) {
		LayerTextures& L = Set.Layers[Id];
		L.HasBounds = L.Enabled && Set.Map->LiveBounds((GrassTrailMap::LayerId)Id, L.Bounds);
	}
}

void RefreshBounds() {
	RefreshBounds(Fine);
	RefreshBounds(Far);
}

void Upload(TrailSet& Set, GrassTrailMap::LayerId Id) {
	LayerTextures& L = Set.Layers[Id];
	if (!L.Enabled) return;
	DirtyRects.clear();
	Set.Map->CollectDirty(Id, DirtyRects);
	if (DirtyRects.empty()) return;
	IDirect3DSurface9* Staging = L.StagingSurface[L.NextStaging];
	L.NextStaging = (L.NextStaging + 1) % kStagingCount;
	const uint16_t* Data = Set.Map->Data(Id);
	for (const GrassTrailMap::Rect& R : DirtyRects) {
		RECT Region = { R.X0, R.Y0, R.X1, R.Y1 };
		D3DLOCKED_RECT Locked;
		if (FAILED(Staging->LockRect(&Locked, &Region, 0))) continue;
		const size_t RowBytes = (size_t)(R.X1 - R.X0) * 4 * sizeof(uint16_t);
		for (int Row = R.Y0; Row < R.Y1; Row++) {
			memcpy((BYTE*)Locked.pBits + (size_t)(Row - R.Y0) * Locked.Pitch,
				Data + ((size_t)Row * kSize + R.X0) * 4, RowBytes);
		}
		Staging->UnlockRect();
		POINT Dest = { R.X0, R.Y0 };
		TheRenderManager->device->UpdateSurface(Staging, &Region, L.DefaultSurface, &Dest);
	}
}

void Upload(TrailSet& Set) {
	for (int Id = 0; Id < Layer_Count; Id++) Upload(Set, (GrassTrailMap::LayerId)Id);
}

bool BoxOverlaps(const GrassTrailMap::WorldBounds& B, float MinX, float MinY, float MaxX, float MaxY) {
	return MaxX >= B.MinX && MinX <= B.MaxX && MaxY >= B.MinY && MinY <= B.MaxY;
}

// The fine map's live cells cluster around the player, so its single box is tight enough. Far-map
// actors scatter over the whole draw distance, so a box passing that test is checked row by row.
bool Reaches(GrassTrailMap::LayerId Id, float MinX, float MinY, float MaxX, float MaxY) {
	const LayerTextures& FineLayer = Fine.Layers[Id];
	if (FineLayer.Enabled && FineLayer.HasBounds && BoxOverlaps(FineLayer.Bounds, MinX, MinY, MaxX, MaxY)) return true;
	const LayerTextures& FarLayer = Far.Layers[Id];
	if (!FarLayer.Enabled || !FarLayer.HasBounds || !BoxOverlaps(FarLayer.Bounds, MinX, MinY, MaxX, MaxY)) return false;
	return Far.Map->LiveIn(Id, { MinX, MinY, MaxX, MaxY });
}

D3DXVECTOR4 WindowConstant(const GrassTrailMap::Map& Map) {
	return D3DXVECTOR4(Map.OriginX(), Map.OriginY(), Map.WindowSize(), 1.0f / Map.WindowSize());
}

// Height of a stamper's feet above the terrain; 0 (on the ground) where there is no loaded terrain to measure.
float TerrainClearance(const Stamper& S) {
	float Height = 0.0f;
	return Tes->GetTerrainHeight(S.X, S.Y, Height) ? S.Z - Height : 0.0f;
}

float FarRadius(float Radius) {
	return Radius > 0.0f ? (std::max)(Radius, kFarMinStampCells * GrassTrailMap::kFarCellSize) : 0.0f;
}

}

void Create(IDirect3DDevice9* Device) {
	if (!Fine.Map) Fine.Map = new GrassTrailMap::Map(GrassTrailMap::kCellSize, true);
	if (!Far.Map) Far.Map = new GrassTrailMap::Map(GrassTrailMap::kFarCellSize, false);
	Fine.Layers[GrassTrailMap::Layer_Ground].Enabled = CreateLayer(Device, Fine.Layers[GrassTrailMap::Layer_Ground], "ground");
	bool VertexTextures = SupportsVertexTextures(Device);
	if (!VertexTextures) Logger::Log("Grass trail map: vertex texture fetch unsupported, tall-grass bending off");
	if (VertexTextures && CreatePair(Device, GrassTrailMap::Layer_Tall, "tall", "far tall"))
		CreatePair(Device, GrassTrailMap::Layer_Shrub, "shrub", "far shrub");
	ResetAll();
	RefreshBounds();
	LastMs = -1.0;
	TrailClock = 0.0;
	HavePlayerPos = false;
}

void Update(const Stamper* Stampers, int Count, float PlayerX, float PlayerY, const void* Space, Constants& Out) {
	FrameProfiler::Scope ProfileScope(FrameProfiler::Buck_GrassTrail);
	if (!Fine.Map) return;

	if (!Space) {
		if (LastSpace) {
			LastSpace = NULL;
			ResetAll();
			RefreshBounds();
		}
		return;
	}

	double NowMs = TheFrameRateManager->GetPerformance();
	double Dt = LastMs < 0.0 ? 0.0 : (NowMs - LastMs) * 0.001;
	LastMs = NowMs;
	TrailClock += std::clamp(Dt, 0.0, kMaxDeltaSeconds);

	if (Space != LastSpace) {
		LastSpace = Space;
		ResetAll();
	}
	if (HavePlayerPos) {
		float Jx = PlayerX - LastPlayerX, Jy = PlayerY - LastPlayerY;
		if (Jx * Jx + Jy * Jy > kTeleportDist * kTeleportDist) ResetAll();
	}
	LastPlayerX = PlayerX;
	LastPlayerY = PlayerY;
	HavePlayerPos = true;

	const SettingsGrassStruct& Settings = TheSettingManager->SettingsGrass;
	Fine.Map->BeginFrame(PlayerX, PlayerY, TrailClock, Settings.CollisionRecoveryTime, Settings.CollisionSpringiness);
	Far.Map->BeginFrame(PlayerX, PlayerY, TrailClock, Settings.CollisionRecoveryTime, Settings.CollisionSpringiness);

	if (LastStamps.size() > kMaxCachedStampers) LastStamps.clear();
	int StampCount = Settings.CollisionEnabled ? Count : 0;
	for (int i = 0; i < StampCount; i++) {
		const Stamper& S = Stampers[i];
		auto It = LastStamps.find(S.RefId);
		bool Moving = false;
		if (It != LastStamps.end()) {
			float Dx = S.X - It->second.X, Dy = S.Y - It->second.Y, Dz = S.Z - It->second.Z;
			Moving = Dx * Dx + Dy * Dy + Dz * Dz >= kStationaryDist * kStationaryDist;
			It->second.X = S.X;
			It->second.Y = S.Y;
			It->second.Z = S.Z;
			if (!Moving && TrailClock - It->second.StampTime < kStampMinInterval) continue;
			It->second.StampTime = TrailClock;
		} else {
			LastStamps[S.RefId] = { S.X, S.Y, S.Z, TrailClock };
		}
		float Hold = Moving ? 0.0f : GrassTrailMap::kStampHold;
		float Clearance = TerrainClearance(S);
		float TallRadius = Settings.CollisionRadius * S.RadiusScale;
		float ShrubRadius = Settings.TreeCollision ? Settings.TreeCollisionRadius * S.RadiusScale : 0.0f;
		Fine.Map->Stamp({ S.X, S.Y, TallRadius, Settings.GroundcoverPressRadius * S.RadiusScale, ShrubRadius, Hold, Clearance });
		Far.Map->Stamp({ S.X, S.Y, FarRadius(TallRadius), 0.0f, FarRadius(ShrubRadius), Hold, Clearance });
	}

	Upload(Fine);
	Upload(Far);
	RefreshBounds();

	Out.Window = WindowConstant(*Fine.Map);
	Out.FarWindow = WindowConstant(*Far.Map);
	Out.Time = D3DXVECTOR4(Fine.Map->NowN(), GrassTrailMap::kTimePeriod, 1.0f / Fine.Map->Recovery(), GrassTrailMap::SpringOmega(Fine.Map->Springiness()));
}

void Reset() {
	if (!Fine.Map) return;
	ResetAll();
	RefreshBounds();
	LastMs = -1.0;
	TrailClock = 0.0;
	HavePlayerPos = false;
}

bool TallEnabled() { return Fine.Layers[GrassTrailMap::Layer_Tall].Enabled; }

bool GroundEnabled() { return Fine.Layers[GrassTrailMap::Layer_Ground].Enabled; }

bool ShrubEnabled() { return Fine.Layers[GrassTrailMap::Layer_Shrub].Enabled; }

bool TallReaches(float MinX, float MinY, float MaxX, float MaxY) { return Reaches(GrassTrailMap::Layer_Tall, MinX, MinY, MaxX, MaxY); }

bool GroundReaches(float MinX, float MinY, float MaxX, float MaxY) { return Reaches(GrassTrailMap::Layer_Ground, MinX, MinY, MaxX, MaxY); }

bool ShrubReaches(float MinX, float MinY, float MaxX, float MaxY) { return Reaches(GrassTrailMap::Layer_Shrub, MinX, MinY, MaxX, MaxY); }

IDirect3DTexture9* TallTexture() { return TallEnabled() ? Fine.Layers[GrassTrailMap::Layer_Tall].Default : NULL; }

IDirect3DTexture9* GroundTexture() { return GroundEnabled() ? Fine.Layers[GrassTrailMap::Layer_Ground].Default : NULL; }

IDirect3DTexture9* ShrubTexture() { return ShrubEnabled() ? Fine.Layers[GrassTrailMap::Layer_Shrub].Default : NULL; }

IDirect3DTexture9* FarTallTexture() { return TallEnabled() ? Far.Layers[GrassTrailMap::Layer_Tall].Default : NULL; }

IDirect3DTexture9* FarShrubTexture() { return ShrubEnabled() ? Far.Layers[GrassTrailMap::Layer_Shrub].Default : NULL; }

}
