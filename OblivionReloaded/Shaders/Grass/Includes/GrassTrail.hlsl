// Grass trail map helpers, shared by the grass vertex shaders and the groundcover pixel shaders.
//
// The CPU keeps a toroidal 512x512 map of 8-unit cells holding each cell's peak deformation and
// the time it was pressed; the shader derives the recovery from the age. The includer declares
// TESR_GrassTrailWindow (origin XY, size, 1/size) and TESR_GrassTrailTime (nowN, period,
// 1/recovery, omega) and the trail sampler. Tall grass and shrubs also read a coarse far map of
// 64-unit cells through GrassTrailBend; both maps share the clock.

// Scale of the ground trail's signed pull channels; must match GrassTrailMap::kPullScale.
static const float GrassTrailPullScale = 32.0;

// The stored time wraps every period: a bilinear fetch straddling a cell stamped just before the wrap and
// one just after blends the time to ~0.5 and reads as expired, a one-cell gap once per period.

// TimeN : a cell's stored press time, as a fraction of the time period
// Returns the cell's age in seconds, signed: a held press is stored in the future and reads negative
// until its hold ends. Must match GrassTrailMap::Map::AgeOf.
float GrassTrailAge(float TimeN) {
    return (frac(TESR_GrassTrailTime.x - TimeN + 0.5) - 0.5) * TESR_GrassTrailTime.y;
}

// TimeN : a cell's stored press time, as a fraction of the time period
// Returns the recovery weight: 1 when freshly pressed and through its hold, dipping negative past
// upright for a spring overshoot, and 0 once the recovery time has elapsed.
float GrassTrailSpring(float TimeN) {
    float t = max(GrassTrailAge(TimeN), 0.0) * TESR_GrassTrailTime.z;
    return t < 1.0 ? (1.0 - t) * cos(TESR_GrassTrailTime.w * t) : 0.0;
}

// TimeN : a cell's stored press time, as a fraction of the time period
// Returns the groundcover recovery weight: the springiness-0 curve after its hold, never negative,
// 0 once recovered.
float GrassTrailGroundSpring(float TimeN) {
    float t = max(GrassTrailAge(TimeN), 0.0) * TESR_GrassTrailTime.z;
    return t < 1.0 ? (1.0 - t) * cos(1.5707963 * t) : 0.0;
}

// Width in world units of the band at the fine window's edge where the far map takes over (tall grass and
// shrubs), also used to fade the far window's own edge.
static const float GrassTrailHandover = 256.0;

// WorldXY : world position being shaded
// Window  : trail window (origin XY, size, 1/size)
// Width   : fade width in world units
// Returns 0 at the window's edge rising to 1 over Width inside it.
float GrassTrailWindowFade(float2 WorldXY, float4 Window, float Width) {
    float2 local = WorldXY - Window.xy;
    float edge = min(min(local.x, local.y), Window.z - max(local.x, local.y));
    return saturate(edge / Width);
}

// WorldXY : world position being shaded
// Returns 0 at the fine trail window's edge rising to 1 over the last 64 units, hiding the seam.
float GrassTrailEdgeFade(float2 WorldXY) {
    return GrassTrailWindowFade(WorldXY, TESR_GrassTrailWindow, 64.0);
}

// WorldXY : world position being shaded
// Returns the tex2Dlod coordinate of that position in the fine trail map.
float4 GrassTrailUV(float2 WorldXY) {
    return float4(WorldXY * TESR_GrassTrailWindow.w, 0, 0);
}

// Cell : one fetch of a tall-grass or shrub trail layer
// Returns xy = push vector and z = flatten peak, both scaled by the cell's spring weight.
float3 GrassTrailCellBend(float4 Cell) {
    float w = GrassTrailSpring(Cell.a);
    return float3((Cell.rg * 2.0 - 1.0) * w, Cell.b * w);
}

// FineMap, FineWindow : the fine trail layer and its window
// FarMap, FarWindow   : the same layer of the coarse far map and its window
// WorldXY             : world position being shaded
// Returns the GrassTrailCellBend at WorldXY: the fine map inside its window, handing over to the far map
// across GrassTrailHandover at the fine window's edge. Each fetch is skipped where its weight is zero.
float3 GrassTrailBend(sampler2D FineMap, float4 FineWindow, sampler2D FarMap, float4 FarWindow, float2 WorldXY) {
    float fine = GrassTrailWindowFade(WorldXY, FineWindow, GrassTrailHandover);
    float3 bend = 0;
    [branch] if (fine > 0.0)
        bend = fine * GrassTrailCellBend(tex2Dlod(FineMap, float4(WorldXY * FineWindow.w, 0, 0)));
    [branch] if (fine < 1.0) {
        float farWeight = (1.0 - fine) * GrassTrailWindowFade(WorldXY, FarWindow, GrassTrailHandover);
        bend += farWeight *GrassTrailCellBend(tex2Dlod(FarMap, float4(WorldXY * FarWindow.w, 0, 0)));
    }
    return bend;
}
