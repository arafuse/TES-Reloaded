// HDR10 output - vertex stage. Passes Hdr10Output's full-screen quad (FVF XYZ|TEX1, TRIANGLESTRIP,
// 2 primitives) straight through; its UVs already carry the half-texel offset.

struct VSIN {
	float4 vertPos : POSITION;
	float2 UVCoord : TEXCOORD0;
};

struct VSOUT {
	float4 vertPos : POSITION;
	float2 UVCoord : TEXCOORD0;
};

VSOUT main(VSIN IN) {

	VSOUT OUT = (VSOUT)0.0f;

	OUT.vertPos = float4(IN.vertPos.xy, 0.0f, 1.0f);
	OUT.UVCoord = IN.UVCoord;
	return OUT;

}
