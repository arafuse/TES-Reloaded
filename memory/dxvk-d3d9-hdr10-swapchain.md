---
name: dxvk-d3d9-hdr10-swapchain
description: "DXVK's ID3D9VkExtSwapchain gives the D3D9 game a real HDR10 swapchain in a borderless window (verified 2026-12-04); CheckDeviceType wrongly refuses windowed A2R10G10B10 — ignore it"
metadata:
  node_type: memory
  type: project
  originSessionId: 10b914b6-5985-4a23-989e-d4cc2222ff41
  modified: 2026-12-05T00:36:57.593Z
---

Native HDR output works through DXVK's d3d9 extension `ID3D9VkExtSwapchain` (uuid 13776e93-4aa9-430a-a4ec-fe9e281181d5, QueryInterface on swapchain 0). Verified on the user's NVIDIA + 4K HDR monitor, borderless windowed, no `dxvk.allowFse`: HDR10_ST2084 and EXTENDED_SRGB_LINEAR (scRGB) supported, BT2020_LINEAR not; `SetColorSpace(HDR10_ST2084)` on an A2R10G10B10 back buffer visibly switched the display to PQ. `GetCurrentOutputDesc` reports ~409 nits peak / ~375 full frame, near-P3 primaries.

An FP16 (A16B16G16R16F) back buffer crashes the ENGINE at startup even though DXVK accepts it: NiDX9Renderer builds its default texture-format table relative to the back buffer's bit depth (sub_764630 via sub_768C10 in NiRenderer_Create), finds no match for 64-bit, and NiPixelData::NiPixelData dereferences NULL (0x70E5CC). Writing A2R10G10B10 back into the present parameters after CreateDevice does not help. What works (verified 2026-12-04): keep the 10-bit back buffer and swap an FP16 render-target surface into `defaultRTGroup->RenderTargets[0]->data->Surface` (as OR's MSAA path does), then sample it at PresentScene. Nothing went missing (menus, HUD, loading screens, water, videos), the engine never swapped its own surface back, and the composited frame then holds values above 1.0 (seen up to ~2 on bright objects: candles, fire, the moon, distant land LOD).

Implemented as `[HDR10]` (Hdr10Output.cpp): the swapchain switch rides the CreateDevice site 0x76A542 (D3D9Hook.cpp), and the PQ encode pass is a Detour on `NiDX9Renderer::PresentScene` 0x769340, which runs after the HUD/menus and walks the renderer's display-frame list (+0x8F4) to present. The encode samples the FP16 stand-in (above) directly, with a highlight shoulder that lands `HighlightMax` on the display peak; it copies the real back buffer instead only on the first frame, with a multisampled back buffer (any AA), or if the stand-in failed. Because the engine draws into the stand-in, the real back buffer holds only the previous frame's PQ encode: vanilla PrintScreen (`TakeScreenshot` 0x411750, `bAllowScreenShot`) does GetBackBuffer + LockRect on it and decodes with the engine's 32-bit format record, so it cannot produce a correct image under HDR10.

Trap: `IDirect3D9::CheckDeviceType(..., A2R10G10B10, Windowed=TRUE)` returns D3DERR_NOTAVAILABLE because DXVK mirrors native D3D9's fullscreen-only rule there, but its CreateDevice/Reset only use the one-argument back-buffer check, which accepts A2R10G10B10 windowed. Request the format and fall back on CreateDevice failure instead of gating on CheckDeviceType. FP16 (A16B16G16R16F) back buffers additionally need `ID3D9VkExtInterface::UnlockAdditionalFormats` on the IDirect3D9.

**Why:** Special K (via SKIF) was in the chain only to do SDR→HDR10; the native path replaces it. Special K worked one layer lower, on the DXGI swapchain NVIDIA's Vulkan driver presents through, so it never changed the format the D3D9 code sees.

**How to apply:** HDR work targets DXVK only (native D3D9 has no HDR output). Once the back buffer is 10-bit, any engine/OR code that assumes an 8-bit back buffer is suspect. Related: [[game-runs-on-dxvk]].
