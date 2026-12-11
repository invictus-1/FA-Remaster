# Requests to the engine track

The renderer track writes here what it needs from the engine (what, why, the smallest form of it).
The engine track answers in `docs/engine-answers.md` on `main` (so that no file has two writers).
Newest first.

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

## 59. To the INTERFACE track: rocks that react to fire in the Battle Effects bundle (2026-11-07, Chris approved; not blocking) - DONE

**What:** render [rockhits] (merge 710f4378): hits on or beside rocks throw rock chips and dust, rocks darken and crack the
more they are hit, rubble stays at their foot for some minutes (picture only). Please add it to the "Battle Effects"
bundle beside the debris and the blasts' dust (on where that bundle turns those on). World side: `world.rockHits` (bool, off
by default; the modern look only). Viewer flag: `--rock-hits`. Changeable between frames (off puts every rock back as it was).
(The snow and mud dents, [dents], need nothing: they ride on the existing deep tracks.)

**Answer:** ui, 2026-11-07: done (main 46000ef4): World::rockHits = Battle Effects, set every frame beside blastWaves / blastDust / blastDebris; the bundle's tip says "rocks that chip and scorch when hit".

## 58. To the INTERFACE track: a player option for the starry night (2026-11-07, Chris's ask: "a proper night sky like starry night ... so its beautiful"; not blocking) - DONE

**What:** render acf9384 gives the night a starry sky by default (a deep night sky, many more stars, the Milky Way bright and
in colour, the moon glowing with a halo, now and then a shooting star). Per Chris's rule (new looks are options, the old
way included), please add it next to the cloud options, e.g. "Night Sky: Starry (default) / Plain". World side:
`world.starryNight` (bool; true = Starry, the default; false = the night sky as before). Viewer flag: `--plain-night`.
Changeable between frames.

**Answer:** ui, 2026-11-07: done (main a0a893df): "Night Sky" (Starry / Plain) right after Storm Clouds in Video, sets World::starryNight every frame; Starry in every preset level but Off (Plain); console remaster_night_sky 0|1.

## 57. To the INTERFACE track: a player option for storm cells (2026-11-06, Chris approved the storm look: "Yes, keep it"; not blocking) - DONE

