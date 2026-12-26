---
name: or-screenshot-dds-diagnostic
description: "The mod's screenshot key saves the effect chain's render target (a raw DDS when ScreenshotType=4) - with RenderEffectsBeforeTonemap=1 it is a raw FP16 capture from before tone mapping, the best tool for diagnosing post-processing artifacts"
metadata:
  type: reference
---

`[Main] ScreenshotKey` (87 = F11) saves via `D3DXSaveSurfaceToFileA` at the end of
`ShaderManager::RenderEffects`, from the effect chain's `RenderTarget`. Two things make it a
debugging instrument, not just a picture:

1. **It captures the effect chain's output.** Which side of the game's tone mapping that is depends on
   `[Main] RenderEffectsBeforeTonemap`: at 1 the chain runs before it (`RenderEffectsBeforeTonemap`,
   FP16 target), at 0 (code default and the user's setting) after it (`RenderEffectsAfterTonemap`). At 1,
   "is the artifact in this file?" splits the pipeline in half: in it = the effect chain; not in it =
   tone mapping/present. Neither order captures the HUD or the HDR10 encode, which happens at present.
2. **`ScreenshotType` is a `D3DXIMAGE_FILEFORMAT`; 4 = DDS**, a raw dump of the surface. The file is
   `<ScreenshotPath>Oblivion<date>` plus the format's own extension (captures from before 2026-12-26
   are named `.jpg` whatever they hold). D3DX saves all of 0-8 from 8-bit, 10-bit and FP16 targets;
   a failed save is logged as `[Screenshot]`.
   With `RenderEffectsBeforeTonemap = 1` that is **A16B16G16R16F**: full float precision, no tonemap, no compression.
   Check the fourCC (offset 84; 113 = A16B16G16R16F) before decoding.

Decode with plain Python - no numpy/PIL needed (neither is installed):

```python
import struct
d = open(path,'rb').read()
H = struct.unpack_from('<I', d, 12)[0]   # 0x0C
W = struct.unpack_from('<I', d, 16)[0]   # 0x10
def px(x, y): return struct.unpack_from('<4e', d, 128 + (y*W+x)*8)  # '<4e' = 4 half floats
```

With `RenderEffectsBeforeTonemap = 0` the capture is 8-bit instead: fourCC 0, 32 bpp, masks
R 0xff0000 / G 0xff00 / B 0xff (BGRA bytes), so read `'<I'` per pixel at `128 + (y*W+x)*4` and mask
out the channels. Debug views that write exact 0/1 per channel survive this; fractional values come
back quantized to /255.

The capture can also be 10-bit (32 bpp, header masks R 0x3FF / G 0xFFC00 / B 0x3FF00000). Those
masks are WRONG: the low 10 bits are BLUE and bits 20-29 red (A2R10G10B10). A colour-coded debug view
proves it: pure red comes back as 0x3FF00000. Check with a known colour before trusting channels.

`array.array` has no `'e'` typecode - use `struct`. To *look* at it, write a PNG with `zlib` +
`struct` (gamma 1/2.2) and open it with the Read tool; scale a crop up 6x to inspect a 1px artifact.
Exact per-channel deltas at an edge can name a leaking buffer and its bilinear weight outright, where
a JPEG or a visual description cannot.
