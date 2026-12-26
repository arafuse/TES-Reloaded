#pragma once

/// Engine side of the grass trail: owns the trail textures (tall grass, groundcover, shrubs), feeds actor stamps into
/// GrassTrailMap, uploads only the dirty bands and exposes the shader constants. A fine map follows the player;
/// a coarse far map (tall grass and shrubs, no groundcover) covers actors out to the grass draw distance.
namespace GrassTrail {

/// One actor pressing grass this frame; X, Y, Z is the world position of its feet.
struct Stamper { UInt32 RefId; float X, Y, Z, RadiusScale; };

/// Per-frame constants: Window and FarWindow = (originX, originY, size, 1/size) of the fine and far maps;
/// Time = (nowN, period, 1/recovery, omega), shared by both maps.
struct Constants { D3DXVECTOR4 Window, FarWindow, Time; };

/// Creates the trail textures; must run before any shader record loads its samplers.
void Create(IDirect3DDevice9* Device);

/// Advances the trail clock, stamps the actors, uploads dirty bands and fills Out. A NULL Space
/// (an interior, where there is no grass) clears the trail and does nothing else.
void Update(const Stamper* Stampers, int Count, float PlayerX, float PlayerY, const void* Space, Constants& Out);

/// Clears the trail and its clock bookkeeping, for a loaded save.
void Reset();

/// True when the tall-grass bending layer is usable (textures exist and vertex texture fetch is supported).
bool TallEnabled();

/// True when the groundcover pressing layer is usable.
bool GroundEnabled();

/// True when the shrub bending layer is usable; it needs vertex texture fetch, like the tall-grass layer.
bool ShrubEnabled();

/// True when live tall-grass trail of either map overlaps the world-space box.
bool TallReaches(float MinX, float MinY, float MaxX, float MaxY);

/// True when live groundcover trail overlaps the world-space box.
bool GroundReaches(float MinX, float MinY, float MaxX, float MaxY);

/// True when live shrub trail of either map overlaps the world-space box.
bool ShrubReaches(float MinX, float MinY, float MaxX, float MaxY);

/// The tall-grass trail texture, or NULL.
IDirect3DTexture9* TallTexture();

/// The groundcover trail texture, or NULL.
IDirect3DTexture9* GroundTexture();

/// The shrub trail texture, or NULL.
IDirect3DTexture9* ShrubTexture();

/// The far map's tall-grass trail texture, or NULL.
IDirect3DTexture9* FarTallTexture();

/// The far map's shrub trail texture, or NULL.
IDirect3DTexture9* FarShrubTexture();

}
