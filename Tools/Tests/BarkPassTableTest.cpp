#include "BarkPassTable.h"
#include <cstdio>
#include <cstring>

static int Failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); ++Failures; } } while (0)

static void PairsShareAPass() {
	CHECK(BarkPassForShader("STB2005.vso") == BarkPass_SunBase);
	CHECK(BarkPassForShader("SLS2003.pso") == BarkPass_SunBase);
	CHECK(BarkPassForShader("STB2007.vso") == BarkPass_PointBase);
	CHECK(BarkPassForShader("SLS2012.pso") == BarkPass_PointBase);
	CHECK(BarkPassForShader("STB2009.vso") == BarkPass_SpecBase);
	CHECK(BarkPassForShader("SLS2018.pso") == BarkPass_SpecBase);
	CHECK(BarkPassForShader("STB2015.vso") == BarkPass_SunHighlight);
	CHECK(BarkPassForShader("SLS2039.pso") == BarkPass_SunHighlight);
	CHECK(BarkPassForShader("STB2016.vso") == BarkPass_PointHighlight);
	CHECK(BarkPassForShader("SLS2041.pso") == BarkPass_PointHighlight);
}

static void OtherShadersHaveNone() {
	CHECK(BarkPassForShader("STB1009.vso") == BarkPass_None);
	CHECK(BarkPassForShader("STB2003.vso") == BarkPass_None);
	CHECK(BarkPassForShader("SLS2003.vso") == BarkPass_None);
	CHECK(BarkPassForShader("SLS2031.pso") == BarkPass_None);
	CHECK(BarkPassForShader("") == BarkPass_None);
	CHECK(BarkPassForShader(NULL) == BarkPass_None);
}

static void ReplacementNames() {
	CHECK(!std::strcmp(BarkShaderName(BarkPass_SunBase), "BARK2003.pso"));
	CHECK(!std::strcmp(BarkShaderName(BarkPass_PointBase), "BARK2012.pso"));
	CHECK(!std::strcmp(BarkShaderName(BarkPass_SpecBase), "BARK2018.pso"));
	CHECK(!std::strcmp(BarkShaderName(BarkPass_SunHighlight), "BARK2039.pso"));
	CHECK(!std::strcmp(BarkShaderName(BarkPass_PointHighlight), "BARK2041.pso"));
}

static void OnlyBasePassesWriteRelief() {
	CHECK(BarkPassWritesRelief(BarkPass_SunBase));
	CHECK(BarkPassWritesRelief(BarkPass_PointBase));
	CHECK(BarkPassWritesRelief(BarkPass_SpecBase));
	CHECK(!BarkPassWritesRelief(BarkPass_SunHighlight));
	CHECK(!BarkPassWritesRelief(BarkPass_PointHighlight));
	CHECK(!BarkPassWritesRelief(BarkPass_None));
}

int main() {
	PairsShareAPass();
	OtherShadersHaveNone();
	ReplacementNames();
	OnlyBasePassesWriteRelief();
	if (Failures) { std::printf("BarkPassTable: %d check(s) failed\n", Failures); return 1; }
	std::printf("BarkPassTable: all tests passed\n");
	return 0;
}
