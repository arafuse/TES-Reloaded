#include "GrassTrailMap.h"

namespace GrassTrailMap {

namespace {

const float kPi = 3.14159265358979f;
const float kStampMarginCells = 1.5f;
const float kBilinearPadCells = 0.5f;
const uint16_t kNeutral = 32768;
const int kDirtyChunk = 8;
const int kChunks = kSize / kDirtyChunk;
const uint64_t kAllChunks = ~0ull;

// Feet clearance, in world units, up to which a layer is pressed fully and from which it is not pressed at all.
// The full range absorbs the gap a character controller leaves on slopes; the end follows typical plant heights.
struct ClearanceRange { float Full, None; };
const ClearanceRange kClearance[Layer_Count] = {
	{16.0f, 80.0f},		// Layer_Tall
	{12.0f, 32.0f},		// Layer_Ground
	{48.0f, 160.0f},	// Layer_Shrub
};

float MinF(float A, float B) { return A < B ? A : B; }
float MaxF(float A, float B) { return A > B ? A : B; }
int MinI(int A, int B) { return A < B ? A : B; }
int MaxI(int A, int B) { return A > B ? A : B; }
float Saturate(float V) { return MinF(MaxF(V, 0.0f), 1.0f); }
float Smooth01(float T) { return T * T * (3.0f - 2.0f * T); }

float SmoothStep(float A, float B, float X) {
	return Smooth01(Saturate((X - A) / (B - A)));
}

int PosMod(int V) {
	int R = V % kSize;
	return R < 0 ? R + kSize : R;
}

uint16_t Quantise01(float V) {
	return (uint16_t)(Saturate(V) * 65535.0f + 0.5f);
}

uint16_t EncodeSigned(float V) {
	return Quantise01(V * 0.5f + 0.5f);
}

float DecodeSigned(uint16_t V) {
	return V / 65535.0f * 2.0f - 1.0f;
}

void ClearTexel(uint16_t* Texel) {
	Texel[0] = kNeutral;
	Texel[1] = kNeutral;
	Texel[2] = 0;
	Texel[3] = 0;
}

}

float SpringOmega(float Springiness) {
	return kPi * (0.5f + 0.7f * Saturate(Springiness));
}

float SpringWeight(float Age, float Recovery, float Springiness) {
	if (Age < 0.0f) return 0.0f;
	float T = Age / Recovery;
	if (T >= 1.0f) return 0.0f;
	return (1.0f - T) * std::cos(SpringOmega(Springiness) * T);
}

float ClearanceStrength(LayerId Id, float Clearance) {
	return 1.0f - SmoothStep(kClearance[Id].Full, kClearance[Id].None, Clearance);
}

Map::Map(float CellSize, bool WithGround) : CellSizeValue(CellSize) {
	for (int L = 0; L < Layer_Count; ++L) Layers[L].Enabled = WithGround || L != Layer_Ground;
	Reset();
}

int Map::CellOf(float World) const {
	return (int)std::floor(World / CellSizeValue);
}

void Map::ClearLayerAll(Layer& L) {
	if (!L.Enabled) return;
	L.Cells.resize((size_t)kSize * kSize * 4);
	for (int I = 0; I < kSize * kSize; ++I) ClearTexel(&L.Cells[(size_t)I * 4]);
	L.Live.assign(kSize, 0);
	L.LiveMin.assign(kSize, 0);
	L.LiveMax.assign(kSize, 0);
	L.DirtyMask.assign(kSize, kAllChunks);
}

void Map::Reset() {
	for (int L = 0; L < Layer_Count; ++L) ClearLayerAll(Layers[L]);
	HasWindow = false;
	OriginCellX = 0;
	OriginCellY = 0;
	SweepCursor = 0;
	NowNValue = 0.0f;
	RecoveryValue = 1.0f;
	SpringinessValue = 0.0f;
}

void Map::MarkDirty(Layer& L, int Row, int Col) {
	L.DirtyMask[Row] |= 1ull << (Col / kDirtyChunk);
}

void Map::ClearColumns(int CellStart, int Count) {
	for (int L = 0; L < Layer_Count; ++L) {
		Layer& Lay = Layers[L];
		if (!Lay.Enabled) continue;
		for (int C = 0; C < Count; ++C) {
			int Col = PosMod(CellStart + C);
			for (int Row = 0; Row < kSize; ++Row) {
				ClearTexel(&Lay.Cells[((size_t)Row * kSize + Col) * 4]);
				MarkDirty(Lay, Row, Col);
			}
		}
	}
}

void Map::ClearRows(int CellStart, int Count) {
	for (int L = 0; L < Layer_Count; ++L) {
		Layer& Lay = Layers[L];
		if (!Lay.Enabled) continue;
		for (int C = 0; C < Count; ++C) {
			int Row = PosMod(CellStart + C);
			for (int Col = 0; Col < kSize; ++Col) ClearTexel(&Lay.Cells[((size_t)Row * kSize + Col) * 4]);
			Lay.Live[Row] = 0;
			Lay.DirtyMask[Row] = kAllChunks;
		}
	}
}

void Map::ClipLiveSpans(int MinCell, int MaxCell) {
	for (int L = 0; L < Layer_Count; ++L) {
		Layer& Lay = Layers[L];
		if (!Lay.Enabled) continue;
		for (int Row = 0; Row < kSize; ++Row) {
			if (!Lay.Live[Row]) continue;
			Lay.LiveMin[Row] = MaxI(Lay.LiveMin[Row], MinCell);
			Lay.LiveMax[Row] = MinI(Lay.LiveMax[Row], MaxCell);
			if (Lay.LiveMin[Row] > Lay.LiveMax[Row]) Lay.Live[Row] = 0;
		}
	}
}

float Map::AgeOf(uint16_t TimeValue) const {
	float D = NowNValue - TimeValue / 65535.0f;
	D -= std::floor(D + 0.5f);
	return D * kTimePeriod;
}

uint16_t Map::PressTime(float Hold) const {
	float T = NowNValue + Hold / kTimePeriod;
	return Quantise01(T - std::floor(T));
}

float Map::Weight(LayerId Id, uint16_t Peak, uint16_t TimeValue) const {
	if (Peak == 0) return 0.0f;
	float SpringAge = MaxF(AgeOf(TimeValue), 0.0f);
	float W = SpringWeight(SpringAge, RecoveryValue, Id == Layer_Ground ? 0.0f : SpringinessValue);
	return Peak / 65535.0f * W;
}

void Map::SweepLayer(Layer& L) {
	if (!L.Enabled) return;
	for (int N = 0; N < kSweepRowsPerFrame; ++N) {
		int Row = (SweepCursor + N) % kSize;
		if (!L.Live[Row]) continue;
		int NewMin = 0, NewMax = -1;
		bool Any = false;
		for (int Cell = L.LiveMin[Row]; Cell <= L.LiveMax[Row]; ++Cell) {
			int Col = PosMod(Cell);
			uint16_t* Texel = &L.Cells[((size_t)Row * kSize + Col) * 4];
			if (Texel[2] == 0) continue;
			if (AgeOf(Texel[3]) >= RecoveryValue) {
				Texel[0] = kNeutral;
				Texel[1] = kNeutral;
				Texel[2] = 0;
				MarkDirty(L, Row, Col);
			} else {
				if (!Any) NewMin = Cell;
				NewMax = Cell;
				Any = true;
			}
		}
		L.Live[Row] = Any ? 1 : 0;
		L.LiveMin[Row] = NewMin;
		L.LiveMax[Row] = NewMax;
	}
}

void Map::BeginFrame(float PlayerX, float PlayerY, double Now, float Recovery, float Springiness) {
	double Frac = std::fmod(Now, (double)kTimePeriod);
	if (Frac < 0.0) Frac += kTimePeriod;
	int Ticks = (int)(Frac / kTimePeriod * 65535.0 + 0.5);
	NowNValue = (float)MinI(Ticks, 65535) / 65535.0f;
	RecoveryValue = MinF(MaxF(Recovery, kMinRecovery), kMaxRecovery);
	SpringinessValue = Saturate(Springiness);

	int WantX = CellOf(PlayerX) - kSize / 2;
	int WantY = CellOf(PlayerY) - kSize / 2;
	if (!HasWindow) {
		OriginCellX = WantX;
		OriginCellY = WantY;
		HasWindow = true;
	} else {
		float CentreX = (OriginCellX + kSize / 2) * CellSizeValue;
		float CentreY = (OriginCellY + kSize / 2) * CellSizeValue;
		float RecentreDistance = kRecentreCells * CellSizeValue;
		int ShiftX = std::fabs(PlayerX - CentreX) > RecentreDistance ? WantX - OriginCellX : 0;
		int ShiftY = std::fabs(PlayerY - CentreY) > RecentreDistance ? WantY - OriginCellY : 0;
		if (ShiftX >= kSize || ShiftX <= -kSize || ShiftY >= kSize || ShiftY <= -kSize) {
			for (int L = 0; L < Layer_Count; ++L) ClearLayerAll(Layers[L]);
			if (ShiftX != 0) OriginCellX = WantX;
			if (ShiftY != 0) OriginCellY = WantY;
		} else {
			if (ShiftX != 0) {
				if (ShiftX > 0) ClearColumns(OriginCellX + kSize, ShiftX);
				else ClearColumns(WantX, -ShiftX);
				OriginCellX = WantX;
				ClipLiveSpans(OriginCellX, OriginCellX + kSize - 1);
			}
			if (ShiftY != 0) {
				if (ShiftY > 0) ClearRows(OriginCellY + kSize, ShiftY);
				else ClearRows(WantY, -ShiftY);
				OriginCellY = WantY;
			}
		}
	}

	for (int L = 0; L < Layer_Count; ++L) SweepLayer(Layers[L]);
	SweepCursor = (SweepCursor + kSweepRowsPerFrame) % kSize;
}

bool Map::InWindow(int CellX, int CellY) const {
	return HasWindow && CellX >= OriginCellX && CellX < OriginCellX + kSize
		&& CellY >= OriginCellY && CellY < OriginCellY + kSize;
}

void Map::StampLayer(LayerId Id, const Source& S, float Radius, float Strength) {
	Layer& L = Layers[Id];
	if (Radius <= 0.0f || Strength <= 0.0f || !L.Enabled) return;
	float Reach = Radius + kStampMarginCells * CellSizeValue;
	int X0 = MaxI(CellOf(S.X - Reach), OriginCellX);
	int X1 = MinI(CellOf(S.X + Reach), OriginCellX + kSize - 1);
	int Y0 = MaxI(CellOf(S.Y - Reach), OriginCellY);
	int Y1 = MinI(CellOf(S.Y + Reach), OriginCellY + kSize - 1);
	uint16_t NowT = PressTime(S.Hold);
	for (int CY = Y0; CY <= Y1; ++CY) {
		int Row = PosMod(CY);
		for (int CX = X0; CX <= X1; ++CX) {
			float DX = (CX + 0.5f) * CellSizeValue - S.X;
			float DY = (CY + 0.5f) * CellSizeValue - S.Y;
			float D = std::sqrt(DX * DX + DY * DY);
			if (D > Reach) continue;

			float VecX, VecY, Peak;
			float DirX = D > 0.0f ? DX / D : 0.0f;
			float DirY = D > 0.0f ? DY / D : 0.0f;
			if (Id != Layer_Ground) {
				float T = Saturate(D / Radius);
				float Influence = Strength * (1.0f - Smooth01(T));
				float Fade = SmoothStep(0.0f, 0.3f, T);
				VecX = DirX * Influence * Fade;
				VecY = DirY * Influence * Fade;
				Peak = Influence;
			} else {
				float Spread = Saturate(1.0f - D / Radius);
				float Pull = Strength * D * Spread * Spread / kPullScale;
				VecX = DirX * Pull;
				VecY = DirY * Pull;
				Peak = Strength * SmoothStep(Radius, 0.35f * Radius, D);
			}

			int Col = PosMod(CX);
			uint16_t* Texel = &L.Cells[((size_t)Row * kSize + Col) * 4];
			uint16_t QPeak = Quantise01(Peak);
			if (QPeak > 0) {
				float Cur = Weight(Id, Texel[2], Texel[3]);
				if (QPeak / 65535.0f >= Cur) {
					Texel[0] = EncodeSigned(VecX);
					Texel[1] = EncodeSigned(VecY);
					Texel[2] = QPeak;
					Texel[3] = NowT;
					if (!L.Live[Row]) {
						L.Live[Row] = 1;
						L.LiveMin[Row] = CX;
						L.LiveMax[Row] = CX;
					} else {
						L.LiveMin[Row] = MinI(L.LiveMin[Row], CX);
						L.LiveMax[Row] = MaxI(L.LiveMax[Row], CX);
					}
					MarkDirty(L, Row, Col);
				}
			} else if (Texel[2] == 0) {
				Texel[3] = NowT;
				MarkDirty(L, Row, Col);
			}
		}
	}
}

void Map::Stamp(const Source& S) {
	if (!HasWindow) return;
	StampLayer(Layer_Tall, S, S.TallRadius, ClearanceStrength(Layer_Tall, S.Clearance));
	StampLayer(Layer_Ground, S, S.GroundRadius, ClearanceStrength(Layer_Ground, S.Clearance));
	StampLayer(Layer_Shrub, S, S.ShrubRadius, ClearanceStrength(Layer_Shrub, S.Clearance));
}

void Map::CollectDirty(LayerId Id, std::vector<Rect>& Out) {
	Layer& L = Layers[Id];
	if (!L.Enabled) return;
	int Start = -1;
	uint64_t Band = 0;
	for (int Row = 0; Row <= kSize; ++Row) {
		uint64_t Mask = Row < kSize ? L.DirtyMask[Row] : 0;
		bool Joins = Start >= 0 && Mask != 0 && (Mask & (Band | (Band << 1) | (Band >> 1))) != 0;
		if (Start >= 0 && !Joins) {
			for (int C = 0; C < kChunks; ++C) {
				if (!(Band >> C & 1)) continue;
				int RunStart = C;
				while (C + 1 < kChunks && (Band >> (C + 1) & 1)) ++C;
				Rect R = {RunStart * kDirtyChunk, Start, (C + 1) * kDirtyChunk, Row};
				Out.push_back(R);
			}
			Start = -1;
			Band = 0;
		}
		if (Mask == 0) continue;
		if (Start < 0) Start = Row;
		Band |= Mask;
		L.DirtyMask[Row] = 0;
	}
}

const uint16_t* Map::Data(LayerId Id) const {
	return Layers[Id].Enabled ? Layers[Id].Cells.data() : NULL;
}

bool Map::LiveBounds(LayerId Id, WorldBounds& Out) const {
	const Layer& L = Layers[Id];
	if (!L.Enabled) return false;
	bool Any = false;
	int MinX = 0, MaxX = 0, MinY = 0, MaxY = 0;
	for (int Row = 0; Row < kSize; ++Row) {
		if (!L.Live[Row]) continue;
		int CY = OriginCellY + PosMod(Row - OriginCellY);
		int X0 = MaxI(L.LiveMin[Row], OriginCellX);
		int X1 = MinI(L.LiveMax[Row], OriginCellX + kSize - 1);
		if (X0 > X1) continue;
		if (!Any) {
			MinX = X0; MaxX = X1; MinY = CY; MaxY = CY;
			Any = true;
		} else {
			MinX = MinI(MinX, X0); MaxX = MaxI(MaxX, X1);
			MinY = MinI(MinY, CY); MaxY = MaxI(MaxY, CY);
		}
	}
	if (!Any) return false;
	float Pad = kBilinearPadCells * CellSizeValue;
	float WinMinX = OriginCellX * CellSizeValue, WinMinY = OriginCellY * CellSizeValue;
	Out.MinX = MaxF(MinX * CellSizeValue - Pad, WinMinX);
	Out.MinY = MaxF(MinY * CellSizeValue - Pad, WinMinY);
	Out.MaxX = MinF((MaxX + 1) * CellSizeValue + Pad, WinMinX + WindowSize());
	Out.MaxY = MinF((MaxY + 1) * CellSizeValue + Pad, WinMinY + WindowSize());
	return true;
}

bool Map::LiveIn(LayerId Id, const WorldBounds& Box) const {
	const Layer& L = Layers[Id];
	if (!L.Enabled || !HasWindow) return false;
	float Pad = kBilinearPadCells * CellSizeValue;
	int X0 = MaxI(CellOf(Box.MinX - Pad), OriginCellX);
	int X1 = MinI(CellOf(Box.MaxX + Pad), OriginCellX + kSize - 1);
	int Y0 = MaxI(CellOf(Box.MinY - Pad), OriginCellY);
	int Y1 = MinI(CellOf(Box.MaxY + Pad), OriginCellY + kSize - 1);
	for (int CY = Y0; CY <= Y1 && X0 <= X1; ++CY) {
		int Row = PosMod(CY);
		if (L.Live[Row] && L.LiveMin[Row] <= X1 && L.LiveMax[Row] >= X0) return true;
	}
	return false;
}

float Map::CellSize() const { return CellSizeValue; }
float Map::WindowSize() const { return kSize * CellSizeValue; }
float Map::OriginX() const { return OriginCellX * CellSizeValue; }
float Map::OriginY() const { return OriginCellY * CellSizeValue; }
float Map::NowN() const { return NowNValue; }
float Map::Recovery() const { return RecoveryValue; }
float Map::Springiness() const { return SpringinessValue; }

const uint16_t* Map::TexelAt(LayerId Id, float WorldX, float WorldY) const {
	int CX = CellOf(WorldX), CY = CellOf(WorldY);
	if (!Layers[Id].Enabled || !InWindow(CX, CY)) return NULL;
	return &Layers[Id].Cells[((size_t)PosMod(CY) * kSize + PosMod(CX)) * 4];
}

CellValue Map::Decode(LayerId Id, float WorldX, float WorldY) const {
	CellValue V = {0.0f, 0.0f, 0.0f, 0.0f};
	const uint16_t* Texel = TexelAt(Id, WorldX, WorldY);
	if (!Texel) return V;
	V.VecX = DecodeSigned(Texel[0]);
	V.VecY = DecodeSigned(Texel[1]);
	V.Peak = Texel[2] / 65535.0f;
	V.TimeN = Texel[3] / 65535.0f;
	return V;
}

float Map::CurrentWeight(LayerId Id, float WorldX, float WorldY) const {
	const uint16_t* Texel = TexelAt(Id, WorldX, WorldY);
	if (!Texel) return 0.0f;
	return Weight(Id, Texel[2], Texel[3]);
}

}
