#pragma once

#include <cstdint>
#include <cmath>
#include <cstring>
#include <vector>

/// CPU-side grass trail map: a toroidal 512x512 grid of 8-unit cells that remembers where actors
/// pressed the grass. Each layer is a RGBA16 image the renderer uploads as a texture, and the
/// spring recovery is evaluated per cell from its press time, so nothing is rewritten while the
/// grass springs back. Free of D3D so it can be tested standalone.
namespace GrassTrailMap {

/// Cells per side of the square window.
const int   kSize = 512;
/// World units per cell of the fine map.
const float kCellSize = 8.0f;
/// World units per cell of the coarse far map, which covers actors out to the grass draw distance.
const float kFarCellSize = 64.0f;
/// Seconds after which the stored press time wraps.
const float kTimePeriod = 256.0f;
/// Per-axis distance from the window centre, in cells, at which the window recentres on the player.
const int   kRecentreCells = 64;
/// Rows swept for expired cells per layer per BeginFrame.
const int   kSweepRowsPerFrame = 8;
/// Ground pull vectors are stored divided by this.
const float kPullScale = 32.0f;
/// Lower clamp of the recovery time in seconds.
const float kMinRecovery = 0.05f;
/// Upper clamp of the recovery time in seconds. Ages are signed (a held press is dated in the future), so an
/// expired cell must be swept long before its age reaches half the period and wraps negative.
const float kMaxRecovery = kTimePeriod * 0.25f;
/// Hold, in seconds, of a stationary actor's restamp: it must cover the restamp interval, or every restamp
/// snaps a slightly recovered bend back to full (visible jitter). Moving actors are stamped every frame with
/// no hold, because a held press rejects the weaker stamps of an actor walking slowly away from it.
const float kStampHold = 0.1f;

/// Trail layers: tall grass bending, ground cover pressing, and shrub bending (TreeCollision), which
/// uses the tall-grass profile and spring at its own radius.
enum LayerId { Layer_Tall, Layer_Ground, Layer_Shrub, Layer_Count };

/// Spring recovery weight at Age seconds after a press: 1 at Age 0, 0 at Age >= Recovery (or negative Age).
float SpringWeight(float Age, float Recovery, float Springiness);
/// Angular frequency of the spring for a springiness in [0, 1].
float SpringOmega(float Springiness);

/// Press strength in [0, 1] of an actor whose feet are Clearance world units above the terrain the layer's
/// plants grow on: 1 on or below the ground, 0 once the feet pass over that layer's plants.
float ClearanceStrength(LayerId Layer, float Clearance);

/// An actor stamping the trail: world position, the radius it affects each layer to (0 skips that layer),
/// the seconds the press holds its full peak before springing back (0 for an actor stamped again next frame),
/// and the height of its feet above the terrain, which weakens the press (see ClearanceStrength).
struct Source { float X, Y, TallRadius, GroundRadius, ShrubRadius, Hold, Clearance; };
/// Half-open rectangle of texture cells.
struct Rect { int X0, Y0, X1, Y1; };
/// World-space axis-aligned bounds.
struct WorldBounds { float MinX, MinY, MaxX, MaxY; };
/// Decoded cell: signed vector in [-1, 1], peak and press time in [0, 1].
struct CellValue { float VecX, VecY, Peak, TimeN; };

/// The three-layer trail map.
class Map {
public:
	/// Creates the map in the Reset state with cells of CellSize world units. Without ground the
	/// ground layer has no storage and ignores stamps.
	explicit Map(float CellSize = kCellSize, bool WithGround = true);
	/// Clears every layer, forgets the window and marks everything dirty.
	void Reset();
	/// Advances the clock, recentres the window on the player and sweeps expired rows.
	void BeginFrame(float PlayerX, float PlayerY, double Now, float Recovery, float Springiness);
	/// Stamps a source into every layer.
	void Stamp(const Source& S);
	/// Appends dirty rectangles (texture cells) of a layer, then clears that layer's dirty state. Consecutive
	/// rows merge only while their dirty columns overlap, so distant actors upload as separate rectangles.
	void CollectDirty(LayerId Layer, std::vector<Rect>& Out);
	/// Texel data of a layer, kSize*kSize*4 values, row-major, memory order R,G,B,A.
	const uint16_t* Data(LayerId Layer) const;
	/// World bounds of live peaks (padded by the bilinear footprint), intersected with the window; false when none.
	bool LiveBounds(LayerId Layer, WorldBounds& Out) const;
	/// True when a bilinear fetch anywhere in the box can read a live cell, judged by each row's live span.
	/// Tighter than LiveBounds when the live cells are scattered.
	bool LiveIn(LayerId Layer, const WorldBounds& Box) const;
	/// World units per cell.
	float CellSize() const;
	/// World units across the window.
	float WindowSize() const;
	/// World X of the window corner.
	float OriginX() const;
	/// World Y of the window corner.
	float OriginY() const;
	/// Quantised current time fraction in [0, 1], the value the shader receives. A press is stored at this
	/// time plus its hold.
	float NowN() const;
	/// Clamped recovery time in seconds.
	float Recovery() const;
	/// Springiness in [0, 1].
	float Springiness() const;
	/// Decodes the cell containing a world position; zeros outside the window.
	CellValue Decode(LayerId Layer, float WorldX, float WorldY) const;
	/// Peak * spring at a world position; the ground layer always uses the non-overshooting curve; zero outside the window.
	float CurrentWeight(LayerId Layer, float WorldX, float WorldY) const;

private:
	struct Layer {
		bool Enabled;
		std::vector<uint16_t> Cells;
		std::vector<char> Live;
		std::vector<int> LiveMin, LiveMax;
		std::vector<uint64_t> DirtyMask;
	};

	void ClearLayerAll(Layer& L);
	void ClearColumns(int CellStart, int Count);
	void ClearRows(int CellStart, int Count);
	void ClipLiveSpans(int MinCell, int MaxCell);
	void MarkDirty(Layer& L, int Row, int Col);
	void SweepLayer(Layer& L);
	float AgeOf(uint16_t TimeValue) const;
	uint16_t PressTime(float Hold) const;
	float Weight(LayerId Id, uint16_t Peak, uint16_t TimeValue) const;
	void StampLayer(LayerId Id, const Source& S, float Radius, float Strength);
	bool InWindow(int CellX, int CellY) const;
	int CellOf(float World) const;
	const uint16_t* TexelAt(LayerId Id, float WorldX, float WorldY) const;

	float CellSizeValue;
	Layer Layers[Layer_Count];
	bool HasWindow;
	int OriginCellX, OriginCellY;
	int SweepCursor;
	float NowNValue;
	float RecoveryValue;
	float SpringinessValue;
};

}
