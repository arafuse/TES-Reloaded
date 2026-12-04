---
name: dxvk-d3d9-hdr10-swapchain
description: "DXVK's ID3D9VkExtSwapchain gives the D3D9 game a real HDR10 swapchain in a borderless window (verified 2026-12-04); CheckDeviceType wrongly refuses windowed A2R10G10B10 — ignore it"
metadata:
  node_type: memory
  type: project
  originSessionId: 10b914b6-5985-4a23-989e-d4cc2222ff41
  modified: 2026-12-04T23:37:30.837Z
---

Native HDR output works through DXVK's d3d9 extension `ID3D9VkExtSwapchain` (uuid 13776e93-4aa9-430a-a4ec-fe9e281181d5, QueryInterface on swapchain 0). Verified on the user's NVIDIA + 4K HDR monitor, borderless windowed, no `dxvk.allowFse`: HDR10_ST2084 and EXTENDED_SRGB_LINEAR (scRGB) supported, BT2020_LINEAR not; `SetColorSpace(HDR10_ST2084)` on an A2R10G10B10 back buffer visibly switched the display to PQ. `GetCurrentOutputDesc` reports ~409 nits peak / ~375 full frame, near-P3 primaries. Implemented as `[HDR10]` (Hdr10Output.cpp): the swapchain switch rides the CreateDevice site 0x76A542 (D3D9Hook.cpp), and the SDR→PQ encode pass is a Detour on `NiDX9Renderer::PresentScene` 0x769340, which runs after the HUD/menus and walks the renderer's display-frame list (+0x8F4) to present.

Trap: `IDirect3D9::CheckDeviceType(..., A2R10G10B10, Windowed=TRUE)` returns D3DERR_NOTAVAILABLE because DXVK mirrors native D3D9's fullscreen-only rule there, but its CreateDevice/Reset only use the one-argument back-buffer check, which accepts A2R10G10B10 windowed. Request the format and fall back on CreateDevice failure instead of gating on CheckDeviceType. FP16 (A16B16G16R16F) back buffers additionally need `ID3D9VkExtInterface::UnlockAdditionalFormats` on the IDirect3D9.

**Why:** Special K (via SKIF) was in the chain only to do SDR→HDR10; the native path replaces it. Special K worked one layer lower, on the DXGI swapchain NVIDIA's Vulkan driver presents through, so it never changed the format the D3D9 code sees.

**How to apply:** HDR work targets DXVK only (native D3D9 has no HDR output). Once the back buffer is 10-bit, any engine/OR code that assumes an 8-bit back buffer is suspect. Related: [[game-runs-on-dxvk]].
