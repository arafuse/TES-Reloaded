// Near-shell seam debug view (Develop.NearShellDebug = 3) - pixel stage.
//
// Paints every pixel by which pass drew depth there, over the finished effect chain:
//   dark green   shell geometry
//   bright green shell geometry within Band units of M
//   yellow       shell geometry inside the depth flatten's margin (above ShellDepth.CoveredMax), so the
//                flatten leaves it at the far pass's depth
//   bright blue  far-pass geometry within Band units of M (the shell drew nothing here)
//   dark blue    far-pass geometry (the shell drew nothing here)
//   red          neither pass drew geometry: sky, or a crack between the passes
//
// NearShellDebug = 4 instead draws depth contours: the decoded view depth modulo SeamDepth.w units
// as a ramp, green over the shell and blue over the far pass (red = neither). A surface whose depth
// was written with another projection row jumps where it meets its neighbours.
//
// Both inputs still hold what this needs at the end of the frame: the coverage resolve is taken after
// the last shell draw, and the flatten only rewrote far depth where the shell drew.
//
// No TESR_ names on purpose: bound by hand from ShaderManager::RenderShellSeamDebug.

float4 SeamData : register(c0);			// x = n, y = M, z = F, w = Band (world units)
float4 SeamDepth : register(c1);		// x = ShellDepth.ClearDepth, y = ShellDepth.CoveredMax, z = ShellDepth.DecodeFar, w = contour period (0 = pass view)
sampler2D ShellDepthMap : register(s0);	// post-shell depth resolve, decoded as (n, SeamDepth.z)
sampler2D FarDepthMap : register(s1);	// far-pass depth resolve, encoded (M, F)

struct VSOUT {
	float2 UVCoord : TEXCOORD0;
};

float ViewDepth(float d, float zn, float zf) {

	return zn * zf / (zf - d * (zf - zn));

}

float4 main(VSOUT IN) : COLOR0 {

	float n = SeamData.x;
	float M = SeamData.y;
	float F = SeamData.z;
	float band = SeamData.w;
	float shell = tex2D(ShellDepthMap, IN.UVCoord).x;
	float far = tex2D(FarDepthMap, IN.UVCoord).x;

	if (SeamDepth.w > 0.0f) {
		if (shell < SeamDepth.x) return float4(0.0f, frac(ViewDepth(shell, n, SeamDepth.z) / SeamDepth.w), 0.0f, 1.0f);
		if (far < 1.0f) return float4(0.0f, 0.0f, frac(ViewDepth(far, M, F) / SeamDepth.w), 1.0f);
		return float4(1.0f, 0.0f, 0.0f, 1.0f);
	}
	if (shell < SeamDepth.x) {
		if (shell > SeamDepth.y) return float4(1.0f, 1.0f, 0.0f, 1.0f);
		return abs(M - ViewDepth(shell, n, SeamDepth.z)) < band ? float4(0.4f, 1.0f, 0.4f, 1.0f) : float4(0.0f, 0.35f, 0.0f, 1.0f);
	}
	if (far < 1.0f)
		return ViewDepth(far, M, F) - M < band ? float4(0.3f, 0.8f, 1.0f, 1.0f) : float4(0.0f, 0.0f, 0.45f, 1.0f);
	return float4(1.0f, 0.0f, 0.0f, 1.0f);

}
