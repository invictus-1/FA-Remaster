# Options menu: reorganising the remastered options

For the ui chat to decide. Chris, 2026-11-08: "eventually we will need to organize the video menu with how many
features we have since its getting kinda big ... keep the same theme/look ... drop down menus that open up different
remaster options. Or putting everything in remaster into its own tab or something I'll let you decide."

**Changed 2026-11-11 (the review's 4.2 item 11, the ui chat's call):** the section Preset (Remastered Preset, Look) is the FIRST section, before Display & Performance: the one control that sets the rest stood ten rows down. Frame Rate offers 60, 90, 120, 144, 165, 240 beside Vertical Sync and Uncapped. Left as they are, on purpose: Ghost Look and Cloak Look stay On / Off (On shows the ghost / the cloak, which is also the original's way: the tip says so); Battle Effects stays one switch (the renderer's thirteen effects have one cost and one look; a split waits for a wish); Go to Section is the tab's first row and scrolls away with it (the grid cannot hold a row in place).

**As built (2026-11-09, recommendation (a)), measured where this paper estimated:** the textures are 698 (panel)
and 178 (tab button) wide, not 700 and 180: the game's four tabs end 6 short of the panel's edge, five get **145**
each (not 146); "Remastered" (105 px in the title font at 16) fits with room to spare, no fallback. FAF's Video tab has
17 items, so **14** rows after the three we leave out (not 12); with our header and the Show button 16. The hover of an
option row needs the row in view (the grid places only the rows it shows). Tested by `ui/tests/options_tabs.lua`.

Read only. Nothing was built or changed. Sources: `fa-remaster-ui/ui/data/hook/lua/options/options.lua`, FAF's
`lua/options/options.lua`, `lua/options/optionsLogic.lua`, `lua/ui/dialogs/options.lua` (lua.nx2), the dialog's
textures (read-only, Steam `textures.scd`), `ui/data/lua/palette.lua`, `ui/user/keymap.cpp`, and the tests named below.

---

## 1. What is there today

### 1.1 Our options: 47, 42 of them in the Video tab

| Tab | FAF's own rows | Ours | Rows in all |
|---|---|---|---|
| Gameplay | FAF's (with FAF's headers) | 4: Simulation Order for New Games, Big Groups in New Games, Retreat to Repair, Commanders and Engineers Retreat | +4 |
| Interface | FAF's (with FAF's headers) | 4: Colour Vision, Path Preview, Score Screen Extras, Key Bindings "Import from FAF..." (a `button`) | +4 |
| **Video** | **12** (15, minus Shadow Resolution, Shadow render distance and Render Sky, which we take out) | **42** | **54** |
| Sound | FAF's | none | |

The grid shows about 10.5 rows (area 604 x 380, rows 36 high), so Video is five pages of scrolling, and our 42 come
after FAF's 12 in the order they were added, with no grouping.

Two placement faults we have today, by the way: our Interface rows sit after FAF's last header "Casting tools" and our
Gameplay row after "Cursor features", so on screen they look as if they belonged to those sections.

The 42 Video options (type, default; "preset" = one of the 30 keys `remasterPresets` sets):

| # | Title | key | type | default | preset |
|---|---|---|---|---|---|
| 1 | Frame Rate | remaster_frame_rate | toggle (5) | Vertical Sync | no |
| 2 | Low Latency | remaster_low_latency | toggle | On | no |
| 3 | Remastered Preset | remaster_preset | toggle (6) | Ultra | (the preset) |
| 4 | Look | remaster_look | toggle | Remastered | yes |
| 4b | Unit Models | remaster_unit_models | toggle | Remastered | no |
| 4c | Map Edge | remaster_map_edge | toggle (4) | As in the Lobby | no |
| 5 | Graphics API | remaster_graphics_api | toggle | Direct3D 12 (not on Windows: Vulkan, the one choice) | no |
| 5b | Graphics Card | remaster_graphics_card | toggle (Automatic and each card that can be used); the row is there only with more than one such card, or while a card is kept | Automatic | no |
| 6 | Upscaling (FSR 1) | remaster_upscale | toggle (5) | Off (4K screen, new profile: Balanced) | no |
| 7 | Temporal Upscaling (FSR 3) | remaster_temporal_upscale | toggle | Off (4K screen, new profile: On) | no |
| 8 | Atmosphere | remaster_atmosphere | toggle | On | yes |
| 9 | Cloud Layout | remaster_cloud_layout | toggle | Mixed | yes |
| 10 | Storm Clouds | remaster_storm_clouds | toggle | Cells | yes |
| 11 | Night Sky | remaster_night_sky | toggle | Starry | yes |
| 12 | Soft Shadows | remaster_soft_shadows | toggle | On | yes |
| 13 | Ray Tracing | remaster_ray_tracing | toggle (1 or 2 states) | On where the card can | yes |
| 14 | Weather Effects | remaster_weather_effects | toggle | On | yes |
| 15 | Water Ripples | remaster_water_ripples | toggle | On | yes |
| 16 | Ground Detail | remaster_ground_detail | toggle | On | yes |
| 17 | Frame Generation | remaster_frame_generation | toggle | Off | no |
| 18 | Cinematic Lens Blur | remaster_lens | toggle | On | no |
| 19 | Remastered Effects | remaster_effects | toggle | On | yes |
| 20 | Effects Quality | remaster_effects_quality | toggle (3) | Full | yes |
| 21 | Shell Tracers | remaster_tracers | toggle | On | yes |
| 22 | Rich Ground on Remastered Maps | remaster_rich_ground | toggle | On | yes |
| 23 | Tracks in Snow | remaster_snow_tracks | toggle | On | yes |
| 23a | Snow Bake (2026-12-18) | remaster_snow_bake | toggle | On | no |
| 24 | Photographic Look | remaster_photo_look | toggle (5) | Off | no |
| 25 | Season | remaster_season | toggle | Summer | no |
| 26 | Battle Effects | remaster_battle_effects | toggle | On | yes |
| 27 | Energy Shields | remaster_energy_shields | toggle | On | yes |
| 28 | Hidden Unit Outlines | remaster_hidden_outlines | toggle | On | yes |
| 29 | Unit Glow Colour | remaster_lamp_colour | toggle | Team colour | no |
| 30 | Scorch Glow | remaster_scorch | toggle | Soft | no |
| 31 | Ocean Glitter | remaster_ocean_glitter | toggle | On | yes |
| 32 | Sea Sparkle | remaster_sea_sparkle | toggle | Off | yes |
| 32a | Clear Water (2026-12-16) | remaster_clear_water | toggle | On | no |
| 32b | Ship Motion (2026-12-17) | remaster_ship_motion | toggle | On | no |
| 32c | Ship Waves (2026-12-17) | remaster_ship_waves | toggle | On | no |
| 32d | Clear Streams (2026-12-17) | remaster_clear_streams | toggle | On | no |
| 33 | Close-up Detail | remaster_unit_detail | toggle | On | yes |
| 34 | Shore Soak | remaster_shore_soak | toggle | On | yes |
| 35 | Shield Bending | remaster_shield_bend | toggle (3) | Subtle | yes |
| 36 | Unit Glow at Night | remaster_unit_glow | slider 0-100 | 75 | yes |
| 37 | Sharpen | remaster_sharpen | slider 0-100 | 50 | yes |
| 38 | Remastered Gateway | remaster_gateway | toggle | On | yes |
| 39 | Ghost Look | remaster_ghost_look | toggle | On | yes |
| 40 | Guide over Grass | remaster_guide | toggle | On | yes |
| 41 | Cloak Look | remaster_cloak_look | toggle | On | yes |
| 42 | Stealth Veil | remaster_stealth_veil | Off / Flowing / Calm | Flowing | yes |

### 1.2 How the options reach the program: the tab does not matter

- Each option's `set` sends a console command (`remaster_*`, listed in `keymap.cpp` `ConsoleNames()`, lines
  310-319); the program never asks which tab an option is in.
