---
name: bark-parallax
description: Tree bark parallax + shadow relief (BarkParallax.cpp, POM/BARK*.pso) swaps the shared SLS pixel shaders on branch draws only; pass table, registers c40-c42 + s12, TEXCOORD9 view vector, and the uncovered multi-torch pass (STB2003)
metadata:
  type: project
---

Same look as near land: one-tap UV shift with a distance fade, plus shadow relief. The height is the
bark diffuse's alpha ([[speedtree-property-classes]]); a height above 0.95 counts as no height map and
stays flat. Follows `[Shaders] POM`; settings are the `Bark*` keys in `POM/POM.ini`. The tuned scale is
0.08 (0.03 was too weak in game).

**Swap:** branches draw with SLS pixel shaders shared with actors and statics, so
`TrackSetupShaderPrograms` replaces the pass's `PixelShader->ShaderHandle` around the engine call only and
puts it back. A draw is bark only when its VS and PS map to the same entry in `BarkPassTable.h`:

| VS | Stock PS | Replacement | Relief on COLOR1 |
|---|---|---|---|
| STB2005 | SLS2003 | BARK2003 (sun) | yes |
| STB2007 | SLS2012 | BARK2012 (sun + 1 point) | yes |
| STB2009 | SLS2018 | BARK2018 (sun + highlight) | yes |
| STB2015 | SLS2039 | BARK2039 (sun highlight) | no |
| STB2016 | SLS2041 | BARK2041 (point highlight) | no |

The pairs come from matching stock shader interfaces, not from a capture. The effect itself was checked in
game and looks right.

**Known gap:** STB2003 is not covered. Its stock outputs are t0-t6 with no fog or colour, which fits the
multipass lighting path for trees under 2+ point lights; the partner PS is unknown (SLS2031/2033 are
candidates). Expected symptom, never observed: bark goes flat there while its STB2016 highlight still
shifts. Settle it with a `[GrassOrderDbg]` capture (`Develop.LogShaders`) beside a tree with two torches.

**Registers (PS):** c40 `TESR_BarkParallaxData`, c41 `TESR_BarkReliefData`, c42 `BarkTexture` (width /
height, live flag), s12 `BarkHeight`. `BarkParallax::BindTree` sets c42 and s12 per tree from the slot 13
hook. They are not `TESR_`-named because SetCT would overwrite a batch's first tree
([[speedtree-shader-variants]]). Every pass reads the height from s12, since the highlight passes bind no
diffuse. s12 is also `TESR_ShadowCubeMapBuffer8` in many SLS/SM3 overrides, which rebind it in SetCT; the
anisotropy level set on s12 is not reset.

**VS side:** STB2005/2007/2009/2015/2016 output the tangent-space eye vector and eye distance on TEXCOORD9
and clip w in TEXCOORD0.z. The eye is solved from ModelViewProj, as c25 is not uploaded for STB2005/2007.
STB2007 is at the 11-output limit of vs_3_0. Distances are in model units, so fade and relief are off by
the scale of a scaled tree.

**How to apply:** `Tools/Tests/Check-BarkShaders.ps1` checks output counts, the position `dp4`s that the
ZFUNC EQUAL passes need, and the registers; `Run-BarkPassTableTest.ps1` checks the table. All five
binaries must load or bark stays flat with a log warning (`CompileShaders = 1` once). GPU cost is not
measured. Related: [[par-shader-interpolator-layout]], [[terrain-land-passes]].
