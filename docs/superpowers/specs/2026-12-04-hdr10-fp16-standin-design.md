# HDR10: keep the engine's above-1.0 range (FP16 stand-in)

Size: small change.

## Intent

The first step toward real HDR. The native HDR10 output re-encodes the finished frame, but the frame lives in a 10-bit back buffer, so everything the engine's HDR composite produces above 1.0 is clipped before the encode sees it. The goal is to keep as much of the original colour data as possible, throwing nothing away. Banding is accepted as out of reach for now.

## Goals, non-goals, anti-goals

- **Goal:** values above 1.0 survive from the engine's HDR composite through image-space effects, the HUD and menus to the PQ encode.
- **Goal:** the encode spends the display's headroom on them, instead of letting the display clip them flat at peak.
- **Non-goal:** a scene-referred pipeline (1.0 = paper white plus a tone curve). That is a later phase.
- **Non-goal:** fixing banding.
- **Non-goal:** native (non-DXVK) D3D9; HDR output stays DXVK-only.
- **Anti-goal:** anything that drops content the SDR path shows (menus, HUD, loading screens, videos, water).

## Constraints

- **The engine must keep seeing a 32-bit back buffer.** An FP16 swapchain back buffer crashes it at startup: NiDX9Renderer's texture-format table is keyed on the back buffer's bit depth, and `NiPixelData` dereferences NULL.
- **The encode stays where it is,** at `NiDX9Renderer::PresentScene` (0x769340), after the HUD and menus.

## Approaches

1. **FP16 swapchain back buffer** (DXVK `UnlockAdditionalFormats`). Spiked: DXVK accepts it, but the engine crashes in renderer setup. Patching the engine's pixel-format bookkeeping has an unmapped tail. Rejected.
2. **FP16 stand-in behind the engine's back buffer** (chosen). The swapchain stays A2R10G10B10. An FP16 render-target texture is swapped into `defaultRTGroup->RenderTargets[0]->data->Surface`, which is the mechanism OR's MSAA path already uses. Spiked successfully:
   - nothing went missing;
   - no vanilla effect clipped;
   - the engine never swapped its own surface back;
   - bright objects (candles, fire, the moon, distant land LOD) carry values between 1.0 and 2.0.
3. **Intercept the scene before the engine's HDR composite** and do our own. That is the scene-referred phase; not now.

For the encode, the user chose to **stretch the highlight shoulder so it reaches the display peak at 2.0**, keeping everything below `HighlightStart` as tuned. They rejected two alternatives: keeping 1.0 at peak (still clips) and scene-referred mapping (drops the tuned look).

## Design

- **Stand-in lifetime**
  - Created at the first `PresentScene`, at the engine back buffer's size, as `D3DFMT_A16B16G16R16F` render target.
  - Swapped in after that present. The first frame encodes through the existing copy path.
  - Each present checks that the engine's surface is still the stand-in. If the engine replaced it, the stand-in is swapped in again, recreated if the size changed.
  - If the stand-in cannot be created, the existing copy path stays in use, and the failure is logged.
- **Encode**
  - Samples the stand-in texture directly; no StretchRect.
  - The copy target (`FrameCopy`) remains only for the fallback.
- **New setting `HDR10.HighlightMax`**, default 2.0.
  - It is the stored (gamma-encoded) value that lands on the display peak. It uses the same scale the spike overlay showed.
  - The CPU converts it to linear (`pow(HighlightMax, Gamma)`).
  - It is in the INI and the in-game menu like the other HDR10 settings.
- **Shoulder formula change (my call).**
  - The current quadratic overshoots and turns back down when it has to compress, so it is replaced with a rational shoulder.
  - With `x = brightest − start`, `X = linear max − start` and `Y = peak/paperwhite − start`, the curve is `f(x) = x / (1 + a·x)` with `a = 1/Y − 1/X`, clamped at `Y`.
  - It has slope 1 at the start, is monotonic, lands exactly on the peak at `HighlightMax`, and expands or compresses with one formula.
  - Hue is preserved as today: the brightest channel is scaled.
- **Visible consequence, at your settings** (paper white 280, peak 409, start 0.5, gamma 2.4):

  | HighlightMax | Old SDR white (1.0) lands at | 0.9 lands at | Peak reached at |
  |---|---|---|---|
  | 1.0 | 409 nits (as today, slightly different curve: 0.9 → 245 vs 257) | 245 | 1.0 |
  | 1.5 | 249 nits | 207 | 1.5 |
  | 2.0 (default) | 239 nits | 203 | 2.0 |

  - Whites, including HUD and menu whites since they share the buffer, drop by about 40%. Values 1.0–2.0 then spread across 239–409 nits.
  - Setting `HighlightMax = 1.0` restores today's brightness, with clipping.
  - Raising `HighlightStart` or `PaperWhite` brings whites back up.
- **MSAA:** with HDR plus `iMultiSample >= 2`, OR's MSAA path owns that surface slot. The stand-in stays off then, the copy path is used, and this is logged.
- **Device reset** is not handled, matching OR's other default-pool targets. The game does not reset in borderless mode.
- **Spike code is removed:**
  - the approach-1 unlock code;
  - the access-violation logger;
  - the over-1.0 overlay and its `SpikeShowOverOne` constant;
  - the `SpikeFP16StandIn` key.

## Left to the builder

- **Reference handoff when swapping surfaces:**
  - the engine keeps a reference to "its" surface, which is now the stand-in;
  - OR holds the original back buffer pointer;
  - nothing is released twice.
- **Wording of the new INI comment and menu entry.**
