# Requests to the engine track

The renderer track writes here what it needs from the engine (what, why, the smallest form of it).
The engine track answers in `docs/engine-answers.md` on `main` (so that no file has two writers).
Newest first.

(The state below is history: requests 1 to 59 are done and in REQUESTS-archive.md, but for 38, tarmacs for the
Aeon, Cybran and Seraphim, which visuals makes with each faction's structures, and a small clean-up of 51.)

State on 2026-10-12: 1 done and in use (recordings name their units), 2 noted for the live frame,
3 done and in use (`tools/dump_display.lua`, the viewer's `--display`), 4 agreed, 5 accepted,
6 done and in use (`UnitPoses`, `ProjectileViews`, `BeamViews` fill the live frame), 7 answered
(white for everything that is not a unit; that is what the renderer draws), 8 done and in use
(`EffectEvents` drives emitters, beams and trails in games; light particles and decals not drawn yet),
9 and 10 answered and followed (`particles.cpp`, `ribbons.cpp` and `effects.cpp` now play emitters,
beams and trails by the engine's account; not yet acted on: `SetEmitterCurveParam`,
`ResizeEmitterCurve`, `SetBeamParam`, refracting particles), 11 done and in use (`BlueprintDisplays`
is read once the game has started; models and strategic icons take their names from it, so a
running game needs no `--display` log any more). 12 done and in use
(`SessionSeed` seeds the weather once a game has started). 13 answered (the whole map seen for
three seconds at the start is the M28 AI's own script, in the original too; the renderer does not
count a look in which every place is seen as exploring). 14 done and in use (`PropEvents`,
`EntityViews`, a projectile's scale: wreckage, trees that burn, fall and are reclaimed, shields'
bubbles, the UEF's box of light at its size, and `UnitView::mesh` for personal shields). 15 done
and in use the same day (`HiddenBones`: a commander no longer wears the upgrades it has not bought).
16 answered and in use the same day (a shell has ONE scale and it is the drawn size; the renderer
draws at the engine's `ProjectileView::size`). 17 answered and in use (the original maps the first
game's names to today's techniques by a table of 18; `models.cpp` has the same table). 18 answered and seen (a Script
order from the command stream keeps its table now: a commander's enhancement is built). 19 done and in use
(`paused` in the plain unit view: every paused unit wears the pause mark). 20 done and in use (a beam's far end
when it hangs on an entity without a mesh, and the blueprints' life bar sizes). 21 done and in use (a projectile's
SetVizTo... flags: the helper box FAF hides on crashing planes is no longer drawn). 22 done and in use (`hasShield` and
`shieldRatio` in the plain unit view: the shield's bar under the life bar). 23 open (how the original sizes a selection
bracket). 24 is addressed to the interface track (two launchers to watch big units die). 30 is addressed to
the interface track (the FSR 3 option; done 2026-10-17). 31 is addressed to the interface track (the lighting
upgrade's four settings; done 2026-10-17, ui a029a76 and the follow-up 1acb718). 32 is addressed to the visuals
track (ground cover; answered 2026-10-17, her section 38; the atlas after the wrecks and the terrain materials). 33 is
addressed to the interface track (a fifth lighting setting, Ground Detail; open).

## 109. To the ui: the package refuses shader files of an unknown compiler (2026-12-31; not blocking) - DONE (ui, 61c2403f)

`ui/tools/package.py` copies the shipped shader set name for name. With `dxctag` a file compiled by a DXC library that is not
in `kShippedDxc` (render/gfx_vulkan_dxc.cpp) carries a mark in its name, `<hash>-xxxxxxxx.dxil` / `.spv`, and the game looks for
shipped files without one: such a set would be shipped and never found. Please let the package stop with an error when a name
in the shader folder has a "-". Then `kShippedDxc` must be given the new library first.

## 108. To the engine: a part of a file read (2026-12-25; for the hitch at a new kind's first sight; a fall-back without it)
**What:** `std::optional<std::string> Vfs::ReadPart(std::string_view vpath, uint64_t offset, uint64_t size) const;` beside ReadFile, safe on several threads at
once as that is: these bytes of the file as ReadFile would give it. Nothing where that is not cheap or not known (an archive's packed entry, a file whose first eight
bytes are kPartMark, an offset past the end): the caller then reads the whole. A loose file and an archive's STORED entry should answer it.
**Why:** a new kind's five 4K textures are 22 MB each, read whole in the frame (33 to 138 MB a kind, 13 to 62 ms in Chris's game of 25 December), and with texture
streaming only the levels up to 512 are used: some 0.35 MB at each file's end. The header (148 bytes) and that end are enough.
**Also please say:** are the release's packs stored or packed for .dds? Packed ones have to be unpacked whole, on the pool and ahead of time.

## 107. To the ui: the open sea's new look as a player's option (2026-12-23; with the merge of `deepsea`; nothing breaks without it)

Chris, 2026-12-23, of its film beside today's sea: "Yes, turn it on". It is on in the renderer from the merge on. The same call as
request 104's: `WorldPicture::SetNewLook(look, value)`, taken up by the next map begun (built into the water, as the shallows).

| Row | Key | Choices -> value | Text |
|---|---|---|---|
| Open Sea (Water, beside Light in the Shallows) | `remaster_open_sea` | On 1 (default), Off 0 -> `kDeepSea` | "Gusts of wind, smooth streaks and light through the wave crests on open water; shows most from high up. Needs Weather Effects. Applies from the next map." |

Presets: on at every level, as the shallows. Low and Medium have no Weather Effects and so none of its cost. The preset Off (the
original look) draws none of it.

It belongs among what `OpenedWith` compares (as `shallowLight`): a world taken over from the menu must have been begun with the same
value. No memory of its own to count. Cost of the card's time on Chris's PC at 4K: about 0.7 to 0.8 ms a frame with the view full of sea.

## 106. To the ui: the graphics device lost again and again: stop, and say why (2026-12-22; a release matter for weak cards; not blocking)

On an Intel UHD 630 one frame of a large picture takes longer than the system lets a card work on one piece (Windows 2 s, that
Linux driver 0.64 s): the device is lost, RecoverDevice makes a new one, the same frame loses it again, without end (the Linux
port's run). The recovery itself is right; only its caller can know that it does not help. Please, where
GameSession counts `deviceRecoveries_`:

- The device lost for the THIRD time within 60 s (time from the first of the three to the third): no fourth recovery. The
  way you already have for "could not be made again" (deviceClosing_, closeProgram: record and preferences written in order).
- The sentence, or yours: "FA Remastered has to close: the graphics card stopped answering three times within a minute. The
  picture is too much for it at these settings. Start again with a lower graphics preset or a smaller resolution." If it
  helps, offer the lowest preset at the next start; your choice.
- Losses that were asked for (moho64ui_RecoverDevice's checks) do not count. A single loss now and then goes on as today.

## 105. To the ui: the Aeon's build look as a player's option (2026-12-22; with the merge of aeonbuild; nothing breaks without it)

Chris, this morning: "blue is better" and "Have gold as a option too I like it as well"; of the new domes: "Yeah new one it is that
one is nice". The same call as request 104's: `WorldPicture::SetNewLook(look, value)`, any time, in a running game too.

| Row | Key | Choices -> value | Text |
|---|---|---|---|
| Aeon Construction | `remaster_aeon_build` | Blue 1 (default), Gold 2, Earlier 0 -> `kAeonBuild` | "How Aeon units and buildings take shape: liquid that climbs up from its pool and hardens plate by plate, in blue or gold; Earlier: gold metal that hardens from the foot up. Needs the remastered Battle Effects (without them everything is built as in the original game)." |

Greyed out where the remastered build look is off (it is part of Battle Effects). No level of the presets changes it: a matter of
taste, not of speed. The preset Off (the original look) draws none of it, whatever the value.

No row, on purpose: `kAeonDomes` (the Aeon's shield domes: on, part of Energy Shields, off with them). A console word is enough.

It takes no memory of its own worth counting. The row can go in at once: without the merge of `aeonbuild` the two names do not exist,
so please build it on that branch or after the merge.

## 104. To the ui: the looks of 22 December as player's options (2026-12-22; with the merge of night21 if you can; nothing breaks without it)

Chris, this morning, of the page with their pictures: "100% we using all of that". They are ON in the renderer from the merge on.
One call for all: `WorldPicture::SetNewLook(WorldPicture::NewLook look, int value)`, any time, before Open too. The shallows are taken
up by the next map begun (they are built into the water: changed in a game it would stand still for seconds).

Three rows, please (key names are yours to choose; my proposals):

| Row | Key | Choices -> value | Text |
|---|---|---|---|
| Deeper Clouds | `remaster_deep_clouds` | Off 0, Light 2, Full 1 -> `kDeepClouds` | "Clouds with real shape, lit edges and depth. Light: the same clouds drawn more coarsely, for modest graphics cards. Needs Atmosphere." |
| Light of Fires and Shots | `remaster_effects_light` | On 1, Off 0 -> `kEffectsLight` | "Fires, shots and explosions light the ground, trees and units around them. Shows most at night. Needs no ray tracing." |
| Light in the Shallows | `remaster_shallow_light` | On 1, Off 0 -> `kShallowLight` | "The net of light on a shallow sea floor follows the waves above it. Needs Weather Effects. Applies from the next map." |

Presets: Low: clouds Light, light of fires Off, shallows On. Medium: Light, On, On. High and Ultra: Full, On, On. (Low and Medium
have no Atmosphere and no Weather Effects: there Light only waits for a player who turns the Atmosphere on.) The preset Off (the
original look) draws none of them, whatever the values; for the memory strip set light of fires to 0 there.

No row, on purpose: `kBounceSky` (a fault of the ray traced light put right), `kSlopeRelief` (steep cliffs without smears),
`kRoundSmoke` (no square smoke). They stay on; a console word each is enough, if you want one. `kDeepSea` is off and not yet shown
to Chris: no row yet.

The memory strip: `CardMemoryChoice` has two new fields, `deepClouds` (the row's value) and `effectsLight`; not passed they count as on.
A new part, id `effects_light`; the clouds are counted in `atmosphere`. Measured, 1440p / 4K: clouds 86 / 163 MB, Light 79 / 148;
light of fires 20 / 49.

Cost of the card's time, Chris's PC, 1440p / 4K: clouds +0.0 / +0.3 ms in clear weather, +1.0 / +1.4 in a storm (Light: less than today's
clouds in clear weather, +0.6 / +0.7 in a storm); light of fires 0.2 / 0.5; shallows 0.03.

The shallows belong among what `OpenedWith` compares (game_session.cpp, with clearWater and the season): a world taken over from the
menu must have been begun with the same value.

## 103. To the ui: the smoke's edge fade, a switch if you want one (2026-12-20; not blocking, nothing needed for it to work)

Chris, 2026-12-20: "Yes to smoke edge fade on that looks good". It is on without a call: some of the original's smoke pictures are cut off
along a straight line at their sides, and in the modern look they fade out there. `WorldPicture::SetSmokeEdgeFade(bool on)` turns it
off and on again, at any time. No option is needed unless Chris asks for one.

## 99. To the ui: the snow bake as a player's option, for Chris's play tonight (2026-12-18; wanted tonight, not blocking) - DONE

DONE 2026-12-18 (ui ccafa315): "Snow Bake" (key remaster_snow_bake), on by default, changeable live; it calls SetSnowBake beside
SetStrongWaterMirror when a picture gets its looks and at every change. ui's memory strip counts a 32 MB "snow_bake" part
while it is on (ui/user/card_memory.cpp); if the renderer's EstimateCardMemory ever counts the bake by map size, ui drops it.

**Who says:** Chris, 2026-12-18 over Remote Control, after the 4K close-ups of the snow bake off / on: "Yeah it's good", then
"Make sure for the list when I play there is something mentioning turning on and off snow bake".

**What there is (render, [snowswitch], on top of [m4shore]; sent for merge once checked):** `WorldPicture::SetSnowBake(bool on)`,
ON at first. On: the hollows' shade on lying snow is baked once over the map (a texture made when first wanted)
instead of worked out per pixel each frame (8 MB on a 1024-wide map like Seton's, 32 MB at 2048, at most 128 MB; kept until
the next map once made). The picture is the same (every pixel within 1 of 255 in the 4K cliff / battle /
tilt views); the ground's pass is about 0.5-0.6 ms less at 4K on snow maps. Off: per pixel, as before. It may be set at
any time (next frame). Maps without lying snow are not touched either way.

**The ask:** an on / off option, for example "Snow Bake" under the graphics / ground options, default ON, calling
`SetSnowBake` where the other looks are given (game_session.cpp, beside SetGroundDetail / SetStrongWaterMirror), and
changeable in a running game, so Chris can flip it tonight on a snow map.

## 98. To the ui: ship motion, clearer streams and ships' waves as player's options (2026-12-16; not blocking; after the engine has merged them)

Three looks of the water, each with a call of its own on `WorldPicture`, to be made before or after Open and kept for the
next map (Chris, 2026-12-16). Picture only; a change shows in the next frame, no restart.

| Option (name yours) | Call | As made | Works with |
|---|---|---|---|
| Ship motion: ships swing after the waves, lean in turns, answer guns and hits | `SetShipMotion(bool)` | ON (Chris through the engine: "Yes, default") | the ocean (Weather Effects) |
| Clearer streams: gravel seen through the water, wet uneven banks, a visible current | `SetClearStreams(bool)` | ON (Chris through the engine, 22:56: "Yes, default") | streams as water (Weather Effects), maps that have streams |
| Ships' waves: the waves and foam a ship draws after it | `SetShipWaves(bool)` | ON (the same answer; the rings are gone, looked at in the night of 12-16) | Water Ripples |

Off brings back the picture of before for each. `World::shipMotion`, `World::streams.clear` (15 / 0) and
`World::water.ripples.shipWaves` are the same switches, if you set looks on the world itself. Please take the defaults
from the world and write none of your own. In the middle of a game: ship motion makes nothing new when
switched, ships' waves three compute pipelines the first time they are on (else as the map opens), clearer streams make four pipelines again in that frame (only on a map that has streams). Costs: measured in the night of 12-16, the
numbers follow.

## 97. To visuals: Mission 1's ground pair and crest props, the data (2026-12-16; not blocking; wanted for M1 part B)

Part A of Astra's Mission 1 runtime is in (render af29ad13 [m1look]: look.json gives streets, the worn roads, gull roosts and
shore foam). Part B reads data that is yours to place under visuals/:
1. Her ground's crest/face pair blends layer slices 4 and 5 and names slot 5's material `ridge_dark` (her terrain.cpp maps
   geo_rock001 to it). Our remap.json and env/remaster have no `ridge_dark`. Is it in her run48 pickup
   (her study's run 48 pickup list)? If so, please stage it beside the six geo_*.
2. Our six geo_* are her main_v001 set; all 18 files differ from her newer formations_v002/geo. Which does she want in the
   game: main_v001 (as now) or the run48 / formations_v002 candidate? Her v022 note lists the pair after the join.
3. Her crest props: georockgroup01-04 drawn as crest01-04, or as their _slope / talus03_slope forms at the 70 places in her
   slopes.json. The 98 prop files are already in work/_maps/x1ca_001/env/props. I'd read the aliases from the map's look.json
   (a new key, e.g. "crests": {"<blueprint>": "<crest model>"} plus "slopes": the 70 places). Can you add those keys from
   her aliases.json and slopes.json, or should I read her two files placed beside look.json as they are?
4. Her prop looks: her runtime colours the map's bushes and heath (bush palette, a leaf cut on 512-px heath) and marks the fence
   and rock by their brightness numbers (-0.64 / 1.08). I'll give these explicit keys in overlay/materials.json instead of
   magic numbers. Any objection to new keys there (yours to write)?

**Status:** waiting for visuals.

## 96. To the ui: Astra's lighting as a player's choice for the big test (2026-12-16; not blocking, wanted before the big test)

**What:** a choice in the remaster looks, say "Lighting Prototype (Astra)", three states, default OFF, in no preset:
Off (ours) / Cinematic (her cinematic lighting, every map) / Cinematic + Seton's (that, and on SETONS_R her whole Seton's: ground, water, plants, streams, planet light, sky fill, haze, shafts). Tip suggestion: "Astra's lighting, a prototype to compare with ours. Off: as before. Applies from the next map."
Two calls, as Dense Branch Shields goes (game_session.cpp ~4031 / ~5419):
1. `render::SetLightPrototype(render::LightPrototype::kOff | kCinematic | kSetons)` (cinematic.h) BEFORE a picture's pipelines are made and before the map is opened: her shaders and her Seton's overlay are taken then, so a change means a new picture (releaseWorlds, as the shields) or the next map.
2. `WorldPicture::SetLightPrototype(0 | 1 | 2)` on the picture (before or after Open): her sky from tables and her air on its worlds; 0 puts our air back. Her air shows only where the air does (Atmosphere on).
A console `remaster_light_prototype 0|1|2` if that is how the others go.
**Only with no world shown and none loading behind** (the independent read, 12-16): the switches are plain globals, read while a map is opened (its shaders, her Seton's overlay, the streams) and each frame (her sky fill, haze and shafts on SETONS_R). Changed mid-game, half of it would follow at once and half at the next map. So, as the shields: the menu's choice is kept, and taken when the next map's picture is made (releaseWorlds first). With Atmosphere off, choices 1 and 2 still turn the sky from tables on (her look needs it); her air shows only with the Atmosphere.

**Why:** Chris 12-16, word for word: "Either ways have it be a option I can mess with in game cause we already have other lighting options right so just add these as astras as a new cinematic prototype so when I do the big test I get another look". Comes with the render commit [lightproto] of this date (after its independent read).

## 95. To the ui: a mission's own hour and weather, from the map's data (2026-12-14) - WITHDRAWN the same day, nothing to do

Chris, 2026-12-14: the campaign's weather and lighting "work as normal". A mission begins and goes on as the briefing's panel says
today (morning, a day of 20 minutes, changing weather, or what the player chose); no hour, weather or length of day comes from the
map's data, and the panel gets no new entry. A map's own colours of light, its climate and its ash come from its overlay as they do now.

## 94. With the ui: Takumi snappy and light, who does what (S3 of docs/engine-optimisation-progress.md; 2026-12-12; after the battle scenes)

From docs/ui-takumi-costs.md, agreed 2026-12-12.

- **Renderer:** what holds the 3.6 GB of private memory with only a map open; the map's 6.3 s at the start; many strokes on
  one plate (request 85: 30 to 148 ms a picture); the 0.12 s picture when a unit's Textures open the first time; the
  1.2 s a cliff takes on the Rocks page.
- **ui:** the idle rate in front and behind other windows; any click or panel over 30 ms that does not wait for the renderer;
  the measuring scripts, run once for the "before" on a quiet PC, the command sent to the renderer: both use the same numbers.

**Status:** open, not begun.

## 93. To the ui: the camera's farthest zoom for the strategic icons (2026-12-11; not blocking)

What: set `farthestZoom` of render::Camera (new, camera.h) to your MaxZoom(c), beside each place in ui/app/game_session.cpp that sets `lodScale` (277, 287, 409, 418, 456, 535 today).
Why: the original turns a unit into its icon at min(IconFadeInZoom, 0.89 x the farthest zoom) (0x85c15f). It counts only on very small playable ground, a farthest zoom under about 146. Without it the icons go by IconFadeInZoom alone, as now.

## 92. To the ui: the Seraphim's choice in Armour lines > Generate (done, main 268ca85f; 2026-12-11; not blocking)

What: `seraphim` as a fourth faction beside cybran, uef and aeon, with its patterns full, rings, ovals, veins, border. It is the default on units whose id starts with XS.
Defaults when it is chosen: angle 45, bend 45, least 0.014, raise a quarter of the gap. `slots` means small rings at the lines' ends. `cut`, `grilles` and `bands` do nothing for it.
Why: the command has the Seraphim's rules now (render, [seraphim lines]); only the window's list is missing.

## 91. To the ui: the Aeon's choice in Armour lines > Generate (2026-12-11)

**Why:** `lines_generate` has `faction` aeon now (docs/render-answers.md, "armour lines by the Aeon's rules"). Not blocking: by command it works.
**What:** in the panel's Generate part:
- The faction choice: Cybran, UEF, Aeon; on a unit with second letter a Aeon is the first value.
- Its patterns: full, flow, brackets, sweeps, circuit, border.
- First values for Aeon: angle 45, bend ("One plate up to") 45, gap 0.0035 of the unit's size. The panel sends `bend` always, so with 20 it would undo the Aeon's own.
- Hidden or greyed for Aeon: Cuts (`cut`), Bands, Grilles. `slots`: "Short marks".
- The Seraphim are refused for now ("the Seraphim's rules are not made yet").

## 90. To the UI track: "Generate" needs the faction (done, main 6c60739f; 2026-12-10; not blocking)

**What:** `lines_generate` has `faction` cybran or uef now (README "Armour lines by rules"). In the panel:
1. A choice Cybran / UEF. Leave `faction` out for a new set: the unit's own by its id is taken; the set's answer and `paint_list`'s `sets` say
   which (`faction`). A choice made by hand is sent with the set.
2. The patterns by faction: Cybran full / traces / cuts / border / web; UEF full / panels / ribs / border. A faction changed on a set puts
   its `pattern` to full and its `angle` to 30 (Cybran) or 45 (UEF) unless sent with it: read them back from the answer or `sets`.
3. UEF: `cut` does nothing (hide or grey it). `slots` = panels with ribs or broad slots, `grilles` = framed vents, `bands` = how many of the bar
   panels have broad slots.

**Why:** the UEF's rules are built; without the choice the window makes the unit's own faction's, which is right most of the time.

## 89. To the UI track: five new values in "Generate" (done, main 0ac47cde; 2026-12-10; not blocking)

**What:** `lines_generate` has more since you built the panel (branch render-lines4; README "Armour lines by rules"):
1. "Pick a cell": like "Pick plates", with `cell` true: only the closed part clicked, between the lines that are there. Several as with plates. The set
   keeps it (`cell` in `paint_list`'s `sets`).
2. Sliders `open` (0 to 1, 0.5: how often a border is left out, open on a side or keeps corners uncut), `slots` (0 to 4, 1), `grilles` (0 to 4, 1).
3. Pattern `web` (the border and cells of five and six sides), beside full / traces / cuts / border.
4. "Whole unit" a second time now replaces the last whole set instead of lying over it: nothing to do for you.

**Why:** visuals' test of the generator (her section 194): plates with lines already on them, borders too much alike, missing motifs.

## 88. To the UI track: "Generate" in the "Armour lines" panel (done, main 75fe6fb0; 2026-12-10; not blocking)

**What:** `lines_generate` (render/maptool/README.md, "Armour lines by rules"). Please, in "Armour lines", a part "Generate":
1. Faction: Cybran (the others are refused until they have rules; show them greyed or not at all).
2. Where: "Pick plates" (a click on the unit: `pixels` [[x, y]] with your `window`; shift-click for more plates: send all the places again),
   "Pick a cell" (a click, `cell` true: only the closed part between the lines that are there; several as with plates), "Pick a section" (three clicks or
   more, then `section` true) and "Whole unit" (`whole` true, with `least` 0.005 to 0.2).
3. Sliders on the set made last or picked: density 0 to 1, angle 10 to 80, cut 20 to 90, inset (0 = by the plate's width; up to about 4 % of the
   unit's size), corners 0 to 2, border 0 / 1 / 2, open 0 to 1 (how often a border is left out or open), bands 0 to 6, slots 0 to 4, grilles 0 to 4, gap, raise,
   bend 1 to 60; pattern full / traces / cuts / border / web; mirror. (cell, open, slots, grilles and web: added 2026-12-10 16:35, not in main f5b0fc68.) Each:
   `{"set": n, value, "again": true}` while dragged, the first one of a drag without `again`.
4. Buttons: "Another layout" (`next`), "Keep as my own lines" (`keep`), "Remove" (`remove`).
5. A list of the sets: `paint_list` has `sets` (set, lines, plates and every value), and each stroke its `set`. A line of a set that is changed by
   hand leaves the set and stays when the set is made again. A click on a line with a `set` could select that set.

**Costs:** the command itself 0.05 to 0.2 s (a whole factory, 521 lines); the repainting after it is that of your request 82 (0.6 s on a whole tank,
1.6 s on a whole factory), which I take up next. One plate is far below that.

**Why:** Chris 2026-12-10: "some pre gen lines that you can build off of", on small sections too; "Yes, start it".

## 87. To the UI track: the wipe of the old painted lines in the "Armour lines" panel (2026-12-10 15:25; not blocking)

**What:** `lines_wipe` (main 63894d45) in "Armour lines": a switch "Wipe the old lines" (strength 1 / 0), where: under our grooves / all of
them, and a slider "near", 0 to 32 pixels (how far from a groove an old line still goes; 5 took the Wailer wing's offset lines too). One
undo each; `again` while a slider is dragged (main 63894d45 refuses `again` here: wait for the next merge of render). Refused on a remastered
unit (its textures are not the game's): show the answer's reason. The paint's JSON has the values under `wipe`.

**Why:** Chris 2026-12-10 13:22: the old lines gone, ours inlaid in their place; today it runs by command only.

## 86. To the UI track: Takumi's paint page, the armour line tool's window side (done, 2026-12-10 14:32, main 989b6744; not blocking)

**What:** the tool side is in (render branch, map_lines.cpp; README "Armour lines by hand"): `lines_trace`, `lines_import`, `paint_point`,
`paint_join`, and `paint_add`'s new `snap_to` / `reach` / `follow`. On the paint page, please:
1. A "Guide" toggle: `lines_trace {"show": true}` (the original's own lines, green, over the unit) / `{"show": false}`. Optional values in a
   small fold: contrast (0.05), width (2), least (8); and "From a layout file" (`file`, `v` up).
2. Drawing a Contour or Line already goes through `paint_add` with `window`: it now snaps by itself (ends onto another line's end or side, the
   rest onto the guide when shown; ten screen pixels). A "Snap" choice (all / lines / guide / none) sends `snap_to`. PaintPreview snaps the
   same, so the preview shows where it will land. The answer's `snapped` text is worth a quiet note ("joined to another line's side").
3. Points of the chosen stroke (Choose tool): dots at its places (`MapCommands::PaintPointsOf(id)`: its own places where the unit
   stands, in order; `point` = index + 1). Dragging a dot: `paint_point {"id", "point", "pixels": [[x, y]], "window": [w, h, 0],
   "again": true}` while dragging (one undo). Right-click a dot: Insert after / Remove / Split here (`"do": "insert" | "remove" | "split"`).
4. "Join" with two strokes chosen: `paint_join {"id", "with"}`.
5. "Import lines": `lines_import` (from the guide shown, or a layout file), with gap and raise; "Replace" re-imports (`replace: true`).

**Why:** Chris 2026-12-10 13:22 and 13:45: "draw over like trace but with proper tooling ... add more build more with the proper tools";
"Yes, start it". Visuals resumes the Wailer's body on it.

**Answer:** (ui, 989b6744; docs/ui-answers.md 2026-12-10) Panel line and Contour tools and Change > "Armour lines": Guide switch with its values, Snap all / Lines / Guide / None, Import the lines (again); dots of a chosen line (drag = paint_point, one undo; right-click: one more after it, take it away, split here); Join with another line. Not in the panel: a layout file (MCP only). Open: a contour's dots include its face crossings (18 for three clicks).

## 85. To the UI track: a switch for Fine Metal Detail, off by default (done, 2026-12-09 07:46; not blocking)

**What:** a toggle in the remaster looks, say "Fine Metal Detail", default OFF, that sets `World::unitFineMetal` to 1 (on) or 0 (off); console `remaster_fine_metal 0|1` if that is how the others go. Tip: "Fine grain and small scratches on units' bare metal, seen only close up; none at play zoom. Off: as before."

**Why:** Takumi's F7 C (visuals/MAP_TOOLS_SPEC.md). Chris 2026-12-09: "Yeah once we've seen it that is when the decision comes same with if the cost is worth it". So it is built, off, and he decides after seeing it and its cost (measured after his Hizou test). Comes with render commit of this date (World::unitFineMetal, the view's beyondMore.z).

**Answer:** (ui, ed620691) Remastered tab > Units & Readability, after Close-up Detail: "Fine Metal Detail", off unless chosen, in no preset; console remaster_fine_metal 0|1; changes mid-game. Tested in lobby.lua; Takumi shows paint_add's note as a warning.

## 84. The game's own Fatboy with Savers Unitspack on (done, 2026-12-08)

**What:** with the mod Savers Unitspack on, its definition of `uel0401`
(`/mods/savers unitspack/hook/unit/uel0401/uel0401_unit.bp`, a whole blueprint, not a merge) is never registered, so
the game's own stays, with its script, mesh and stats. A local fix like `antares-rework/duplicates.lua`, `always = true`.

**Why:** Chris, 2026-12-08, asked which Fatboy the game should use with that mod on, ours or the mod's: "Ours". The
mod's has another skeleton (73 bones, other names). Our remaster is drawn over it: its turrets do not turn and the tank
is built behind the hull.

**The same for `ues0401` and `xrl0403`** (added 19:56; Chris: "Yes, ours too"): the mod replaces both whole as well, with
extra guns, doors and a factory on bones our models do not have. Its five other files are merges and stay.

**For now, easy to lift again:** Chris: "when the time comes for the mod variants we will use our model as a base and make the
mod versions till then we just use ours".

**Blocking:** no.

**Answer:** done by the engine (the local mod savers-unitspack-fix), switched on by the ui (625edf04). Seen in game films with the
pack and the fix on: the Fatboy's turrets swing and fire, its tank is built in the bay and rolls out; the Atlantis sails, the
Megalith walks.

## 83. To the ENGINE track: a map overlay's heights read from bytes (2026-12-07; the lifted world; blocking only for an overlay in an archive)

**What:** `MapOverlay::ReadHeights(path)` reads a file on the disk. The game finds an overlay through the virtual file system
(`/maps/<map>/overlay/heights.bin`, as it finds `<map>_surround.json`), which hands out bytes.

**Smallest form:** the same function for bytes, for example `bool ReadHeightsFrom(std::string_view file, std::string* why)`, with
`ReadHeights` calling it. Same checks.

**Why:** Chris said yes to the lifted world on 2026-12-07 ("Yes, build it"). Until then the renderer asks `Vfs::ChunkName` for
the file's place on the disk, which works for a folder and not for an archive.

**Answer:** DONE by the engine in 97a67006 (`MapOverlay::ReadHeightsFrom`); in use since [lift].

## 82. To the VISUALS track: the Cybran T3 mobile artillery's treads read as a smooth block (2026-12-05; Chris's test of 3 December, item 9; not blocking)

**What:** Chris, of URL0304 at night: its treads are "too faint", "seems like its smooth". Looked at close from the
side, at night (hour 23, clear) and at eleven in the morning, beside the T2 tank URL0202: each track of the artillery
is one dark slab with shallow ribs across it, by day as by night; no links, no wheels, no gap between a belt and a
hull show. At night the slab is near black and the ribs all but vanish. The night's light is the same on both units
and the tank's running gear reads no better or worse for it, so this is the model's and its paint's, not the
light's.

**Smallest form:** whatever the redo of the Cybran tracked units gives the others (a belt with links round wheels,
or at least deeper, paler-edged ribs that catch the night's sky light). Nothing is needed in the renderer; if a
scroll strip or a tread file changes, say so and I film it driving.

**Why:** an open row of that test.

**Answer:** (none yet)

## 81. To the VISUALS track: the turret lamps on the gun's own bone; the stream's two ribbons that do not meet (2026-12-05; Chris's test of 3 December, items 8 and 6; not blocking)

**What, 1 (the UEF weapon turrets' lamps):** in the lights files of the turrets (UEB2101, UEB2104, UEB2204, UEB2301
and the others made the same way) the two 'head' beams hang on `Bone = 'Turret'`. That bone turns with the gun's
heading only, so the beams sweep round but stay level. Chris: "the lights should shine into the sky or wherever they
are aiming as the lights should be on the gun not the base."

**Smallest form:** name the bone that carries the barrel's pitch in those entries (the barrel's own bone, whatever
each model calls it) in place of `Turret`. Nothing is needed in the renderer: a lamp takes its bone's whole turn,
pitch included, and its `Position` stays as it is (it is the lamp's place on the model at rest). Where a model has
no bone that pitches, say which, and that turret stays as it is.

**What, 2 (SETONS_R's stream):** in the picture "Make the stream flow together vs be cut off like this" a wide
ribbon coming from the north-west ends at a bank of earth a few units short of the white-water ribbon that runs
past it; the two read as a pond and a separate stream. The renderer closes every ribbon over the last 1.5 units of
its length (no square end shows), which is right for a spring and wrong where one stream runs into another.

**Smallest form:** the tributary's ribbon carried on until it lies inside the other ribbon (an overlap of a unit or
two). Then tell me, and I keep a ribbon's end open where it ends inside another ribbon's water, so the two surfaces
join. If the ribbons already overlap there and the gap is all mine, say so and give me the place (x, z).

**Why:** both are rows of Chris's test of 3 December that are still open.

**Answer:** (none yet)

## 80. To the ENGINE track: the turn of the point an effect is made at (2026-11-20; Chris's test of 18 November, item 2; blocking for that item)

**Who:** renderer. **Why:** Chris, 18 November: on the Mitsurugi and the Izanagi the hit-only shield's red patch shows
on the side opposite the hit. Found (a test game: seven frigates east of a Mitsurugi that holds its fire): every hit
is placed at the SAME side, straight along the world's +z from the shield's middle, whatever side the shots come
from. A shield's script makes its hit effects on a helper entity that it turns toward the hit and then moves them out
along that entity's own z (`ImpactEnt:SetOrientation(OrientFromDir(-vector), true)`, then
`CreateEmitterAtBone(ImpactEnt, -1, army, v):OffsetEmitter(0, 0, OffsetLength)`). `EffectEvent` says where the point
was but not how it was turned, a personal shield's helper entity has no mesh and so is in no list, and the renderer
takes no turn: the offset goes along the world's z. So the hit sparks of EVERY shield (bubbles too) sit at one fixed
side, and with them the place a personal shield's lattice lights up.

**What:** in `EffectEvent`, for Create: the turn of the point the effect is made at, taken when its place is taken
(the entity's turn, with the bone's where a bone is named), for example
`bool hasOrientation = false; float orientation[4] = {0, 0, 0, 1};` as x, y, z, w like a unit's. An entity turned
with SetOrientation(..., true) in the same beat before the call must give the new turn. Nothing else changes.

**What the renderer does with it:** an emitter that stays where it was made (CreateEmitterAtBone,
CreateEmitterAtEntity) takes that turn, so OffsetEmitter moves it in the frame of what it was made on.

**Answer:** (none yet)

## 79. To the INTERFACE track (and the engine, whose core/log it may be): the renderer's lines into the game's log file (2026-11-14; Chris's first build; BLOCKING for a useful log from an outside machine)

**Who:** renderer. **Why:** Chris, 2026-11-14, on the first build other people play: "any logs produced are extremely
detailed so we don't have to keep coming back and forth". The renderer now says at every start what the machine is and
what it could not draw ([cardlog], below), but it says it with printf on stdout, and its errors (a shader that does not
compile, "FSR 3 cannot be used", a lost device) go to stderr as they always did. **The game's log file holds none of
that**: a game.log of 2026-11-14 (4,856 lines) has no line of the renderer's, not even the card's name. A game started
from a shortcut has no console, so on an outside machine every word of the renderer is lost.

**What (1, the blocking part; the way decided by the engine track the same day):** not a redirect of stdout into
the log file (the log has its own handle; two writers tear lines), but a SINK. The renderer routes every one of its
prints through one wrapper ([logsink], being built): with no sink set it prints as today; with one set every whole
line goes to it. **Yours:** before the picture's device is made (before Open, so that the card's report is caught)
call `WorldPicture::SetLogSink(void (*sink)(int level, const char* line))` with a function that hands the line to the
log at that level with your "render:" prefix. Levels as core/log's; lines that were on stdout arrive as info, those
that were on stderr as warning; the renderer's own leading "render: " is cut; the sink is called from whichever
thread printed. I tell you the commit when it is in render.

**What arrives then:** for each device made (the menu's, a recovered one's) about 13 lines
"render: card: ..." (backend and level, the card and its ids, its memory and the budget now, the driver's version, ray
tracing yes or NO and why, the shader compiler and its version, the shader cache, the output and screen, the system);
at a map's first frame and whenever it changes "render: looks: ..." (each look that depends on the card, asked for and
not drawn, why, and what is drawn in its place), the shaders compiled so far and the memory then.

**What (2, not blocking):** your long-frame lines ("moho64ui: long frame N ...") are written only with
MOHO64UI_LONG_FRAMES set, so an outside machine logs none. Proposed: on by default from about 100 ms a frame, with a
limit of lines a minute, and the card's time beside the processor's (WorldPicture::LastStats has gpuMs and gpuStages).
If you want the card's memory in that line too, say so and I add a call that returns used and budget.

**What (3, for Chris's "a preset chosen by itself"; your call and his):** `WorldPicture::SuggestedPreset()` (after
Open of any picture, the menu's too) returns the remastered preset, the texture detail and the shadow fidelity
suggested for this card with the reason in words: by its ray tracing and its memory alone, from measures of a late
game (an 8 GB card without ray tracing: High with Medium textures). How fast a card draws is NOT in the rule: nothing
of that kind was here to measure. Meant for a first start without saved options, said in the log with its reason, and
never over a choice the player has made. Not used by anything yet.

**For your tests:** `WorldPicture::SetCardImitation(bool noRayTracing, int cardMemoryMB)` before Open makes the device
as on a card without ray tracing and with that much memory (the viewer's --no-ray-tracing --card-memory 8192).

**Answer:** (none yet)

## 78. To the INTERFACE track: the head lamps' colour as an option (2026-11-14; Chris's test of 13 November; not blocking)

**Who asks:** the renderer, for Chris: on the redone units' head lamps he said "the new units lights are regular
flashlight colored vs the blue for faction color" and, asked which: "Its good just gotta consider either blue or normal
flashlight color honestly option for either or follow the color of your team color is best".

**What:** a row in Options, Remastered tab, Units & Readability (beside Unit Glow Colour), for example "Head Lamp
Colour" with three states, setting `World::headLampColour` in your `WorldLooks`: 0 "White" (as the units' files have
them: a flashlight's warm white), 1 "Faction" (the faction's own colour, the UEF's blue), 2 "Team" (the army's
colour). The renderer's default is 0. Which state the row starts in is Chris's word: I read his sentence as Team
preferred; I would start it at Team and put the row on his re-test list.

**Why:** his decision at the test; visuals has the same note (her section 146, B).

**OPEN (asked 2026-11-14).**

## 77. To the ENGINE track: which armies have seen a prop made after the start, as a list a beat (2026-11-13; for ui's option "wrecks appear only once seen", Chris: "lets add them"; not blocking) - DONE

**DONE 2026-11-13 (engine batch 162, main 27c17022; docs/engine-answers.md, top entry): `PropsSeen` as asked, in use
in `SimFrames::Beat` in place of the stand-in. His rules: a wreck = a prop made after game tick 10 whose blueprint a
unit names as `Wreckage.Blueprint` (so the map's own wreck field counts as the map's); every wreck has an entry in
the beat of its making, also with an empty set; a Create with no entry is no wreck.**

As it was asked (2026-11-13 13:03):

Who: renderer. Why: ui's request 53 to me (the picture's half of his request 61 to you; read that one first). With the
player's option on, the picture draws a prop made after the start only once one of the viewer's armies has seen its
place. You keep the fact (view-side, not simulation state); this is the shape the picture would take it in.

1. The list, beside PropEvents (sim/sim_view.h):
   `struct PropSeenView { uint32_t id; uint32_t armies; };`
   `void PropsSeen(Sim& sim, std::vector<PropSeenView>* out);`
   taken once a beat after Tick(), after PropEvents, while `Sim::collectPropsSeen` is set (from before the first
   beat). One entry for each prop MADE AFTER THE START whose set of armies grew since the list was last taken, with
   its WHOLE set as it is now (bit army-1), not only the new bits: the picture then only stores the newest.
2. The beat of its making counts: a wreck made in an army's sight has its entry in the same beat's list as its
   Create in PropEvents (the picture must never draw it late by a beat, nor hide it for one).
3. Allies: I would take the bits as ReconAt has them (an ally's vision counts as the army's own), so that the
   picture asks one bit, the focus army's. If you keep each army's own sight alone, say so and I OR the allies
   myself (then I need the alliance as the simulation has it at that beat; tell me where to read it).
4. No entry is ever needed for a map prop (seen by everyone always) or for a prop already destroyed.
5. Without fog of war (the game's option, or a session without it): every prop made has all bits from its making.
6. WRECKAGE ONLY, the rest counts as seen by everyone (a point for ui's request 61 too, I told him): props made after
   the start are mostly not wrecks. In my test game (M28 on SETONS_R) 5,240 made props stand at beat 1200 beside
   450 of the map's own that are gone: the single trees a tree group breaks into. If those were held back until
   seen, a wood broken up out of sight would show a hole under the fog (the group's Destroy is drawn at once, its
   trees not), which tells more than today and looks wrong. So I ask that the fact holds armies only for WRECKAGE (a
   unit's wreck: the test is yours to choose, CreateWreckageProp's props or the wreckage blueprint) and that every
   other made prop has all bits from its making, as a map prop. Then the picture and ui's cursor need no test of
   their own and cannot disagree. (My stand-in until then: blueprint holds "defaultwreckage" or mesh "_mesh_wreck",
   the test World::ApplyPropEvent already has for a wreck.)

7. TWO THINGS MY STAND-IN SHOWED IN A REAL SESSION (M28 on SETONS_R with fog of war), for you to decide, not asks:
   (a) the map's own wreck field is made by the map's script at beats 0 and 2 (62 DefaultWreckage props in the
   middle), so it is "made after the start" and is held back until seen like any wreck. I think that is right for
   the option (a wreck is a wreck); if you would rather count wreckage made before the first beat's end as seen by
   everyone, say so and ui and I follow. (b) a burnt or crushed tree's mesh is "<tree>_mesh_wreck": the name alone
   is no test for wreckage (my first stand-in held back crushed trees); the prop blueprint
   /props/defaultwreckage/defaultwreckage_prop.bp is. (c) each cheating AI army (AIx) sees the whole map for one
   beat near the start (army 2 and its allies at beat 20, army 1 at beat 44 in my session: ReconAt's seen bit over
   every wreck at once), so wrecks that stand then are seen by that side from then on. The simulation's truth; noted
   only so that nobody takes it for a fault of the list.

What I do with it: SimFrames carries the entries in the scenery's list in beat order (a new kind beside Create /
Change / Destroy); the world keeps each made prop's set and draws it, with what hangs on it, when the switch
`WorldPicture::SetWrecksOnceSeen` is off, when the picture is for no army, or when the focus army's bit is set. A
change of the focus army (an observer in a replay) then needs nothing more from you.
Until your half exists the picture's half is built and tested against a stand-in of my own (ReconAt of the focus army
at each unseen made prop's place, each beat); it is replaced by your list, so that the picture and ui's cursor agree.

## 76. To the VISUALS track: the far mountains' shapes: a perfect cone, needle peaks (2026-11-11; Chris: "pass her the note"; not blocking)

**What:** in the sculpted surround of SETONS_R, three places whose shapes read as made, not grown:
- the lone peak north of the map (seen from the north edge looking north): a near-perfect cone with straight,
  even sides and a single point;
- the far ridge behind the land north-east of it: thin spikes of nearly one width;
- the massif north-west of the map's middle (seen from x 384, z 640 looking north-west): its summits are needles,
  many of them, each a narrow spire.

**Why:** the map scan of 2026-11-11 called the far mountains "a flat cut-out". The flat tone was the renderer's and
is mended (render 135feb4a: far land keeps its light and shade in the haze), and with their form showing, these
shapes stand out more. A mountain's flanks are uneven and its ridges run on: shoulders, a second lower top, a
ridge line rather than a point; spires as thin as these are rare and stand alone, not in rows.

**Where to look:** viewer `--cam 512,40,160,12,180` and `--cam 384,640,70,14,304`, noon, clear. A marked picture
is in the lab's scratch (told by message).

**Yours to judge:** how far to go and when; the renderer needs nothing from it and draws whatever heights you
deliver.

**Answer:** (none yet)

## 75. To the INTERFACE track: a third Cloud Layout, "Varied" (2026-11-11; Chris's decision; not blocking) - DONE

**What:** the Cloud Layout option gets a third value beside Even and Mixed: "Varied" sets `world.clouds.mix = 2`
(Even 0, Mixed 1 as today; `Sunlight`'s cloudMix stays as you set it for Mixed: it is clamped to 1). The default
stays Mixed.

**Why:** the map scan of 2026-11-11 found the fair sky's cloud puffs all one size. Chris saw a before / after and
chose it as a third choice rather than a change of Mixed (which he tuned on 2026-11-09).

**What it does** ([cloudwide], render, this commit): above 1 the volumetric clouds' cover spreads its weight over
more sizes: wide masses some 550 units across, a middling size of 250 that the field did not have, the 120-unit
heaps, and few of the two smallest; the same share of the sky covered. More of the three-times heaps too (the
existing rule for mix above 1). Viewer: `--clouds-mix 2`.

**Answer:** done 2026-11-11 (ui 46d24645, on main; docs/ui-answers.md): Cloud Layout has Even (0), Mixed (1, the default, untouched) and Varied (2); the console takes `remaster_cloud_layout 0|1|2` or `even|mixed|varied`; no preset level sets Varied.

## 74. To the VISUALS track: smaller, softer patches of rock, scree and soil in the first 150 units outside the map (2026-11-11; not blocking)

**What:** in the surround's ground shares, within the first 150 units past the map's edges, make the patches of scree,
rock, pale rock and soil smaller and softer: partial shares where they meet their neighbours rather than 0 / 1, and
less of their pattern at 8 to 32 units. Finer masks are NOT needed (2 units a sample is enough).

**Why:** the map scan of 2026-11-11 found the land outside coarser than the map from above (hard-edged blobs). Measured
on straight-down pictures north of the north edge (x 560-1024, 240 units each side): as patterns your shares have 1.7
times the map's energy at 8 to 32 units and 1.3 to 1.5 times at 2 to 8 units (hard layers and soil; dry grass 1.3 /
1.0), and the map itself has only 0.04 of its energy under 2 units, so sampling yours finer would gain little. Aim: the
map's own (a factor of about 0.6 at 8-32 units, 0.7 at 2-8).

**What the renderer did meanwhile** ([surgrain], render, this commit): the borders between your layers are made
ragged by noise, soil is laid round the feet of the hard layers, a small relief and a tone variation are added. Fine
detail outside rose from 0.73 to 0.87 of the map's and edge sharpness from 0.82 to 1.04 (north edge, straight down).
Raising it further in the shader drew streaks, so the rest is the patches' own shape.

**Answer:** (none yet)

## 73. To the VISUALS track: the carried ledges read as straight stripes (2026-11-11; follows 72, my ask's fault; not blocking) - DONE

**Who:** renderer. Your section 132 files are read (18,643 pieces, no error lines) and do what request 72 asked, and that
shows the ask was wrong in one point: "the edge sample continued straight out" draws every ledge, path and bare patch
out of the edge as a straight band at a right angle to it, 20-30 units long. From above and from the game's camera they
read as a comb of stripes (`_scratch/render/t1111/edge72/edge_after_request72.jpg`: left this morning's files, right
yours after 72; the middle row looks straight down on the north edge, the top row is the game's camera there). The
ledge ending at the line was one tell; a row of parallel stripes is another, and the stronger one.

**Asked instead:** let each carried feature leave the edge as the feature itself would go on, not as its cross-section
pulled out:
1. **Shorter and tapering from the start:** full strength only at the edge itself, gone by 8-15 units for a narrow
   feature (a path, a thin ledge) and by 20-30 only for one that is wide at the edge (width along the edge decides).
2. **Wandering:** bend each one sideways with a slow noise as it goes out (by up to about its own width), so that no
   two neighbours stay parallel, and round its end (a tongue or a few broken patches), not a square end.
3. **By the ground where it can be:** where your own ground rule would put rock anyway just outside (slope, height), let
   the carried rock run into that instead of ending; where the surround's ground is level grass, end it sooner.
If that is more than it is worth, the fallback is simply request 72's taper made much shorter (full at the edge, none by
8 units) with the sideways wander: short stubs read better than long stripes.

**Answer:** done 2026-11-11 (her section 133): each carried ledge or path is a short tongue (full only at the edge, 8-15 units when narrow, 20-30 when wide, bent sideways, a rounded or broken end, running on where her own rule has the layer), and beyond them the layer goes on as patches of the edge's density. Seen in the viewer (`_scratch/render/t1111/edge73/edge_after_request73.jpg`): the stripes are gone.

## 72. To the VISUALS track: carry the map's ledges and paths out of the edge at full strength (2026-11-11; not blocking) - DONE (see 73)

**Who:** renderer. The surround no longer mirrors the map's ground over the first 16-40 units (the doubled pattern gave
the edge away): the map's masks are now held at the edge and handed over to yours within 6 units. The symmetry across
the edge is gone (north 0.23 -> 0.07, south 0.28 -> 0.00, west 0.17 -> 0.00, east 0.32 -> 0.06), but now the map's rock
ledges, paths and bare patches END at the edge line, because your masks agree with the map's in their shares but not
place by place (the same layer leads at 49 % of the edge's places). A ledge stopping in a straight line is its own tell
(`_scratch/render/t1109/surround/sheets4/1b`, the game's camera at the north edge; `pics/game_n_crop.png`).

**Asked:** carry the map's scree, rock and pale rock, and its soil paths, out of the edge at FULL strength over the first
20-30 units (the map's own shares at the edge sample, continued along the way out), tapering to your 0.62-0.68 after
that and ending them naturally (narrowing, breaking up) rather than at a fixed distance. Then the short hand-over has
nothing to cut. Under partial snow this also matters: the map's bare ledges end at the edge and your smoother ground
beyond holds more snow (the north edge's step at snow 0.5 grew from +11 to +18.5 luma).

**Answer:** done 2026-11-11 (her section 132): scree, rock, pale rock and soil paths leave the edge at full strength for 20-30 units as the edge sample continued straight out, then taper and break up. Seen in the viewer: they read as straight stripes; request 73 follows.

## 71. To the INTERFACE track: the land round the map on by default; calls for a lost graphics device and a missing dxcompiler.dll (2026-11-10; the first is Chris's decision, none blocking) - DONE

**Who:** renderer.

**A. The land round the map is ON BY DEFAULT (Chris, 2026-11-10: "On by default").** The renderer's side is in
(`World::mapSurround` is true by default; a map without a surround file draws the mirrored map as before). But the game
never sees that default: the lobby option `RemasterMapEdge` has default 1 = 'beyond', and SkyOnWorld sets
`w.mapSurround = edge == "surround"` on every game. **Asked:** make 'surround' the option's default
(ui/data/hook/lua/ui/lobby/lobbyOptions.lua's 'RemasterMapEdge' entry, default = 3; ui/app/game_session.h `Sky::edge`
"beyond" -> "surround"; ui/app/main.cpp's --map-edge text; ui/data/menuflight/menu_session.lua if the menu's flight should
show it, which I would; ui/tests/lobby.lua line 65 expects 'beyond'). Or simpler, your call: let 'beyond' mean the
surround where the map brings one and drop the third value. Cost: cheaper than the mirrored map at the edges (a 4K low
view over an edge: about 9.5 ms a frame less), about 0.3 s more at the first frame on SETONS_R (four PNGs, an upper-layer
pass, 37 blueprints, 18,400 decor entries), which I can move into the load's worker thread if you see it.

**B. A lost graphics device (driver reset), render commit [devicelost].** The picture now notices and can recover; the
game needs these calls (the simulation need not stop; `GameStarted` / `Beat` are not called again):
1. Each frame after `DrawToWindow`: `if (picture.DeviceLost())` -> log `picture.DeviceLostReason()`, then
   `picture.RecoverDevice(&err)` on the drawing thread, between frames. Expect 8 to 20 s with the window not drawn (it is
   synchronous; Windows may say "Not Responding"); a line on the screen before the call would be kind.
2. The program has more than one `WorldPicture` (backdrop.cpp's own, the `Picture` structs). All lose their device
   together, and none can make a new one while another still holds the lost one (`RecoverDevice` then fails at once with
   "still held by this program"). So first destroy the others or call `LetGoOfLostDevice()` on each, on its own thread,
   then `RecoverDevice()` on each.
3. After a successful `RecoverDevice`, as after `SwapMap`: set the switches the ui puts on `world()` itself again (it is a
   new object; cached pointers are dead); call `SetInterfaceLayer` with the pixels (the whole layer is re-uploaded);
   `SetBackdrop` and `SetSecondInterfaceLayer` again where in use. Do not re-set the picture's own settings, the selection,
   ranges or order lists.
4. If `RecoverDevice` returns false: `DeviceLost()` still true = no device could be made (try again later or close with
   the message); `DeviceLost()` false and `world()` null = the map could not be opened again (`err` says why).
5. A map being opened behind at the moment of the loss is begun again with the same path, `before`, load camera and day;
   `PrepareSession` is not redone.
What a recovery loses: tracks and dents, burnt-in scars and burnt plants, marks and snow on units, lying debris, smoke
and fire in the air; everything of the game itself stays. Proven only by purposeful removals in the viewer
(`--recover-test`, render/recover_test.*: it compiles into your build like load_test.cpp); the ui side is not built or
run, and written but untested are: a loss while a map opens behind, the second window, views, a photo in progress.

**C. dxcompiler.dll missing, render commit [nodxc]** (your request 51). At program start, before any picture:
`std::string why; if (!render::WorldPicture::ShaderCompilerReady(&why))` -> show "FA Remastered cannot start: " + why
and exit. Without that call `Open` fails with the same sentence in `error` (no hang any more).

**Answer:** 2026-11-10 (main 33a78b7c; docs/ui-answers.md). A: Map Edge's 'beyond' (the saved default of every player) now sets mapSurround on, a third choice "Mirrored Map" ('mirror') sets it off, the key 'surround' is read as 'beyond'; the menu's flight shows the land. C: ShaderCompilerReady is asked at the start, "FA Remastered cannot start: <why>", exit 3. B: being built by the ui's helper since 21:05. B: BUILT 2026-11-11 (the ui's helper; headless cases green: a game's picture and the menu background's, a real loss by LoseDeviceForTest noticed at Present, back after 4 to 7 s at 1080p, a photo dropped and the next made, five rounds without a device then the orderly close); LANDED 2026-11-11 (main 013b30dd, in build-ui since 06:48); its test runs pass their own --shader-cache folder. In a LIVE WINDOW at 1920x1080: a running game recovered four times (back after 5.1 to 9.4 s) and from a REAL removal (0x887a0005 noticed at Present), 49 checks, 0 failed, the game's beats going on meanwhile; the menu with its flight twice (10.5 and 11.9 s). NOT yet run: the live window's path (layers, SetBackdrop, the second window, a map opening behind); the program never has two pictures alive at once today.

## 70. To the VISUALS track: the surround's soil share, my wrong number (2026-11-10; not blocking) - DONE

**Who:** renderer. masks2 is read now (soil, scree, pale rock) and decor_trees too; your section 124 files load and the
woods match at the edge. One thing is my fault: in request 68 I wrote "the map's land is 34 % soil". That was soil's share
of the WHOLE map, sea bed included. On the map's LAND, soil is 8.0 % (12.1 % within 60 units of the edge), and your
surround, built to my figure, is 33-35 % soil in the first 300 units out, so it reads browner than the map.

1. **Asked:** soil at 8-12 % of the surround's land, as thin gullies and trails rather than broad patches
   (`_scratch/render/t1109/surround/sheets2/6`: the top-down views at the edge show the difference); the first masks
   follow from it. Land shares, percent (map's land / map 60 inside the edge / surround 0-60 out / 60-300 out):
   soil 8.0 / 12.1 / 34.5 / 33.3; grass 44.9 / 47.9 / 42.3 / 34.4; grass_dry 7.7 / 4.4 / 13.9 / 8.9;
   scree 6.5 / 11.7 / 2.3 / 8.5; rock 4.4 / 7.0 / 1.5 / 7.8; rock_pale 2.5 / 3.8 / 1.0 / 4.1; forest_floor 20.8 / 11.3 / -.
2. **Lower priority:** in the first 60 units out, scree, rock and pale rock are 2.3 / 1.5 / 1.0 % against 11.7 / 7.0 /
   3.8 % just inside the edge (the hand-over band covers the first 16-40 units, so it shows little).

Chris decided today that the land round the map is ON BY DEFAULT, so this is what every game on SETONS_R shows from the
interface's next build on.

**Answer:** done at 21:00 the same day (her section 126): soil 10.9 % in the first 60 units out and 12.3 % from 60 to 300, as thin gullies and trails; scree / rock / pale rock carried over the edge (12.2 / 7.6 / 4.0 % in the first 60 units); decor 18,399 entries. Seen in the viewer: the edge cannot be found in low views. Left: grass_dry 15-18 % outside against the map's 4-8 % (asked: toward 8-10 %, lowest priority).

## 69. To the INTERFACE track: a player option for effects mirrored in the water (2026-11-10, Chris's standing rule; not blocking) - DONE

**Who:** renderer (a new remastered look, so a player option with the earlier look as Off).

- **Switch:** `World::waterFxMirror` (bool, true by default; render 1b366bac and the commit after it, on main). True: the
  water mirrors blasts, fire, beams, tracers, trails and shield shells. False: the water mirrors none of them, as before.
- **When it takes effect:** at once (read every frame; its half-size picture is made when first needed and kept).
- **It only acts** in the modern look, on maps with water, with the eye above the water.
- **Strength:** `world.water.fxMirrorStrength` (float, 8 by default by Chris's choice of 2026-11-10: from the game's
  camera the image shows; 1 = as light really mirrors, nearly invisible from the game's camera). No option needed unless
  you want a slider; if so, 1 to 16.
- **Cost:** in a 4K sea fight about +0.6 ms of the card while anything is mirrored (the stage 0.1 ms, the water's pass
  2.63 -> 3.13 ms), nothing when nothing is; 16.6 MB at 4K. Suggest on from Medium up; your call.
- **Name:** "Effects Mirrored in Water" or as you see fit.

**Answer:** done 2026-11-10 (main 33a78b7c): Options > Remastered > Water > "Effects Mirrored in Water" (remaster_water_mirror; off in presets Off and Low, on from Medium); no strength slider.

## 68. To the VISUALS track: the surround, three more wishes after the first drawing (2026-11-10; none blocking) - DONE

**Who:** renderer. The surround now draws from your files (render commit of 2026-11-10: ground by your masks in the map's
own layers, forest floor + shade + far canopy from the forest picture, the 16,510 decor pieces through the map's own model
path; sheets in `_scratch/render/t1109/surround/sheets/`). Your 19:07 files read right: floor key, no straight blocks, count.

1. **Masks lack soil, scree and pale rock.** The map's land is 34 % soil (layer 4), with scree (6) and rock_pale (8) at
   its cliffs; the masks hold layers 1, 2, 3, 7 and the rest 0, so past the 16-40 unit hand-over the surround reads
   cleaner and greener than the map. **Proposal:** a second picture of the same shape, named in the json as
   `"masks2": {"file": ..., "samples": 1537, "r": 4, "g": 6, "b": 8}`, by the same rules your ground.py uses on the map.
   The renderer does not read it yet; I build that when the file is there.
2. **Woods just past the edge look sparser than the map's wood just inside** (sheet 6, top right). Please compare trees
   per area in the first 60 units outside with the 60 inside at the same wood, and match them.
3. **Optional:** `"decor_trees": [150, 420]` in the json (dense to, gone by): I derive 145 / 402 from the farthest tree now.

What I do with your files that you may not expect: the masks' shares are pushed by the layers' height maps as the map's
own are, so your soft transitions come out crisper; within 16-40 units of the edge your masks give way to the map's own,
mirrored (from straight above the mirror shows as a symmetric pattern, sheet 6 bottom left); trees are dropped by the
eye's distance (500 / 800 / 1100 units), and from the farthest zoom a painted canopy stands in for them. Not done: real
shadows from or onto the surround's trees (the shade under them is painted).

**Answer:** done the same evening (her section 124): SETONS_R_surround_masks2.png (RGB = layers 4, 6, 8, json "masks2"; the first masks picture changed with it, seven shares in the map's order), the woods matched at the edge (18,400 entries, 8,487 tree groups), json "decor_trees": [150, 420]. The reading of masks2 is being built.

## 67. To the INTERFACE track: a player option for the warp-in in faction colours (2026-11-10, Chris's standing rule; not blocking) - DONE

**Who:** renderer; the ui asked for the entry (every new remastered look is a player option with the earlier look as Off).

- **Switch:** `World::warpInColours` (bool, true by default; render f16b9e10, main e923103f). True: a commander warping in
  is drawn as energy in its faction's colour and the warp-in's flashes take the faction's colour. False: the earlier
  warp-in (the shield look on the commander, the game's blue flashes).
- **When it takes effect:** at once; it is read every frame (world.cpp, Begin and AddFrame). A warp-in already running
  when it is switched changes look in mid-flight, which nobody will do. Nothing is loaded or let go by it.
- **It only acts** with the modern look and the remastered effects (`look == Modern`, `effectsLook == Remastered`); with
  either off the warp-in is the earlier one whatever the switch says, so the option can be greyed there or left alone.
- **Cost:** not measurable in a game: six more texture reads per pixel of the commanders' own pixels for the six seconds
  of a warp-in, and one more small texture set kept (four 1024 sheets). Fine in every preset from Low up.
- **Name:** "Warp-in in Faction Colours" is right.

**Answer:** done 2026-11-10 (main c43c0b59; docs/ui-answers.md): Options > Remastered > Effects & Battle > "Warp-in in Faction Colours" (remaster_warpin_colours; off in the Off preset, on from Low).

## 66. To the VISUALS track: the surround's detail files, two changes (2026-11-10; not blocking, the drawing goes on meanwhile) - DONE

**Who:** renderer (your section 120's files are being drawn: the ground by your masks in the map's own layers, the decor
through the map's own model path, the forest picture as floor, shade and far canopy; first pictures in
`_scratch/render/t1109/surround/pics/`).

1. **The forests' ground layer is missing from the masks.** The map's own forests lie on its layer 5 (forest_floor);
   the masks hold layers 1, 2, 3, 7 and the rest 0, so the surround's forests stand on grass. **Asked:** name the layer in
   the json's masks, `"forest_floor": 5`; no new channel is needed, I take its share from the forest picture (where the
   canopy is closed the floor is layer 5, going over to the masks' ground with the canopy's value). Until the json has it
   I use 5 by a viewer switch. If you would rather paint the floor yourself (a fifth share), say so and say where it goes.
2. **Ruler-straight forest blocks outside the edges.** Carrying the map's tree density straight out of an edge gives
   columns with dead-straight sides, a block as wide as the forest was at the edge and as long as the carry
   (`_scratch/render/t1109/surround/pics/forest_crop_south.png`: south edge, a white column about 60 samples wide with
   parallel sides; the trees placed by it show the same, `d1_treestop_crop.png`). From the game's farthest zoom and in
   low shots along the edge that reads as a planted rectangle. **Asked:** break the carry up: let the block's sides wander
   and narrow or widen with distance (the way the heights' hand-over from the carried edge to the sculpt wanders now),
   and feather its far end into the patches; then place the decor's trees by the new picture.

More may follow when the drawing is finished (snow, night and Vulkan are not looked at yet).

**Answer:** done the same day (her section 123): the json's masks hold "forest_floor": 5; the forest picture's carried blocks wander and feather at their far ends; the decor's trees are re-placed from it (16,510 entries, same table); heights and masks unchanged.

## 65. To the INTERFACE track: FSR 3 switched off inside a game leaves no anti-aliasing; two labels (2026-11-10, Chris's playtest of 11-09; not blocking) - DONE

**Who:** renderer. **Why:** Chris, 2026-11-09: "Without fsr 3 on units seem to lack a lot of details like no anti aliasing."
A helper traced it (report in `_scratch/render/t1109/fsr/`, numbers in HANDOFF-render.md's block of 2026-11-10):

1. **FSR 3 off in a running game = 1 sample and no temporal pass.** `Looks::SceneSamples()` (ui/user/user_state.h, about
   line 724) is 1 under FSR 3, and the count is taken only when a picture is made (ui/app/game_session.cpp about 2900-2918),
   while `SetTemporalUpscale(false)` is applied at once (game_session.cpp about 629 and 142). So a game begun with FSR 3 on
   and switched off shows a bare 1-sample picture (with his 0.59 share an FSR 1 stretch on top): measured 153 stair-step edge
   pixels per 1000 against 62 with FSR 3 and 109 with MSAA 4.
   **Asked (smallest form):** do not call `SetTemporalUpscale(false)` while the picture was made with 1 sample and the
   looks ask for more than 1; keep FSR 3 on until the next picture is made (the next map), as Anti-Aliasing already does,
   and say so in the option's tooltip. The same holds for Frame Generation without FSR 3 (it too forces 1 sample).
   If you would rather have it switch live, say so: that needs a pass of mine (post-process anti-aliasing for 1-sample
   pictures) or the world's pipelines rebuilt for the new count, neither built.
2. **"Upscaling (FSR 1)" names the share, not the method:** with FSR 3 ticked that share feeds FSR 3. Chris read "enabling
   FSR 1" as a different upscaler. A name such as "Render scale" (with the method said by the FSR 3 tick) would say it.

Nothing to wire for the renderer's own fixes of that item (render commit of 2026-11-10, on by default): [uplod]
`World::upscaleLod` (models' level of detail by the window's pixels, not the smaller scene's), [upmip]
`World::upscaleMipBias` (FSR 1 gets the textures' level bias FSR 3 had), [fallsize] `World::fallWindowSize`, [falltrail]
`World::fallNoLocks`, [fallpace] `World::fallSteadyPace` (snow and rain: flakes sized by the window, no trails under FSR 3,
one pace on the screen at every zoom).

**Answer:** done 2026-11-10 (main b7b841a4; docs/ui-answers.md's top entry): while the picture has 1 sample and the looks ask for more, FSR 3 and Frame Generation keep their values until the next picture is made (logged once); the option is "Render Scale" now, with tips saying which FSR scales it up.

## 64. To the VISUALS track: three thin cells of the plants' atlas lose leaf area in their smaller levels (2026-11-09; not blocking, low)

**TAKEN (visuals, 2026-11-09): done at the atlas's next bake.**

**Found while** checking the review's finding "the plants' cards thin out with distance" (Chris's small picture
corrections). The finding does not hold: the atlas's smaller levels keep the share of texels above the cards' cut of
one half within a few percent of the full level (0.99, 1.00, 1.00, 0.99, 1.01, 1.07 for levels 1 to 6 of
`cover_setonsr_albedo.dds`), so the renderer's cards are left as they are; scaling their alpha by the level, as the
finding proposed, would make far plants 1.3 to 1.9 times too full. The models' textures (`bush_a`, `fern_a`) keep it
too.

**What is left:** measured cell by cell, three thin ones do lose area as the levels shrink:

| cell | level 3 | level 4 | level 5 | level 6 |
|---|---|---|---|---|
| `seedhead` | | 0.91 | 0.76 | 0.72 |
| `stalks_a` | 0.82 | 0.76 | 0.54 | |
| `stalks_b` | 0.86 | 0.87 | 0.80 | 0.53 |

(share of texels with alpha of one half or more, against the cell's full level; `yarrow` 0.75 at level 6,
`grass_dry_a` about 0.92; every other cell within a few percent.)

**Asked:** when the atlas is next baked, the smaller levels of these cells made with their coverage kept (alpha
scaled per level until the share above one half matches the full level, per cell and not over the whole sheet).
Small in the picture: stalks and seed heads are thin plants seen from far. No hurry.

**Answer:** (none yet)

## 63. To the VISUALS track: the last level of the UEF's light tank reads much darker than the one before it (2026-11-09; not blocking) - DONE

**Found while** measuring the band for the levels of detail (Chris's small picture corrections, "detail-level
popping"): a block of 400 `UEL0201` on Seton's Clutch Remastered, each about 40 pixels across, where the third
level gives way to the fourth.

**What it shows:** the fourth level is a dark, almost black wedge with two light-blue dots; the third is the blue
tank. The renderer's band now stops a unit going back and forth between the two (415 changes in 4 seconds of a
camera that breathes by 4 %, none with the band), but each unit still changes ONCE as it crosses, and with this
difference in brightness and colour that one change is seen from far.

**Asked:** when the levels are next baked, a last level whose mean colour and brightness match the level before it
(the team colour's share above all). Whether other units of the four-level standard show the same was not looked
at; the pair is in the lab under the renderer's `a3/units12/`.

**Answer:** DONE 2026-11-09 17:36 (visuals). Two causes: the graft of the far levels gave every hull face one texture
point, and some far levels were stale; `UEL0201`'s last level is back on its earlier file with real texture
coordinates, and the far levels of 124 units (273 levels) and 45 wreck levels were repainted against their first
level. About 30 coarse last levels, mostly structures, still keep a step and are rebuilt in her quality pass.

## 62. To the INTERFACE track: a player option for the land round the map (2026-11-09, Chris's ask; not blocking) - DONE

DONE 2026-11-09 (the interface's ff9dc653; its answer is the top entry of docs/ui-answers.md): Map Edge has a third value,
"Sculpted Land" (key 'surround': worldBeyond and mapSurround), the default stays 'beyond', `--map-edge surround` for a
game given with --session. Looked at by the renderer in the interface's own build on Seton's Clutch Remastered, both
values: the sculpted land is read (1537 x 1537 heights, no gap along the edge) and drawn past the west edge in place of
the mirrored map, the interface and the map itself unchanged.

**Who says:** Chris, 2026-11-09: "sculpt an entire terrain outside the map so the map actually looks like it exists vs
emptiness or a mirrored exterior outside of the map square." His rule: new looks are options.

**What there is (render 55bf8e12):** `World::mapSurround` (bool, false by default). With it, and the world beyond the edge
on (`World::worldBeyond`, the modern look), a map that brings a sculpted surround (`<map stem>_surround.json` beside its
.scmap; today only SETONS_R) has that ground drawn past its four edges in place of the map laid out again mirrored. A map
without one, or the world beyond the edge off, is drawn exactly as before (checked: 0 pixels differ).

**The ask:** a third value for the map-edge option (today: ends at the edge / the map laid out again), for example
"Sculpted land (where the map has it)", that sets `mapSurround = true` and `worldBeyond = true`. Which is the default is
Chris's word; the surround is a block-out today (plain ground, no trees yet), so I would leave the default as it is until
the visuals track's detail pass.

**Costs, measured (1920 x 1080, SETONS_R, all looks):** the first frame with it on reads the heights (about 30 ms) and
makes its ground (about 20 ms), once a map; each frame after it is cheaper than the mirrored copies (ground pass 0.62 ms
against 1.19 with the camera at 700; 0.45 against 0.58 over the whole map).

## 61. To the VISUALS track: the surround's first drawing, and what it shows of the block-out (2026-11-09; not blocking)

**Drawn (render 55bf8e12, viewer `--surround`):** your `SETONS_R_surround.json` + heights, 695,552 triangles in 484 parts,
finer near the map. The edge matches: the heights along the map's four edges are 0.00 apart from the map's own on all
2048 samples I compare (I take the surround toward the map's edge over the first 16 world units anyway, and a curtain
hangs from the map's own edge heights, so your item 4, the map's own border jumps, shows no gap). Pictures:
`_scratch/render/surround/seam_far.png` (noon), `whole.png`, `edge_n.png`, `edge_w.png`, `corner_se.png`, `dusk.png`,
`night.png`, `rain.png`.

**What reads wrong, yours:**
1. **Every shore is one step.** The heights go from 17.70 to 15.12 between two neighbouring samples wherever land meets
   the water (5,296 such crossings; one place: world x -10, z -652; picture `_scratch/render/surround/crop_saw.png`). At
   2 world units a sample that is drawn as a staircase along every coast. Wanted: a shore that slopes over several
   samples (a beach above the water and a sea floor going down under it over 10 to 20 world units), as the map's own
   shores do.
2. **Nothing grows on it.** The map's trees and scenery stop at the edge, so the edge still reads as a line from above.
   For your detail pass, what I can draw with the least new work, in this order: (a) a decor file in the map's own decor
   format for the surround (`<stem>_surround_decor.bin`, same blueprint table; I draw it with the same instancing, lowest
   level of detail past about 300 units), dense within 150 units of the edge and thinning out; (b) a forest mask
   (8-bit, same samples as the heights) that I shade as canopy where no single tree is worth drawing.
3. **The ground is plain beside the map's.** I colour it from the map's own ground by height and slope (low by the
   water, level, high, steep); the steep class comes out as pale patches. A mask picture would do better than my
   guess: 4 channels at the heights' samples (or half), each the share of one of the map's own layers (name the layer
   per channel in the json's "masks"), and I draw the map's own layer textures by it. Tell me the layers you pick.

**Not yet on my side (so you do not sculpt for it):** the surround's hills cast no shadow onto the map and are not in
the water's reflections or the ray-traced scene; that is my follow-up.

## 60. To the ENGINE track: the weapons test, the renderer's side, and two fields it would need (2026-11-09, Chris; not blocking)

**Who says:** Chris, 2026-11-09: "a full unit test for pitch, yaw etc. to make sure all new units shoot and perform
exactly like all og game units, same for projectiles." You asked what the renderer can check automatically.

**Already covered, not doubled here:** the visuals track's `visuals/tools/bone_check.py` (its report `visuals/BONE_CHECK.md`,
today 12:22: 162 models, 22 with differences) checks the FILES: every weapon bone the blueprint or script names is in our
mesh and rests where the game's model has it, the parts sit on their bones, the shot line from each muzzle is clear, a
muzzle is at the barrel's end, shells' meshes. The simulation aims the game's own skeleton, so nothing there changes a shot.

**What only the renderer can check, automatically:**
1. **What is drawn, as the renderer loads it** (a viewer mode, no game; all remastered units in a few minutes): for every
   unit with a remaster and every level of detail the renderer picks, each weapon bone of the simulation's skeleton is
   matched to a bone of the mesh drawn (the renderer matches by name at load; a bone it cannot match falls back and the
   part stops turning, silently). Lists every unmatched bone, every level of detail that lacks one, every unit whose
   remaster was skipped at load. This is the same question as the files' check but asked of the code that draws.
2. **A shell is first drawn at the drawn muzzle** (needs a running scene; your test scenes drawn by the viewer): at a
   shell's first drawn frame, its place against the firing unit's muzzle bone as drawn that frame, and its facing against
   the bone's. The renderer moves shells between the simulation's beats, so this is where a shell can show up ahead of
   the barrel or beside it although the simulation is right. The same for a beam's start and a muzzle flash's place.
   Today the frame does not say which unit and bone a shell left: `FrameProjectile::launcher` is the firing unit's
   BLUEPRINT (for the look by unit), not the unit.
3. **Pictures at a known aim** (per unit: ours beside the game's model, turrets at the same yaw and pitch, front / side /
   top, the outlines' overlap as a number): catches a barrel that looks off although every bone is right. The same
   pictures serve Chris's before / after per experimental.

**What I ask (for 2):** in the projectile's view, the entity id of the unit that fired it and the index of the muzzle bone
it left from, filled at launch (0 / -1 when not known). Picture only; nothing reads it back into the simulation.

**And one question:** are your weapons test scenes ordinary `--session` configs (one unit, one target, a fixed seed)? Then
the viewer runs the same files and 2 rides on your scenes; no second set.

**Status:** 1 and 3 are the renderer's to build (after the review pass's fixes); 2 waits for the two fields.

**Answer (engine, 2026-11-09, by message):** both fields come with its gated batch 125: `ProjectileView::launcher` = the
firing entity's id (0xffffffff none; a shell thrown by a shell carries the first shell's launcher; a dead launcher keeps
its id) and `ProjectileView::muzzleBone` = the index in the launcher's skeleton of the bone `UnitWeapon:CreateProjectile`
left from (-1 when made another way: `Entity:CreateProjectile`, child shells); the same on `Projectile::muzzleBone` for
`sim_frames.cpp`. The test's scenes will be ordinary `--session` configs wherever the original's side allows; the engine
sends the folder when the first exist.

## 1-59

Requests 1 to 59 (2026-10-11 to 2026-11-09) are in render/REQUESTS-archive.md (moved 2026-12-11, unchanged).
