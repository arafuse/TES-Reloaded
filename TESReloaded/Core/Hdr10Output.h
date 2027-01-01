#pragma once

/// Creates the game's D3D9 device with a 10-bit back buffer and switches its swapchain to HDR10 (PQ)
/// through DXVK's swapchain extension. Creates the device unchanged on any other runtime or when Special K
/// is injected (SKIF); leaves the swapchain SDR on failure.
HRESULT CreateDeviceWithHdr10(IDirect3D9* D3DInterface, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DDevice9** ppReturnedDeviceInterface);

/// Hooks NiDX9Renderer::PresentScene and the movie player's own presents so every presented frame is
/// re-encoded from SDR to HDR10. Frames that show a video skip the gamut expansion.
void CreateHdr10OutputHook();
