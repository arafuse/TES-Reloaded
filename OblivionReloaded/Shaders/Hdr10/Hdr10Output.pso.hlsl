// HDR10 output - pixel stage. Re-encodes the finished frame (scene, HUD and menus; above 1.0 where the engine composite went) for an HDR10
// swapchain: gamma decode, highlight expansion toward the display peak, optional gamut expansion,
// BT.709 -> BT.2020, then the SMPTE ST 2084 (PQ) curve. Bound by hand from Hdr10Output.cpp at
// NiDX9Renderer::PresentScene, hence no TESR_ names.

float4 Hdr10Params : register(c0);	// x = paper white / 10000 nits, y = shoulder top (peak / paper white - start), z = highlight start (linear), w = SDR decode gamma
float4 Hdr10Extra : register(c1);	// x = gamut expansion (0 = exact BT.709, 1 = read as P3), y = shoulder curvature a, z = shoulder range (linear HighlightMax - start)
sampler2D SdrFrame : register(s0);	// copy of the SDR back buffer

struct VSOUT {
	float2 UVCoord : TEXCOORD0;
};

static const float3x3 Bt709ToBt2020 = {
	0.627404f, 0.329283f, 0.043313f,
	0.069097f, 0.919540f, 0.011362f,
	0.016391f, 0.088013f, 0.895595f,
};

static const float3x3 P3ToBt2020 = {
	0.753833f, 0.198597f, 0.047570f,
	0.045744f, 0.941777f, 0.012479f,
	-0.001210f, 0.017601f, 0.983608f,
};

// Scales the colour by its brightest channel so hue and saturation survive. Identity below the
// highlight start, then the rational shoulder x / (1 + a x): slope 1 at the start, monotonic, and
// landing on the peak at HighlightMax whether it has to expand or compress. Brighter input clips.
float3 ExpandHighlights(float3 Color) {

	float Brightest = max(Color.r, max(Color.g, Color.b));
	float X = min(max(Brightest - Hdr10Params.z, 0.0f), Hdr10Extra.z);
	float Shoulder = X / (1.0f + Hdr10Extra.y * X);
	float Mapped = Brightest > Hdr10Params.z ? Hdr10Params.z + Shoulder : Brightest;
	return Color * (Mapped / max(Brightest, 1e-6f));

}

float3 EncodePQ(float3 Normalized) {

	const float M1 = 0.1593017578125f;
	const float M2 = 78.84375f;
	const float C1 = 0.8359375f;
	const float C2 = 18.8515625f;
	const float C3 = 18.6875f;

	float3 Power = pow(max(Normalized, 0.0f), M1);
	return pow((C1 + C2 * Power) / (1.0f + C3 * Power), M2);

}

float4 main(VSOUT IN) : COLOR0 {

	float3 Sdr = max(tex2D(SdrFrame, IN.UVCoord).rgb, 0.0f);
	float3 Linear = ExpandHighlights(pow(Sdr, Hdr10Params.w));
	float3 Wide = lerp(mul(Bt709ToBt2020, Linear), mul(P3ToBt2020, Linear), Hdr10Extra.x);
	return float4(EncodePQ(Wide * Hdr10Params.x), 1.0f);

}