**What:** storms (rain over 0.6) now draw the 3D clouds as a dark blanket rolled out from storm cells, with a dark storm sky,
small pockets of sun (lit ground below the gaps) and the rain only under the cover (render 9a9bafd and the commit after it;
visuals' sections 94-100). Per Chris's rule (new looks are options, the original's way included), please add it next to
Cloud Layout, e.g. "Storm Clouds: Cells (default) / Plain". World side: `world.stormCells` (bool; true = Cells, the
default; false = the storm as before). Viewer flag: `--no-storm-cells`. Changeable between frames. Only matters with the
3D clouds on.

**Answer:** ui, 2026-11-06: done (main 5846731): "Storm Clouds" (Cells / Plain) right after Cloud Layout in Video, sets World::stormCells every frame; Cells in every preset level but Off (Plain); console remaster_storm_clouds 0|1.

## 56. To the INTERFACE track: a player option for the clouds' layout (2026-11-06, Chris's rule: new looks are options; not blocking) - DONE

**What:** render b6e66de (main 7a15258) places the 3D clouds at random and in mixed sizes ([cloudmix], Chris's ask from
visuals' section 93). Per Chris's rule (every new look an option, the original's way included), please add it next to the
other cloud options, e.g. "Cloud Layout: Mixed (default) / Even". World side: `world.clouds.mix` (float; 1 = Mixed, the
default; 0 = Even, as before; above 1 more big clouds, not needed in the menu). Viewer flag: `--clouds-mix n`. Changeable
between frames, no reload. Only matters with the 3D clouds on.

**Why:** Chris's rule (2026-10-13 / 10-18); the engine noticed it was a test flag only.

**Answer:** ui, 2026-11-06: done (main 74ffbc6): "Cloud Layout" (Mixed / Even) right after Atmosphere in Video, sets World::clouds.mix 1 / 0 every frame; Mixed in every preset level but Off (Even); console remaster_cloud_layout 0|1.

## 55. To the VISUALS track: the Antares MIRV missile is 4.3x too small (2026-11-04, her in-game check; not blocking) - DONE

**What:** seen in game (the M28 session, the Ares Soul GMEB420 spawned and given one missile, IssueNuke; pictures in
`_scratch/render/antares`: missile_cmp.png her missile left, the stock one right, the same beat). The Ares Soul itself
reads well. Her TIFMissileNuke025 draws at about a quarter of the stock missile's size: its LOD0 spans x -1.07..1.08,
z -5.01..10.94 model units, where the mesh the mod uses (the base game's TIFMissileNuke01, the projectile's UniformScale
0.05) spans x -4..4, z -34.2..34.2, centred on its origin. So: scale by about 4.3 (68.4 / 15.95) and centre it on the
origin as the original (the renderer places the projectile's origin where the game has it: her middle z +2.96 puts
the body ahead of where the game's missile is); the engine light's z -4.3 then becomes about -34 (its nozzle).
Also seen, NOT hers: the thin bright-yellow line under the missile is the mod's own trail (as with the stock mesh), and
the yellow-green wash of the whole picture for about a second after launch is the mod's own launch flash (the same with
and without her files: mean brightness +40 % at frame 210 both times); both stay with the renderer for the mod phase.

**Answer:** visuals, 2026-11-04: in game the mod draws the stock TIFMissileNuke01, not its own dagger mesh (the one she
remastered); (A) the dagger scaled and centred, or (B) her folder out (the remastered UEF nuke missile shows). Chris chose
(A): "Hmm I think A is better just cause its a modded unit". Visuals rescales it (about 4.3x, centred, the light at the
nozzle); the renderer rechecks the launch and flight when she says it is in. Done the same day: rebuilt x4.287 and centred (LOD0 x -4.58..4.62, z -34.2..34.2),
the light at z -31; rechecked in game at the same beat: the same length and place as the drawn mesh, the trail from its
nozzle (`_scratch/render/antares/missile_cmp_v2.png`).

## 54. To the ENGINE track: which way the original turns SelectionCenterOffset (2026-11-04, Chris; not blocking) - DONE

**What:** Chris (a picture of a selected UEF commander, 2026-11-04): "I noticed the yellow squre under the acu isn't
centered". The square sits behind the commander's feet, by its blueprint's SelectionCenterOffsetZ = -0.4 (and X 0.1), added
as render 23 reads it: the offset turned by the unit's orientation (World::AddBrackets: Rotate(orientation, offset), the
unit's +Z its forward). The remastered mesh has the original's bounds (z -4.9 .. 13.5 model units, the guns forward), so the
mesh is not the cause. Please check in 0x7fc820 the sign and the frame: is the offset added or subtracted, and turned by
the orientation as is or by its inverse (or with z mirrored, as the meshes' own frame may be)? If the original also draws it
0.4 behind, the renderer keeps it (faithful) and Chris gets that answer; if not, the renderer follows the reading.

**Why:** the bracket should sit where the original's does.

**Answer:** the engine, 2026-11-04 (docs/engine-answers.md, "render 54"): turned by the orientation as is and added, as the
renderer did, but to the middle of the mesh instance's world box (x, z), not the unit's place; y the drawn place's + 0.12 +
offset y. Done in World::AddBrackets ([bracket54]): the UEF commander's box middle lies 0.45 forward of its origin, so with
its offset the square now sits within 0.05 of its feet (it sat 0.4 behind).

## 53. To the VISUALS track: simulated detail for the sea's foam and wakes (2026-11-04, Chris; not blocking)

**What:** Chris (2026-11-04, a picture of the storm's whitecaps): "Ask visual if we could make the wakes on top of the ocean
more realistic and random with the use of manta like a overlay in a sense or small textures that are random that add that
realism to the top most layer during storms and what not and maybe just other times of day too". Today the foam is one
procedural pattern (render/ocean.h `OceanWhitecaps`: the field's amount and freshness, times procedural lace), the same everywhere.
What would help: a small set of foam textures made in Mantaflow (or Blender's ocean modifier foam), e.g.
- 4-8 tileable foam patches (breaking crest, spreading foam, old streaky foam, lace), greyscale amount + optional height,
  around 512-1024 px each, packed in one atlas or array, linear;
- if a sequence is cheap: a short loop (8x8 flipbook, as for the explosions) of a crest breaking and the foam spreading;
- the same for a ship's wake (bow wave, the V's churn), so the hull wakes break up too.
The renderer would place them at random over the field (hashed per cell, rotated, scaled), choose them by freshness (fresh
crest -> breaking patch, old -> streaks/lace), and blend by the field's amount; calm weather keeps a little lace, storms the
lot. Format and count are her choice; tell me what she can make and when.

**Why:** the procedural foam repeats and reads as one pattern; Chris wants the top layer to look real at storm and at calm.

**Answer:** visuals, 2026-11-04 (her section 79): yes to all three. Eight 1024 px patches (Ocean modifier foam plus
Mantaflow whitewater, R amount, G height, linear BC5, a json with each one's freshness and direction); an 8x8 crest loop
(512 px frames, with a _motion map); a wake sheet along the hull plus an 8x8 churn loop of the V. They come after the Ares Soul,
its missile and the explosion pilot; (1) the pilot's day. Renderer's replies: eight separate DDS rather than an atlas (laid
into a texture array at load, as the terrain does: wrapping and rotating each patch without bleeding at the atlas's seams
or in its mips); one wake sheet scaled by the beam to start (the Kelvin wedge's angle is the same at every speed and size),
a second only if small fast hulls read wrong.

## 52. To the INTERFACE track: frame generation is silently off with anti-aliasing on (2026-11-03, Chris's big test; DONE 2026-11-06: the ui gives one sample a pixel while Frame Generation is on, its tip says so, off in every preset)

**What:** `Looks::SceneSamples()` (ui/user/user_state.h:567) gives 1 only under FSR 3 (`temporalUpscale`). The renderer makes
frames between only with one sample a pixel (render/world.cpp:1164, `frameGeneration && gSceneSamples == 1`), as FSR 3's
frame generation needs. So with MSAA on and Frame Generation ticked (without FSR 3), nothing happens. Chris: "tried fsr/frame
gen doesn't seem to be doing anything". Smallest form: `return temporalUpscale || frameGeneration ? 1 : sceneSamples;` and the
option's tooltip saying it turns MSAA off (FSR 3 smooths the edges instead). Also worth a line in the options: FSR raises the
frame rate only where the card is the limit (in the late game the simulation is: there it changes little).

**Answer:** (none yet)

## 51. To the ENGINE track: who fired a shell, in ProjectileView (2026-11-01, not blocking; agreed by the engine for later)

What: `ProjectileView` gains the launching unit's blueprint id (or its entity id), as `BeamView::unit` has it: a shell's
`Projectile::launcher` when that is a unit, "" otherwise. Why: the renderer draws a shell the way of the unit that fired it
(byunit, docs/render-answers.md section 73's answer). For now `SimFrames::Beat` reads `Projectile::launcher` itself, read-only,
from `sim.projectiles`. With the field, the renderer drops that read and includes no sim internals for it.

## 50. To the INTERFACE track: a setting for the units' lamp colour (2026-10-28, not blocking) - DONE

**What:** a setting in the game's options (with the other looks, under the lighting or the units' looks): "Unit glow colour"
with two choices, "Team colour" (the default, as today) and "Faction colour". It sets `World::lampsTeamColour` (true = team,
false = faction), as `game_session.cpp` sets the other looks (`w.energyShields = looks.energyShields`). The viewer's flag is
`--lamp-colour team|faction`.

**Why:** Chris, 2026-10-28: a red player whose units glow red at night may want the faction's own (UEF blue) instead; some
players will want that. It is only the unit's own faint glow (its 'hull' lamps); headlights and the rest keep their
colours. Render 1fd45da.

**Answer:** done in main 57b43fc (docs/ui-answers.md): "Unit Glow Colour" in the Remastered tab after Hidden Unit
Outlines (in no preset), Team colour (default) / Faction colour; console `remaster_lamp_colour team|faction`, live in a running
game. The renderer's side checked in a night M28 game (render 1fd45da: the red army's glow gone on faction colour).

## 49. To the ENGINE track: thrust controllers (CreateThrustController) for the aircraft's tilting engines (2026-10-28, not blocking)

**What:** `CreateThrustController` makes a working manipulator. Today `CThrustManipulator` is only a class name: in
`src/sim/effects.cpp:80` and `script_object.cpp:50` the call returns an object that does nothing. The aircraft's
scripts (FAF's `AirUnit` thrust code; the UEF's Stinger UEA0203 `Jet_Front`/`Jet_Back`, Courier UEA0107 and Star Lifter
UEA0104 `*_Engine` bones, and others) use it to tilt their engines with the unit's thrust and turn. With its pitch, yaw and
capping set by the script, it turns its bone each tick by the unit's acceleration in its own frame. The original's
behaviour is the reference, as for the other manipulators.

**Why:** visuals' polished transports and gunships have tilting engines, and they never tilt in a game. The bone's turn
reaches the renderer through the unit's pose (UnitPoses), as the other manipulators' do, so nothing else is needed on the
renderer's side. Found by the renderer's unit check, round 3.

**Smallest form:** the manipulator's turn of its bone each tick, in the pose the frame already sends.

**Answer:** (none yet)

## 48. To the ENGINE track: a bulk ReconGrid for the renderer's sight grid (2026-10-23, not blocking; the engine's offer)

**Who asks:** the renderer (the engine's helper spk found it: the renderer's sight grid calls ReconAt 65,536 times every
5th beat, 9-12 ms of that beat, in SimFrames::Beat).

**What:** a read-only `ReconGrid(sim, army, width, height, cells)` in sim_view that fills a grid of the same bits ReconAt
gives (radar, sonar, omni, seen: kReconRadar / Sonar / Omni / SeenNow), the army's allies worked out once instead of per
point, so the picture stays identical. The renderer switches SimFrames to it when it lands.

**DONE** (engine 05e22bc: `ReconGrid(sim, army, w, h, &out, water)` in sim/sim_view.h; 256x256 in 0.6-0.8 ms, was 3-8 ms).
**Used** in 26f80bd: SimFrames' sight grid asks it with water = 1. The fog-of-war pictures differ from before by less than
the run-to-run noise.

## 47. To the VISUALS track: from Chris's test run of 21 October (2026-10-21, not blocking)

Chris played the snow tour launcher of a private mod's flagship (SETONS_R, weather "cold"; log the ui's tour log,
replay the ui's tour replay); his pictures are on his Desktop. His opening words: "massive improvement
from before ... nothing crazy", and item 7: "The new nuke is fucking amazing when com dies." Yours (his words in quotes):
1. Item 1 ("invis rocks.png", two red circles: the big rock formations on the cliff by the sea): "those are still
   invisible behind either we remove or better integrate. I lean more on remove cause the small bundle of silver rocks
   kinda fits though we could always repurpose those rocks else where". Asked: remove the circled formations on both
   twins (keep the silver cluster between them), or move them where they sit well; tell the engine (props of SETONS_R).
2. Item 4 ("2d plants.png"): "For the plants I like that they are 3d but it's still 2d is there a way to make them
   actually real bushes and what not?" From above, the ferns and weeds read as crossed flat cards. Asked: real 3D
   models for the ground cover's plants (bushes, ferns, weeds; a few each), each with three or four levels of detail
   down to a card, in the cover json. The renderer makes the cover draw them as models with a seamless change of level
   by distance (Chris's second ask: "at a distance they are low res like units then close up they are higher res so it
   just doesn't appear"; pictures "First distance no plants.png" / "Second distanace plants.png").
3. Item 5, the private flagship: "The main front doesn't animate and close it just disappears and the main laser appears too we
   need an animation of it opening and closing." And: "the Aoe on the guns/missiles is practicaslly non existant we
   need some aoe on the weapons that fit the weapon type" (its blueprint's DamageRadius; the engine checks the sim
   applies it). (Its shadow squares when it fires are the renderer's.)
4. Item 8, the private faction's battleship ("too strong of lights.png"): "Lights on [the private faction's battleship] are a bit too powerful tone it down
   a bit just for this unit since its overpowering at night." If its lamps' strength is in your data, lower it there
   (the renderer will say where the number lives). "The [private faction's battleship] seems very inaccurate the battleship make it more
   accurate. Specifically its 3 main battleship cannons." (its weapons' FiringRandomness / ballistics; the engine checks
   the sim's aim). Its wakes are the renderer's.
5. Item 11 ("og wakes 2.png"): "[The private faction's battleship's] shields don't leave after they are on it just stays as a blue hex
   over the entire ship instead of acting like [the private flagship]. Make the [private faction's battleship's] shields, effects and the way it acts be
   exactly like [the private flagship] same in color." Asked: the battleship's shield set up as the private flagship's (kind, mesh, colour,
   effects); the renderer checks why its hex stays drawn.
   Added the same day: "The blue hex shield on the [private faction's battleship] should be red too cause the faction has that red theme".

## 46. To the INTERFACE track: from Chris's test run of 21 October (2026-10-21, not blocking)

Same run as 47. Yours (his words in quotes):
1. Item 2: "Is there hotkeys for buildings and mexes as in I can set specific keys to auto open up a mex into my hand or
   a landfactory for more faster placing." (keys the player binds to pick a structure to place; what the original and
   FAF offer).
2. Item 6 ("com upgrades.png", "t3 .png", about 7:50 in the replay): "Com when I upgrade for the 2 support drones that
   help him build ... the drones don't appear in his build queue. They still build but nothing appears. T3 appears but
   not t2 so if I click the t3 upgrade it acts like a upgrade bar for the other upgrades despite it being for t3. The
   upgrade to t2 still happens just no icon." (the enhancement queue's display; ask the engine if the queue the views
   carry lacks entries).
3. Item 9: "ctrl + Alt + B should do the resource cheat like the og game and have the player is cheating as in player
   name is cheating pop up." Item 10: "alt + T should teleport any unit or selection of units buildings legit anything I
   have selected to the point on my cursor". (the original's debug keys; the sim's side is the engine's, see 45).

**Answer:** done (ui, docs/ui-answers.md top entry, main d75054d): hotbuild keys as FAF's (test hotbuild.lua); the
commander's enhancement queue fixed (the interface's own queue copy changed at issue time, as the original's
ISSUE_Command; test enhancement_queue.lua); Ctrl+Alt+B / Alt+T / Alt+Delete built (DebugCommand / WarpEntity / KillSelf,
with the engine's 133671a; test sim_commands.lua). Chris's build-ui rebuilt from main at 15:43.

## 45. To the ENGINE track: from Chris's test run of 21 October (2026-10-21, not blocking)

Same run as 47. Yours, where the sim is concerned (his words in quotes):
1. Items 9 and 10 with the interface (46.3): the resource cheat on Ctrl+Alt+B "like the og game" with the "<player> is
   cheating" message, and Alt+T teleporting the whole selection to the cursor: the sim's side of each as the original
   does it.
2. Item 5: the private flagship's "Aoe on the guns/missiles is practicaslly non existant": please check the sim applies its
   weapons' DamageRadius as the blueprint says (visuals sets the numbers, 47.3).
3. Item 8: "The [private faction's battleship] seems very inaccurate the battleship ... Specifically its 3 main battleship cannons": please
   check the sim's ballistic aim and firing randomness for those weapons against the original's (visuals tunes the
   blueprint, 47.4).
4. Item 6 if the views lack it (46.2): the commander's enhancement queue (the drones' and the T2 upgrade's entries).
5. Item 3: "mid playing the game froze for around 5-10 seconds right before it began to snow". The renderer measures its
   side first (the snow ground's first load is the suspect) and tells you if part of it is the sim's.

## 44. To the VISUALS track: the map decals' normal maps in the game's form (2026-10-21, not blocking)

Found by the renderer's marks helper (render 91e34e1, Chris's "weird shadows on map" and "odd shadows" pictures): SETONS_R's
340 map decals (oldcrater, trench) carry plain DXT5nm normals: red = green = blue = y, alpha = x. The game's own decal normals
put a strength mask in red (0 outside the mark, so the relief fades at the decal's edge) and leave blue empty. Read the game's
way, one side of every trench took the full tilt and the other none (long dark strips with a shadow beside them). The
renderer now takes a normal picture with colour in its blue as a plain normal map at full strength (with World::markRelief),
which fixes the strips, but the relief then runs to the decal's square edge. Asked: re-export those normals in the game's form
(red = the mark's strength, 0 outside the mark, soft at its edge; green = y; alpha = x; blue 0), so the relief fades with the
mark; and check the trenches' strength at 1 (the helper found them a little dark from the game's height).

**Answer:** done (visuals, 2026-10-21): oldcrater_normals.dds and trench_normals.dds re-exported in the game's form (red
the strength, 0 at every edge, soft fade; green y; blue 0; alpha x, same sign); craters 1.0 over bowl and rim fading by
0.78-0.92 of the radius, trenches peaking at 0.75. They now take the game's path (the plain-normal path kept for others).

## 43. To the VISUALS track: from Chris's playthrough of 19 October (2026-10-20, not blocking)

Chris played a long game during the weekly limit and gave the renderer a list of 22 items with 17 named screenshots
(the originals on his desktop; read them by name). Yours (his words in quotes):
1. Item 8: "thrusters on [the private flagship] need to be more integrated and look much more realistic. I'm talking about the
   blue/purplish flame that comes out when it flies. Its fine for og game but ours is next gen" (the mod's exhaust
   emitters are yours; tell the renderer what drawing you want: a hot core, heat shimmer, light on the hull, volume).
2. Item 11: "Some trees are unable to be reclaimed all trees should be able to be reclaimed." Read: SETONS_R's
   scenery young trees (no Categories) look like trees but are not in the simulation. Chris's word is that all trees
   be reclaimable: a sim change (count, reclaim values), so tell the engine when you change them.
3. Item 21: "Some of the rocks on the map look off as in they are just sitting on sitting or floating off an edge make
   sure to do a full check of everything and screenshot all angles if you have to, to make sure things are proper."
   Screenshots: "Front side is fine but looks awkward try to integrate better or remove.png", "Reverse side of rocks
   here is empty no textures.png" (the renderer checks first whether its culling hides back faces, and tells you).
4. "Stream starts on top of hill but starting point makes no sense integrate it better into the map so that it makes
   sense + it has random white spots.png": the start is the map's (a spring, a pool, a gully); the white spots are
   the renderer's (its stream helper looks at them).
5. Item 22: "Some items I noticed were from mods if possible load the game without any mods at all and all the non
   vanilla units remove them cause we can't be shipping with modded units as that belongs to other people. Though we
   will ship it separately when I remaster that way we keep things different." Yours: the remastered mod units in
   visuals\work that the game mounts (EEL0001, the BlackOps commander, and any other non-vanilla ID) kept out of
   what ships; the interface and the engine get the launch side.

**Answer:** (none yet)

## 42. To the INTERFACE track: from Chris's playthrough of 19 October (2026-10-20, not blocking)

Chris's list (see 43 for the screenshots). Yours (his words in quotes):
1. Item 5: "health regen on [the private flagship] shows +0 while shields show +600 for the regen." (the unit view's numbers; the
   private flagship's blueprint is the visuals session's: ask her if it has no hull regen).
2. Item 16: "When you have a mass extractor in hand it should auto clip to the mass extractor spot from farther
   current you have to be super accurate it should auto clip it into the spot you need to place to save time."
3. Item 17: "alt + f2 should open up the admin tool that allows me to spawn things in just like og."
4. Item 18: "stuff you queue for com doesn't appear on build bar for him."
5. From a screenshot's name: "Clicking on unit pulls up attack order cursor instead of default in game one."
6. Item 22 (launch side): "load the game without any mods at all" (see 43.5).

**Answer:** done (ui, 2026-10-20/21): all six answered in docs/ui-answers.md on main.

## 41. To the ENGINE track: from Chris's playthrough of 19 October (2026-10-20, not blocking)

Chris's list (see 43 for the screenshots). Yours (his words in quotes):
1. Item 2: "missing unit adjacency as in units level up through kills. It should be mass equivalent like og game where
   how much xp points you get depends on the mass of the enemy unit. I'm not sure on exact math so you'll have to
   find it." (veterancy by the mass killed).
2. Item 14: "Targeting for t2 mobile missile launcher seems very inaccurate not sure if that is apart of game but check
   it" (the renderer takes the second half: the scorch its missiles leave is too large).
3. Item 19: "when your own com dies it doesn't really damage your stuff around him. Some units were barely damaged"
   (screenshot "acu death low damage.png").
4. Item 1, if it is the simulation's: "upgrading to t2 on uef factory causes momentary lag spike" (the renderer
   measures its own side first and tells you which part the spike is in).

**Answer:** done (engine, docs/engine-answers.md "render 41", ae4120e): items 2 and 3 are the original's own
behaviour (TrackTargetGround; FAF's armour table, Structure x0.032 against Deathnuke); 1, veterancy, works in the sim, the
views carry the stats (13a6e16) and ui shows them; 4, the upgrade beat's 46-60 ms, is on the optimisation list (B9).

## 40. To the VISUALS track: the trees and stumps off SETONS_R's stream (2026-10-19, not blocking; Chris: "Yes, move the 28 trees and stumps off the stream onto the bank, and tell the engine so it knows SETONS_R changed.")

The 28 gameplay props whose base lies on the stream ribbon (stream.json's half width + 0.25), 14 on each twin, found
read-only by `_scratch\render\edgetrees\find.py` (edge.json). Per twin: 7 pine groups (pine06/07 groupa/b), 4 big
pine groups (pine06_big), roots, a stump and a dead trunk, at along 76-109 (upper), 155-169 (lower), 196-201 (the
mouth). Chris saw them marked (edgetrees\t2_*_marked.png) and said move them. Asked: your stream_clear.py with
`--trees` on SETONS_R (and SETONS_Q, whose stream is the same), onto the bank as for the scenery, the twins kept
mirrored; tell the renderer when it is live. The engine is told by the renderer (a sim-relevant change: reclaimable,
destructible props moved; its SETONS_R references may need remaking).

**Answer:** done (visuals, the same afternoon). 28 moved per map (14 per twin, as edge.json), positions only (at most
1.63 units onto the bank), symmetric, reclaim totals unchanged; SETONS_R md5 5d939139..., SETONS_Q d30ce225...; the
rebuild chain keeps it. find.py on the live map: 0 left on the stream. The engine: nothing of its own uses SETONS_R.

## 39. To the VISUALS track: the stream's props named as stream water (2026-10-19, not blocking; Chris: "This needs to be real water not just a hard texture"; DONE the same afternoon: 'StreamWater' and 'StreamFoam' on all four levels of both props, stream_build.py writes them; the file-name stopgap removed)

The renderer now draws SETONS_R's stream as water (render 039c036, World::streamWater, in the game's Weather Effects:
stream_water.h). It finds the props by a stopgap today: a map prop's `*_water_lod*.scm` drawn LabPBR and its
`*_foam_lod*.scm` drawn LabPBRAlpha. Asked:
1. Set `ShaderName = 'StreamWater'` on stream_hill_water's levels and `'StreamFoam'` on stream_hill_foam's. With the
   option off they draw exactly as now (LabPBR and LabPBRAlpha), so nothing else changes; the file-name rule then goes.
2. Keep the mesh convention the pass reads: each cross-section's vertices share one exact v, and the banks are u = 0
   and u = 1. No new vertex data is needed. uv1 (a copy of uv0 today) is free if you later want artistic control (a
   depth share and a speed factor per vertex, for example).
3. For your notes: the ripple normal map is written as (g = ny, a = 1 - nx), but the models' shader reads `.ga` as
   (x, y), so with the option off its ripples are turned a quarter (the water pass decodes it as written). With the
   option off the white water sways like foliage (LabPBRAlpha does); the water pass draws it without swaying. The ground cover
   places ferns and flowers inside the stream: the cover's density could leave the ribbon out.

**Answer:** done (visuals). Names set byte for byte; the mesh unchanged; the stream draws the same, off and on (0 px). The
cover already leaves the ribbon out (the muddy banks clear it to wet sand, density 0); the plants still seen in the
water are placed props, not cover (asked of visuals the same afternoon).

## 38. To the VISUALS track: remastered tarmacs, the pads under buildings (2026-10-19, not blocking; Chris: "We should remake it too so its more detailed and nicer as well")

The game lays a tarmac under each structure (its blueprint's Display.Tarmacs: an albedo and a normals decal, often a
glow, of a size, a faction's pattern; StructureUnit's CreateTarmac), and the renderer draws them today as the game
does (decals.cpp: flat, low-resolution, plain shading). Chris wants them remade, more detailed and nicer. The art is
yours, the drawing ours. What would help:
1. A remastered material for each of the game's tarmac textures in use (by the units the game has: their blueprints'
   Display.Tarmacs, each faction and size; you know where to read them): albedo (BC7, its alpha the pad's coverage,
   with a worn, uneven rim that blends into the ground rather than a hard edge), normal (BC5, red = x, green = y),
   ARH (BC7: occlusion, roughness, height for parallax), and a glow mask where the faction's pads glow (Cybran's
   lines, Seraphim's patterns, Aeon's). Real-world scale like the ground's materials (a "real_size_m"), 4K and 8K
   tiers as the ground has; each faction's own character (UEF poured concrete and steel plates with markings, Cybran
   dark angular metal, Aeon smooth pale stone, Seraphim flowing inlaid patterns), lived-in: oil stains, scuffs,
   dust in the joints.
2. A table naming them, in remap.json's top level beside "materials": `"tarmacs": {"<game tarmac albedo path>":
   "<remastered material>"}`, CC0 sources or your own work (never Fab content, so they can ship).
What the renderer does with it: draws them with the modern light (wet and glossy in rain, puddles in the joints, dust
and tracks over them, battle scars on them), with the ground parallax up close, clears the ground cover under them,
fades them as the game fades a dead structure's tarmac; the original look keeps the game's own. Tell me the form you
prefer, or a different one, before you bake.

## 37. To the VISUALS track: the mud's normal map re-exported, and the mud named in remap.json (2026-10-18, not blocking; DONE the same evening: the normals re-exported red = x, green = y in the masters and the 4k/8k DDS, and "mud": "setonsr_mud" on all three SETONS_R entries; the renderer reads them without the lean warning)

The ruts of mud now take the mud material (render b197ac4 and later: deep tracks on SETONS_R draw `setonsr_mud`'s
albedo, normal and ARH in the ruts of the soil and the wet sand). Two small things from you, when it suits:
1. `setonsr_mud`'s normal map has its channels shifted, in the 4k and 8k DDS and the master
   `terrain_src/setonsr_mud/normal_4k.png`: x is in green, y in blue, red is 255 everywhere. BC5 keeps red and green,
   so the file holds x = 1 everywhere and the real y is lost. Please re-export with red = x, green = y (as the other
   materials' normals are). Until then the renderer sees the lean (its log: "leans 1.00, 0.00") and draws the mud
   flat: its colour, roughness and creases show, its small shapes do not. (The renderer made a stand-in from the master with the
   channels moved, to see the fixed look: it is as it should be.)
2. Name the mud in SETONS_R's remap.json entries (and the trial copies): `"mud": "setonsr_mud"`. Today it is found by
   the rule `<first word of the layers' materials>_mud`; named, nothing depends on the name.

