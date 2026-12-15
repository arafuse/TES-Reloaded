---
name: ingame-menu-settings
description: In-game settings menu is hand-maintained in 4 places plus GameMenuManager type lists; a new INI setting is invisible in the menu until added; only expose settings consumers re-read live
metadata:
  node_type: memory
  type: project
  originSessionId: d47be34a-c301-4cf5-a2e5-8f175da1e51a
  modified: 2026-12-15T00:35:58.169Z
---

The in-game settings menu does NOT read the INIs. Every setting must be added by hand in SettingManager.cpp to
`GetMenuSections` (section list), `GetMenuSettings` (display), `SetMenuSetting` (live edit) and `SaveSettings`
(write-back), and, if it is a bool or int, to the `BoolValues` / `IntValues` strings in GameMenuManager.cpp
(matched with `strstr`, so a name that is a substring of another entry gets that entry's type; unlisted
names step by Menu.StepValue as floats).

**Why:** settings added with new features (the whole [Point] shadow section, LightMerge, ExteriorsSkin/Ortho, etc.)
were loaded from INI but silently missing from the menu until fixed in Dec 2026.

**How to apply:** when adding an INI setting, also add it to the menu — but only if its consumers re-read the
field after startup. Do NOT expose settings that size resources or gate hook installation at init
(e.g. Point ShadowCubeMapSize, ExteriorsOrtho ShadowMapSize: a per-frame constant is derived from the setting
while the texture keeps its init size). Mirror any clamp the loader applies. Sun-shadow (`Exteriors`) edits must be
followed by `SyncShadowWeatherTiers` (already done at the end of the Shadows branch of SetMenuSetting), because
the shadow passes read the weather copies `ExteriorsAlt` / `ExteriorsPrecip`, see [[shadow-bias-world-units]].