- The profile keeps the options as ONE flat table (`optionslogic.GetCurrent`: `curOptions[item.key]`), not per tab.
  `GetCurrent`, `SetCurrent`, `Apply`, `ResetToDefaults`, `FindOptionItem` all loop over every table in `options`,
  so a new `options.remaster` table is picked up by all of them by itself.
- So moving an option between tabs, or adding a tab, needs **no prefs migration**; every player keeps his values.

### 1.3 What FAF's dialog can do (we only hook it)

From `lua/ui/dialogs/options.lua` and `lua/options/options.lua`:

- **Tabs**: one button per entry of `optionsOrder` (`{"gameplay","ui","video","sound"}`), each `options[key] =
  { title, key, items }`. Buttons are `UIUtil.CreateButtonStd(dialog, '/scx_menu/tab_btn/tab', ...)`, 180 px wide
  (texture `tab_btn_up.dds` 180 x 60), the first at x 10, each next one `RightOf(prev, -10)`. The panel
  (`/scx_menu/options/panel_bmp.dds`) is **700** px wide: 10 + 4 x 180 - 3 x 10 = 700, **four tabs fill the bar
  exactly. A fifth would end at 870, 170 px outside the panel.** No limit in code, but a fifth tab needs narrower
  buttons. The chosen tab is drawn as a separate Bitmap `tab_btn_selected.dds` (also 180) centred on the hidden
  button (`SetNewPage`).
- **Item types**: exactly `header`, `toggle` (the game's drop-down Combo, 250 wide), `button` (a small standard
  button on a line), `slider`. `header` = the row's box made invisible (`bg:SetAlpha(0)`), only its title shows;
  FAF uses it in Gameplay and Interface ("Camera controls", "HUD", ...). The table of types
  (`controlTypeCreate`) and `CreateOption` are module **locals**: a hook can add a type only through
  `debug.getupvalue` chains.
- **Scrolling**: one Grid of rows (row = `content-box_bmp` 604 x 36), a vertical scrollbar, the wheel scrolls one row.
  Each page is rebuilt from `tabData.items` when its tab is clicked (`SetNewPage`, a **global** set inside
  `CreateDialog`).
- **No collapsible section and no sub-dialog** exist. Both would be ours, built from hooks.
- **Tooltips**: the dialog shows `Tooltips["options_" .. key]` from `/lua/ui/help/tooltips.lua`
  (`Tooltip.CreateMouseoverDisplay(self, "options_" .. key, .5, true)`). FAF's `tip =` field is never read by the
  dialog (FAF's own items' tips live in tooltips.lua).
- **The one hard rule for any layout**: `optionslogic.SetValue` changes an option only when its control exists
  (`if optionItem.change and optionItem.control`), and controls exist only for the page on screen. Our Remastered
  Preset (`SetRemasterPreset`) and FAF's Fidelity Presets work through `SetValue`. **So every key a preset sets must
  be on the same page as the preset, and on screen (not collapsed).** Ours: 30 keys.
- A second working set is dangerous: the dialog keeps `currentOptionsSet` (a copy of all options taken when it
  opened) and OK / Apply save and `set` the WHOLE copy. Anything that changes options beside it while it is open
  (a second dialog with its own copy) is reverted by FAF's OK.

### 1.4 Found while reading: our tips never show (worth fixing in the same change)

Our 38 `tip =` texts are not in `Tooltips`, and FAF's dialog reads only `Tooltips["options_<key>"]`, so hovering
one of our option titles shows the key ("options_remaster_atmosphere") and "No Description" (and logs
`No tooltip in table for key`). Nothing in `ui/` registers them (searched `ui/data`, `ui/user`, the tooltips hook).
Confirm with one hover; fix: a loop at the end of the options hook,
`Tooltips['options_' .. item.key] = { title = item.title, description = item.tip }` for every item of ours with a
`tip` and no entry yet.

### 1.5 Who reads the option lists

- **Command palette** (`ui/data/lua/palette.lua` `Gather`, lines 171-188): walks `optionsOrder`, then each tab's
  `items` (skips `header`), keeps `tabKey`, `row = index` (the row in the grid, headers counted), searches the title,
  the key and the tab's title. `ShowOption` (604-643) finds the tab button by `control.tabData == options[tabKey]`,
  clicks it, finds the row by `_label._tipText == key`, `ScrollSetTop(row - 2)`. Works for any tab in
  `optionsOrder`, as long as rows are not hidden.
- **Tests**: `lobby.lua` 70-73 builds `video[key]` from `options.video.items` and uses it for ~60 checks (every
  remaster key, "the Video tab has ..."); 335 walks all tables. `screens.lua` 37 uses `options.video` only for FAF's
  adapters. `palette.lua` 122 ("vertical sync" is `option Video`, FAF's own Vertical Sync) and 229-237 (opens the
  dialog at a Video option). `colorvision.lua` 50, `pathpreview.lua` 62, `keybind_import.lua` 67 look in
  `options.ui`. `firststart.lua` uses only `RemasterPresetValues` / `optionslogic`. `keys.lua` 234-236 only console
  names. `postgame.lua` 103 only the pref value.

---

## 2. Grouping: 42 picture options in 8 sections

Order follows FAF's Video tab (screen first, then the preset, then the details), and goes from the world down to the
finish of the picture:

| Section (header) | Options | n |
|---|---|---|
| Display & Performance | Frame Rate, Low Latency, Graphics API, Upscaling (FSR 1), Temporal Upscaling (FSR 3), Frame Generation, Texture Streaming (2026-12-18) | 7 |
| Preset | Remastered Preset, Look | 2 |
| Sky & Light | Atmosphere, Deeper Clouds (2026-12-22), Cloud Layout, Storm Clouds, Night Sky, Haze & Mist, Soft Shadows, Ray Tracing | 7 |
| Ground & Weather | Rich Ground on Remastered Maps, Ground Detail, Tracks in Snow, Snow Bake, Weather Effects, Season, Legacy Campaign Look, Legacy Map Look | 8 |
| Water | Water Ripples, Ocean Glitter, Sea Sparkle, Shore Soak | 4 |
| Effects & Battle | Remastered Effects, Effects Quality, Shell Tracers, Battle Effects, Aeon Construction, Seraphim Construction (2026-12-24), Light of Fires and Shots (both others 2026-12-22), Scorch Glow, Energy Shields, Shield Bending, Remastered Gateway | 8 |
| Units & Readability | Close-up Detail, Unit Glow at Night, Unit Glow Colour, Hidden Unit Outlines, Ghost Look, Guide over Grass, Cloak Look, Stealth Veil | 8 |
| Picture & Camera | Photographic Look, Sharpen, Cinematic Lens Blur | 3 |
|  |  | **43** |

The seven of "Display & Performance" (six until Texture Streaming, 2026-12-18) are exactly the ones no preset level touches by design (the hook's own comment:
"choices of smoothness and screen, not looks"); they sit above the preset, so its tip "Sets the remastered looks
below together" stays true. All 30 preset keys are in the sections below it, on the same tab (the rule of 1.3).

Not moved (they are interface / game features, and FAF players look for them there): Interface keeps Colour Vision,
Path Preview, Score Screen Extras, Key Bindings; Gameplay keeps Simulation Order. Each gets a header
**"FA Remastered"** above it (fixes the "Casting tools" / "Cursor features" look of 1.1).

---

## 3. The four ways compared

