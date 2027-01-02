---
name: engine-movie-presents
description: "Full-screen Bink movies and still images call IDirect3DDevice9::Present directly (0x4107C6, 0x4109E9), NOT through NiDX9Renderer::PresentScene; current-movie record at 0xB33428"
metadata:
  type: reference
---

The exe has three device presents: the display target's (0x76D6D0, reached from
`NiDX9Renderer::PresentScene` 0x769340) and two in the movie player that bypass it:

- 0x4107B5-0x4107C7 in the movie frame function 0x4106C0: full-screen movies (startup logos, new-game
  intro, credits, `PlayBink`), which run in the blocking loop Movie::Play 0x410A70.
- 0x4109DB-0x4109EA in 0x410840: a still image shown full screen.

`[0xB33428]` is the current movie record (NULL = none): +0x00 HBINK, +0x04 device, +0x08 textures,
+0x20 state: 0 closed, 1 full screen, 2 background of the menus. State 2 (`SMainMenuMovie`) is drawn
at 0x57F3A5 inside a normal frame and IS presented by PresentScene.

**How to apply:** anything that must touch every presented frame needs all three. Hdr10Output.cpp
hooks PresentScene and replaces the two direct presents; without that, movies reach the PQ swapchain
as raw SDR. Video frames skip GamutExpansion.
