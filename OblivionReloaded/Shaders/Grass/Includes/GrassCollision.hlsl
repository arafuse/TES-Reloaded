// Grass collision, shared by every GRASS vertex shader override.
//
// Blades are bent by the grass trail map (see GrassTrail.hlsl): a bilinear fetch of the tall-grass
// layer at the blade's world XY gives the push vector, flatten peak and press time, and the spring
// weight turns those into the current bend. Past the fine map's window the coarse far map takes over.
// The includer declares TESR_GrassTrailWindow (c249), TESR_GrassTrailTime (c250),
// TESR_GrassTrailFarWindow (c251), TESR_GrassCollisionParams (c253: y push strength, z flatten
// strength, w = 1 when either trail reaches the batch), TESR_GrassTrailTall on vertex sampler 0 and
// TESR_GrassTrailFarTall on vertex sampler 1.
//
// The bend is limited by the vertex's height above the root, as a blade can only lean and sink
// as far as it is tall. Short groundcover is pressed in place instead of sliding as one patch.

// Fraction of its height a vertex can lean sideways or sink; below 1 keeps flattened grass off the terrain.
static const float GrassCollisionMaxBend = 0.8;

// The body of GrassCollisionDisplacement, for a batch the trail reaches.
float3 GrassCollisionDisplacementLive(float2 BladeXY, float TipWeight, float BladeHeight) {
    float pushStr = TESR_GrassCollisionParams.y;
    float flatStr = TESR_GrassCollisionParams.z;

    float3 bend = GrassTrailBend(TESR_GrassTrailTall, TESR_GrassTrailWindow, TESR_GrassTrailFarTall, TESR_GrassTrailFarWindow, BladeXY);

    float3 collisionDisp;
    collisionDisp.xy = bend.xy * pushStr * TipWeight;
    collisionDisp.z = -bend.z * flatStr * TipWeight;

    float h = max(BladeHeight, 0.0);
    float maxBend = h * GrassCollisionMaxBend;
    float leanSq = dot(collisionDisp.xy, collisionDisp.xy);
    float leanScale = min(1.0, maxBend * rsqrt(max(leanSq, 0.001)));
    collisionDisp.xy *= leanScale;

    // The tip travels on an arc around the root, so leaning also lowers it.
    float arcDrop = h - sqrt(max(h * h - leanSq * leanScale * leanScale, 0.0));
    collisionDisp.z = max(min(collisionDisp.z, -arcDrop), -maxBend);
    return collisionDisp;
}

// BladeXY     : world XY of the grass instance
// TipWeight   : bend weight of this vertex (0 at the root, 1 at the tip)
// BladeHeight : scaled model-space height of this vertex above the root
// Returns the model-space displacement to add to the vertex position.
//
// A batch the trail does not reach gets c253.w = 0; a real branch on it (uniform across the draw)
// skips the texture fetch.
float3 GrassCollisionDisplacement(float2 BladeXY, float TipWeight, float BladeHeight) {
    float3 collisionDisp = 0;
    [branch]
    if (TESR_GrassCollisionParams.w > 0.5)
        collisionDisp = GrassCollisionDisplacementLive(BladeXY, TipWeight, BladeHeight);
    return collisionDisp;
}