| | (a) one "Remastered" tab, FAF's headers | (b) Remastered tab, collapsible sections | (c) several new tabs | (d) "Remastered..." button, own dialog |
|---|---|---|---|---|
| Game's look kept | Yes: FAF's own tab, rows and headers (FAF's Gameplay tab looks the same). Only change: tab buttons 146 px instead of 180 (art stretched to 81 %). | Partly: no such control in the game; a header that opens would be our new control, or FAF's `button` row ("Show"/"Hide"), which looks like an option, not a header. | No: 8 more tabs at ~65 px each, or two rows of tabs; neither exists in the game. | Yes if built from the same textures; but a dialog over a dialog, two OK/Cancel rows. |
| Findability | All picture options in one place, grouped; the palette unchanged and can add the section name; the old place gets a signpost. | Closed sections hide what exists; the palette must open the section first. | Spread over tabs; palette fine. | One click deeper; the palette needs a second way in (open the dialog, then the sub-dialog). |
| Presets | Work unchanged (all 30 keys on the tab, all controls exist). | **Break** for closed sections (`SetValue` needs a control) unless we write FAF's `currentOptionsSet` through `debug.getupvalue`. | **Break**: the preset's keys spread over tabs; same fix needed. | Need the sub-dialog to share FAF's `currentOptionsSet` (upvalue), or FAF's OK reverts what the sub-dialog applied. |
| FAF's dialog code | Unchanged. One small hook: lay out the tab buttons for 5 tabs. | Unchanged, but a new row type through local upvalue chains (`SetNewPage` -> `CreateOption` -> `controlTypeCreate`), page rebuilt on every click, open/closed state kept somewhere. | Unchanged + the tab-bar problem x8. | Unchanged, but a whole second dialog (grid, scrollbar, buttons, modal input, Escape) re-built by us. |
| Effort | Small: ~120 lines of Lua + tests. | Medium-large. | Medium, and the result is worse. | Large. |
| Risk | Low: the tab label must fit (testable); a later FAF change to the dialog's locals only loses the narrowing. | High (presets, palette rows, state). | High (presets). | Medium-high (two working sets). |
| What moves for a player who knows today's place | The 42 leave the bottom of Video for the next tab; a "Show" button stays where they were; values kept. | Same, plus hidden behind a click. | Spread over 8 tabs. | Behind a button at the bottom of Video. |
| FAF's video settings | Video = exactly FAF's own again (12 rows). | Same. | Same. | Same. |

Chris's "drop down menus that open different remaster options" maps best onto the game's own drop-down (the
`toggle` Combo) used as **"Go to Section"**: it scrolls the Remastered tab to the chosen header. It hides nothing,
so presets and the palette are untouched. It is part of the recommendation as its last, separable step.

---

## 4. Recommendation: (a), a "Remastered" tab after Video, with FAF's headers and a "Go to Section" drop-down

### 4.1 Layout (mock, panel 700 px; header rows = text only, option rows = FAF's box, control at x 338)

```
+---------------------------------------------------------------------------------+
|                                    OPTIONS                                      |
| [GAMEPLAY][INTERFACE][ VIDEO ][REMASTERED][ SOUND ]      (5 tabs x 146 px)      |
|  +---------------------------------------------------------------------------+ |
|  | Go to Section                              [ Display & Performance    v ] |^|
|  DISPLAY & PERFORMANCE                                                        | |
|  | Frame Rate                                 [ Vertical Sync            v ] | |
|  | Low Latency                                [ On                       v ] | |
|  | Graphics API                               [ Direct3D 12              v ] | |
|  | Upscaling (FSR 1)                          [ Off                      v ] | |
|  | Temporal Upscaling (FSR 3)                 [ Off                      v ] | |
|  | Frame Generation                           [ Off                      v ] | |
|  PRESET                                                                       | |
|  | Remastered Preset                          [ Ultra                    v ] |v|
|  +---------------------------------------------------------------------------+ |
|                                      [Reset] [ OK ] [Cancel] [Apply]            |
+---------------------------------------------------------------------------------+
   scrolled on:
  | Look                                       [ Remastered               v ] |
  SKY & LIGHT         Atmosphere, Cloud Layout, Storm Clouds, Night Sky, Soft Shadows, Ray Tracing
  GROUND & WEATHER    Rich Ground on Remastered Maps, Ground Detail, Tracks in Snow, Snow Bake, Weather Effects, Season
  WATER               Water Ripples, Ocean Glitter, Sea Sparkle, Shore Soak
  EFFECTS & BATTLE    Remastered Effects, Effects Quality, Shell Tracers, Battle Effects, Aeon Construction, Seraphim Construction (2026-12-24), Light of Fires and Shots (both others 2026-12-22), Scorch Glow,
                      Energy Shields, Shield Bending, Remastered Gateway
  UNITS & READABILITY Close-up Detail, Unit Glow at Night [slider], Unit Glow Colour, Hidden Unit Outlines,
                      Ghost Look, Guide over Grass, Cloak Look, Stealth Veil
  PICTURE & CAMERA    Photographic Look, Sharpen [slider], Cinematic Lens Blur
```

Remastered tab: 1 + 8 headers + 43 options = 52 rows (about 5 pages; "Go to Section", the wheel and the palette
get anywhere in one step).

Video tab: FAF's 12 rows as FAF has them, then

```
  FA REMASTERED
  | Picture options: the Remastered tab        [  Show  ]   |   (FAF's 'button' type; clicks the Remastered tab)
```

Interface tab: FAF's rows, then header "FA REMASTERED" and our 4 rows as now. Gameplay: FAF's rows, then header
"FA REMASTERED", Simulation Order for New Games and Big Groups in New Games (Set Off Together by default: Chris,
2026-12-20), Retreat to Repair (Off by default, or below 25, 40, 60 % of the health) and Commanders and Engineers Retreat
(Neither by default), both of 2027-01-01.

**Retreat to Repair** (asked for in GitHub issue 15; `ui/data/lua/retreat.lua`, the orders in `ui/user/user_units.cpp`).
Once a second of the match the player's units below the chosen share are told to go back, by the player's own ordinary
orders (Move, Dock) through the command stream: the simulation has no part in it, a recording holds them as it holds a
click, and off means not one order more. Aircraft go onto the nearest air staging platform with room. The others go to the
player's repair spot, one on land and one in the water for ships, set or taken away under the mouse with the key action
`remaster_repair_spot` (Ctrl-Alt-H), and without one before the nearest engineering station, else the nearest factory. A
unit that gets another order from the player obeys and is left alone until it has been mended (share + 5 %). Left out:
what is unfinished, carried or docked, a loaded transport, pods, satellites, what blows itself up, a commander on an
upgrade, and everything in a replay, for a watcher and for an army that is out. The spots are kept in a saved game. Test:
`ui/tests/retreat.lua` (with FAF and with `--files plain`).

Why after Video and not at the end: picture options next to picture options; the tab positions all shift anyway
with the narrower buttons. Tab title "Remastered" (as the preset and the Look call it); if the test of 4.3 finds the
label too wide in the game's title font at 146 px, "Remaster", or the five labels at 14 instead of 16.

### 4.2 Code changes

1. `ui/data/hook/lua/options/options.lua`
   - Replace the loop that appends `looks` to `options.video.items` (lines 819-821) with: a `remasterSections` list
     (title + keys, section 2's table), a `byKey` map of `looks`, one `{ title = ..., type = 'header', key = '',
     default = '' }` per section (FAF's header convention) followed by its items, built into
     `options.remaster = { title = "Remastered", key = 'remaster', items = ... }`; any look not named in a section
     appended under a last header "More" (nothing is ever lost; a test keeps that section empty);
     `table.insert(optionsOrder, <index of 'video'> + 1, 'remaster')`.
   - The ray-tracing default metatable loop (811-818) stays as it is (it works on `looks`).
   - After the `leftOut` removal (936-941): append to `options.video.items` the header "FA Remastered" and the
     signpost `{ title = "Picture options: the Remastered tab", key = 'remaster_show_tab', type = 'button',
     default = 0, set = function() end, update = function() RemasterShowOptionsTab('remaster') end,
     custom = { text = "Show" } }`. `RemasterShowOptionsTab(key)`: the tab button whose `tabData ==
     options[key]` and not hidden, `OnClick()` (as palette's `OptionsTab`).
   - Before the 4 `table.insert(options.ui.items, ...)` and the one into `options.gameplay.items`: a header
     "FA Remastered" each.
   - At the end: the tooltip loop of 1.4 (over `options.remaster`, our Interface / Gameplay items and the signpost).
   - The "Go to Section" row as the first item of `options.remaster`: `type = 'toggle'`, `key =
     'remaster_goto_section'`, states = the 8 section titles (keys 1..8), `default = 1`, `set` doing nothing,
     `update(control, value)`: the grid is the row's parent chain (combo -> control group -> row box -> grid);
     `grid:ScrollSetTop('Vert', <row of that header>)` (the index in `options.remaster.items`, as the palette uses
     `row`); `init`: set the combo back to the first section without `update`
     (`item.change(item.control, 1, true)`), so it never shows a stale choice when the tab opens.
   - Comments at the top (lines 1-6) and the README's options paragraph (`ui/README.md` ~218): "Video tab" -> "the
     Remastered tab".
   - Optional, same change or later: each preset key's `update` sets `remaster_preset` to Custom (5) when the value
     leaves the level, as FAF's Fidelity / Shadow Fidelity do for `fidelity_presets` (today changing Atmosphere by
     hand leaves the preset showing "Ultra"). Done 2026-11-09 (helper flight2): `RemasterPresetLookChanged` in the
     options hook, checked by `options_tabs.lua`.

2. New hook `ui/data/hook/lua/ui/dialogs/options.lua` (~40 lines, the pattern of the keybindings hook):
   - Wrap `CreateDialog(over, exitBehavior)`: call FAF's, then `RemasterFitTabs()`: n = number of tab buttons;
     width = min(180, floor((panelWidth - 10 + 10 * (n - 1)) / n)) with panelWidth from
     `GetTextureDimensions(UIUtil.UIFile('/scx_menu/options/panel_bmp.dds'))` (n = 4 gives 180: no change; 5 gives
     146); `LayoutHelpers.SetWidth` each button; the first `AtLeftTopIn(dialog, 10, 64)`, each next
     `RightOf(prev, -10)` (FAF's own placing). The dialog is FAF's module local `dialog`, read with
     `debug.getupvalue(FAF's CreateDialog, 'dialog')`; the buttons are its children with `tabData` and `OnClick`.
   - `SetNewPage` is a global that `CreateDialog` sets each time: after FAF's `CreateDialog`, wrap the new one so
     that, after it, the lit tab's Bitmap (`currentTabBitmap`, an upvalue of `SetNewPage`) gets the button's
     width; and size the one FAF's `CreateDialog` already made for the first tab.
   - If an upvalue is not found (a later FAF changes the dialog), leave the layout as FAF's (a WARN, no error).
   - FAF's `lua/ui/dialogs/options.lua` itself stays untouched; nothing of FAF's code is copied.

3. `ui/data/lua/palette.lua` `Gather` (171-188): while walking a tab's `items`, remember the last `header`'s
   title; put it on the entry (`section`) and into its search words (so "water" finds Shore Soak); the detail line
   (273-275): "Options > Remastered > Water | On". `ShowOption` needs no change.

### 4.3 Test changes

- `ui/tests/lobby.lua` 70-73: build `video` from `options.video.items` AND `options.remaster.items` (one map;
  headers have key `''`); "the Video tab has X" -> "the Remastered tab has X" (the checks stay). New checks:
  - `optionsOrder` is gameplay, ui, video, remaster, sound;
  - `options.video` has no `remaster_*` key except `remaster_show_tab` (Video is FAF's own again);
  - every key of `RemasterPresetValues(4)` and `remaster_preset` are in `options.remaster` (the presets' rule);
  - every key is in exactly one tab; the "More" section does not exist; 8 headers, none empty;
  - every option of ours with a `tip` has `Tooltips['options_' .. key]` with that text.
- `ui/tests/palette.lua`: entries count check (99) still holds; add `query("ocean glitter")` -> `option
  Remastered`, detail with "Water"; `query("water")` lists Ocean Glitter among options (section words); after
  Enter on it, the lit tab is the one with `tabData == options.remaster` and `shownOption ==
  'remaster_ocean_glitter'` (the same steps as 222-238). The "vertical sync" check (122) stays "option Video".
- New `ui/tests/options_tabs.lua` (front end, `--lua`): open the dialog (`CreateDialog(GetFrame(0))`);
  5 tab buttons, each inside the dialog's Left..Right, neighbours overlapping 10 px, each label's width <= its
  button's width - 12; the lit Bitmap as wide as its button; Remastered tab clicked: 52 rows; the preset's combo set
  to Low through its `OnClick` -> `currentOptionsSet` (read as the palette reads controls) has Sharpen 0, Shore Soak 0,
  Atmosphere 0 (the preset works on its new page); "Go to Section" Water -> the grid's top row is the Water header;
  Video tab: its last row's button clicks over to the Remastered tab; Cancel. A picture with `--screenshot` for
  Chris (the stretched tab art, the headers).
- Unchanged: `colorvision.lua`, `pathpreview.lua`, `keybind_import.lua` (Interface items stay), `screens.lua`
  (FAF's adapters stay in Video), `firststart.lua`, `keys.lua`, `postgame.lua`.
- Note: the README's pixel check of the options dialog against the original (README ~558) will differ in the tab
  bar from now on, by design.

### 4.4 If Chris wants literally everything in the tab

Variant: also move our Interface 4 and Gameplay 1 into the Remastered tab as two last sections "Interface" and
"Game". Technically the same (flat prefs, no preset involved); then `colorvision.lua` 50, `pathpreview.lua` 62 and
`keybind_import.lua` 67 read `options.remaster` instead of `options.ui`. Not recommended: a colour-blind or FAF
player looks for Colour Vision and the key import in Interface, and that tab is not crowded.

## 5. "Tab Defaults" (built 2026-11-13; Chris: "lets add them")

The review of 2026-11-09 (section 5, "In the options"): FAF's one Reset puts every option of every tab back at once
(`optionslogic.ResetToDefaults`), the sound's and the gameplay's with the graphics', after a question, and closes the
dialog. Ours adds a fifth button left of it, "Tab Defaults" (`ui/data/hook/lua/ui/dialogs/options.lua`,
`RemasterTabDefaults`): each row of the tab SHOWN is changed to its default the way a hand changes it (the dialog's own
`item.change`: the control, the dialog's working set, and the option's own `update`, a slider's preview). So nothing
is kept until OK or Apply, Cancel leaves the options as they were, and no question is asked. Headers and button rows
have nothing to put back. On the Remastered tab the preset goes to its default (Ultra) and each look to its own.

The game's four buttons fill the row (170 wide each, 6 over the next, 15 from the panel's right edge), so a fifth would
stand 143 outside the panel on the left: the five get 138 each, the textures drawn narrower, as the tab buttons
(section 4). Tooltip: `options_tab_defaults` (ui/data/hook/lua/ui/help/tooltips.lua). Test: `ui/tests/options_tabs.lua`
(every option of the tab at its default in the working set, another tab's option untouched, nothing kept before OK,
Cancel leaves all, every button's label inside its button; at 1920x1080 and 3840x2160).

## 6. "Wrecks Appear Once Seen" (built 2026-11-13; Chris: "lets add them")

A toggle in the Remastered tab's section Units & Readability (`remaster_wrecks_once_seen`, console the same; set by
no preset level: it is no look). OFF by default, Chris's word: "default to how the og game performed". Off is the
original's and FAF's way (the review of 2026-11-09, row L: FAF's wreckage.lua leaves wrecks visible to every army
on purpose): a wreck made out of sight is drawn under the fog at once, takes the reclaim cursor and has its reclaim
label.

On, a unit's wreck is in the picture, under the reclaim cursor and among the reclaim labels only once the player's
army or an ally has had its place in sight. Trees, rocks, the map's own wrecks and whatever else is no unit's wreck
are never held back; nor a death's scorch mark, smoke and burnt plants (Chris: "leave it as is"). An observer, and a
replay showing all armies, see everything. A wreck reclaimed out of sight goes at once, as before. Nothing of the
simulation changes: no order, no checksum, no replay.

Three layers, one fact:
- the engine keeps, beside the simulation, which armies have seen each wreck (`Sim::collectPropsSeen`, set by the
  host before the first beat in every game so that the option can be switched in the middle of one; `PropSeenBy`,
  `ReclaimableAt`'s `armyMask`; ui request 61, `docs/engine-answers.md` 2026-11-13);
- the renderer leaves an unseen wreck out of the picture (`WorldPicture::SetWrecksOnceSeen`; ui request 53);
- the interface (`LookSettings::wrecksOnceSeen`): the reclaim cursor and the right click's reclaim order ask
  `ReclaimableAt` with the focus army's bit (`ReclaimTargetAt`, user_units.cpp), and FAF's reclaim labels go through
  our hook `ui/data/hook/lua/ui/game/reclaim.lua`: a point the simulation tells of for an unseen wreck is held back
  and handed to the game's `UpdateReclaim` once `moho64ui_PropSeen(id)` says so (asked each beat for the held ones;
  every label judged anew when the option is switched or the view goes to another army).

A prop's entity id does not fit a Lua number (a 32-bit float; ids from 0x2ff00000): ids go as their texts, as FAF's
own scripts have them (`Sync.Reclaim`'s keys).

Test: `ui/tests/wrecks_seen.lua` (the suite's job `wrecks_seen`; fog of war, FAF's cheat prop spawn makes a unit's
wreck blueprint at the map's four corners and beside the commander): off, all are the view's; on, the corner wrecks
take no reclaim cursor and their labels are held back while the one beside the commander has both; a scout of ours
beside one: cursor and label come; switched off: the held label shows; switched on in the middle: it goes again.
The picture's half is the renderer's own check.

## 7. "Allies' Pause Marks" and "Head Lamp Colour" (built 2026-11-14; Chris's test of 13 November)

Two rows in the Remastered tab's section Units & Readability (57 rows on the page now), set by no preset level.

**Allies' Pause Marks** (`remaster_allies_pause_marks`, console the same; OFF by default since 2026-12-04: Chris's
test of 3 December, picture "Pause marks too big.png": "For allie pause marks that should default off with on as an
option I shouldn't be able to see ally pause marks take up my entire screen". A profile that saved its options before
keeps the 1 it saved; the mark's size is the renderer's: `StrategicIcons::Draw` draws a mark at twice its picture's
size in screen pixels at every zoom). Chris's picture "I don't
think I should be able to see what allies pause.png"; told that the original marks allies too: "yeah lets make it an
option and have it stick closer to the unit vs floating up so high". On is the original's way: its icon pass marks
a paused or switched-off unit of every army allied to the focus army (0x85bd99 `IArmy::IsAlly`); off, the mark is on
the focus army's own units only. The renderer's `WorldPicture::SetAlliesPauseMarks` (`LookSettings::alliesPauseMarks`;
ui request 54). The mark's place is no option: the original draws the pause picture centred on the unit's icon place
(its RenderUnitIcon 0x85d9a0: one centre for the icon's quad and the pause picture's), ours floated above the unit
until render e4a967c1 and is there now.

**Head Lamp Colour** (`remaster_head_lamp_colour`, console `white|faction|team` or 0|1|2; Team by default). The
renderer's request 78 for Chris, on the redone units' head lamps: "option for either or follow the color of your team
color is best". White: as the units' files have the lamps (a flashlight's warm white); Faction: the faction's own
colour (the UEF's blue); Team: the army's colour. `World::headLampColour` through `WorldLooks`
(`LookSettings::headLampColour`). The lamps are the remaster's (the original's units have none), so there is no
original's way to keep; the row starts at Team on his "is best".

**Head Lamp Brightness** (2026-12-29; `remaster_head_lamp_brightness`, a slider 0 to 200 by tens, 100 at first; console 0..2), right
under the colour. Chris on the new head lamps: "can have the new as a default and if someone wants brighter its a toggle like unit
glow". `World::headLampStrength` through `WorldLooks` (`LookSettings::headLampStrength`), 1 as made. Seen at once while dragged, in no
preset level. 80 rows on the tab now.

Test: `ui/tests/options_tabs.lua` (both at their defaults, switched by the console as the rows' `set` does, and
back). What the picture then shows is the renderer's own check.

## 8. Wreck Poses, and the recommendation under the dialog (2026-11-17)

**Wreck Poses** (`remaster_wreck_poses`, console the same; ON by default; the Remastered tab's section Units &
Readability, after Wrecks Appear Once Seen: 58 rows on the page now; set by no preset level). The renderer's
`WorldPicture::SetWreckPoses` (render 7b30aa05) with the engine's batch 173: on is the original's way, a unit's wreck
keeps the pose the unit died in (a tank's turret turned where it pointed, a walker lying as it fell); off, every
wreck in its resting pose, as the remaster drew them until that day. The simulation is told to keep the poses
(`sim.collectCopiedPoses`) whenever a picture of the world is drawn. `LookSettings::wreckPoses`.

**Land Mirrored in Water** (`remaster_land_mirror`, console the same; ON by default; the Remastered tab's section
Water, before Effects Mirrored in Water: 59 rows on the page now; set by no preset level). The renderer's
`WorldPicture::SetStrongWaterMirror` (render 507b42ca; Chris to the renderer, 2026-11-17: "Yes, default on"): without
ray tracing the water mirrors land and rocks strongly, as the ray-traced mirror does; off, the earlier look (mostly the
sky). With ray tracing on it changes nothing. An option by Chris's rule that a new look keeps the earlier way.
`LookSettings::strongWaterMirror`.

**Snow Bake** (`remaster_snow_bake`, console the same; ON by default; the Remastered tab's section Ground & Weather, after
Tracks in Snow; set by no preset level; live, the next frame). The renderer's `WorldPicture::SetSnowBake` (render 365afe3b
[snowswitch], its request 99; Chris 2026-12-18: "Make sure for the list when I play there is something mentioning turning on
and off snow bake"): the hollows' shade on lying snow baked once over the map (8 MB on a 1024 map, 32 MB at 2048, at most
128 MB) instead of worked out per pixel each frame; the same picture, the ground about 0.5-0.6 ms less at 4K on snow; maps
without lying snow untouched. The memory strip counts it at 32 MB while on (`snow_bake`, ui/user/card_memory.cpp, until the
renderer's estimate has a part of its own). `LookSettings::snowBake`.

**The recommendation** (Chris, 2026-11-17, asked whether a first start should pick the preset for the card by itself:
"it should recommend settings and if users want to use it but max is default"). Nothing is set by itself, at a
first start or ever; the defaults stay at their highest. The graphics-memory strip under the dialog
(`data/lua/memory_strip.lua`) asks the renderer what it suggests for this card (`moho64ui_SuggestedPreset`:
`WorldPicture::SuggestedPreset`, by the card's memory and ray tracing alone: the Remastered Preset, Texture Detail,
Shadow Fidelity). Where the dialog's choice differs, a line says "Recommended for this card: ..." and a button, "Use
recommended", puts the three into the dialog as picking them there would (a setting on the tab shown through its
control; one on the other tab into the dialog's working set, the preset with the looks its level sets). The player
still presses Apply or OK; Cancel drops it. The reason in the renderer's words goes into the log once. Without a
picture of the world on the interface's thread there is no suggestion and no line.

## "Vapour Contrails" (built 2026-11-20; Chris: "Yes add the option for contrails")

A toggle in the Remastered tab's section Effects & Battle, after Shell Tracers (`remaster_contrail_vapour`, console the
same; ON by default; set by no preset level). The tab has 60 rows with it.

On is the look since render 74a8c0c7 ([contrailvapour]): an aircraft's contrail is vapour: pale, lit by the hour's sun
or moon and the sky as a thin cloud is, in the clouds' shadow where they shade it, lighting nothing. Off is how the
remaster drew it before: the game's contrail trail taken by the tracers' rule, white hot with an orange end, as bright
at one in the night as at noon. The renderer's switch is `World::ribbons.contrailVapour`; the interface sets it in
`WorldLooks` from `LookSettings::contrailVapour`, so it follows a change in the middle of a game and a world made anew.
An option because of Chris's rule that a new look keeps the earlier way as a choice
(memory `supcomlab-looks-are-player-options`).

Tests: `ui/tests/options_tabs.lua` (on at first, switched by the console as the row's `set` does), `device_lost.lua`
(switched off it reaches the world's own switch, also on a world made anew after the device is lost), `keys.lua` (the
console's name among those beginning `remaster_c`), `lobby.lua` (the rows' count). What a contrail then looks like is
the renderer's own proof.

## "Shadows of Trees Outside the Map" (built 2026-11-21; the renderer's [surshadow], render ffc7877c)

A toggle in the Remastered tab's section Sky & Light, after Soft Shadows (`remaster_outside_shadows`, console the same;
ON by default; set by no preset level). The tab has 61 rows with it.

On is the look since that render: the trees that stand on the land outside the map cast real shadows, as the map's
own do (it shows only with shadows on, the modern look and the surround's detail). Off is the picture as before: no
shadows out there. The renderer's switch is `World::surroundTreeShadows`; the interface sets it in `WorldLooks` from
`LookSettings::outsideShadows`, so it follows a change in the middle of a game and a world made anew. His measure:
0.12 ms of the card a frame at 2560x1440 with the thickest wood outside filling the picture, nothing otherwise; so one
switch, no levels. An option because of Chris's rule that a new look keeps the earlier way as a choice (memory
`supcomlab-looks-are-player-options`).

Tests: `ui/tests/options_tabs.lua` (on at first, switched by the console as the row's `set` does), `device_lost.lua`
(switched off it reaches the world's own switch, also on a world made anew), `lobby.lua` (the rows' count). What the
shadows look like is the renderer's own proof.

## "Loading Screens" (built 2026-12-04; Chris: the remastered faction loading pictures, a first-release item)

A toggle in the **Interface** tab, under its header "FA Remastered", after Menu Battle Sound (`remaster_loading_screens`,
values `remastered` / `original`; REMASTERED by default; no console command: the loading screen reads the option itself
when a game loads; set by no preset level). Beside Menu Background, the other row for what the interface shows behind
itself; the Remastered tab stays the world's picture (section 2's rule "Not moved: interface features").

What it changes: the picture of a game's loading screen and of FAF's "IN TRANSIT" cover after it. Remastered: the
visuals track's faction pictures (3840 x 2160, BC7, one level: `<remasters root>/_ui/export/moho64/loading/<faction>_load.dds`,
<faction> the faction's `loadingTexture` of FAF's /lua/factions.lua in lower case) and, where a faction has one, its
film beside it (`<faction>_load.sfd`, the same name with .sfd: an MPEG-1 program stream as the game's own films; the
first, 2026-12-04, cybran_load.sfd, 2560 x 1440, 30 pictures a second, a 12 s seamless loop). Original: the game's
own, which is also what a faction without a remastered file shows either way.

- **Where the pictures are shown** (FAF's /lua/ui/game/gamemain.lua): during the load, `LoadDialog` plays the faction's
  film (`/movies/<faction>_load.sfd`, `Movie` + `FillParent`, `Loop(true)`, `Play`). Our maker for the chunk's `Movie`
  (for that one call) puts in its place: the remastered FILM where the faction has one (the game's own Movie of our
  file, which the screen loops and plays as its own), with the remastered still under it (a child Bitmap at the film's
  Depth - 0.5, gone with it) until the film has its first picture: taken away in the film's first frame step
  (`moho64ui_MovieShown`), so only one picture over the whole window is drawn after that. The film's first picture is
  decoded as it opens (the Movie's `InternalSet`), so the still under it is never seen when the film opens; it is
  what shows if the film does not open (a broken file, `/nomovie`: the film is destroyed and the still put in its
  place; without a still, the original's film). Without a film, the remastered still takes the film's place (a
  Bitmap), as before the films. FAF's IN TRANSIT and tip lines and our load-step lines lie over the film or the still
  as over the original's film. After the load, `StopLoadingDialog` lays `<faction>_load.dds` over the window, fading
  it from 1.5 s to 3.5 s: its one Bitmap gets the remastered texture (the chunk's `Bitmap`, ours for that one call);
  this stays the still also for a faction with a film. Our hook: ui/data/hook/lua/ui/game/gamemain.lua
  (`RemasterLoadingPicture`, `RemasterLoadingFilm`, `RemasterCoverTexels`, `RemasterEmblemBottom`, `RemasterLoadScreen`
  for the tests: `.loading` the film's or the still's path, or "film" for the original's; `.under` the still laid
  under a film; `.stillLeft` the pictures the film had when the still was taken away).
- **Cover, not stretch**: a remastered picture or film fills the window with its shape kept, centred, the overflow cut
  off. Made by the texels shown (`SetUV`, whole texels, texture border 0; the film by the Movie's `SetUV`, ours, the
  same meaning as Bitmap's: maui/simple_controls.cpp), the bitmap or film itself the window's size, so the graphics
  card still takes it as the picture over the whole window (maui/control.cpp `OfferToCard`). Laid again when the
  window's size changes (the still's, the film's and the cover's frame step). The original's pictures and films stay
  stretched, as the original has them. Texels shown of 3840 x 2160: 16:9 all; 2560x1080 (21:9) 0,270-3840,1890;
  1920x1200 (16:10) 192,0-3648,2160; 1280x1024 (5:4) 570,0-3270,2160; of the 2560 x 1440 film the same times 2/3
  (0,180-2560,1260; 128,0-2432,1440; 380,0-2180,1440). The lines' places take the film to have the still's composition
  at its own size (the emblem's places times 1440 / 2160).
- **The film's cost** (2026-12-04): pl_mpeg decodes a 2560 x 1440 picture in ~13 ms on one
  thread (_scratch/ui/loadfilm_2026-12-04/bench.c). A film of 640 x 480 or more is decoded on a thread of its own
  (ui/draw/movie.h `MovieDecoder`, `kAheadPixels`), but the frame thread waits for the step under way at its next
  frame (`Ended` and `Advance` call `Collect`), so a frame shorter than the decode waits for the rest of it; and the
  file is read whole (43 MB) and its first picture decoded on the frame thread when the screen is made. Measured
  headless (side build, CPUs 16-31, the film over a 1920 x 1080 front end, 600 frames of 1/60 s): opening 71 ms; a
  frame without a picture due 0.1 ms (median), one with a picture due waits for its decode, 17.7 ms (95th percentile),
  22.6 ms at worst, 7.05 ms a frame on average. Not measured: a real window, where the card's copy of each new picture
  (2560 x 1440, GameSession's CardSink) comes on top and the frame's own time overlaps the decode.
- **The screen's lines over a remastered picture** (2026-12-04, the lead's rule): none lies on the emblem, at any window
  size and interface scale. FAF's IN TRANSIT line (on the loading screen and on the cover after it) goes 10 pixels
  under the emblem's lowest point in the cropped picture where that is lower than FAF's place (200 below the middle;
  the art's composition: centre y 1048, ring ticks to radius 389, the same bound for all four factions); FAF's tip line
  follows it (FAF's CenteredBelow 40); ours keep 14 under FAF's lowest line, the second 26 under the first, never above
  their own places. Everything stays 8 pixels inside the window's bottom: in a window too short for that the lines go
  as low as fits (measured: 1280x720 at interface scale 200 %, IN TRANSIT then on the ring's lower edge). With the
  original's pictures every line keeps FAF's place exactly. Places (y, scale 100 %): 1920x1080 IN TRANSIT 729 (FAF 728),
  ours 831 / 857 as before; 2560x1080 788 / ours 888, 914; 1920x1200 809 / 909, 935; 1280x1024 700 (FAF's) / 803, 829;
  3840x2160 1447 / 1547, 1573. `RemasterPlaceUnderEmblem` in the hook.
- **The files**: mounted at `/remaster_ui/` from the first `--remasters` root that has `_ui/export/moho64` without a
  HOLD file (ui/app/main.cpp); in an installed copy that root is `units/` beside the program, and the shared art pack
  carries `_ui` (ui/tools/package.py packset: shared = _effects, _terrain, _ui). The interface's texture reader decodes
  BC7 on the processor (ui/draw/bc7.cpp; ~75 ms for one 3840 x 2160 picture, once, in the loading screen's first
  frame); checked texel for texel against texconv's own decoding: the four pictures and two made-up files that use all
  eight modes, 64 of the two-subset and 61 of the three-subset partitions: no texel differs.

Test: `ui/tests/loadscreen.lua` (cases cybran: the film at five window sizes and a short one, the still under it until
its first picture; cybran_still: a root with only the still, at the same sizes; cybran_nomovie: the film not opening,
the still instead; uef, aeon, seraphim: the still, or the film where the root holds one; missing: a root without the
faction's file; off: the option on Original).

## "Sounds" (built 2026-12-08; Chris: remaster the game's sounds, the tools in Takumi first, the fine tuning with him)

A toggle in the **Sound** tab, at its end under the header "FA Remastered" (`remaster_sounds`, values `original` / `remastered`;
ORIGINAL by default until Chris has tuned the sounds; console `remaster_sounds original|remastered`; set by no preset level). It
counts from the next sound that begins.

- **What ships** is a book of recipes (`ui/data/sound/sounds.json`, made with Takumi's Sound page) and, when there are some, our
  own recordings (`ui/data/sound/sounds`): never a game sound, changed or not. The player's PC makes the sounds from its own game
  files the first time the option is on, on a thread of low priority, while the originals play (`ui/sound/remastered.*`; the same
  code as Takumi's, `remaster`, `makers`, `recipes`). They are kept in `<LOCAL_APPDATA>/FA Remastered/sounds`, each under a name
  that says its recipe, its wave and its layers, so the next start only opens them; what no recipe names any more is removed.
- A wave that is not the one its recipe was made for (another version of the game, a mod's bank) is left alone: by its hash.
- Off, nothing is read, made or kept in memory.
- `--sound-book <file>`: another book, read again whenever it changes, what is made in `sound_cache` beside it: with Takumi's
  `<work>/sounds.json` a running game follows the Sound page.
- The book of 2026-12-08: 1,620 waves, all factions' and the shared ones (not the voices, the music, the menu's clicks, the mods').
  The values beyond tone and air: snap (the hit), detail (the quiet part between), spark (new overtones), smooth (single sharp tones
  tamed), strength (all of it more or less), peaks (tops cut off when it was recorded brought back), hit / tone / grain (its three
  parts louder or quieter), spots (boxes in time and pitch); `ui/sound/remaster.*`.
- Measured with that book: about 3 minutes in the background the first time, under a second after that, 449 MB on the disk.

Test: `ui/tests/sound_remastered.lua`, three runs (the suite's `sound_remastered`: made, there the second time, a wave that is
another one).

## "Echo of the Place" (built 2026-12-21; Chris agreed to the engine's idea the same day; ON by default since 2026-12-22)

A toggle under "Sounds" (`remaster_place_echo off|on`; set by no preset level). Live, also for what sounds already. Its strength is the
softer of the two Chris heard ("after is good, not the stronger one"). Cost: 1.4 to 2.3 % of one core more in a large battle.

- **What it does** (`ui/sound/place.*`): for each sound of the world, 16 rays over the interface's copy of the heights say how high
  and how far the walls round it are. The strongest three answer it as separate echoes (the way sound - wall - listener as a delay,
  from their side, duller from afar), and all sounds share one reverb that follows the place the camera looks at: short and faint
  over open land, long in a valley, thin over the sea. The echoes of a sound are fixed when it begins; the reverb moves from place to
  place over a third of a second.
- **Under water**: a sound whose source is under water (a torpedo's launch, a submarine) is dull from above. With the camera under
  water all of the world's sounds are; no camera of ours goes there today (the free camera is held above the surface).
- **Untouched**: the interface's sounds, the voices, the music and the ambience that has no place. Running sounds (engines, hums) go
  only into the reverb. Nothing of the simulation is read or written.
- Off, the mixer's old way runs, sample for sample (`ui/tests/sound_trace.lua`).
- A recipe's own `tail` (the Sound page) would come on top of it; no recipe of the shipped book has one.

Test: `ui/tests/sound_place.lua` (the suite's `sound_place`): made-up places through the measure, the echoes' times and sides, the
reverb's length, no jump in the samples when the place changes, under water, on and off.

## "Fine Metal Detail" (built 2026-12-09; the renderer's request 85, render cf465635)

A toggle in the Remastered tab's section Units & Readability, after Close-up Detail (`remaster_fine_metal`, console the
same; ON by default since Chris's word of 2026-12-09; in the preset levels as Close-up Detail: off at Off, on from Low).
The tab had 62 rows with it (63 since Dense Branch Shields, 2026-12-16).

On: a brushed grain and sparse small scratches on units' bare metal, seen only close up, none at play zoom (Takumi's
F7 C). Off is the picture as before. The renderer's switch is `World::unitFineMetal` (0 or 1 from here; it takes up to
2); the interface sets it in `WorldLooks` from `LookSettings::fineMetal`. First off unless chosen, as Chris wanted to decide after
seeing it and its cost; the renderer measured about 0.15 ms a frame with a unit filling the screen and nothing at play
zoom, and Chris said (2026-12-09): "Turn it on by default".

Tests: `lobby.lua` (on unless chosen, on in the program at the start, the five preset levels; switched off in the menu
it reaches the program, the console's `remaster_fine_metal 1` turns it on; the rows' count).

## "Dense Branch Shields" (built 2026-12-16; Astra's integration, the inventory's row T53, render f8c1a711 [densebranch])

**Dense Branch Shields** (`remaster_dense_shields`, console the same; ON by default since 12-16, see Default; the Remastered tab's Effects &
Battle, after Shield Bending): where a Cybran shield bubble is hit, its pattern is drawn as Astra's dense branches (her pass74),
spliced into the shields' shader by the renderer (`render::denseBranchShields`).
- **When it takes effect:** when the window's picture is made, before the shields' pipelines are. A change shows from
  the next map, the way anti-aliasing does: `EnsureWindowPicture` remakes the picture when no game's world shows in it.
  The menu flight's world is not handed over to a game when the value differs (`KeepMenuMap`). The picture of the game's
  own (no window, `--gdi`) takes it the same way as the samples.
  The shader cache is keyed by the whole source, so neither state can pick up the other's entries (the renderer, 12-16).
- **Default:** ON. Chris, 12-16 (via the engine, verbatim): "For dense branch for shield that should be on since it's
  apart of shield effects and each faction has that. Like uef hex and what not." Off is the earlier pattern. The renderer's
  own default (`render::denseBranchShields`, render d094a5a3: the viewer and the map tool) matches. Cost (the renderer's
  card6, a Cybran shield hit every 0.3 s at 1080p): the shields' pass differs by under 0.01 ms on vs off (0.019-0.027 ms),
  so it stays on at every preset level, Low included.
- **In no preset level.**

Tests: `options_tabs.lua` (on at first since 12-16, off before; the console switches the program's setting off and on) and the rows' count, now 63.
Cinematic lighting follows as a row of its own once the renderer's `render::SetCinematic` / `render::CinematicAir` are in
(its look is more than the shader splice: the sky tables and Astra's air too).

## "Lighting Prototype (Astra)" (built 2026-12-16; the renderer's request 96, render c775dc65 [lightproto])

Chris, 2026-12-16: "have it be a option I can mess with in game ... add these as astras as a new cinematic prototype so
when I do the big test I get another look".
**Lighting Prototype (Astra)** (`remaster_light_prototype`, console the same with off|cinematic|setons or 0|1|2; OFF by
default; Sky & Light, last; in no preset):
- **Off:** ours.
- **Cinematic:** her cinematic lighting, sky from tables and air, on every map.
- **Cinematic + Seton's Light:** that, and on SETONS_R her own light (planet light, sky fill, haze, sun shafts, her ground
  materials' light set). Her Seton's map itself becomes the only SETONS_R look in the game (Chris, via visuals and the
  renderer, 12-16), so it isn't a choice here.

How it is taken, as Dense Branch Shields:
- `render::SetLightPrototype` sets the renderer's switches before the window's picture's pipelines are made.
- `WorldPicture::SetLightPrototype` puts her sky and air on the picture's worlds. With Off it is not called (-1: the
  worlds' sky and air as ever).
- A change remakes the picture from the next map. The menu flight's world is not handed to a game when the value differs.
- The game's own picture (no window, `--gdi`) takes it as the samples do.
- The menu flight's kept first frame is keyed by it when it isn't Off, so Off keeps the key as before.

Her air shows only with the Atmosphere on. Tests: `options_tabs.lua` (off at first; by name and number) and the rows' count, now 64.

## "Legacy Campaign Look" (built 2026-12-16; the renderer's [legacycampaign], render ba0440d4)

Chris, 12-16 (via the engine): "Campaign will still have legacy naturally as an option ... our remaster is the default
when you play with the legacy being something you have to manually enable."
**Legacy Campaign Look** (`remaster_legacy_campaign`, console the same, 0|1; OFF by default; Ground & Weather, after
Season; in no preset): on, the campaign's maps (`/maps/scca_*`, `/maps/x1ca_*`) are drawn in the original's own look,
without the remastered surround and its drawn-only props, the map's overlay or its remapped ground. Units and effects stay
remastered. The renderer's proof: with every remaster file mounted and the switch on, Mission 1 equals the stock map to the
pixel at Astra's 8 cameras.
- **When it takes effect:** each map takes `render::legacyCampaignLook` as it is begun (`WorldPicture::BeginMap` captures
  it; `Open` too). The ui sets it on the main thread just before every `BeginMap` of the window's picture, before the
  game's own read-back picture opens, and in `beginBackdrop`. No picture is remade, so a change shows from the next map.
  `KeepMenuMap` needs no check: it hands over only the Seton's flight, never a campaign map.
- **Default:** off (the remaster).

Tests: `options_tabs.lua` (off at first; on and off by the console), `keys.lua` (the `remaster_l` names) and the rows' count, now 69 (Clear Water 2026-12-16, the three after it 2026-12-17).

## "Legacy Map Look" (built 2027-01-01; render::legacyCoreLook)

**Legacy Map Look** (`remaster_legacy_maps`, console the same, 0|1; OFF by default; Ground & Weather, after Legacy Campaign
Look; in no preset): on, the game's own skirmish maps (`/maps/scmp_*`, `/maps/x1mp_*`) are drawn in the original's own look,
none of our files for them taken. Set, taken and tested as Legacy Campaign Look above; the two are apart.

## "Texture Streaming" (built 2026-12-18; the renderer's [texstream] / [streamon], WorldPicture::SetTextureStreaming on main)

**Texture Streaming** (`remaster_texture_streaming`, console the same; the Remastered tab's Display & Performance, after
Frame Generation; Chris, 2026-12-18: "Yes, on by default"): a unit's texture larger than 512 is made at a smaller size
first and at its full size once it is drawn large (TextureCache::streaming); off: every texture whole from the start.

- **How it is taken:** `LookSettings::textureStreaming` (true) gives the renderer's side, 512 on, 0 off
  (`TextureStreamingSide`), to every picture the interface opens, next to the Texture Detail: the game's own picture
  (`OpenPicture`), a game's map behind the window, the menus' map behind it (so that a game may still take the flight's
  world over), and the background's read-back picture (`Backdrop::Begin`). It applies to the next map opened.
  `OpenedWith::streaming`: the flight's world is handed to a game only when it opened with the game's setting
  (`KeepMenuMap`).
- **Why the menus' map too:** the renderer leaves its pictures off unless told; the menu's flight is the game's own
  world (its SETONS_R handed to the first game), so it takes the player's setting.
- **The card memory calculator** (memory_strip.lua) counts it (the renderer's request 101, render 19474800:
  `CardMemoryChoice::textureStreaming`, the side; only the units' textures and what is made ahead move, measured on
  SETONS_R's late game: at 1440p with 4x MSAA, High 6721 -> 4766 MB, Medium 4658 -> 3141, Low the same). Off, it is
  among the settings the strip names as giving memory back.
- **Default:** on.

Tests: `options_tabs.lua` (on at first; off and on by the console), `keys.lua` (the `remaster_t` names), the rows' count,
now 70.

## A few rows of each section first (built 2026-12-25)

Chris, 2026-12-25: a reorganisation "so that its easier to find things". The tab had grown to 69 options in one list.

- **The eight sections stay**, in the same order. Each shows the two to three rows most players look for (23 in all); the
  others stand behind a button on the section's header ("10 more" / "Fewer"). What is open stays open while the program runs.
- **Go to Section** opens the chosen section and scrolls to it; its last choice opens all of them.
- **The command palette** finds every option, opens its section, and knows more words than the title (`remasterWords` in
  options.lua: "fog" finds Atmosphere, "fps" Frame Rate).
- **Two pairs became one row each** (nobody would set them apart): Close-up Detail (with Fine Metal Detail), Gateway and
  Warp-in. Land and Effects Mirrored in Water stay two: the presets themselves set them apart at Low. Both keys of a pair stay in the profile, the presets and the console: the
  second row is made but never shown (`remasterWith`), and the first sets it too.
- **Real Ocean** (`remaster_real_ocean`, `LookSettings::realOcean`, WorldPicture::SetRealOcean) is a row of its own in Water:
  it hung on Weather Effects, whose tip did not name it. A profile without it begins with what its Weather Effects say; the
  presets have it where they have those (High and Ultra). The console's `remaster_weather_effects` alone moves both until the
  ocean was set once.
- **Grey titles**: a row that does nothing while another is off (`RemasterNeeds`) is grey; it can still be chosen.
- **Where it moved**: Snow Bake from Ground & Weather to Display & Performance (it changes no look).

How it works (ui/data/hook/lua/ui/dialogs/options.lua): the game's dialog makes every row as before, since a preset level only
changes options that have a control; `BeginPage` then lays the grid again with the open rows. If the dialog is not as the hook
knows it, every section stays open and the log says so.

Tests: `options_tabs.lua` (the counts, the buttons, the greys, the pairs, the way to a closed row), `lobby.lua` (the sections,
the ocean's first value and its console name), `palette.lua` (a closed row found by its name and by another word).

## "Reload Bars" (built 2026-12-27; Chris's yes to a player's wish)

**Reload Bars** (`remaster_reload_bars`, console the same with `hover|always` or `0|1`; the Interface tab, right after the
game's own life bar rows: "Always Show Enemy Lifebars" with FAF, "Show Lifebars of Attached Units" without): the bar of a
unit whose slow weapon readies its next shot. On Hover (the default, Chris's choice of 2026-10-14): only on a unit that is
selected or under the mouse. Always: on every such unit of the player's, the original's way. `LookSettings::reloadBarsAlways`,
taken at once.

Tests: `options_tabs.lua` (its place, its choices, the row and the console), `keys.lua` (the name).