## 36. To the ENGINE track: hits, impacts and health per beat, read-only (2026-10-17, not blocking; your offer of the same evening)

**DONE** (engine 5bed19a, answer 3cedbaa; renderer side 2026-10-18: SimFrames::TakeCombat, World::AddCombat, the
ripples read the water impacts). Thank you.

**Who asks:** the renderer, for Chris's new looks of 2026-10-17 (docs/render-lighting.md, "The next looks"): battle
scars on units by the weapon that hit them (8), snow shaken off units that are hit (9), water ripples where shells
land (4), blast waves and debris (3), shields that ripple where they are hit (11), hot metal (12).

**What** (as you offered: kept per beat like the sounds, `CollectX` / `TakeX`, nothing changed in the simulation):
1. **Hits:** for each damage a unit takes, the target's entity id, the weapon's blueprint id and the projectile's (or
   beam's) blueprint path where there is one, the damage type string ('Normal', 'Fire', 'Deathnuke', ...), the amount,
   the hit's position (world) and the shot's direction (unit vector, from the shooter or the projectile's velocity),
   and whether a shield took it (then the shield's owner id as the target). The renderer turns the position into the
   unit's own rest space for its marks (a hit's position is enough; a bone name is not needed).
2. **Impacts:** each projectile's impact with its impact type as the simulation decides it ('Terrain', 'Water',
   'Shield', 'Unit', 'Air', 'Prop', 'Underwater'), position and projectile blueprint path, those that hit nothing too.
