#pragma once

/// Creates the game's D3D9 device with a 10-bit back buffer and switches its swapchain to HDR10 (PQ)
/// through DXVK's swapchain extension. Leaves the swapchain SDR on any other runtime or on failure.
HRESULT CreateDeviceWithHdr10(IDirect3D9* D3DInterface, UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DDevice9** ppReturnedDeviceInterface);

/// Hooks NiDX9Renderer::PresentScene so every presented frame is re-encoded from SDR to HDR10.
void CreateHdr10OutputHook();
