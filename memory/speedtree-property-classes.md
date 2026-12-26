---
name: speedtree-property-classes
description: SpeedTree BRANCH properties derive from BSShaderPPLightingProperty (textures[0] at 0xBC is the bark diffuse); LEAF properties are a sibling class with no texture array there
metadata:
  type: project
---

The two SpeedTree lighting properties sit in different parts of the class tree (read from the RTTI
hierarchy in Oblivion.exe):

- **Branch:** `SpeedTreeBranchShaderProperty` (vtable 0x00A92A94, size 0xF4) →
  `SpeedTreeShaderPPLightingProperty` → `BSShaderPPLightingProperty` → `BSShaderLightingProperty`.
  So the PP fields are valid, including `NiTexture** textures[4]` at 0xBC (0 = diffuse, 1 = normal).
- **Leaf:** `SpeedTreeLeafShaderProperty` (0xB0) → `SpeedTreeShaderLightingProperty` (0xA8) →
  `BSShaderLightingProperty`. A sibling of PP; 0xBC is past the end of the object.

GameNi.h declares only the leaf side. `SpeedTreeBranchShader` (vtable 0x00A9459C) likewise derives from
`ShadowLightShader`, which is why branches draw with the shared SLS pixel shaders.

The installed bark diffuse alpha is a HEIGHT map (0.1-0.7), not opacity; [[bark-parallax]] reads it.
Alpha-testing a branch against it (threshold 0.2 in ShadowMap.pso) would cut holes, so
`ShadowManager::SetupAlphaTexture` returns early for branch properties. Leaves never reach it.

**How to apply:** test the vtable before any PP cast on a tree property: branch is safe, leaf is not.
Related: [[speedtree-shader-variants]], [[shadow-bias-world-units]].