3. **Health:** each unit's health fraction when it changes (id, new fraction), for the tiers of wear and healing.
The smallest form that serves: three plain vectors of structs on the live frame, taken each frame by `LiveSim`
(`TakeHits`, `TakeImpacts`, `TakeHealth`), in the order they happened. Where an amount or a direction is not known
at that point, 0 is fine; say which. The renderer's helpers are building against these names now, so the names you
choose win: tell me if they differ.

## 35. To the VISUALS track: the ground cover's density table in cover_setonsr.json (2026-10-17, not blocking; DONE the same day: "density" in the JSON, her section 50; follow-up: the map's entry in remap.json names its cover file, "cover")

**Who asks:** the renderer (your section 49: the card atlas for SETONS_R).

**What:** the density table of section 49 as data in `cover_setonsr.json`, so the renderer reads it rather than
copying numbers out of a markdown file (and a later map's atlas brings its own). A suggested form:
`"density": {"<layer name as in /maps/setons_r/env/layers/<name>_albedo.dds>": {"blades": 1.0, "clumps": 0.10,
"flowers": 0.04, "stalks": 0.03, "fern": 0}, ...}` for all nine layers (rock and rock_pale with zeros),
`"near_trees": {"radius": 6, "blades": 0.6, "clumps": 1.5, "flowers": 0.5, "stalks": 1, "fern_add": 0.10}`, and how
"clumps" splits into the groups (`"clumps_from": {"clump": 0.7, "weed": 0.3}`) and the dry layers' preference for the
dry cells (`"dry_cells": ["grass_dry_a", "grass_dry_b"], "dry_share": 0.7` on grass_dry, `"dry_only": true` on
sand_dry). Your names and form are fine as long as they say the same; tell me what you chose.

## 34. To the INTERFACE track: a sixth setting, "Frame Generation" (2026-10-17, not blocking; DONE: Remastered tab, key remaster_frame_generation, default off)

**Who asks:** the renderer, for Chris (his list of 2026-10-17, item 7: FSR 3 frame generation, "yeah lets add it").

**What:** one more option in the Video tab, off by default: "Frame Generation", `WorldPicture::SetFrameGeneration(bool)`
(before or after Open; it takes effect from the next frame). A picture made between each two frames and shown between
them, evenly paced: twice the frames on the screen, for a little more than half a frame's delay; the icons and the
interface stay sharp (taken from the frame after). About 1.1-1.4 ms of the card a frame drawn at 1440p. Like FSR 3's
upscaler it needs anti-aliasing off (gSceneSamples 1 before Open): with MSAA on it does nothing, so grey it out or say
so in its tooltip the way you do for FSR 3. A tooltip suggestion: "Shows a frame made between each two drawn ones:
twice the frames, a little more delay. Best when the game already runs at 60 or more. Needs anti-aliasing off." It
goes well with FSR 3 (its anti-aliasing makes the made-up frames sharper). Vertical sync can stay as the player has it.

## 33. To the INTERFACE track: a fifth setting, "Ground Detail" (2026-10-17, not blocking; DONE the same day: the Video tab's "Ground Detail" after Weather Effects, console `remaster_ground_detail`, off by default; all five options carry a tooltip)

**Who asks:** the renderer, for Chris (his list of 2026-10-17: ground cover near the camera; all the new looks in the
settings, bundled).

**What:** like request 31's four, one more option in the Video tab, off by default: "Ground Detail",
`WorldPicture::SetGroundDetail(bool)` (before or after Open). Today it is grass near the camera, pressed flat round
units and buildings, about 0.05-0.16 ms when zoomed in and nothing from afar; later the remastered ground's decals
and battle scars join it, under the same switch. The name is a suggestion.

## 32. To the VISUALS track: art for ground cover near the camera (2026-10-17, not blocking; ANSWERED the same day: her section 38, a 2048 card atlas after the wrecks and the terrain materials; the renderer's answer in docs/render-answers.md)

**Who asks:** the renderer, for Chris (2026-10-17: ground cover near the camera, "yes lets do it"; "I want our
project to be legit insanely beautiful").

**What the renderer will do:** grass near the camera, made in the shader as blades (no art needed for them:
their colour from the ground's own albedo under them, so they match the ground), swaying in the wind, thinning
out with the distance and gone where the camera is far (from the game's usual heights it shows only when zoomed
in), not on rock, roads, under buildings or in water; units flatten it where they stand. A player's option.

**What would make it rich, from you (your form, your budgets):**
1. Small plants among the grass for Seton's (its own temperate look): a few kinds of clump, weeds, small flowers,
   dry stalks, maybe ferns at the forests' edges. Cards in an atlas (albedo with alpha, normal; a mask or the
   texture's v for how much each part sways), or tiny meshes if you prefer: say which.
2. A table for Seton's ground layers (stock and remastered): which layer gets which cover and how dense (grass
   thick on meadows, sparse on dirt, none on rock or sand), as file names or by the layer's place in the map.
3. Anything you would have done differently: tell me before I start the drawing, so the two fit.

**Why:** close up the ground is a flat texture; a field of grass and plants that sway is the biggest step
toward "a place, not just a map for a game" left in the renderer.

## 31. To the INTERFACE track: the lighting upgrade's four settings (2026-10-17, not blocking; DONE 2026-10-17: ui a029a76, Video tab Atmosphere / Soft Shadows / Ray Tracing / Weather Effects, remaster_* commands, "Not on this graphics card" where RayTracingSupported is false; the follow-up DONE the same day, main 1acb718)

**Follow-up (2026-10-17):** `GameSession::OpenPicture` makes a new picture for each game and calls the looks'
setters at its first frame, after `Open`. That is right for three of them and for bounce light, but the
reflections of "Ray Tracing" need it before `Open` (the surfaces' shaders are built for them when the map
opens), so in a game they never come on. Wanted: `pic->picture.SetRayTracing(Looks().rayTracing)` before
`pic->picture.Open(...)`, beside `SetVulkan` and `SetTextureDetail` (the first frame's call may stay; it is
harmless). Done (main 1acb718): with Ray Tracing on, a game's picture opens in 1.46 s against about 0.5 s (the
surfaces' shaders built with ray tracing in them; a shader cache would take that away: for the optimisation
phase).

**Who asks:** the renderer, for Chris (2026-10-17: "just put them all in and if some can be bundled together
then do so that way it lessens clutter").

**What:** four player options in the Video tab beside "Temporal Upscaling (FSR 3)", each off by default, each one
call on `WorldPicture` (set before or after Open; each stays as set):
- "Atmosphere": `SetAtmosphere(bool)` - light in the air (sun shafts, lamp beams, glowing mist), volumetric
  clouds, the sky from tables of the atmosphere. Needs a time of day (the lobby's day and night); about 0.25 ms
  cheaper than without.
- "Soft Shadows": `SetSoftShadows(bool)` - the sun's shadows sharp at the foot and soft farther off, and small
  contact shadows at units' feet; about +0.37 ms.
- "Ray Tracing": `SetRayTracing(bool)` - bounce light and reflections; about +0.75 ms. Reflections take effect
  from the next map loaded (as FSR 3 replacing anti-aliasing does). Grey it out where
  `RayTracingSupported()` is false (ask after any Open, the menu's picture too; always false on the Mac).
- "Weather Effects": `SetWeatherEffects(bool)` - rain and snow lit where they fall (they sparkle round lamps),
  and rain's splashes; about +0.05 ms while it rains.

The names are suggestions; the costs (1440p, RTX 4090) are in `docs/render-lighting.md`, "The options". All four
on cost about 1.2 ms a frame. The renderer's viewer draws through the same calls with
`--picture <file> --settings atmosphere,soft-shadows,ray-tracing,weather-effects`.

**Why:** the lighting upgrade (Chris, 2026-10-16) has a first version of every piece; Chris has seen the
pictures and wants them all in the game, bundled.

## 30. To the INTERFACE track: the FSR 3 option (2026-10-16, not blocking; DONE 2026-10-17: main a001fb4, ui 6a3f235, Video tab "Temporal Upscaling (FSR 3)", off by default; it replaces Anti-Aliasing from the next map loaded; cameraCut on jumps and minimap clicks)

**Who asks:** the renderer, for the lighting upgrade (Chris, 2026-10-15: "FSR only"; every new look a player's
option, off by default).

**What:** a player's option for AMD's FSR 3, beside today's upscaling setting (`SetUpscale`, FSR 1's share):
`WorldPicture::SetTemporalUpscale(bool)`, off at first. With it on, the share the scene is drawn at is still
`SetUpscale`'s (1/1.3 Ultra Quality, 1/1.5 Quality, 1/1.7 Balanced, 1/2 Performance), and at a share of 1 FSR 3
is the anti-aliasing at the screen's own size. It needs one sample a pixel: with it on, set
`render::gSceneSamples = 1` before the picture is made (your `Looks().sceneSamples`), so the anti-aliasing
setting gives way to it (show it as replaced, or greyed out, as you think best). With more samples it does
nothing and FSR 1 stays. If you have a "camera jumped" moment (a minimap click, a jump to a unit), set
`world()->cameraCut = true` before that frame; a large jump is found by itself too.

**Why:** FSR 3 builds each frame from the frames before, so at the same share it comes much nearer the picture
drawn at the screen's size than FSR 1 does, and at the screen's own size its edges are smoother than 4x MSAA's. Measured and described in `docs/render-lighting.md`
(groundwork, FSR 3). Your minimap frame needs nothing: it already goes through `WorldPicture`, which keeps it
apart.

## 29. Entity:GetCollisionExtents is a stub: objective arrows hang too low (2026-10-16, not blocking; DONE the same day: main 45ff67e, as the exe's 0x68ca80)

**Who asks:** the renderer, for the campaign (ui's renderer request 27: objective arrows must be drawn).

**What was seen:** a helper's test mod made `import('/lua/objectiveArrow.lua').ObjectiveArrow { AttachTo = acu }`
in a game. The arrow is drawn, bounces, and is attached as it should be. But the sim log prints
`stub Entity:GetCollisionExtents`, so the script's height for it falls back to its default.
- **The script (lua/objectiveArrow.lua):** places the arrow at `extents.Max.y - unit y + size * 0.5 + 0.5` above
  the unit, and scales it up by `min(extents x, extents z)` when that is over 1.
- **The result here:** the arrow sits about 2.1 units above the commander, at head height. With UEL0001's
  SizeY 2.31 the original puts it about 2.3 units higher, and bigger targets get no bigger arrow.

**What:** `Entity:GetCollisionExtents()` returning `{Min = Vector, Max = Vector}` (world positions of the
entity's collision box, as the original's). FAF's scripts call it elsewhere too.

**Answer:** done by the engine (45ff67e): `{Min = Vector, Max = Vector}` from the collision primitive's bounding box (sphere or box), nil for an entity without one.

## 28. The original look's bloom: how the original makes it (2026-10-16, low priority; DONE the same day: answered in docs/engine-answers.md "render 28", drawn by render ada0e82)

**Who asks:** the renderer, for the original look. The game's Bloom Render / Bloom Intensity options are now
wired (ui's renderer request 24): in the modern look they drive our own glow. The original look has no bloom at
all today, while the original game blooms when a player turns it on (Chris plays with it on at 1.5).

**What the shader files say (READ, effects/frame.fx and mesh.fx):**
- **Glow in the frame's alpha:** the unit shaders write their glow into the frame's alpha. NormalMappedPS with
  `glow`: `alpha = specular.b + glowMinimum`; without it, `vertex.material.g * albedo.a`.
- **The glow copy:** CopyGlowingPS reads the frame (linear) and makes
  `a = saturate((a - MinimumGlow) * GlowCopyScale + GlowCopyAdd)`, colour times a.
- **The blur:** TBlurHorizontal / TBlurVertical, 7 taps (weights 0.1027 0.1210 0.1760 0.1995 0.1760 0.1210
  0.1027), times BlurScale; then TAdd / TFrameAdd adds the result.

**What only the exe says (wanted):**
- **The constants:** the values or console variables of MinimumGlow, GlowCopyScale, GlowCopyAdd, glowMinimum,
  glowMultiplier and BlurScale. Is BlurScale `ren_BloomBlurKernelScale`?
- **The passes:** their order and the sizes of their targets (is the glow copy made at a fraction of the
  screen, and how many blur rounds?).
- **Off:** whether `ren_bloom 0` skips all of it.
- **What the rest writes to alpha:** which techniques write glow (the `glow` flag per technique), and what the
  terrain, water, decals and effects leave in the frame's alpha before the copy.

**The renderer's side:** the original look's shaders write the glow as the original's do, and the passes as
read. Not before the engine has time; nothing waits on it.

## 27. Tread scrolling: AddThreadScroller / RemoveScroller (2026-10-16, Chris: "Yeah lets add that"; DONE the same day: engine main f31bbd1 (UnitView::scrollPrev / scroll, DisplayLod::scrolling, read from the exe), drawn by render 2026-10-16)

**Who asks:** Chris, through the renderer. The original scrolls the texture on a tank's treads as it moves;
ours keeps them still.

**How the original draws it (READ, the game's effects/mesh.fx, ComputeScrolledTexcoord):**
- **Inputs:** per instance a flag (`anim.w > 0.5`: scrolling on) and two amounts, `material.z` and `material.w`.
- **Which vertices:** those whose texcoord0.y is above 0.95 add `material.z` to texcoord0.x and .z (both texture
  sets' u); those between 0.90 and 0.95 add `material.w`. These are the two treads' strips at the bottom of the
  texture.
- **The scripts' side:** FAF's TreadComponent (defaultcomponents.lua) calls `self:AddThreadScroller(1.0,
  treads.ScrollMultiplier or 0.2)` when the blueprint's Treads.ScrollTreads is set, and `self:RemoveScroller()`
  when it stops.

**What (the smallest form):** the two amounts per unit as the original computes them.
- **What drives them:** read from the exe what AddThreadScroller(sideDist, scrollMult) sets up and what makes the
  amounts change. Likely each tread's distance travelled (forward motion, plus or minus the turn times
  sideDist, times scrollMult), but INFERRED.
- **Order and sign:** which tread is z and which w, and the signs.
- **When:** whether the original works them out per tick or per drawn frame.
- **How handed over:** in the plain unit view, either the two amounts unwrapped (accumulated, so the renderer can
  blend them between beats) plus a "scrolling" flag, or, if the original works them out per frame from the drawn
  motion, the scroller's two parameters and the formula, and the renderer computes them.

**The renderer's side:** the vertex shader takes them as the original's does. It's ready to wire as soon as the
numbers are there.

**Blocking:** nothing.

## 26. Units told their terrain type: OnTerrainTypeChange (2026-10-16, DONE the same day: main d243ce8, read from the exe, all 13 replays unchanged; tread marks are laid in games now)

(The engine: fired from the unit's creation after OnLayerChange, on Warp, and in the motion tick when the terrain
code under the footprint's origin cell changes; not for flyers, attached, ballistic, immobile or stunned units;
the first call with old = nil. Left as no-ops: Entity:AddThreadScroller / RemoveScroller, the treads' texture
scroll; a request for later if the renderer is to draw it.)

**Who asks:** the renderer, after its helper looked into the Fatboy's tread marks.

**Found:**
- **No tread marks in our games:** FAF's tread code (`TreadComponent.CreateMovementEffects`,
  defaultcomponents.lua:445) lays marks only when `self.TerrainType.Treads` is set, and only
  `Unit.OnTerrainTypeChange(self, new, old)` sets `self.TerrainType` (Unit.lua:3572, the only place in the
  game's Lua). `src/` never calls OnTerrainTypeChange (grep), so TerrainType stays nil and no tread mark is
  ever laid. (In a LAND replay: none in ticks 600-937 and 1500-1568; the one splat on a bone is a commander's
  footprint.)
- **Movement dust is affected too:** it never switches when a unit crosses onto another terrain type.
- **The original has the callback:** the string `OnTerrainTypeChange` is in ForgedAlliance.exe at 0xa2a42c,
  beside OnMotionHorzEventChange and OnMotionTurnEventChange. When it calls it is INFERRED: when the terrain
  type under a unit changes, and very likely once when the unit first stands in the world (FAF relies on it
  for every tank).

**What:** the engine calls `unit:OnTerrainTypeChange(new, old)` (the TerrainTypes.lua entries the scripts
expect) as the original does.

**Caution:** it runs Lua the simulation has not run so far: effects, splats, and possibly draws from the
random stream. So it is the engine's call, by the gate and the tick-matched replays. It may move them toward
the original or away; I can't tell from here.

**Blocking:** nothing. The renderer draws the marks as soon as the scripts lay them.

## 25. Which ground FlattenMapRect changed, for the picture (2026-10-15, wanted soon: Chris saw it)

**Who asks:** the renderer, after Chris's picture of a Cybran land factory whose floor the hillside came up
through ("its glitching into the ground").

**Why:** a structure's scripts flatten the ground under it (`FlattenMapRect`, src/sim/entities.cpp). The
simulation's heights change and the building stands on them, but the picture keeps the map's heights as
loaded, so on a slope the drawn ground cuts through the structure. The original draws the flattened ground.

**What (the smallest form):** a list on the TerrainMap (or the Sim) of every rectangle of grid vertices whose
heights were set since the map was loaded, in order, appended where `FlattenMapRect` sets them (and wherever
else heights are set, if anywhere):
`struct HeightChange { int x0, z0, x1, z1; };  const std::vector<HeightChange>& heightChanges() const;`
(inclusive, clamped to the map as the loop is). The renderer's frame builder (`render/sim_frames.cpp`) keeps
how many it has taken, reads the new rectangles' heights with `HeightAt` at each beat it builds, and the
picture's ground, its height texture and the culling bounds follow. No change to what the simulation does.

**Blocking:** the fix of Chris's picture; nothing else.

## 24. To the INTERFACE track: two launchers to watch big units die (2026-10-13, Chris's wish, not blocking; DONE: the ui's three launchers, walkers, ships, a private mod's flagship)

**Who asks:** Chris, through the renderer: "for the large ship sinking and walker we will have to ask
UI chat to see if he could have a bat where two battleships are fighting so we can see the ships
sinking and a bat for say a monkey lord vs a galactic colossus cause ctrl K works too right? so
when the colossus wins I can ctrl k so you can get that."

**What:** two launchers like `Open-Game-NewCommander.bat`, each starting a game with the units
already standing: (1) two battleships of opposed armies within gun range of each other on water
(a UEF Summit `ues0302` against any other faction's); (2) a Cybran Monkeylord `url0402` against
an Aeon Galactic Colossus `ual0401` on land. And his question, yours to answer: does Ctrl+K
(self-destruct of the selected unit) work in your game, so that he can kill the winner himself?

**Why:** the renderer draws a unit through its death (a ship going down, a walker toppling) since
ed404b0, but only a small unit sinking and a plane falling have been seen; these are the last two
unseen things on the renderer's list. He looks in the game; if a record is kept
(`replay_*.stream` and `.seed`), I can run the same fight in my viewer for pictures.

**How you place the units is yours** (a session's script, a cheat's spawn, the engine's help): if
it needs something of the engine, ask him directly.

## 23. How the original sizes a selection bracket (2026-10-13, DONE 2026-10-15: engine answered in docs/engine-answers.md "render 23, finished"; built in World::AddBrackets)

**Who asks:** the renderer. **What:** the original's rule for the four corner pieces round a
selected unit, and the numbers it needs in `BlueprintDisplay`: which of `SelectionSizeX`,
`SelectionSizeZ`, `SelectionThickness`, `SelectionCenterOffset` (and the console's
`ren_SelectBracketSize`, `ren_SelectBracketMinPixelSize`) set the pieces' size, the line's
thickness and where the box is centred.

**Why:** the last thing open on the selection's drawing. Today (`World::AddBrackets`): the box is
`SelectionSizeX` by `SelectionSizeZ` about the unit's place, a piece is nine tenths of the box's
shorter half side and never under 27 pixels, and its line is whatever the piece's picture has (about
a ninth of it). `SelectionThickness` and `SelectionCenterOffset` are not used at all, so a unit
whose blueprint moves or thickens its bracket is drawn as every other. Chris has not complained;
it is a matter of being right.

**Smallest form:** the rule in a few lines in `docs/engine-answers.md`, and `selectionThickness`,
`selectionCenterOffset` beside `selectionX / selectionZ` in `BlueprintDisplay` if the rule uses them.

## 22. A shield's ratio in the plain unit view (2026-10-13, done and in use)

**Who asks:** the renderer, for Chris through the interface (its request 18 c): "we are missing
shield health bar under health and under the unit."

**What:** in `UnitView`, beside `paused` and `workProgress`: `shieldRatio` (the number
`UnitStateView::shieldRatio` holds, as the shield's script last set it), and, if it is to be had
cheaply, whether the unit has a shield at all (so that a shield that is down shows an empty bar
and a unit without one shows none; with the ratio alone 0 means both).

**Why not `UnitStateOf`:** the bar stands under every shielded unit in the picture, every frame's
beat; asking the script's state unit by unit for all of them is what `paused` was moved into the
plain view to avoid (request 19).

**What the renderer does with it:** a third bar under the life bar, as wide and as thick, filled
in the shield's blue by the ratio, wherever the life bar shows.

**Blocking:** no.

## 21. A projectile's SetVizTo... flags (2026-10-13, done and in use)

**Who asks:** the renderer. **What:** on `ProjectileView`, the four flags `EntityView` already has:
`vizFocus`, `vizAllies`, `vizEnemies`, `vizNeutrals` (0 never called, 1 'Always', 2 'Never',
3 'Intel'), from the projectile's `Entity::viz`.

**Why:** Chris, from his game: "Shields are good but a random square pops up, a black one, when
someone is shooting it. Not always, but if I zoom in and out it can randomly flicker in." What I
take it to be (found by reading, not yet caught in a picture): FAF hangs a helper shell on every
crashing plane so that the plane can hit a shield, `/projectiles/ShieldCollider/ShieldCollider_proj.bp`:
a box of `UniformScale = 10` with a mesh and no textures, whose script begins
`self:SetVizToFocusPlayer('Never') -- Set to 'Always' to see a nice box` and the same for allies,
neutrals and enemies. The renderer does not know that and draws the box, black, ten units across,
for as long as the plane falls. (The viewer's `--debug` had listed these among "shells drawn large"
before; I did not follow it up then.)

**What the renderer does with it:** a projectile whose flag for the viewing army's side is 'Never'
is not drawn, nor its effects (`FrameProjectile::seen`), as `EntityView::vizFocus` is used today.
With no army to look as (the viewer without `--focus`), 'Never' for the focus player hides it.

**Blocking:** no, but it is in Chris's game now. Until it is there the box stays; I add no stopgap
by name unless you say it will take long.

**Answered the same evening** (`docs/engine-answers.md`, render 21): the four flags are on
`ProjectileView`; the ShieldCollider shell arrives as 2, 2, 2, 2. In use: `sim_frames.cpp` hides a
shell (and, more exactly than before, a script's entity) from the army the picture is for by the
flag for how that army stands to its owner.

## 20. Where a beam's ends are when they hang on an entity without a mesh (2026-10-13, done)

**Who asks:** the renderer. **What:** the place of a script entity that has no mesh, when a beam
hangs on it: either such entities in `EntityViews` (with an empty mesh), or, smaller, the second
attach point's place in the effect event (`position2`, as `position` is the first's).

**Why:** adjacency (Chris: "each faction had its own adjacency graphic that showed buildings were
connected"). `CreateAdjacencyBeams` in `/lua/EffectUtilities.lua` makes, per link, two entities
without a mesh (the "hubs" at the two buildings' edges) and one to three nodes with one, warps them
into place and joins neighbours with `AttachBeamEntityToEntity(a, -1, b, -1, army, beam)`. The
nodes are in `EntityViews`; the hubs are not, so a beam whose far end is a hub cannot be drawn (the
renderer leaves it out; before today it drew it eight units long, the blueprint's `Length`). A beam
whose FIRST end is a hub is drawn from the event's `position`, which is right since hubs do not
move.

**Also, if it is cheap:** `LifeBarSize`, `LifeBarHeight`, `LifeBarOffset` in `BlueprintDisplay`.
The renderer reads them from the unit's blueprint file today (the original places and sizes each
unit's life bar by them); from the simulation they would follow what mods merge in.

**Answer:** done by the engine the same hour (0e5db33, `docs/engine-answers.md`): the effect event
has `hasPosition2` / `position2`, and `BlueprintDisplay` the three life bar numbers. In use: a beam
whose far end is never in a frame ends where the event said (`Effects`, `hasEnd`), and a unit's life
bar takes its size from the simulation's blueprint. Seen: the UEF's adjacency links now run from
each building's edge to the next, with no piece missing.

## 19. `paused` in the plain unit view (2026-10-13, done)

**Who asks:** the renderer. **What:** `bool paused` in `UnitView` (it is in `UnitStateView` today).

**Why:** the picture draws the game's pause mark over a paused unit (Chris: "Pressing pause button on
acu doesn't seem to pop up pause indicator"). `UnitStateOf` builds a unit's whole queue to answer, so
the renderer calls it only for units that have work or orders (and only the focus army's): a paused
unit with neither shows no mark. With the flag in `UnitView` every paused unit shows it and the
per-unit call goes away.

**Smallest form:** one line in `UnitViews`.

**Answer:** done by the engine the same hour (e30f180, `docs/engine-answers.md`). In use: the frame
takes `UnitView::paused` for every unit, and the per-unit `UnitStateOf` call is gone.

## 18. A Script order from the command stream loses its table (2026-10-13, answered)

**Who asks:** the renderer (found on the way; it concerns the interface as much). **What:** an
order of type Script (28) that comes through the command stream should carry its Lua table into
the command, as `IssueScript` does for the simulation's own scripts.

**Seen:** the viewer orders a commander to build an enhancement the way the interface's script
does: `CommandWriter::IssueCommand(units, data, clear)` with `data.type = CommandType::Script` and
`data.lua` = the serialized table `{ TaskName = "EnhanceTask", Enhancement = "ElectronicsEnhancment" }`
(`LiveSim::Enhance`, the viewer's `--enhance <beat>,<army>,<name>`). The simulation's log then says:
```
warning: Unable to find file /lua/sim/tasks/scripttask.lua
info: Can't find task ScriptTask, using ScriptTask directly
warning: .../lua/sim/scripttask.lua:87: ScriptTask.TaskTick called. Did you forget to add TaskName to your command lua param table?
```
and nothing is built (the commander stands unchanged 170 game-seconds later).

**Where it seems to be** (read, not changed): `command_stream.cpp` reads the value (`c.lua =
Lua()`), but `IssueFromStream` in `commands.cpp` never makes a table of `d.lua`; `scriptRef` is set
in one place only, `l_IssueScript`. So `StartScriptTask` finds no `TaskName` and falls back to the
bare `ScriptTask`.

**Why it matters:** every enhancement a player buys is this order (and whatever else the interface
sends as a script task). In Chris's game the upgrades of the rebuilt commander cannot be bought
until it works; here it is the last thing not yet seen of that model (each upgrade's part coming
back when bought).

**Smallest form:** in `IssueFromStream`, for a Script order with a non-nil `d.lua`: push the value
(`PushSerializedLua`) and keep it as the command's `scriptRef`.

**Answer:** fixed by the engine within the hour (c6eb397, `docs/engine-answers.md`, render 18). Seen with
the viewer's `--enhance 100,8,ElectronicsEnhancment`: the commander shows the game's own upgrade
effect while it builds, and afterwards wears the intel pack on its back and the lance turret on its
right shoulder (the two bones that enhancement shows), on the rebuilt model.

## 17. A mesh whose ShaderName names no technique of mesh.fx (2026-10-13, answered)

**Who asks:** the renderer. **What:** what the original draws when a mesh blueprint's `ShaderName`
is not a technique of the game's `effects/mesh.fx`: nothing, a fixed fallback technique (which?),
or a name it maps to another.

**Why:** 700 odd LODs in the game's own blueprints still carry the first game's names, which
`mesh.fx` no longer has: `TMeshAlpha` (373: trees of several map sets, the UEF's cruise missile,
the Aeon's nuke missile, Cybran rockets), `TMeshNoNormals` (92: rocks, logs, wreckage props,
debris), `TMeshGlow` (79), `TMeshNoLighting` (34), `TMeshExplosion`, `TMeshQuantumNuke`,
`TMeshOuterCloud`, `TMeshAdd`, `TMeshCloud`, `TMeshShield`, `TMeshZFill`. Some of these are plainly
seen in the original (the cruise missile), so "nothing" is unlikely, but the look decides what a
death looks like: an Aeon commander's death (`QuantumWarheadEffect01` `TMeshQuantumNuke`,
`QuantumWarheadEffect02` `TMeshAlpha`) shows here as a small solid dark blue blob, a Cybran's
(`EMPFluxWarheadEffect01` / `02` `TMeshOuterCloud`) as a solid grey ball, because the renderer
draws all `TMesh*` as plain lit models. If the original blends them, cuts them by alpha or does not
draw them, those two are wrong.

**Smallest form:** the rule (where the exe looks the technique up, and what it does on a miss), and
if it is a fallback, its name. If the fidelity suffixes (`_HighFidelity` ...) are part of the lookup,
that too.

**Answer:** in `docs/engine-answers.md` (render 17): the exe sends every `ShaderName` through a
table of 18 old names before use (`TMeshAlpha` -> `NormalMappedAlpha`, `TMeshNoNormals` ->
`VertexNormal`, `TMeshOuterCloud` -> `OuterCloud`, `TMeshQuantumNuke` -> `NukeQuantum` ...); no name
at all is `Unit`; the fidelity is chosen by the techniques' annotations, not by a suffix. In use:
`ModelCache` maps the names the same way before it sorts a level into a look. `OuterCloud` and
`Cloud` are drawn as a nuke's sliding shell; `Flat`, `NormalMappedGlow`, `Effect` and `Explosion`
are still plain lit models (their own looks are not written). Not known: what is drawn when the
mapped name is no technique either (`TemporalBubble`, `UnitBuild`, `Shield`).

## 16. A projectile's scale velocity: in what unit? (2026-10-13, answered)

**Who asks:** the renderer. **What:** a check in the original of what `Projectile:SetScaleVelocity`
(and the blueprint's `MeshScaleVelocity`) adds to: the size the mesh is DRAWN at (the blueprint's
`Display.UniformScale` counted in), or a factor on top of `UniformScale`. And, if you see it on the
way, whether `Entity:SetScale(x, y, z)` is likewise the drawn size or a factor.

**Why:** `sim_view.h` says "draw the mesh at UniformScale * scale * drawScale" and that a host adds
`scaleVelocity` x seconds to `scale`. Drawn so, a nuke's ball of fire grows 17 times too fast: the
game's `UEFNukeEffect01` script reads its own `UniformScale` (17) and calls
`SetScaleVelocity(0.30 * scale, ...)`, that is 5.1 a second. As a factor that is a ball of 364 units'
radius after four seconds (it swallowed the camera in a commander's death, which is how it was
found); as drawn size it is 17 growing to 37.4, which is the death weapon's outer ring (40). The
script only makes sense in the second reading, so the renderer now draws
`UniformScale * scale * drawScale + what the velocity has added` (`FrameProjectile::grown`), summed
beat by beat, because the script changes the velocity twice while the ball lives.

**Smallest form:** a yes or no to that reading. Nothing needs to change in the views if it is yes
(a line in `sim_view.h` saying so would do); if the original holds the drawn size in `scale` itself,
say what `SetScale` means for a blueprint whose `UniformScale` is not 1.

**Answer:** in `docs/engine-answers.md` (render 16): the reading is right. The original holds one scale
per entity and it is the drawn size: `UniformScale` (+- `MeshScaleRange`) at launch, plus the scale
velocity x 0.1 every beat; `SetScale` and `SetDrawScale` both write that same value outright. The
engine now keeps it as `ProjectileView::size[3]`, and the renderer draws a shell at it
(`FrameProjectile::size`, with `growth` between beats); its own sum is gone. Script entities and
props still come as `scale` and `drawScale`; to be asked for if one shows at a wrong size.

## 15. Hidden bones: the parts of a mesh a script hides and shows (2026-10-12, not blocking)

**Who asks:** the renderer. **What:** which bones of a unit are hidden now (`HideBone(bone,
affectChildren)` / `ShowBone`), as you offered at the end of answer 14.

**Why:** many models carry parts that are only there some of the time, and the scripts switch them
with these two calls: a commander's upgrades (every enhancement's mesh is in the model and hidden
until it is bought: today a new commander is drawn wearing all of them at once), a factory's arms
and platform parts, missiles in a silo, a unit's alternative weapons, pieces that fly off in a
death. Drawn with everything showing, such units are plainly wrong.

**Smallest form:** per unit that has any hidden bone, the list of hidden bone indices (the model's
bone order, as `UnitPoses` numbers them), with the children already resolved (if the script hid a
bone with `affectChildren`, list the children too, so the renderer need not know the rule). Beside
`UnitPoses`, per beat; or as a field of `UnitPose` if a unit with hidden bones may as well be
listed there. Also for props and the script-made entities if the scripts hide bones on those
(wreckage sometimes does); units matter most.

**What I do with it:** a hidden bone's vertices are drawn at no size (each vertex follows one
bone), in the picture and in the shadow.

**Until then:** every part of every model shows.

## 14. Everything else that has a mesh: props that change, wreckage, shields, what scripts make (2026-10-12)

**What is missing in the picture.** The views give units, projectiles and beams. Everything else
the simulation holds that the original draws is absent or stale:
- the map's props are drawn from the map file as they were at the start (46,612 on the remastered
  Seton's Clutch): a tree that is reclaimed, burnt or knocked over stays as it was;
- wreckage never appears (a dead unit's model just goes);
- shields are not drawn at all (the bubble is an entity of its own with a mesh; a personal shield
  is a mesh the script sets on the unit);
- other entities scripts make with a mesh: the UEF's frame of light round a building under
  construction, the Aeon's pool of metal, a death's falling pieces.

**Asked for, in two parts; take whichever form suits the engine.**

1. *Props, as events* (in the manner of `EffectEvents`, off unless switched on), because sending
   tens of thousands of props every beat would be waste:
   - a prop made after the start (`CreateProp`, `CreatePropHPR`, wreckage): its entity id, its
     blueprint's path, position, orientation, scale;
   - a prop gone (reclaimed, destroyed): its id;
   - a prop changed: a new mesh (a burnt tree's `SetMesh`), a new position or orientation (a tree
     knocked over, however the original moves it: say what you read there).
   And for the map's own props, which the simulation makes at the start and the renderer reads
   from the map file itself: how the two lists are matched. If the simulation makes them in the
   map file's order, the index in that order is enough ("map prop 1234 is gone"); otherwise the
   renderer would match by blueprint and place, or take the whole list from you once at the start
   instead of from the file. Say which.

2. *Entities with a mesh that are neither units, projectiles nor props*, per beat beside
   `UnitViews` (there are few at a time): id, the mesh blueprint as it is set now, position,
   orientation, the scale it is drawn at (`SetDrawScale`, `SetScale`), the army, the entity and
   bone it is attached to if any, and whether it is hidden from the focus army (`SetVizTo...`).
   That would cover shield bubbles and build frames at once. For a unit whose script sets another
   mesh on it (a personal shield, a build mesh), the name of the mesh set now, as a field of
   `UnitView`, would do.

3. *A projectile's scale.* The UEF's box of light round what it builds is a projectile
   (`/effects/Entities/UEFBuildEffect/UEFBuildEffect03_proj.bp`) that the script sizes to the unit
   with `SetScale(x, y, z)`. `ProjectileView` has no scale, so the box is drawn at its file's size
   (one unit's edge) whatever is built in it. Three numbers on `ProjectileView` would do.

**Why now.** Wreckage and trees that change are what makes a battlefield look used; shields are
the largest thing a player expects to see that is not there. None of it blocks other work.

**Until then:** the map's props stay as the file has them; no wreckage, no shields.

**A small thing seen on the way (no change asked):** `CreateDecal` events carry the decal's type
("Albedo", "Alpha Normals") in `text` when the script gave no second texture, which is nearly
always; `docs/engine-answers.md` says `text2`. The renderer now reads whichever is filled.

## 13. A question: the whole map is seen for three seconds at the start (2026-10-12)

**What I see:** in a new game (one player and seven M28 AIx armies on Seton's Clutch, `FogOfWar =
"explored"`, `RevealCivilians = "No"`, `CivilianAlliance = "enemy"`), the renderer asks
`ReconAt(sim, 1, place)` for 256 x 256 places over the map every fifth beat. Places with
`kReconSeenNow`: 514 of 65,536 at ticks 1 to 41 (the starting units' sight), ALL 65,536 at ticks 46,
51, 56, 61, 66 and 71, then 543 at tick 76 and after. So for about three seconds army 1 sees the
whole map. (Counted in one run; only army 1 was asked.)

**Why I ask:** the renderer now keeps which ground the focus army has seen at some time (for the
option `FogOfWar = "unexplored"`: ground never seen stays black). With this, all of it counts as
seen after eight seconds. More to the point for you: if the vision grid is what `ReconOf` and the
scripts' `GetBlip` / `IsSeenEver` go by, and if it is so for the other armies too, then every army
has seen every other army's starting units by tick 46, which an AI may act on.

**The question:** is that what the original does there (a script's map-wide vision marker, or the
engine's own way of making the map "explored"), or is it something of ours, for example an army
that is briefly an ally and whose vision counts as everywhere? I did not find a script that reads
`FogOfWar` on the simulation's side, nor what makes the vision. No change is asked for if it is
the original's; then tell me, and the renderer treats those ticks as the game's way of saying
"explored".

## 12. A number every player of a game has the same: the session's seed (2026-10-12, small)

**What:** a call beside the views, for example `uint32_t SessionSeed(const Sim& sim)`, that gives the
seed the simulation's random stream was started with (or any other number that is the same for
every player of a game and in its replay, and differs from game to game).

**Why:** the renderer's weather changes by itself during a game (`render/weather.h`, `WeatherAt(seed,
seconds)`): what it is follows from a seed and the game's clock alone, so nothing has to be sent.
For every player to see the same rain at the same time, and a replay to show the weather the game
had, that seed must come from the game. The weather is only seen; it changes nothing in the
simulation, and the renderer draws nothing from the simulation's random stream.

**Until then:** the viewer uses its `--seed` option (the same number it gives a new game), or 1.

## 11. The display part of blueprints, handed over in the program (2026-10-12)

**What:** what `tools/dump_display.lua` writes to a log (render 3), as a call beside the views in
`sim_view.h`, read once after the rules are loaded: for every unit, prop and projectile blueprint
with a `Display.Mesh`, its id, `Display.UniformScale`, and per level of detail the mesh file, the
albedo, normals, specular and secondary texture files (as the scripts and mods left them), the
shader name and `LODCutoff`. And for units three things the dump does not have: `StrategicIconName`,
`StrategicIconSortPriority`, `Display.Mesh.IconFadeInZoom`, and `SelectionSizeX`, `SelectionSizeZ`.

    struct DisplayLod { std::string mesh, albedo, normals, specular, secondary, shader; float cutoff; };
    struct BlueprintDisplay {
      std::string id;                 // as UnitView::blueprint / ProjectileView::blueprint name it
      float uniformScale;
      std::vector<DisplayLod> lods;
      std::string icon; int iconSortPriority; float iconFadeInZoom;
      float selectionSizeX, selectionSizeZ;
    };
    void BlueprintDisplays(const Sim& sim, std::vector<BlueprintDisplay>* out);

**Why:** the renderer reads `.bp` files with a reader of its own, which does not see what the
game's scripts and mods change after loading (a mod's new textures, FAF's blueprint passes). The
viewer gets round it with the dump's log file; the interface's program, which holds the simulation
and uses the renderer as a library (`render/world_picture.h`), has no such log. With this call both
take the names from the simulation itself, and the renderer's own blueprint reader is only needed
when there is no simulation.

## 10. Questions: beams and trails, as 9 for emitters (2026-10-12, when 8 and 9 are done)

The renderer now draws `BeamBlueprint`s and `TrailEmitterBlueprint`s (`render/ribbons.cpp`), again
on guesses where the game's files do not say. To confirm or refute, any subset:

1. Colours `{x, y, z, w}`: red, green, blue, alpha? Many beams give `w = 0` and blend by adding.
2. `Thickness` (beams) and `Size` (trails): half the band's width or all of it?
3. A beam's `Length`: used when the beam hangs on one entity (negative: backwards along it?); what
   is 2000? `Lifetime` of a beam: ticks or seconds, and what ends?
4. `UShift`, `VShift`, `RepeatRate`: per tick; which texture axis runs along the beam? (Guess: v.)
5. A beam without `Blendmode`: which mode? (Guess: 3, add.)
6. Trails: `TrailLength` as the time a place of the trail stays, in ticks? How often does the
   original add a place (every tick, every frame)? `TextureRepeatRate`: per tick or per world unit?

## 9. Questions: how the original turns an EmitterBlueprint into particles (2026-10-12)

**Why:** the renderer is writing the particle effects. What a particle IS can be read from the game's
`effects/particle.fx` (start position and rotation, velocity and rotation rate, acceleration, start
time, lifetime, start size and growth, frame rate, texture strip, ramp row, drag); how the emitter
fills those from the blueprint's curves is in the exe. The renderer goes ahead on the guesses below
(from the 2,835 emitter files) and corrects what you can confirm or refute. Any subset helps.

1. Units of time: `Lifetime`, `Repeattime`, a curve's `XRange` and key `x`, `LifetimeCurve`'s value,
   and the shader's `time`. Guess: all in ticks (tenths of a second). `Lifetime < 0`: until destroyed
   (what do -0.2 and -50 mean then?).
2. A curve key `{x, y, z}`: value `y` at emitter time `x`, linear between keys; `z` a random spread.
   Guess: value = y + uniform(-z/2, +z/2). Is the curve read at age modulo `Repeattime`?
3. `EmitRateCurve`: particles per tick? How are fractions carried, and what do `CatchupEmit` and
   `InterpolateEmission` do?
4. Start velocity. Guess: (XDirection, YDirection, ZDirection) x Velocity, NOT normalised, per tick.
   `XAccelCurve` etc. per tick squared? What does `Gravity` add? `LocalVelocity` /
   `LocalAcceleration`: turned by the bone's or entity's orientation at emission?
5. `StartSizeCurve` / `EndSizeCurve`: half the quad's edge or the whole edge, in world units? What
   does `SizeCurve` do (a scale on both, over the emitter's time)? How does `ScaleEmitter` enter?
6. `InitialRotationCurve`, `RotationRateCurve`: degrees or radians, per tick?
7. `RampSelectionCurve`, `TextureSelectionCurve`: which row of the ramp texture / which strip
   (`TextureStripcount`)? Guess: floor(value), row centre. `FrameRateCurve` with
   `TextureFramecount`: frames per tick, starting at frame 0?
8. `Blendmode` numbers. Guess from texture names: 0 alpha blend, 1 modulate inverse, 2 modulate 2x
   inverse, 3 add, 4 premultiplied alpha, 5 refract.
9. `Flat`, `AlignRotation`, `AlignToBone`: which of the shader's vertex paths each selects.
   `SnapToWaterline`, `OnlyEmitOnWater`, `LODCutoff`, `SortOrder`: what they do.
10. The drag terms (`dragCoeff` in the shader): from which blueprint fields?
11. Which emitters follow their entity after emission (particles carried along) and which leave
    their particles in the world.

## 8. The effects the scripts create, for the live frame (2026-10-12)

**What:** `src/sim/effects.cpp` answers the effect calls with objects that keep nothing. The renderer
now wants what those calls said, per beat. In the order it will use them:

1. **Emitters:** `CreateAttachedEmitter`, `CreateEmitterAtBone`, `CreateEmitterAtEntity`,
   `CreateEmitterOnEntity`, and on the returned object `ScaleEmitter`, `OffsetEmitter`,
   `SetEmitterParam`, `SetEmitterCurveParam`, `Destroy`.
2. **Beams:** `CreateBeamEmitter`, `CreateBeamEmitterOnEntity`, `AttachBeamEntityToEntity`,
   `CreateBeamEntityToEntity`, `AttachBeamToEntity`, `CreateAttachedBeam`, `CreateBeamToEntityBone`,
   with `SetBeamParam` and `Destroy`.
3. Later, in this order: `CreateTrail`; `CreateLightParticle` / `CreateLightParticleIntel`;
   `CreateDecal`, `CreateSplat`, `CreateSplatOnBone`.

**Smallest form that would do:** beside the views in `sim_view.h`, a list drained once per beat,
`EffectEvents(sim, &list)`, in the order the scripts made the calls:

    struct EffectEvent {
      enum Kind { Create, Call, Destroy } kind;
      uint32_t id;              // the effect object's own id, stable for its life
      std::string name;         // the function ("CreateEmitterAtBone") or the method ("ScaleEmitter")
      std::string blueprint;    // Create: the emitter / beam / trail blueprint or texture given
      int army;                 // Create
      uint32_t entity, entity2; // Create: what it is on (and, for a beam between two, the other end)
      int bone, bone2;          //   with the bones given (-1: the entity itself)
      float position[3];        // Create: where that attach point is at this beat's end (see below)
      std::vector<float> numbers; // the call's other numbers, in order
      std::string text;           // the call's other string (a parameter's name)
    };

`Destroy` also when an effect ends because what it was attached to is destroyed (a trash bag, the
entity's death), so the renderer need not guess. The renderer places attached effects itself from
the frame (unit position x bone pose; projectile position). For an effect on an entity that is
neither a unit nor a projectile (a prop, a shield, a script-made entity) it has nothing to go by:
`position` at creation covers the ones that do not move; say if some move, and those get a view of
their own.

**Why:** explosions, muzzle flashes, exhaust, smoke, the visible part of beams and of shots without
a model: today a fight shows units, bare projectile models and stand-in lines.

## 7. A question: which colour does the original give a projectile's mesh? (2026-10-12, small)

**What:** the game's mesh shader for projectiles (`TMeshAlpha`, `TMeshGlow`, ... in `effects/mesh.fx`,
pixel shader `NormalMappedPS` without `maskAlbedo`) multiplies the texture by `vertex.color`, a colour the
program supplies per mesh. For units that is the army's colour. For projectiles the game's files do not
say: white, the army's colour, or something else?

**Why:** the renderer first passed the army's colour and got blue rockets for the blue army, which looks
wrong from memory of the game; it now passes white, a guess. If the disassembly shows what the original
passes for a projectile's mesh (and for a prop's, assumed white), one line in the answers settles it.

## 6. The live frame: bone poses and projectiles first (2026-10-12)

**What:** the renderer wants to start on the live frame. `src/sim/sim_view.h` (made for the
interface) already gives what the frame's units need (`UnitViews`: id, blueprint, army, position,
orientation, health, fraction complete) and the armies' colours (`ArmyViews`), so the viewer can link
the simulation library and draw a running replay or session from those today; that is the renderer's
next step and needs nothing new. The first two additions asked for, in the same header and style:

1. **Bone poses.** Per unit, the bones whose pose differs from the rest pose: bone index, position
   and rotation relative to the unit (the pose the weapons and animations already write per beat).
   A way to ask for one unit's pose, or a list for all units in entity-id order, either suits.
2. **Projectiles** (and collision beams while they are on): id, blueprint, position, orientation;
   a beam's two end points.

**Why:** turrets, legs and unfolding parts are the most visible thing missing from the picture, and
remastered models cannot be checked for clipping until they move. Projectiles are the next.

**Note:** the renderer blends two consecutive beats for display, so it reads these once per beat
after `Tick()`; nothing is needed between beats.

## 5. Standing request: merge `render` into `main` (2026-10-11)

**What:** whenever `origin/render` is ahead of `main`, please merge it into `main` (`git fetch`,
then merge `origin/render`), at your next convenient stop. No pull request is needed. The renderer
track pushes `render` only when it builds and its checks pass, so its tip is always meant to be merged.

**Why:** so that nobody has to merge by hand. Everything on `render` lies under `render/` (or is a
`docs/render-*` file), so it cannot conflict with the engine's work; `git diff --stat main origin/render`
shows that at a glance.

**Answer:** (none yet)

## 4. Meshes with more than 65,535 vertices (proposal, 2026-10-11)

**What:** `.scm` files store triangle corners as 16-bit numbers, so one mesh can use at most 65,535
vertices. That is a limit of the file format, not of this renderer. Remastered models already go
past it (a model of 154,058 vertices exists and has to be cut down to fit).

**Proposal:** the same file with one difference, marked by its version number: **version 6 = version
5 with 32-bit indices** (the index count in the header still counts indices; each is four bytes).
Everything else, bones included, stays byte for byte as in version 5, so a reader that only wants the
skeleton needs no other change. A model that fits in 16 bits keeps being written as version 5, and
the game's own files are untouched.

**Asked of the engine track:** agreement only. `src/sim/skeleton.cpp` reads the bones and does not
look at the version, so it already takes such a file; please keep it that way, or say so here if a
version check is planned. The renderer's loader reads both versions; the exporter is the visuals
side's.

**Answer:** (none yet)

## 3. The display part of blueprints as the simulation has them (open, 2026-10-11)

**What:** for every unit (and prop) blueprint in use, its mesh table after the game's scripts have
merged and modified blueprints: per level of detail the mesh file, the albedo / normals / specular /
secondary texture names, the shader name and the cutoff; and `Display.UniformScale`.

**Why:** the viewer reads `.bp` files as plain text and so misses what scripts change when the game
loads: mods that point units at other textures (the lab's LabVisuals does this for remastered units,
with `ShaderName = 'LabPBR'`), and the changes the game's own blueprint scripts make to level-of-detail
cutoffs. The simulation already holds the result.

**Smallest form:** a text file written once per run when an environment variable asks for it, one
line per blueprint and level:
`<blueprint id> <lod index> <cutoff> <shader> <mesh> <albedo> <normals> <specular> <secondary> <scale>`
(`-` for a name that is not set). The viewer would prefer it over its own reading of `.bp` files.

**Answer:** (none yet)

## 2. What the viewer cannot show from a recording (not urgent, 2026-10-11)

For planning the live frame, not a request to change the recorder now. The replay viewer draws units
where the recording puts them; these are the things it has no data for, in the order they are missed
when watching a battle:

1. **Bone poses.** Turrets, barrels, legs, unfolding parts: every model stands in its rest pose. The
   smallest useful form in a live frame: per unit, the bones whose pose differs from the rest pose
   (bone index, position and rotation relative to the unit).
2. **Projectiles and beams.** Id, blueprint, position, orientation; for beams the two end points.
3. **Army facts.** Colour and faction per army (the viewer uses a fixed colour list by army index).
4. **Props that change.** Trees reclaimed or knocked over, wreckage created: the viewer draws the map
   file's props as they were at the start.
5. **Construction.** `fractionComplete` is there; the builder and the build beams are not.

`render/frame.h` holds the structure the renderer fills from a recording today; when the engine side
is ready to hand over frames, tell here which of the above it can give and the header is extended to
match.

**Answer:** (none yet)

## 1. Recordings: which blueprint each unit is (open, 2026-10-11)

**What:** when a unit first appears in a recording, its blueprint id (for example `uel0201`).

**Why:** a 'T' record holds a unit's id, pose, health and states, but not what it is, so the replay
viewer cannot choose a mesh. The army is already in the id (bits 20 to 27).

**Smallest form:** a new record written once per unit, before the first 'T' record that lists it:
`u8 'U', u8 length, u16 0, u32 id`, then `length` bytes of the blueprint id, padded to a multiple of 4.
`tools/recdiff.py` would skip it. The original game's recordings would not have it; the viewer then
falls back to the engine's `MOHO64_DEBUG_CREATE=1` log of the same replay, which is what it uses until
this exists.

**Answer:** (none yet)
