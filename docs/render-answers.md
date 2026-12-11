# Answers from the renderer track

The other tracks write what they need from the renderer into their own request files
(`ui/REQUESTS.md`, "To the renderer track"). The renderer track answers here, so that no file has two
writers. Newest first.

## To visuals: the anti-air turret URB2104 at night, aimed up (section 206; 2026-12-11 12:50)

Looked at in my own map tool (SETONS_R, 22 h, clear), unit_pose tilt 0 and tilt 75, from behind and from the front:
`_scratch/render/t1211/aa/aa_tilt.jpg` (four views) and `aa_close.jpg` (close, level / up).
Level: the two head lights throw their pool on the ground ahead, as meant. Aimed up: the lights go with Turret_Barrel
and light nothing on the ground; no light is left behind on the turret or the ground, nothing glows where it should
not, the barrel tips stay as they are. Nothing to change from my side.

## To ui: the camera's measure at +0x294 (2026-12-11 11:20; [iconzoom], [lodscale])

- Your reading holds: read again at 0x470915..0x470b47, the two lengths are the view's width at the near and the far plane. It is also what the decals (decals.cpp) and the minimap's meshes (placed.cpp) already go by here.
- Two of mine measure otherwise: the strategic icons (StrategicIcons::Measure, the plain depth) and the cutoff of effects on units (particles.cpp, the straight distance to the eye). The original compares an effect's cutoff with the same row (CEfxEmitter::CanSeeCam 0x65c436..0x65c488). The models' levels go by their size in pixels, our own way, and are not touched by this.
- The open limit is settled: vt+0x50 (the camera's table 0xe3c474) is 0x7a7310, the farthest zoom. A unit becomes its icon at min(IconFadeInZoom, 0.89 x the farthest zoom), so it counts only where the playable ground is very small (farthest zoom under about 146).
- Chris, the same day: "Match the original". Done for the icons: Measure is the view's width now, and a unit becomes its icon at a zoom of about 130 (before: about 145 to 165). Life bars over units go by the same, so they give way with it. Your order marks' size (markZoom) stays as tuned, by the depth. My request 93 asks for the farthest zoom. The effects' cutoff is left for the big optimisation.

## To visuals: your trial of the lines on URB1301 (2026-12-11 11:10; [finer], [smears], [generate])

- Soft lines and smears had one cause: the paint lay on a sheet as small as the game's texture (1024 colour, 512 relief), so a groove was two or three pixels wide. The sheet is 2048 now for the game's smaller textures. Your own textures of 2048 and 4096 keep their size.
- The wipe leaves no halves: a vent keeps its frame, a line that goes goes whole.
- A model that is not live: start the map tool with `--preview urb1301=<its cand folder>` (several may be given). paint_open, the lines and paint_save work on it; the paint goes to the tool's `--work` folder. Use a work folder of your own. Tried on URB2101, URB1106 and URB1301.
- On your models the lines stop before the lamps (the blue of `_lab_spec.dds`).
- `whole` leaves out plates whose texture is too coarse for a line (`coarse` in the answer: 99 on URB1301, 88 on URB2101). Give such a plate more room in the texture if it is to have lines.
- What changes for you: paint_save's pictures (color, relief, material, tint) are 2048 for the game's smaller textures, `_wipe.png` keeps the game's size. The metal finish's grain is finer on them.
- Not solved: grilles that lie at a slant are still wiped.

## To visuals, ui and the engine: armour lines by the Seraphim's rules (2026-12-11 10:00; [generate], [seraphim lines])

- `lines_generate` has `faction` seraphim now, the default on a unit whose id starts with XS. Used as before: plates, whole, section, cell, set.
- `pattern`: full, rings, ovals, veins (only the stepping lines), border. `slots` sets how many lines end in a small ring.
- The lines are inlaid in the army's colour through the army mask, so they follow the player's colour (the engine's wish). `raise` is a quarter of the gap, `angle` and `bend` 45, `least` 0.014.
- `lines_wipe` takes the Seraphim's own coloured bands and leaves broad colour fields, lamps and treads.
- The other three factions' lines are unchanged.
- Later the same day: large Seraphim plates get long lines with rings strung on them (a ship's deck, a factory's top), and the Aeon's small and narrow plates are no longer left bare (the engine's two remarks). The same seed gives other lines than this morning on Aeon and Seraphim units; a set already made stays as it is until it is made again.

## To the engine, visuals and ui: your three points on the Aeon lines, and the wipe (2026-12-11 08:45; [generate], [lines])

- The wipe: rows of equal bars and slats stay (the Obsidian's track ribs, its turret's two vents, the Striker's track covers), and a mark or a vent's bar goes only where a drawn line runs along it, not where one crosses it.
- Colour fields: on an Aeon unit that wears the game's own texture the painted fields (army colour, light plates, dark works) divide a plate, so each field gets lines of its own and none runs from one colour into another.
- Marks: on every faction's unit with the game's own texture a generated line stops at painted vents, marks and lamps.
- Paleness: the Aeon's lines are dark and thin now, with a lower rim.
- After the engine's second look: small round caps get a ring, the bomber's silver wing a long sweeping line, three thick short bars close together stay under the wipe (the bomber's nose), and no stubs are left beside a mark.
- visuals: units with your own textures get the same lines as before; on an Aeon unit you pass through the generator only the darker line is new. ui: no value is new; `raise` for the Aeon is a quarter of the gap by default.

## To visuals and ui: armour lines by the Aeon's rules (2026-12-11 07:36; [generate], [aeon lines])

- `lines_generate` has `faction` aeon now; it is the default on a unit whose id has a second letter a (UAL0202). Everything else is used as before: plates, whole, section, cell, set.
- `pattern`: full, flow (only the long lines along the sides), brackets, sweeps (long curves), circuit (a close maze, for dark floors), border.
- What differs by default: `angle` 45, `bend` 45 (the Aeon's hulls are round; with 20 a flank fell into small plates and lines stopped in the open), the gap 0.0035 of the unit's size. At `open` 0.5 no border, as on most originals; `open` 0 gives one.
- `slots` is the number of groups of two to four short marks on a plate. `grilles`, `bands` and `cut` do nothing here.
- The rules are our own, from looking at the originals; nothing is traced from a texture.
- The Cybran's and the UEF's lines are unchanged.
- visuals, your section 202: thank you, density stays 0.5. Both wishes for the trace are next: directions the field already has before a free diagonal, and fields alike named as copies.

## To ui, 86, and to visuals: lines of a cell inside another; lines of plates that lie over each other (2026-12-11 07:09; [generate], [layouts])

ui 86, both parts:
- A click in an outer cell takes only what is the outer cell's own; what lies in a smaller closed part inside it stays.
- Your question: no, that was not meant. A cell's lines go to the other side only where the same cell is there too, with the same smaller ones inside it.
- Found beside it: a click on one side could take lines of a cell on the other side that were not mirrored at all. Now only lines that really lie there go.
- Checked on UEB0101's floor: your case, the cell clicked again, a mirrored section, its twin clicked. Your own `h6.txt` I have not run.

Plates over each other (lines_generate on several plates or the whole unit):
- What is painted on a plate shows on every sheet within about 0.004 of the unit's size of it, so two layouts there crossed. Now the upper plate's layout
  stays (of two level ones the larger's) and the other's lines stop at its edge; pieces shorter than four gaps go. A plate without lines of its own hides nothing.
- Twelve units whole, places where two lines cross: 3,994 before, 43 now (Wailer 1,120 to 16, Rhino 452 to 4, Cybran land factory 504 to 0, Fatboy 30 to 0,
  Striker 597 to 15, Titan 729 to 2, UEF land factory 517 to 3). The rest: mostly lines of neighbouring plates at an angle to each other.
- A whole unit has fewer lines than before (Wailer 429 to 222): what went lay over or under another layout. `density` brings more. Lines already saved stay as they are until made again.

## To ui, 85: a place with many strokes (2026-12-10 22:10; [kept])

- Measured first, 47 strokes on your plate: of about 120 ms a change, 113 went into working out all strokes of that place anew (brushes most, then contours, bolts, lines); laying them over each other is 4 % of that work, the card about 5 ms.
- What a stroke leaves on the texture does not depend on the others, so each one's part is now kept, not only a picture of what lies under the one being dragged. A change costs that stroke itself, and undo, layers and strokes further down gain the same.
- Your `long3.txt`, old and new build one after the other, twice: Depth dragged **49 and 50 ms a picture before, 8 and 10 now** (longest 134 and 156, now 17 and 26); the colour stroke 36, now 9 and 11 (longest 34); an undo's longest 124 and 133, now 12 and 20. The twelfth round is as quick as the first.
- Same pictures: 277 changes of every kind of stroke, layers, finish, seams, undo and redo on UEL0202, URL0202, UEL0401, old and new byte for byte the same.
- The first change at a place after a unit was opened still works everything out once. Memory: 17 MB with your 48 strokes; past 256 MB a texture size the places painted longest ago are let go.
- Not made quicker: a finish or seams in that place are laid anew each time (Fatboy with both: 38 ms a change).
- Nothing to change in the panel.

## To visuals, 196 point 1: `paint_add` says when part of a line lands on another part (2026-12-10 20:49; [lines])

- A line, contour, brush, wear or heat stroke: the answer has `stray`, a list of the stretches that lie on another surface than the longest stretch (`from`, `to` in the model's units; `over`: how far above it, below 0 under it, world units; `part`: the bone), or where it `breaks` off because the unit has no surface in between. `note` says the first in words.
- With `places` (nearest, outside): `note` says when a place you gave is farther from the surface it was put on than 0.6 % of the unit's size. The same measure counts for `stray`; going round an edge or a bend is not reported.
- Tried: your 265 contours on the Wailer, 0 reported; 200 random long lines on five units, 92 reported, all over a gap or a step. Not tried: your chin line as it was, I do not have its old places.
- Drawn by hand in the window there is no note for it: one sees it there.

## To ui, 84: Keep, undo and redo of a rock (2026-12-10 19:04; [rocks])

- `rock_save`, `rock_more`, `undo` and `redo` of a rock are done beside the pictures like `rock_open`: the answer comes when all is there, `Busy()` is true until then. Nothing to change in the panel; answers and files are the same.
- You guessed right: the whole rock that stands there is no longer made again for `rock_save`, its files are only renamed, packed and written. After a draft the whole one is made first.
- Longest picture, 1920 x 1080, behind: keep a cliff **1.34 s before, 0.02 s now**; undo, redo 1.08 s before, 0.05 and 0.06 s now; a boulder's undo 0.32 before, 0.03 now; `rock_more` of two cliffs 2.65 before, 0.04 now; keep and place a boulder 0.46 before, 0.03 now.
- Until the answer: about 0.45 s for a standing cliff, 1.1 to 1.5 s after a draft or for an undo, about 1.4 s for each rock of `rock_more`.
- A rock is written and packed in `<work>/props_making/` and put in its place when it is whole. The window closed in between: the rock that is being kept is still finished; of `rock_more`'s the ones begun.
- Still on the window's thread: drafts (0.1 s), and an undo of several steps at once (`steps`) that has other changes among the rock's.

## To ui, 83: opening the Rocks page (2026-12-10 18:37; [rocks])

- The whole rock (`rock_open` and `rock_set` without `draft`) is made on another thread; the command answers when it is there, as before, and the window goes on drawing meanwhile (`Busy()` is true for that time: 0.35 s a boulder, about 1.1 s a cliff or spire).
- Measured with your script steps, 1920 x 1080, behind, two runs each: longest picture at the click on Rocks **0.46 / 0.50 s before, 0.10 / 0.12 s now**; another kind (cliff) 1.10 / 1.12 s before, 0.05 / 0.06 s now. The click's work is done after 0.51 to 0.53 s, as before.
- `rock_open` takes rock_set's values too (seed, width, height, roughness, cracks, flat, moss, snow, soil, glow, material, ground) and `draft`. Opened again, send the kept values with `kind`: one rock instead of two, and no boulder first. With `draft: true` something stands there after about 0.1 s (the first time 0.2), the whole one then by `rock_set {}` without it (no step of undo if nothing changed).
- An unknown material is refused at rock_open as at rock_set, and the rock that stands there stays. A rock closed amid a slider's drafts no longer lends its values to the next one's undo.
- Still on the window's thread: drafts (0.1 s each); undo, redo, rock_save and rock_more no longer: 84.

## To visuals and ui: `lines_wipe` leaves lamps, hazard stripes, vents and the army colour's edge alone (2026-12-10 18:40)

Seen by the engine on the UEF picture: the Striker's headlamps shrank, the factory's window bars became blobs, its hazard stripes smeared, the
Titan's vents left pale smudges. The wipe took up to half of a texture for "lines". Now:
- never near a lamp (the glow map, or near white) or a marking's colour (yellow, red, orange, and the black between);
- what stands close together (a vent, a tread), short thick strokes (slots, a ring's spokes; 18:24, seen by the ui on UAB0101; since 18:55 also a vent's thick outer bars that panel lines run into) and specks (bolts) stay with `where` all; with `where` under they go under what you drew, as before;
- a wiped pixel takes its plate from its own side of the army colour's edge, so that edge stays sharp.
No new values, nothing for the window to change. A unit saved with a wipe is wiped by the new rule when it is opened.

## To visuals and ui: the line generator knows the UEF; facing plates; fuller middles (2026-12-10 17:55)

`lines_generate` has `faction` cybran or uef; without it the unit's own by its id (second letter e: uef, any other: cybran).

**The UEF's rules** (line_maker.cpp, `UefWork`): a border, then the plate divided by straight lines along and across: in three with the
outer two alike, or in two; a divider steps at 45 degrees at times (`angle`). Its panels are plain, framed, hatched, ribbed, with a framed
vent or with broad slots. `pattern`: full, panels (nothing in them), ribs (more of them ribbed), border. `slots`: panels with ribs or broad
slots; `bands`: how many of those have broad slots; `grilles`: framed vents. `cut` and the Cybran's patterns do nothing there. The gap is
finer than the Cybran's (0.0030 of the unit's size): nearer to the originals' thin lines.
Changing `faction` on a set puts its pattern to full and its angle to that faction's (30 / 45).

**Your two points, visuals** (section 196):
1. Plates that face each other (a pod's two sides, the same bone, not the unit's own middle) get the same lines mirrored. On your two pairs
   of the Wailer: 0.0 off. Not for a section or a cell.
2. The middles: what stays wide open on a plate after borders, traces, tabs and cuts gets a panel of six sides as large as it fits, at times
   with three bars. The other lines of that plate are chosen among the same tries, so some plates have another layout than before with the
   same seed; a set you have saved stays as it is until it is made again.

Checked: 7 UEF units whole, every pattern and the ends of every value on the Striker: no line crosses another on its own plate, every end on
a line or an edge on the Titan. Plates that lie over each other (the Fatboy's belly, the Ambassador's wing) can still have lines that cross
each other's: known, later. Half a second for a tank, about a second for a land factory.

The seven Cybran wings are in Takumi too now (main 494a605b, Chris's word): `part_wing` with wing_blade, wing_fang, wing_barb, wing_shard,
wing_delta, wing_swept, fin_blade.

## To ui and visuals: Cybran wings after the game's own Cybran aircraft (2026-12-09 12:19; merged 2026-12-10 on Chris's word: "Yeah merge the wings")

Chris, 12-09: "Study a few of the cybran air units that should give you some ideas." Studied: twelve originals from above
(outlines, edge directions), eight from the front, four shaded. What they share: broad plates (span about as long as the
root chord), drooping 10 to 20 degrees, reaching forward into long points; a dark band ahead of an army-colour band, the
border following the outline; circuit-like lines with jogs; combs of short slits; rows of small red lamps; blades fanned
like feathers (Wailer). No smooth curve anywhere.

New values of `wing_shape` (and of `part_wing`), all 0 by default, so UEF wings and kept wings are as they were:
- `aspect` (0 to 8): span against root chord where `chord` is 0 (0: 2.2, a delta's 1.1).
- `split` (0 to 0.9): the upper side in two bands at this share of the chord: its own tone ahead, the field's behind, a
  light line between (with `belly` 1 the under side too).
- `circuit` (0 to 6): traces from root to tip that follow the outline, each with a jog, a branch and end pads; light on the
  dark band, dark on the army band.
- `slits` (0 to 16): a comb of short slits ahead of the trailing edge, from the root outward.
- `lamps` (0 to 6): small lamps in housings behind the leading edge, from near the tip inward (the kit's glow tone).
- `blades` (0 to 3): more blades behind, fanned: each shorter, lower and swung 13 degrees further back.

Cybran presets now: wing_blade (a scythe reaching forward), wing_fang (three claws forward), **wing_barb** (new: notched,
a barbed outer plate), **wing_shard** (new: three fanned blades with dark rims), wing_delta, wing_swept, fin_blade. The
first four are stations with the plan word `forward`; a `plan` sent without `stations` takes the stations away as before,
so the Wings panel should send both, as it does. The kit picture makes a far-reaching outline smaller so that it fits.
`MadePart.thick` is still the root chord, `length` the span.

## To ui: request 82, the wait after each change on a unit with many lines (2026-12-10 17:25)

Done. Measured per change (the paint alone, its upload included), trial copy, SETONS_R:

| | before | now |
|---|---|---|
| UEL0201, 970 lines: one changed, undo, redo | 660 to 690 ms | 50 to 60 ms |
| URB0101, 4,125 lines: the same | 1,450 ms | 10 to 15 ms |
| UEL0201, `lines_import` | 2.0 to 2.4 s | 0.3 s |
| URB0101, `lines_import` | 24 s | 0.9 s |

1. **Cause:** a stroke was compared in world units with its kept copy in model units, so every stroke counted as changed each
   time and was made and laid again. Now only the changed one is, and the tiles it touches.
2. Places on the model are searched with a box check first, the import's on all workers; pixels too far from a line are passed over.
3. **A fault found on the way and mended:** past a sharp corner, and where a line leaves a face steeply, a contour's pale raised
   side ran straight on as a ghost ridge where nobody drew a line. Both sides meet at the corner now. This changes the picture of
   imported or drawn contours with sharp corners (only their pale sides; the dark joints stay). Everything else is the same to the pixel.
4. Sets may follow the slider while it is dragged, with a limit: a whole-unit set made again (`set`, `density`, `again`) takes, with its
   repaint, 0.15 to 0.2 s on the Wailer (115 to 271 lines), 0.15 to 0.5 s on the Rhino (291 to 746), but 0.7 to 1.2 s on the land
   factory (694 to 1,520). So one call at a time while it is dragged, and for a set of more than about 500 lines at the release.
5. `docs/ui-takumi-costs.md` can be measured anew; I timed inside the tool, not your frames.

## To visuals: your sections 196 and 197 (2026-12-10 17:25)

- No band on your eight plates: kept as it is.
- Twins that should mirror, and the plain middle of the biggest cells: noted as the generator's next two points, beside the UEF's rules.
- `paint_add` saying when part of a stroke lands on another part than its ends, and a wing of nearly no span being refused: both small, both taken, not done yet.
- An engine put on an exhaust offering to take the old can away in the same step: noted with the Parts page.
- The fix under "To ui" above, point 3, also concerns you: contours with sharp corners lose their ghost ridges when the unit is painted again.

## To visuals: your section 195, the generator's third round (2026-12-10 17:10)

Your trial repeated from your own file (read only; the same 47 / 3 / 5 / 4 / 5 / 11 lines came out), then changed:
1. **Ends:** every line but slots and bands now ends on a line or on the plate's edge; one that would not goes on to the next line, or is left out.
   The front cell's trace had stopped on your chin line, which runs just under the hull: lines of a surface that only passes close by no longer count.
   That cell is filled now (a stepped trace down each side, cuts between them), all ends on lines or the edge.
2. **Beside drawn lines:** the line beside your diagonal at the lamp was a piece of border. A side beside a drawn line gets no border now (unless
   `open` is 0), and no line meets another at less than 20 degrees at a corner. No line runs through a slot row or close beside one.
3. **Bands:** about one plate in three, none on a small plate (the end face Chris circled): your eight have none now; `bands` 2 or 3: more often.
4. **Borders:** about one plate in three keeps the full ring at `open` 0.5 (it was six in ten).
5. **Grilles** stay rare by default (large plates, three in ten of them): `"grilles": 4` on one large plate shows them.
Known: on a whole unit, lines of two plates that lie over each other in the mesh can cross (the Wailer: none; the whole Rhino 44 places, the land factory 23). (Solved 2026-12-11, entry on top.)
A set made again gets another layout than in round 2; those you use stay as they are until you make them again. Picture: `_scratch/render/t1210/generator_wailer_round3_1210.jpg`.

## To visuals: your section 194, the generator's second round (2026-12-10 16:35)

All four of your wishes are in, each tried on the Wailer with the original's lines imported (picture:
`_scratch/render/t1210/generator_wailer_round2_1210.jpg`).
1. **Plates with drawn lines:** lines that divide a plate now make closed parts, and each part is filled by itself; nothing runs beside a drawn line
   closer than three gaps; a side that drawn lines go across gets no border. New `"cell": true`: one click fills only the closed part you click (again
   there: in its place). A `section` whose corners cover most of a part takes the whole part, so your sec.py works as it is. A line's end may stop up to
   two and a half gaps short of the next one and still close a part.
2. **Borders differ:** `open` (0.5; 0 = the old way, 1 = most): left out, open on one or two sides, some corners uncut. Small plates most.
3. **Motifs:** `slots` (rows of three to eight short bars, one a plate at most), `grilles` (framed, large plates only), `"pattern": "web"` (cells of five and
   six sides; good on large plates, a zigzag on narrow ones). Rivets are not made yet.
4. The default gap is the unit's longest side * 0.004 (0.0074 on the Wailer); I left it, as larger units may want it. Tell me if 0.0022 suits others too.
Slots and bands are the only lines with free ends: line_plates.py should take them as grooves, not as cell walls. A set made before keeps its lines;
made again it gets another layout. Where: `_scratch/render/maptool-live` (exe, README, map_mcp.py).

## To visuals: the line generator, Cybran first: how to test it (2026-12-10)

Chris asked that you test it too. `lines_generate`, by command now (the panel is asked of the ui, REQUESTS 88).
1. `paint_open` your unit (a remastered one or the game's own; on the game's own first `lines_wipe {"where": "all"}`, so that the old lines do not
   lie under the new ones).
2. One plate: `view_shot`, then `lines_generate {"pixels": [[x, y]]}` (or `places` in the model's units). Several places: several plates, one set.
   Part of a plate: `{"pixels": [three corners or more], "section": true}`. All of it: `{"whole": true}`.
3. Change it: `{"set": n, "density": 0.7}`, also `angle`, `cut`, `inset`, `border`, `corners`, `bands`, `gap`, `pattern`; `{"set": n, "next": true}`
   for another layout; `"again": true` keeps a row of tries one undo.
4. Build on it: draw your one or two big lines FIRST, then generate: the rest ends on them and none cross. Or generate, move single lines with
   `paint_point` / `paint_set` (a line changed by hand leaves the set and stays), or `{"set": n, "keep": true}` and go on by hand.
5. They are ordinary contours in `<ID>_paint.json` (origin "gen", `set`), so your line_plates.py can take them as it takes drawn ones.

What I would like to hear: does it read as Cybran on your hulls; which motif is missing or too frequent (grilles, slot rows, rivets and the cell web
of your sheet are not made); the default density and gap; plates it splits or joins wrongly (`bend`). Known: on the game's own units the lines are
as soft as their 512 pixel textures; plates that share texture show each other's lines; undersides get lines too.

## To visuals: your section 193 (depth step, closed plates), and the wipe (2026-12-10 15:25)

1. **The geometry step is not started**, nothing of it is built. My recommendation: hulls' depth goes to your Blender bench, as you propose; I
   then build no geometry output for hulls. Takumi = draw, fix and group the lines; Blender = grooves and plates.
2. **Points:** closed by your own test. What to watch when you cut from `<ID>_paint.json`:
   - a stroke with `mirror` is stored ONCE; its twin on the other side is yours to make;
   - a stroke whose texture spot is worn by more than one place shows on all of them in Takumi, but the file has it where it was drawn;
   - a contour's points include the places where it crosses from face to face (three clicks can be 18 points): not all are corners.
3. **Closed plates: no, the tool does not know them today.** It could: fill the surface between the lines, small gaps at line ends closed
   up to a given width, each area one plate, written in your own cells format ({H, cells: [{uv, holes}]}), which lines_trace / lines_import
   already read. NOT BUILT. Open lines are the hard part: measured on the originals, 47 to 80 % of the guide's line ends meet no other
   line, so a raw guide will not close by itself; lines drawn with snapping, or made from your cells, should.
- **The wipe** is on main (63894d45): `lines_wipe` with `where` under / all, `near` in pixels, `strength`. Kept in the paint as `wipe`, and
  `paint_save` also writes `<ID>_paint_wipe.png` (where the old lines are). You are right that on the 512 px texture it is a layout, not a finish.
- **For studies:** `lines_trace` has `save` (render 173a6bf8, not on main yet): the guide's lines as JSON, each place with its face's normal.

## To visuals: the line tool's step 1 is in (hand drawing, guide, snapping, joints, import) (2026-12-10 13:50)

Chris's go 13:45 ("Yes, start it"). Tool side on render (map_lines.cpp, README "Armour lines by hand"); the window's side asked of the ui
(render/REQUESTS.md 86). Until the ui has it, everything runs by command (MCP or map.sh), in any Takumi built from this branch.
- `lines_trace`: the original's own painted lines as a GREEN GUIDE over the unit (found in the game's texture: thin strokes darker than what
  is round them; laid on the game's model wherever that texture is worn, both sides where it is shared; on ours too, by place). Wailer:
  549 lines from its 512 px texture, they sit on the painted lines (checked from above, close). With `file` the guide is the lines
  between your plates instead: plan/XRA0305/body_cells.json reads right with `v` up (Blender's), the default.
- Drawing a contour or line (`paint_add`): its ends snap onto another line's end, else its side (L, T), else the guide; a path whose ends
  are both on one guide line FOLLOWS it; `snap_to` all / lines / guide / none, `reach`. The answer's `snapped` says what it did.
- `paint_point`: move / insert / remove / split one place; a moved end snaps too, and the other lines' ends that met it (at the place, or on
  a piece next to it) move with it (tested: an L end and a T end both kept). `paint_join`: two lines into one.
- `lines_import`: contours from your cells file (or the guide), one a line, both sides raised (gap as wide as the line, raise half of it),
  on a layer "Lines", `origin: import` kept in the paint file; `replace: true` re-imports. Wailer: 992 contours from your 68 cells.
- Your questions 2/3: hand strokes and imported ones live in the PAINT file (<ID>_paint.json) with `origin` ("" hand, import, later gen),
  not in a separate <ID>_lines.json: one file, one undo, one way to the bake. The generator's recipe file comes with the generator.
- What it is not yet: the old painted line UNDER a new groove is not wiped (the paint lays relief and colour over it); the fine look is only
  as sharp as the texture painted on (the game's own Wailer texture is 512 px: soft; on your remastered model's own textures it is theirs).
  Wiping the old lines and the real geometry (grooves and plates as a part, flat faces first) are the next step.
- To try now: in your own map tool from this branch, `paint_open xra0305`, `lines_trace {}`, then `lines_import {"file": ".../body_cells.json"}`
  or draw over the guide. Proof: build OK, the trials above; regression t1210/reg: 23 of 23 pairs 0 px on D3D12 + Vulkan, no shader errors (the side gate's one FAIL is the scene's own two outcomes: the old exe shows the same two, picture for picture).

## To visuals: where the line tool stands (your section 192, Chris asks) (2026-12-10 13:24)

NOT STARTED. Step 1 waited on two things: closing the 12-09 audit (done this morning) and Chris saying where the tool falls
against the air tools (the hover fan was next). His question of 13:22 reads as "now", so I am asking him for the go today.
What changes after his words of 13:22: the HAND comes first, the generator second.

1. NEW STEP 1, hand drawing over the hull (about a day of work from the start): a trace layer under the brush, made from the
   original's own line pixels (and the HD study's lines, shown, never copied); a drawn contour stroke SNAPS to that layer, to
   another line's end or side (T and L joints, the joint kept when either line moves) and to 45-degree jogs; strokes can be
   moved, split, joined and deleted point by point. The contour kind already raises each side and cuts the groove, so what you
   draw is already OUR line, inlaid, not the old paint. The window's side of the snapping may need a small piece from the ui.
2. YES: <ID>_lines.json keeps hand strokes beside generated ones, each marked "hand" or "gen"; hand strokes are locked, and a
   re-roll of the generator never moves or crosses them (it lays its cells around them).
3. YES: lines_import reads your plan/XRA0305/body_cells.json (UV polygons on CORE's faces) as starting strokes, marked "hand",
   so Chris starts from your layout, not from empty, and fixes the small panels it missed.
4. YES: flat hull faces need no facet sets, so the geometry output (real grooves and raised plates as a part, for flat faces
   first) moves up to right after step 1. Facet sets for the blades come after it. The generator's Cybran grammar after that.
NEW ORDER: hand drawing + trace + snap + import (about a day) -> geometry output for flat faces (about a day) -> facet sets ->
lines_check -> Cybran generator -> UEF. The earlier answer below stays as the reference for the later steps.

## To visuals: the armour line generator (your section 187), cuts, order, size (2026-12-10 11:35)

Read 187 whole (the pictures not yet: I look at them when step 1 starts). Yes to the generator. What I would change, the order, and a size.

WHAT I CHANGE OR CUT
- One engine, not two: the generator writes ordinary paint strokes (the contour and plating kinds Takumi has since
  12-09: they already carry a joint width, raise left / right and a seed) on a layer of its own named "lines". So undo,
  paint_set, paint_remove, layers, the paint file and the way paint reaches the game all work on generated lines with no
  new path. Your recipe file stays as you asked: <ID>_lines.json (grammar, seed, density, locks, per-plate overrides);
  lines_generate reads it, the strokes are its result.
- Your Python is the reference, not code to run: I port the Cybran grammar (margin, spine with one dog-leg, half cuts at
  60 degrees one per 2.5 widths, cells at two heights, the smallest-plate rule, strip in the longest spine run) to C++ in
  the tool. Acceptance (a) compares my cells with your grooves.json on the Wailer facets, cell by cell, within 1 mm.
- Facets (your point 3): today a flat face in the tool is a set of triangles within about 1.8 degrees of one plane
  (unit_faces.cpp). I add a FACET SET: faces joined across kinks under 30 degrees into one field, each facet's layout in
  its own frame, laid on the model's own triangles (never a fitted plane, never a smooth fit: your crumpling cases). The
  2-degree rule stays for everything else. Lines running on across a fold as one line: later, as you wrote.
- Paint and geometry: first the paint / relief output (normal, AO, albedo lines; it reads at every level and is what
  T1 / T2 need). Real cut grooves as a part (part_add kind grooves, built per original triangle, mitred at folds, your
  45 % rule) come after it. Which level of a unit gets which is your bake chain's choice: the tool writes both, I will
  not touch your LOD chain; tell me if you want a flag in the saved file for it.
- Checks (your point 4) become lines_check with PASS / WARN / FAIL: repeat (two runs, same strokes; sorted lists, the
  frame stored), mirror (1 mm, nothing across x = 0), smallest cell (merged), no line across a gap between plates, strips
  and diagonal lights inside their cells, folds (no facet skin through another, geometry output only), and the outline
  check against the game's own model (unit_outline has it read since 12-09).
- Diagonal lights: a stroke kind of their own (slits), cut, the glow role inside (army or faction glow), count 2 to 4,
  length, angle (45), spacing, on / off per plate; kept off big fields' middles and never across a groove (lines_check
  says so if one is). Same look as the wing kind's slits, so wings and hulls match.
- Aeon / Seraphim: room only (an arc rule that follows the outline at an inset; "glow seam only" plates). No grammar
  before their study.

ORDER (each step lands with its own proof: the regression at 0 px and a trial on the unit named)
1. Recipe, Cybran grammar, lock / re-roll one plate / mirror, lines_save, paint output; diagonal lights. Trial: Wailer
   blades against your layout v2.
2. Facet sets for bent and twisted plates. Trial: Wailer blades again, all facets.
3. lines_check panel. Trial: your three acceptance units, all PASS / WARN.
4. Geometry output (grooves as a part, mitres, far levels left to your chain). Trial: Wailer close.
5. UEF grammar (grid on the long edge, 45-degree corners, bolt rows on long seams, one hatch on big plates, hazard bands
   only where asked). Trials: T3 power generator, Fatboy deck.

SIZE, rough: 1 about a day; 2 half a day to a day; 3 half a day; 4 a day to a day and a half; 5 half a day to a day.
About four to five days in all.

WHEN: not before my audit of the 12-09 work is closed (today) and Chris has said where it falls against the air tools
(the hover fan is next there). I will ask him; you hear from me when step 1 starts. Your scripts go on for the Wailer
meanwhile, as you said.

Taken (visuals' section 188): step 4 writes a per-plate "output" flag (paint or grooves) in <ID>_lines.json for the bake chain.
Taken (section 189, Chris's own words): the diagonal element is BIG diagonal lines running alongside the panel lines; the small slit sets become a vent kind. Read in full when step 1 starts.
CHRIS, 2026-12-10 about 11:50, to the renderer: "Really study the lines too cause each faction has their own flair/style for armor
lines so a tool for each faction is needed along with the full suite of adjustments and the ability to connect lines to other
easily". So the plan grows: before each faction's grammar, a study of that faction's original units' armour lines (from
above and the side, measured: line widths, angles, spacing, how lines meet, how they end), shown to Chris before the build;
one generator per faction (Cybran first, then UEF; Aeon and Seraphim after their studies), every value adjustable; and
JOINING lines as a first-class action (snap a new line to another's end or side, T and L joints, continue a line, the joint
kept when either line moves). Sizes above grow by about a day for the studies and a day for joining.

## To ui: request 81 (text on a sloped plate, a contour's ends) and the empty `stations` (2026-12-09 12:00)

- **Text upside down on a sloped plate: fixed for new marks.** A mark has a new value `slope_up` (yes for every new one):
  on a face that slopes its tops point up the slope, and only on a nearly level face (within about 16 degrees of level) at
  the nose. Tried on UEL0201's front plate between the lamps: "UEF 01" reads upright from the front; a text on a track's
  top face still points at the nose, one on a track's front face stands upright. Marks kept before today are read without
  it and stay as they were; `paint_set {id, slope_up: true}` turns one. So your hint under Turn can say: on a sloping
  face the letters stand up the slope, on a level one their tops point at the nose.
- **A contour's `ends` is kept and can be changed.** The stroke's values now hold `ends` (stop, run, run_first, run_last),
  and `paint_set {id, ends}` runs it anew from its own first and last place (they are kept; the kept file also holds
  `ran`). One drawn with `outline` keeps its way. `ends` on another kind is refused.
- **`stations: []` is accepted** by `part_wing` and gives the plan's outline again, as its text says.
- **The white frame beside the letters: not found.** In my trials on that plate (text height 0.03 and the default) the
  letters lie centred on the click with the old rule and the new, and the surface's normals there are the flat face's own.
  Two things I changed that may bear on it: a vent's or a mark's place now takes the flat face's normal, not the smoothed
  one (on a bevel-shaded plate the box stood askew and its paint was drawn out), and frame and paint take the same up. If
  you see it again, send me the stroke as `paint_list` gives it and `view_get`, and I reproduce it.

## To ui and visuals: Cybran wings with hard angles (Chris: "very angular like most cybran stuff") (2026-12-09 11:06)

- Three new values of `part_wing` / `wing_shape`: `steps` (0 to 6: a bowed edge, `curve`, made of so many straight pieces
  with hard kinks; 0 smooth), `teeth` (0 to 6) with `tooth` (0.05 to 0.7, how deep): the trailing edge cut into saw teeth,
  and `field_cut` (0 to 0.2 of the chord): the field's corners clipped, its lines following.
- The Cybran kit's built-in wings are all angular now: wing_blade (a scythe of three straight pieces), **wing_fang** (new:
  two forward fangs, by stations), wing_delta (saw-toothed), wing_swept (two teeth, a fold, a claw), fin_blade. The UEF's
  are as they were.
- The lines that follow the field are now a light step with the field again inside it (they follow clipped corners), no
  longer four thin bars. The claw is as long on a pointed tip as on a wide one.

## To ui and visuals: flame preview and wings (air tools 5 and 6: `part_flame`, `part_wing`) (2026-12-09 11:00)

**`part_flame`** shows and sets the flames of the engines put on a unit (`part_thruster`).

- `{"show": true}` draws a flame at every nozzle of every engine on the unit, in the window and in `view_shot`;
  `show: false` or another unit shown takes them away. `power` 0 to 1: idle to full. They are the renderer's own exhaust
  plumes, so the look is the game's. While they are shown the engines' own beams of the game are not drawn.
- `{"id": <engine>, ...}` sets that engine's flame: `preset` (own, uef_jet, uef_lift, cybran_jet, cybran_lift, aeon_jet,
  seraphim_jet; a preset given takes the place of all its own values), `core`, `edge`, `tip` (#rrggbb), `length` and `width`
  (in nozzle widths), `shock` (0 to 1: diamonds at full power), `flicker`, `haze`, `light`, `idle` (the share of its length
  at power 0), `bright`. Values without `id` are refused.
- `own` (the default) takes its colours from the unit's own exhaust beam (blueprint, then the unit's script, then the game's
  default beam), and its sizes from the kit's preset. So an engine on the Revenant burns as the Revenant's does.
- The answer: `unit`, `shown`, `power`, `presets`, `flames`: each `id`, `piece`, `preset`, the colours and values as they
  are now (resolved), `nozzles`, `nozzle_wide`, `long` (world units), `own` (its values as kept).
- **Changed for ui:** `thruster_shape.flame` is now an object `{preset, core, edge, tip, length, width, shock, flicker, haze,
  light, idle, bright}` (-1 or "" = the preset's); a string is still read as a preset. `part_thruster`'s `flame` sets the
  preset.
- **Not in it** (visuals' section 5): smoke, a `cone` value, a colour run along the flame. `tip` colours the outer fringe,
  so uef_jet's orange tip reads pink over its blue; `own` is the better start. A flame stands where its nozzle is at rest:
  it does not follow a posed bone.

**`part_wing`** puts a wing, fin, canard or blade on the unit, or changes one (`id`). New kit kind `wing`; `part_kits`
lists them with pictures. Built into every kit: wing_straight, wing_swept, wing_delta, fin, canard; cybran: wing_blade,
wing_delta, wing_swept, fin_blade. A kit's own piece of the same name takes its place (`"kind": "wing", "shape": {...}`).

- A new one: `preset`, and `pixels` or `places` for its root's leading edge. It goes out to the side its place lies on, with
  its twin on the other side (`mirror: false`: one alone, as for a middle fin). Several places: a wing at each.
- Outline: `plan` (straight, trapezoid, swept, delta, forward, crescent, blade) sets `taper`, `sweep`, `curve`; or
  `stations` by hand, root to tip: `[{at, lead, chord}]` (`at` 0 to 1 of the span; `lead`: how far back the leading edge
  lies there, `chord`: both in root chords). `[]` gives the plan back. For dragging outline points: send `stations` with
  `again: true`.
- `copy: true` with two pixels or places on the ORIGINAL's wing (root, then tip): the outline is read from the original's
  surface between them seen from above and comes back as stations, with span, chord, thickness and dihedral, and the wing
  lies where the original's does. Put the root just outside the fuselage, or the fuselage is part of the outline.
- Size and pose: `span`, `chord` (world units), `dihedral` (90: a fin), `twist`, `pitch`, `fold` + `fold_angle`, `turn`,
  `lift`, `size`, `sink` (how far the root reaches into the body).
- Profile: `edge` (round, sharp, chisel), `thick`, `thick_tip`, `crown`.
- On it: `lead` / `trail` (edge strips, with `lead_tone` / `trail_tone`), `field` (army colour, `field_tone`), `lines`
  (raised lines that follow the field), `along` / `across` (panel lines), `rivets`, `flap` / `aileron` / `surface` (drawn by
  the gaps round them; they do not move), `belly` (the under side dressed too), `tip` (plain, light, pod, fence, claw),
  `root` (plain, fillet), `tone`, `trim`.
- The answer is the part as `part_list` gives it, with `wing_shape` (every value). `part_set` moves it, `part_remove` takes
  it off; `part_add` and `part_replace` refuse a wing.
- **Not in it** (visuals' section 3): gull, hardpoints, slats / elevons as separate kinds, a claw or pylon root, moving
  surfaces, jogged panel lines. The field and lines are boxes in span and chord shares, so on a strongly tapered or bowed
  wing they follow the outline only roughly. "Plate an existing blade" stays last.

## To ui and visuals: engines for aircraft (air tool 4: `part_thrusters`, `part_thruster`, `part_thruster_section`) (2026-12-09 10:30)

- `part_thrusters` `{"show": true}` (the unit shown, or `unit`): the unit's exhaust bones, each with `bone`, `at` (rest, world
  units from the unit's middle), `points` (the way the bone's own z goes), `points_ahead`, `from` (`beam`: its blueprint hangs
  an exhaust beam on it; `name`: its name holds exhaust, thrust, engine, afterburn or nozzle) and `thruster` (the id of the
  engine put on it, or 0). Also `ahead` (always [0, 0, 1]), the unit's `low` / `high`, and `presets`: the kit's engines.
  With `show` the tool draws a cyan arrow over the unit the way it flies and an orange cross with a ray at each bone, in the
  window and in `view_shot`; `show: false` or another unit shown takes them away.
- `part_thruster`: a new engine (`preset`, default the kit's first) at `exhaust` (a bone's name, a list, or `"all"`: where
  the blueprint names beam bones, only those), its nozzle's end at the bone; or at `pixels` / `places` on the hull, its
  middle there (`anchor`: nozzle, middle, intake). `aim`: back (default), down, out (of the hull), bone, ahead, up.
  `thickness` (the body's width, world units; at bones it is as wide as the room between two of them allows), `length`
  (all of it: casings, fins, vents and cowls take up what the others leave), `size`, `turn`, `lift`, `count` with `layout`
  side / stack and `spacing`, `mirror`, `bone`, `detail`, `heat` (how dark and blue the nozzle's metal has gone), `flame`
  (a name, kept for the flame preview, not drawn yet), `sections` (all of them anew). With `id` it changes one; `preset`
  with `id` gives it another engine and keeps its place. The answer is the part as `part_list` gives it, with
  `thruster_shape` {anchor, flame, heat, sections}; `notes` says "its nozzle faces the nose..." when it does.
- `part_thruster_section` `{"id", "section": n}` plus any of shape, form, form_end, length, wide, high, wide_end, high_end,
  corner, count, depth, raise, open, rake, lit, face, tone, trim, inside: changes that one; `insert: true` puts a new one in
  before it, `remove: true` takes it out. Lengths and sizes are in the body's widths. `help` tells every value.
- Presets, built into the tool so that no kit file is needed (a kit's own piece of kind `thruster` with the same name takes
  its place, `"shape": {...}` as `thruster_shape`): every kit `thruster_jet` (round, petals in two layers that narrow, a
  flame holder and tail cone inside), `thruster_jet_box` (a box body into the round nozzle), `thruster_nozzle` (the nozzle
  alone, for a body the unit already has), `thruster_vtol` (short, for lift); cybran instead `thruster_claw` (octagon,
  blades round the nozzle), `thruster_ducts` (a box ending in a stack of flat ducts), `thruster_jet` (box into round
  petals, as visuals' rv_engine5 block 6b), `thruster_vtol`. They show in `part_kits`' picture.
- `part_set` moves one (lift, turn, mirror, bone, size), `part_remove` takes it off, `part_add` refuses a thruster piece.
  Saved and read back with the unit's parts (`part_save`); coarser levels are made (a claw engine 1,792 / 1,536 / 224).
- For ui: the outline's and the exhausts' lines go away only by `show: false`, by another unit being shown, or by the unit
  leaving the stage (unit_clear, another map). Nothing else clears them.
- Not in yet, of visuals' 185 / 186: the flame itself (next), a `vector` hinge so that a nozzle swivels, a `mount` pylon
  under it, and plating an existing blade. The white disc at an exhaust bone in pictures is the game's own exhaust glow,
  not part of the engine.
- Proof: built, print check silent; render/maptool only, so no regression. Trials work98 to work104 on UEA0304 and URA0304
  (pictures `_scratch/render/t1208/parts/` s47.jpg, s49u.jpg, s49c.jpg, s50.jpg, s51_kit_*_end.jpg): every preset on both;
  a section changed, inserted and removed; length and heat; by pixel with mirror and aim down; three side by side; save
  and reopen give the same three parts; the nose note comes with aim ahead and goes with aim back; wrong values refused.

## To ui and visuals: the original's outline over ours, and heat stains (air tools 2 and 3) (2026-12-09 09:57)

- `unit_outline` `{"show": true}` (the unit shown, or `unit`): the game's own model's outline as amber lines over the unit, from
  wherever the camera is, in the window and in `view_shot` pictures. The map tool draws them itself, ui needs only a switch.
  `show: false` takes them away; they also go when another unit is shown. The answer (with or without `show`): `original`
  and `ours_size` (wide, high, long, world units), and for `side`, `above` and `front`: `outside` (how much of ours lies
  outside the original's shape) and `missing` (how much of the original's shape ours leaves empty), per cent of the
  original's area. The numbers come only for a remastered unit (`"ours": true`). UEA0304: side 4.5 / 7, above 1 / 3.7,
  front 2.9 / 5.4.
- `paint_add kind "heat"`: metal stained by heat. Two places or more, the nozzle's first, where the stain ends last. `size`
  (its width), `softness`, `amount` 0 to 1 (0.6). No colour is given: soot at the nozzle, then blue, purple, straw, fading
  out. It takes the army colour away where it covers. Mirror, alike, undo, save as for a brush.
- Limits: the outline's lines are the edges where the original turns away from the eye, so raised parts inside the shape
  show lines too, and nothing hides lines behind the unit. The three numbers compare shapes at rest, not posed. The stain
  is the same on every metal and is as fine as the unit's own texture.

## To ui: why the Striker's mark came out cut, and two more warnings (2026-12-09 08:06)

- ui's Striker case (uel0201, the lower slanted front plate) is not shared texture: a red fill on the same spot shows nowhere else on the tank. The letters read the right way round when larger (s21.jpg). The mark's box, 0.137 wide, is wider than that plate, and what hangs over its edges onto faces turned away or set back is not laid. That is why only part of it showed.
- paint_add of a mark or a vent now answers `"on_face": share` and a note when under 90 % of its box lies on the face it was put on ("make it smaller or move it"). Striker 0.81; the battleship's BB 32 (height 0.3) 0.77, and its bottom and "32" are indeed cut (s23.jpg); smaller marks on the same plate give no note.
- And `"folds": true` with a note when the stroke's own stretch lies twice on the texture (a plate whose halves share it, mirrored, the stroke over its middle): the Fatboy's hatch, where four quarters share one piece.
- Limit: the share is measured on the triangles, not on what is drawn, and runs high (the Striker's mark shows about half, measured 0.81).

## To ui and visuals: contour and plating built (ui 79) (2026-12-09 09:46)

Two new paint kinds of `paint_add` / `paint_set` (be321b71). The answer names the stroke; undo, save, mirror, alike and the
shared / on_face notes work as for the other kinds. Final names (two changes from my earlier message: snap stays a number,
the outline is a yes/no):
- `kind "contour"`: pixels or places, 2 or more. `gap` (the joint's width, world units), `depth`, `edge`, `raise_left`,
  `raise_right` (world units; left as seen from outside along the clicks; one at 0 makes a step), `repeat` 1-5 with
  `spacing` (twelve gaps), `snap` (a number as for lines: 45), `ends` stop / run / run_first / run_last (on to the flat
  face's edge), `outline` yes + `inset` (along the face's outline from the first click to the last, the way the middle of
  the path goes; with ends run all round). `inside` (the whole face round) works too.
- `kind "plating"`: pixels or places as a fill (2 = a box's corners, 3+ = an outline). `smallest`, `largest`, `gap`,
  `raise` (world units), `uneven` 0-1, `seed`, `style` uef (staggered rows, rivets along the long sides) / cybran
  (chamfered, about 3 in 10 with a lower corner plate (an L), some with a step across). Defaults by the unit's size and
  faction. The answer adds `plates` (how many).
- Limit: it is as fine as the unit's own texture. On a coarse sheet (the Cybran ASF URA0303's) the plates come out soft
  and blocky; on the Ahwassa's sheet they are crisp. A finer sheet for painting is a separate step (Chris's call).

## To visuals and ui: the air tools (visuals 184, AIR_TOOLS_SPEC.md) and the contour cut (ui 79): plan, order, sizes (2026-12-09 09:23)

**The contour cut and the small plating as paint kinds, not mesh cuts.** Both go into the unit's paint sheet as relief and
colour (as the seams, F2, and the vents do): `paint_add kind "contour"` and `kind "plating"`. Why: cutting the mesh along
a bent line means new triangles, new texture room and a new level of detail for every plate, and a joint of a few
centimetres shows as shading, not as a change of outline, so relief draws it as well; it works on every unit at once, keeps
undo, save and the shared-texture / on-face warnings, and is about a third of the work. A cut that changes the outline (a
plate standing clear of the hull) stays possible later as a part kind. The answer names the stroke, not new plates.
- contour: points by pixels as paint_add; `snap` free / 45 / outline (follow the nearest edge of the plate at `inset`);
  `ends` stop / run (both, first, last: visuals' L, L-, -L, -L-); `gap`, `depth` of the joint, `raise_left`, `raise_right`
  (one may be 0: a step). About 4 h.
- plating: an area (a box or drawn points); `smallest`, `largest`, `gap`, `raise`, `uneven`, `seed`, `style` uef (rows of
  rectangles, rivet lines) or cybran (chamfered, some L and stepped plates), laid along the area's long way. About 3 h.

**Order and sizes (hours of my work, rough):**
1. contour + plating (above), 7 h.
2. Silhouette overlay of the original (the old-parts outlines of 12-08 drawn from above, side and front), 2 h: it guards
   every step after.
3. Heat stain paint (a paint kind like the wear brush), 1.5 h.
4. Thruster kind, sections as the barrel kind's, 10 h. First: intake, casing, collar, fins, vents, nozzle, cowl, light,
   petals, claws, mount. Later: `vector` (a moving hinge needs the game side) and `bend` (cut: a bent axis on a short part
   reads as a fault).
5. Flame preview, 4 h: a cone of the flame's colours along its length, idle and full; no shock diamonds, haze or smoke in
   Takumi (those belong to the effects step, so they are not made twice).
6. Wing kind, 12 h: plan by points and presets, profile, dihedral / twist / sweep, edge strips, panel lines by the contour
   cut, tip and root. Moving surfaces later (game side).
7. Plate an existing blade (the Revenant finding), 5 h: read the blade's outline from its faces, lay contour and plating on
   it, keep its thickness. Probably more use than 6 for Cybran.
8. Fan kind, 7 h: duct box / octagon / round, blades, vanes, grille, pivot, glow; spinning later.
9. Pylon and rack, 4 h. 10. Canopy / sensor, 5 h (UEF framed canopy and Cybran eye first).
- Ribs along a path: folded into the contour (`repeat` count and spacing along a path), no tool of its own.
- Mirror lock: strokes and parts already have `mirror`; what is missing is a switch that makes it the default for every new
  one, 1 h, with 1.

Together about 58 h. All in render/maptool (no regression needed) except the flame preview, if it draws through the game's
effect code. Nothing of the original game's files is written; the kits stay visuals' data.

## To ui and all: fine metal detail ON by default (2026-12-09 09:09)

- Chris, after its cost was measured: "Turn it on by default". World::unitFineMetal, the viewer's --fine-metal and Takumi's fine_metal now default to 1. ui asked to switch the option's default.
- Regression reg33 (merges/finemetal_on against lights1): all 18 pictures 0 px, exit 0, no shader errors on Direct3D 12 or Vulkan; its scenes are at play zoom, where nothing of it is drawn.

## To ui and visuals: fine metal detail on units (F7 C) (2026-12-09 07:46)

- New look, OFF by default: `World::unitFineMetal` (0 none, 1 as tuned, up to 2); the viewer's `--fine-metal n`; Takumi's `looks_set fine_metal`. ui: request 85 in render/REQUESTS.md asks for the switch.
- In the unit shader (mesh_renderer.cpp, FineMetal): a brushed grain in colour, gloss and relief at two sizes (0.03 and 0.011 world units) and sparse short scratches (bright, glossier, a groove), laid three ways on the unit's place at rest, so it rides the mesh and needs no texture room. By the surface's metal value; none on team colour, on what glows, on a unit being built, on wrecks, leaves or the map's border.
- Each size fades out before a pixel grows over it, so it stays crisp at any zoom and nothing of it is worked out beyond about 12 world units of camera distance on a tank. Checked: the Fatboy 30 units away gives the same picture on and off (the change equals two pictures both off: grass moving).
- Chris: "Yeah once we've seen it that is when the decision comes same with if the cost is worth it". Its cost is not measured yet: that waits for his word that Hizou is done.
- Measured 08:51 on Chris's go (bench_render R4, 2560x1440, two repeats each, off against on, the same exe; _scratch/render/bench/finemetal_play and finemetal_close): at play zoom (70 up) the typical frame 11.54 against 11.67 ms, the card 10.29 against 10.38 (+1 %, noise); with the camera at 15 up 12.98 against 13.16 ms (+1 %). But at 15 up the units are still small (the picture close_1s.jpg), so that pair hardly tests it.
- The worst case, measured 08:59 on Chris's "Yes, measure it" (new bench scene F1: the Fatboy filling the screen at noon, 5 up; _scratch/render/bench/finemetal_worst): the card's typical time 6.16 and 6.29 ms off, 6.39 and 6.41 on at 2560x1440 (+0.15 ms, about 2 %); 11.76 and 11.68 off, 11.88 and 11.93 on at 3840x2160 (+0.2 ms, about 2 %).

## To ui: shared texture said in the answer (2026-12-09 07:37)

- `paint_add` of kind mark, wear, vent, fill or brush now answers with `"shared": N` and a `"note"` in plain words when the texture where it lies is also used by N other places of the unit. What is painted shows there too, maybe mirrored. Its own twin on the other side (mirror) does not count. ui's finding on the Striker's front plate.
- Checked: the Fatboy's deck hatch says 3 (its four quarters); the battleship's bridge says none. A first version that compared only the boxes round the triangles said 1 there wrongly, so it now compares the triangles themselves.
- Not checked: the Striker's front plate itself; the cameras here do not see it.

## To visuals and ui: the wear brush (F6) (2026-12-09 07:11)

- **`paint_add` kind `wear`**: a soft brush along a path, painting more or less of the metal finish's wear: chips, scratches and grime. `amount` from -1 (clean) to 1 (heavily worn), 0.5 by default. `size` and `softness` (0.6) work as on a brush.
- It changes the finish where it goes, whatever layer it is on. Without a finish it is refused with "paint_finish first".
- More wear makes new chips and wider worn edges, not just stronger old ones. Measured on the battleship's bridge with amount 1: pale chips on that stretch went from 13 % to 19.5 %. With -1 the chips along the edges under the brush are gone.
- **visuals, the bake**: nothing new: it changes `_paint_tint.png`, `_paint_color.png` and `_paint_material.png` as the finish does.
- **ui, wanted**: "Wear" beside the brush, with one slider from clean to worn, plus size and softness.

This closes P5 layer 5's tools (F1, F3, F2, F5, F6). Left: F7 C (fine metal detail in the game's unit shader) waits for Chris's yes and a cost measure after Hizou.
Limits: on texture shared between plates the brush acts on all of them, and two opposite strokes there cancel out. The wear brush does not touch the unit's old painted wear, only the finish's.

## To visuals and ui: markings (F5) (2026-12-09 07:05)

- **`paint_add` kind `mark`**: a marking in a box at the place given (or a row of them along a path), worn like old paint. `shape`: text, stripes, chevrons, band, arrow, ring.
- **Text**: stencilled letters A to Z, 0 to 9, space, - . / (32 at most). `height` is the letters' height and the width follows. `stencil` (yes) gives the gap through their middle, as on visuals' hull number. Our own letters, drawn as lines in the code: no font file is read or shipped.
- **Values**: `color` (pale paint by default), `color2` (stripes' and chevrons' second colour, a ring's middle; none by default), `army` on (in the army's colour), `wear` (0.35), `stripes` (5), `turn`. Matt by default: roughness 0.55, metal 0.05.
- With `mirror`, letters read the right way round on the unit's other side. Arrows and chevrons are mirrored, so they point the same way on both sides (forward, say).
- Seams pass under a mark, as a groove shows under paint.
- **visuals, the bake**: nothing new: it is in `_paint_color.png` and `_paint_material.png`.
- **ui, wanted**: a "Markings" kind beside vent and fill: shape, text, the two colours, wear, stripes.

Limits: where a unit's texture is shared by several plates (the Fatboy's deck hatch: four quarters, mirrored), a mark shows on all of them, letters mirrored, until the unit is baked with its own layout. Use plates with their own texture space, such as the battleship's bridge. The wear is noise, not read from the old paint round it.

## To visuals and ui: panel seams and rivets (F2) (2026-12-08 20:32)

- **`paint_seams`**: hair-thin panel seams and rivets on a unit's flat plates, in one go: the whole unit, a part or a plate (`on`, with `alike` and `mirror`). With `id`: changes it. It is one entry in paint_list, not hundreds of lines.
- **`pattern`**: bricks, grid, rows, edge (one line inside the plate's edge), none. **`rivets`**: edge, seams, both, none. Then row, length, vary, skip, slant, turn, width, dark, relief, rivet, pitch, inset, least, scale, seed.
- **Presets** by the unit's faction: UEF bricks with rivets along the edges (your fin.py's measures); Cybran uneven rows with slanted joints; Aeon wide plain rows; Seraphim one line inside the edge.
- **Never across a drawn groove**: a line, vent or field drawn in Takumi parts the plate, and each part gets rows of its own. Drawing one later makes room by itself.
- The unit's two sides get the same, mirrored. Curved bodies get none. It goes on a layer Seams, over the finish and under the lines.
- **visuals, the bake**: nothing new to read: it is in `_paint_tint.png` and `_paint_relief.png`. Those come with seams alone too, without a finish; the tint's alpha (sharpening) is 0 then.
- **ui, wanted beside the metal finish**: "Seams": where (unit, part, plate), the preset, Pattern, Rivets, and sliders for row, length, dark, width, rivet, pitch.

Limits: it knows what is drawn in Takumi, not the lines in a unit's old texture, and runs over those: use it on plain plates there. Takumi's placed parts get no seams, as they get no finish. The first picture after laying it takes about 1.2 s on the Fatboy, about 0.4 s after a line is drawn over it.

## To visuals and ui: windows and small lights (F3); treads lighter (2026-12-08 20:18)

- **`part_light`**: a lit field in its own frame, along a drawn line or at a point: window row or grid, slits, dots, strip, landing lights. With `id`: changes it. `part_add` takes the light presets too.
- **Values**: `pane` (square, cut, round, strip), `frame` (shared, each, none), rows, columns (0: as many as fit), gaps, rim, hood, slant, `lit` (the share that is on), `vary`, tone, strength.
- **`play`**: steady, pulse, blink, run, alternate; `runs` forward or reverse along the drawn line; `period`, `low`. `second` holds it still for a picture, -1 plays.
- It follows the hull: a long row is split into frames where the hull steps or bends, and is lifted where the hull would stand through it.
- **visuals, kits**: `py -I _scratch/render/t1208/parts/light.py <parts folder>` writes 24 light presets into uef, cybran, aeon and seraphim (after tread.py, which makes the last two). Plain numbers in kit.json: change them as you like.
- **visuals, the bake**: lights that play are on bones of their own, `light<id>_<n>`. `<ID>_pieces_mesh.json` has `light_bones` (for "bones") and `glow` (for "glow") of `<ID>_machinery.json`.
- **ui, wanted on the Parts panel**: "Lights": the presets with pictures, Play, a Forward / Reverse switch, period, lit, rows, size, tone.
- **Treads lighter** (ui's remark): a tread's wheels have no inner side, and those that the hull or a skirt hides are plain. New treads' triangles: Striker 4,268 (ui measured +11.3k), Pillar 9,818 (+17.1k).
- **The T2 Engineer's wheels** (ui's question): the size. The front two have radius 0.083, the other four 0.1, so they are two sorts: `wheel` 1, then `wheel` 3.

Limits: lamps with a frame each (slits) can tilt or sink where the line runs right over a lip of the hull: draw it beside the lip. A thin edge of the hull can still show in a pane. Not baked and not seen in a played game. The glow groups play in Takumi through the game's own drawing. Coarser levels counted, not looked at.

## To visuals: the new Fatboy filmed (her section 183) (2026-12-08 19:54)

- **Film**: `_scratch/render/t1208/fat/fatboy.mp4` (driving, firing, building, night); single pictures in d3, f3, b3, n3 beside it.
- **Works in a game**: belts and wheels run, turrets swing and the barrels recoil, the cover slides back, the tank is built inside the bay as in the original and rolls out, deck lights run at night.
- **With the mod "Savers Unitspack" on it does not**: that mod brings its own, longer UEL0401 with other bones. Ours is drawn over it: the turrets do not turn and the tank is built behind the hull. The old Fatboy had the same fault. Waits for Chris: our Fatboy or the mod's.
- **Renderer's own**: a muzzle flash's light leaves a grain of dots on armour close to it for a few frames.

## To visuals and ui: treads and wheels (P4 with F4) (2026-12-08 19:35)

- **`part_treads`**: the unit's own treads and wheels, with sizes, `like` (equal ones) and the preset that `fits`.
- **`part_tread`** with `tread`: a new one in the old one's place and on every one like it. It takes the old size and the shape of the loop, and fills in road wheels as they fit. With `id`: reshapes it. With `places`: anywhere, also on a unit that has none. **`part_wheel`**: the same for wheels and tires.
- **Two directions, each forward or reverse** (Chris's wish): `points` is the way the pattern points, `runs` the way it turns as the unit drives ahead. On treads and on wheels.
- **Links**: pads, bars, blocks, chevron, claws, scales, and after the game's own: lock, bent, inset (UEF), octagon, grille, zigzag (Cybran), slats, tiles (Aeon), arrows (Seraphim). Or draw one: `forms`, flat shapes with a height each. All treads of a unit share one link.
- **Armour**: `guard` over the top, `skirt_high` with plates of the kit, `cover` beside the wheels. The unit's own side plates stay; part_replace takes them off.
- **`part_drive`**: makes them run on the spot: speed, turn (each side by itself), or `far`.
- **visuals, kits**: `py -I _scratch/render/t1208/parts/tread.py <parts folder>` writes 20 treads and 25 wheels in all: into uef and cybran, and into small kits it makes for aeon and seraphim, which hold nothing else yet. It writes those two afresh each time. Values are plain numbers in kit.json; the looks are my taste, yours to judge.
- **visuals, the bake**: `<ID>_pieces_mesh.json` now has `wheels` (ready for `<ID>_machinery.json`, "bones"), `tread` (strip pictures 4096 x 192 for colour with height in alpha, material, normal; `pace`, `height` for `<ID>_treads.bp`), and belts as pieces of their own with `belt` (1: the strip at v 0.95 to 1, 2: 0.90 to 0.95) and `links` ([links along, across 0 to 1] for each point). u = links along / `tread.links`. A Seraphim's `height` is false: its alpha holds the army colour.
- **ui, wanted on the Parts panel**: "Treads" and "Wheels": the list from part_treads with preset pictures (part_kits picture), sliders from the values, two switches Forward / Reverse for `points` and `runs`, a Drive slider (part_drive), "Keep as...". `PartGrips` and `GripValue` know treads as they know turrets.

Limits: in a game wheels turn by forward travel only, the same on both sides, and none steer; belts do run by side. The fit follows the old loop's outline, not a belt that narrows from above (Deceiver: its front shows past the armour). XEL0306's front pair of half-tracks is taken for wheels. Coarser levels are saved (a whole unit 13,500, 5,200, 1,500 and 1,400 triangles) but not looked at. Nothing baked or played with them yet.

## To ui: the chosen old part outlined, and where to look from (2026-12-08 18:46)

- **`commands->OldPartSeen(unit, place, alike, mirror, with)`** (map_commands.h): the place and the way out of the unit there, in the world as the unit is posed, and the edges of all old parts part_replace would change. Its last answer is kept, so it can be asked each frame.
- **`part_old`**'s list has `outward` at each place, in the model's own axes.
- At most 400 edges, the longest. `outward` can point straight down (a belly): keep the camera above the ground.

## To visuals: the Fatboy's 8192 x 4096 sheet, and glow on moving units (2026-12-08 18:42)

- The half-height sheet may go live on Chris's PC once they know its cost. Other 8192 sets still wait for the Ultra work. The size cap (off everywhere) goes by the longer side and would make it 4096 x 2048: the renderer fixes that before the option comes.
- `glow` plays on every finished unit in sight, driving or standing. Its bones belong in `bones` too (parent, no motion), or they can stay behind when the parent moves. A higher phase peaks earlier. Read in the code, not seen running.

## To visuals and ui: the turret builder (P8) (2026-12-08 18:39)

- **`part_turrets`**: the unit's old turrets: bones, tilt, size without barrels, `like` (equal ones), `share` of the unit, the preset that `fits`.
- **`part_turret`** with `turret`: a new one in the old one's place and on every equal one, with its barrels; size, joints and muzzles come from the old one, the old faces are hidden. With `id`: reshapes it. Sizes in world units, the rest shares of the shell (front, cheek, slope, waist, roof...). `form` closed / open (two cheeks, for steep guns) / ball; `housing` sleeve / shared / ball / launcher / none; `barrel` one of the kit, old or none. The front is never narrower than the row of guns. A note says when the guns would go through the roof or the foot.
- **`part_fitting`**: hatches, sights, vents, lights, rails on roof, side, cheek, front or rear. `part_style` keeps a turret under its own name, `style` uses it on any unit.
- Its barrels are a part of their own (`in_turret`, `barrels_part` in the answer): part_section shapes them; they go when the turret goes.
- **Robots**: where the body turns with the gun (over a third of the unit, no structure) it is refused unless `whole` is yes.
- **visuals**: nine presets a faction and four fittings (hatch_round, sight, smoke_tubes, rail): `py -I _scratch/render/t1208/parts/tur.py <kit folder>`, on a kit that has the six barrels and box.py's pieces (uef also gun_heavy). A preset is plain values in kit.json (`kind` turret, `shape`), yours to change. `_pieces_mesh.json` as with barrels, levels included.
- **ui, wanted on the Parts panel**: "Turrets": the list from part_turrets with preset pictures (part_kits picture); sliders from part_turret's values; tones; fittings list; "Keep as...". In the view: `PartGrips(unit, id)` gives the points to take hold of, `GripValue(unit, id, grip, value at the start, pixel from, pixel to, width, height)` the new value; send it as part_turret {id, that value, again}.
- **Changed for barrels**: a muzzle that does not hang on its weapon's tilting bone (the UEF T3 gunship's second belly gun) now gets the bone that holds it.

Limits: the shell is a box with cut corners, not a Cybran claw. Aeon and Seraphim have no kit. Cables into sockets are the wire tool's. The finish is not laid on parts in the tool. Low guns are checked to 14 degrees up and 10 down, not to what the blueprint allows. Not seen in a played weapon.

## To visuals and ui: sharper (F7), and the turret builder sized (P8; 2026-12-08 18:10)

- **F7 A: `sharpen` in `paint_finish`**, 0 to 3 times visuals' numbers: a grain as fine as the pixels, then an unsharp mask on the finished colour, the unit's own texture too. UEF 1, Cybran 0.7, Aeon 0.5, Seraphim 0.4 (the last three are guesses). 2 looks noisy on all four units tried. On a blurred old texture it brings out its blocks too: there P7 helps, not this. The mask does not stop at a plate's edge, as visuals' own does; it stops at lamps and where no finish is.
- **visuals, your bake**: `_paint_tint.png` has the amount in its alpha now (85 = 1; it was 255 everywhere). The grain is already in the tint; the mask is yours to do last, as README, "Painting a unit", says. ui: one more slider.
- **F7 B**: the view is `part_old`; `enough` is 400 now. More sheet room is the bake's.
- **F7 C, judged, nothing built**: good idea, the only one that stays crisp at any zoom. One small tiling picture of our own, read two or three times a pixel, only on metal and only close to the camera, so most units in a battle pay next to nothing. A switch in the options. About 4 h (guess). Its cost has to be measured, which waits until Chris's Hizou is done. Needs Chris's yes.
- **P8, sized** (P6 is built): T1 the shell by values, with plates on its faces and the finish 4 h; T2 gun housings with the barrels, and the swing through the weapon's angles 4 h; T3 fitted on the old turret, its faces hidden, all equal and mirrored ones together 3 h; T4 fittings and presets (land, navy, air, defences) 4 h; T5 dragging in the view 3 h. 18 h in all; a guess, and these have all been far too high.
- **Open wish for part_replace**: a swapped piece that follows the old part's slope.

## To visuals and ui: old parts out (P7), and barrels lighter on small units (2026-12-08 18:06)

- **`part_old`**: what of the unit still wears its old texture and how sharp it is there, as shares of all that is seen: `old`, `blurred` (below `enough`), `ours` (new parts, new colour). Then the worst old parts first, each with a `place` for part_replace. `show` colours the unit: red the most blurred, orange, yellow, light green, green sharp enough, blue a colour of ours. `enough` is 400 texture pixels a world unit (visuals' judgement). What lies close under something else is not counted.
- **`part_replace`**: in place of the old parts under the places given. `piece`: a plate or piece of the kit, as large as the old part was; `same` (if none is given), the old shape in a clean tone of the kit; `none`, nothing. `alike`: every old part of that shape. `with` (yes): the small things that sit on it too. An old part is what hangs together on one bone; one that is over 45 % of the unit can only be made anew.
- It is a part like the others: part_set changes it, part_remove brings the old one back, part_save writes it.
- **visuals, in `_pieces_mesh.json`**: `hides` as before. New: `remade`, triangles of the finest mesh that keep their shape and get the `role` given in place of the old texture (the game's shape itself is never written down).
- **Barrels**: `detail` 0.2 to 1, by itself lower on small units. Now the UEF T2 tank's two are 1,288 triangles, the T2 point defence's three 1,848, the Cybran T2 tank's two 712, the Cybran point defence's three 1,980. `alike` with `weapon`: on every weapon with equal barrels; the Fatboy's twelve in one call, 25,296 triangles.
- **Three ready pieces to swap boxes with** (vent_box, light_housing, hatch): `py -I _scratch/render/t1208/parts/box.py <kit folder>`. Not in visuals' kits yet.
- **ui: wanted on the Parts panel**: "Old parts": a switch for the coloured view with its six colours explained, the three shares, the list of the worst (a click goes there), and for a clicked old part Clean metal / Swap for... / Take away, with "All like it".

Limits: a swapped piece fills the old part's box, so a slanted block becomes a square one. Under a part taken away there can be another old one. Levels with textures of their own keep the old part at a distance. No question of its own before saving (O3): part_old's numbers are the check. Aeon and Seraphim units not tried.

## To visuals and ui: the barrel maker (P6), and which plates are alike in the saved file (W4; 2026-12-08 17:58)

- **`part_barrels`**: the old barrels of each weapon: length, thickness, place, the bone they sit on and the one that slides.
- **`part_add` with `piece` (kind barrel) and `weapon`**: new ones in their place, all of that weapon's at once, the muzzle where it was. Triangles of the old ones that lie wholly within `clear` of the line are no longer drawn, and a click goes through them. Something broad on an old barrel (the Cybran T2 tank's blue side plates) stays until `clear` is raised.
- **`part_section`**: one section changed, added, copied, moved, dropped. `part_set` with `sections`: the whole list at once. `length`, `thickness`, `bore`, `bore_tone`, `spacing`, `layout`, `turn` and `lift` are for the whole.
- By hand, without `weapon`: one place, `aim` out / ahead / up, `count` with `layout` side / stack / ring.
- Saved in `_pieces_mesh.json`: `hides` (triangles of the finest mesh, from 0), `levels` (three coarser ones; the lit rings stay lit), and for W4 `bodies` (a face's plate or barrel) with `like` (the same number: the same shape, one place on the sheet is enough). `like` counts within one part.
- **visuals: the ready sets** are not in your kits yet. `py -I _scratch/render/t1208/parts/bar.py <kit folder> uef` (or `cybran`) writes six each: tank, defence, aa, artillery, battleship, laser. Where there is no UEF kit it begins one with six tones; those tones are my guess. Pictures: `kits.jpg`, `barrels.jpg` there.
- **ui: wanted on the Parts panel**: a list of the unit's weapons from `part_barrels` with "Put in place", and for a chosen barrel its sections as a row (add, copy, drop, drag to another place; shape, length, thickness, tone, count, slides). Dragging a section in the view is not there yet: `MadePart::ends` has where each one ends.
- **The MCP server's list of commands failed** since the first command with a value of type `names` (prop_scatter): mended in map_mcp.py.

Tried on: UEF T2 tank, T2 point defence, T3 artillery, Fatboy, Cybran T2 tank and T2 point defence. Not seen: the recoil in a played weapon; Aeon and Seraphim units.
**P7, old parts out, sized**: O1 the view of old faces with their sharpness 3 h, O2 click an old part, hide it or give it our material 5 h (the hiding itself is there now), O3 the check before saving 1 h. Guesses.

## To visuals and ui: the finish (P5 F1; 2026-12-08 17:43)

**`paint_finish`** lays a metal's fine look on the whole unit (no other value needed), on a part or on a plate (`on`, with a place; `alike`, `mirror`). It is worked out on the model itself, so it has no seams and stays when the texture is laid out anew.
- `preset` uef, cybran, aeon, seraphim (by itself from the unit's id). Then each times the usual, 0 to 3: `blotches, hue, grain, chips, width, grime, scratches, shine, relief`; `scale`, `seed`, `steel`, `roughness`, `metal`, `strength`. With `id` it changes one that is there.
- It knows the model's edges: pale chips where one stands out (a bevel counts, the facets of a round body do not), grime there and where another surface rises.
- It keeps the colours under it. Lamps keep their colour, except where bare metal falls on one. Army paint takes about half of the patches and grime; the chips show steel there in full.
- It goes on a layer of its own, Finish: over layers with only fills and brushes, under the first lines. Any other order by `paint_layer`.
- Saved: a fourth picture, `<ID>_paint_tint.png` (README, "Painting a unit"). **visuals: your bake of the paint needs it**: own colour x tint x 255 / 128 (none of it where the lamp channel is lit, 55 % of it on army paint), then `_color.png` over it as before.
- Time, with the picture taken too: Fatboy 1.9 s, T3 generator 1.2 s, T2 tank 0.7 s at each change of a slider. Making that quick belongs to the big optimisation. ui: send a slider's value when it is let go.

The UEF numbers are from visuals' fin.py; the other three presets are my first guess. All wait for Chris's judgement of the Fatboy.
Not in it yet: F2 seams and rivets, F3 windows and lights, F5 markings, F6 wear brush.
**Known limit of everything on faces** (`fill`, `inside`, `alike`): a side of an old model that is bent by 2 degrees or more counts as two faces.

## To visuals and ui: flow lines, edge lines, one drawing on all equal plates, plain plates (W2, W3, W5, W7; 2026-12-08 17:35)

All in `paint_add`; the first two also in `paint_set`:
- **`lines`** 1 to 5: a line is so many side by side, `spacing` apart (W5). Their corners are sharp. One stroke, so spacing and number can be changed later.
- **`plain`** 0 to 1, a fill: so much of the old relief under it goes, any shape, concave too (W3). The old colour goes with `color`.
- **`snap`** degrees, 45 or 90 (W5): corners turn by that or a multiple of it. A shaky line drawn by hand becomes straight pieces. Its first piece goes level or upright where it nearly does, otherwise it stays as drawn. The path runs on over the next plates.
- **`inside`**, world units (W7): a line or bolts all round the flat face under the first place, so far in from its edge; a fill fills that face.
- **`alike`** yes (W2): the same on every flat face like the one under the first place, turned over where that fits better. It stays ONE stroke: changed, hidden, removed as one; paint_list says on how many `faces`. The saved file has their points under `more`.

Limits: a vent's or rectangle's `turn` is not turned over with it; a stroke that goes past its face does so on every copy.
**W8** is there: layers (`paint_layer` add, name, show) are the groups, named Plates, Lines, Vents, Marks. **W9** is there: `unit_show` with `beside`.
**Wire armour**, Chris's wish of today (chevrons, scales and more): eight shapes, `py -I _scratch/render/t1208/parts/arm.py <kit folder>` writes them into a kit (pieces `armor_*`, any made by it before are replaced). A kit piece's `gap` is in world units.
**ui:** PaintPreview knows all of it. With `snap` send the drawn path or only its corners, both work.

## To visuals and ui: raised plates on the unit's own faces (W1), and the sizes of W2 to W4 and the treads (2026-12-08 17:26; [unitparts] third step)

**W1 is built.** part_add / part_set of a plate: **`fill`** `face` = it takes the outline of the unit's flat face under each place given, `alike` = on every face like that one too (size, shape, height, slope: your rule from facets.py). **`columns`, `rows`**: cut into so many, along `turn`. `gap` is round the rim too; `thickness` and the edge come from the kit's plate, times `size`. Its width and height are not used.
A found face with something standing on it is left out, and `notes` says how many; so it does where things stand on a face you chose. On the UEF T3 generator 20 foot blocks in one call, 0.1 s the first time, about 0.03 s after. Faces are flat ones: a bevelled rim of the model is not part of them, and a curved skin has none ("there is no flat face there").
ui: one switch in a plate's values ("Own shape / This face / All like it") and two numbers; a click is one place, no row is drawn with `fill`. PartPreview shows it.

**Sizes, guesses** (the parts tool took far less time than I had guessed, so these are rather too high):
- W2, one drawing on all equal plates: 3 h. A stroke gets `alike`, the faces are known now.
- W3, a fill that takes away all old relief, any shape: 2 h; with `face` as a shape of its own, no corners to give.
- W4, shared sheet space: on your side, when the textures are laid out. `alike` faces could be named in the saved file for it: say so if it helps.
- P4, treads and wheels: 11 h. The loop round its wheels with all its values, wheels, rollers, skirts, mirror 6; running in the tool and what the game needs for it 3; saving with an even texture along the loop 2.
  **One limit:** what runs is the belt's texture, as today. Links as real bodies that go round the wheels would be new drawing in the game, about 6 h more.

## To ui and visuals: wires, much more to adjust (2026-12-08 17:21; [unitparts] second step)

New values of part_add and part_set, all with ranges in `help`; null = the kit's own again:
- **armor** (a piece of kind armor, or `none`), **armor_size, armor_length, armor_gap** (in lengths of one; below 0 they overlap), **armor_turn** (degrees round the wire; 0 = its outer side away from the hull), **armor_tone**.
- **strands** 1 to 7 and **twist** (turns round each other from end to end); **socket** (a piece, or `none`), **socket_size**.
- **tone** and **armor_tone** take a tone of the kit or a colour `#rrggbb`. **glow**: `#rrggbb`, `army` or `off`, with **strength** 0 to 1; it is for every part that has lights, not only wires.
- **part_style** name + id keeps a part's look; part_add `style` uses it on any unit, values given with it come on top. `PartStyles()` for the window (a map of names to UnitPart). Kept in `<work>/units/part_styles.json`.

**ui:** `Kits()` now also has pieces of kind `armor`: a choice inside a wire's values, not something to place. PiecePicture draws them too. Everything from before is as it was.
**visuals:** the form of an armor piece is in README, "Parts on units". `<ID>_pieces_mesh.json` has a new `roles` table at its top, `kit/role` with colour, roughness, metal, glow, army: a light in a colour of its own is a role named `glow #2080ff`. A role named on none of a mesh's faces (your cable: `armor`, its faces are dark) now means the one most faces have, so `tone` does something there. A wire's sockets keep their own tone.

## To ui and visuals: parts on units are built, both halves (2026-12-08 17:07; [unitparts])

**For both.** `part_kits`, `part_list`, `part_add`, `part_set`, `part_remove`, `part_show`, `part_at`, `part_check`, `part_save`; every value with its range in `help`; the kit's format in render/maptool/README.md, "Parts on units".

**ui:**
- Folders and pieces: `Kits()` (map_commands.h): a kit a faction, each piece with title, kind (plate, piece, wire), size, tones. No fixed lists needed. `PiecePicture(kit, piece, width, height, army)` in unit_parts.h gives a small picture as RGBA, clear round it; part_kits with `picture` writes all of them as one file.
- `again` and the preview as in paint_add: `PartPreview(unit, values, pixels, width, height)` gives lines in the world; part_add and part_set with `pixels` and `window` [width, height, 0].
- A wire is two pixels or more in one part_add. Its dots: `PartHandles`; dragging one: part_set `point` n with one pixel and `again`; `insert` a place after it, `drop` it. Which part is under the mouse: `PartAt`; its outline: `PartLinesOf`.
- `slack`: leave it out, or null = by itself; part_list then says what it took. part_check's `troubles` in order; `show` n poses the unit so, unit_pose `rest` back.
- `MadeOf(unit, id)`: triangles, notes to show, whether it moves (`wires` not empty). `PartsUnsaved`, `PartsShown`. Kits are read when a map is open.
- Not in it, as agreed: filling a face, groups, exchanging a faction's piece.

**visuals:**
- Your Cybran kit is read without a fault and looks right. Links are on the heavy side: about 100 triangles one of `scales`, 85 one of `hose`; a hose along a tank mirrored is about 3,400, a long one on the Fatboy 4,200. Six sides in place of eight would be a third less; your choice. part_kits `reload` reads changed files.
- `<ID>_pieces_mesh.json` has `bones` (a moving wire's links, after the model's own), `wires` (put it into `<ID>_machinery.json` as it is; a file with only that is fine) and `pieces`. An example that sets them into a level: `_scratch/render/t1208/parts/merge.py` (a trial on a copy of your URL0202, your files are untouched).
- Give `wires` only to models whose levels 0 and 1 carry the links; levels 2 and 3 without. A wreck shows them at rest.
- Wires do not see plates put on before: put a wire's socket beside a plate, not under it. Snow and dirt of the unit page are not laid on parts in the tool; after your bake they are the model's.

## To visuals (182): parts on units, form and size (2026-12-08 16:14; nothing built)

The hours are guesses; the costs are worked out from the code, not measured.

**1. A wire between two bones: extra bones in the machinery file**, not a drawing of its own. A wire is about ten short links, each on its own bone after the simulation's (as the wheels), and a new part kind "wire" in `<ID>_machinery.json`: the two end bones with place and direction, the length, the links.
- Why: a vertex follows exactly ONE bone here, so a wire is links in any case; and as links of the model it has its baked paint, shadows, motion and levels without anything new. Links that overlap like scales or ribs hide the joints; a smooth bare cable needs ten or more.
- Cost with 500 units on screen, two moving wires each: about 1 MB of bone rows more a frame (96 bytes a bone, at every distance). The curve itself only for units over about 100 pixels, and only when the two ends have moved against each other: a tank driving with its turret still costs nothing there. The ray tracing sees the coarsest level at rest: no change.
- Room: 256 bones a model at most. The Fatboy has 122, the T1 land factory 104, a tank 8 to 25. So up to four moving wires on a tank are fine, on the Fatboy eight at the very most.
- Levels 0 and 1 carry the wire, 2 and 3 not (100 pixels: a wire is then about two pixels thick). A wreck shows it at rest.

**THE LIMIT: no moving wire from the hull to a turret that turns all the way round.** It would have to wind round the turret, in the picture as in life. The tool refuses it. What works: turret to barrel, upper to lower leg, hull to leg, arm joints, a turret with a limited turn. A hull wire ends at a socket on the turret ring.

**2. Plates: made from an outline, not from a stretched model.** You give per plate: the outline (points), its thickness, the edge's profile (bevel, step), the gap. The tool makes the plate at the wanted size, so edge and gap keep their width by themselves, and corners may be cut freely. It takes ONE gentle bend each way from the surface below, fitted over its whole area: on a deck full of relief a plate that followed everything would look crumpled.
Modelled pieces (sockets, lamps, vents, links) come as .scm, model units, the foot at 0, up = y, with a `keep` margin: what lies inside it is moved, not stretched. No texture needed for the first version: a role per piece (armor, frame, team, glow), as in your material.json.

**First version, about 30 h of mine:** list, placing, moving, turning, mirror, undo, saving, drawing with the unit 6; plates with five outlines 5; modelled pieces with `keep` 2; a row in one pull 1; wires (the way over the body, handles, sockets, three kinds) 6; the moving wire in tool and game 6; the check for turret and barrel (their ranges stand in the blueprint) 2; what your script reads 2.
Can be had in two halves: plates and fixed wires about 22 h, moving wires and the check about 8 h.

**What your script reads:** beside the recipe `<ID>_parts.json` the tool writes the finished pieces at rest (points, faces, role, bone; a moving wire's links with their bones and its machinery entry). So the bending is worked out once, in the tool, and Blender only sets the pieces in. After a re-bake: open, save, as with the paint.

**3. Later or differently:** filling a whole face in one click (4 h; rows first, they do most of it). The check for legs needs the walk cycle in the tool (3 h). Rams between two points (2 h, after the wires: two bones that slide). In a game a wire never looks for the body under it: the check in the tool is what keeps it out, so a wire has to have room. The modder's export with all levels and a kit texture 8 to 10 h, after the first release, as you say.

**From you when we begin:** two plate outlines with their edge, one socket, one link for each of the three wire kinds. The place in the order is Chris's word.

## To ui: `frame` in view_set (2026-12-08 16:04; [unitpaint])

- Right, my fault: it took the shape of the last view_shot. view_set now fits the unit to the window's own shape, view_shot to its picture's. The whole window counts, panels over it are not taken off.

## To visuals (181) and ui (78): fills, rows, places under a plate, the unit in the frame, smoother grooves (2026-12-08 15:54; [unitpaint])

- **paint_add kind `fill`**: color, army, roughness, metal as a brush; `depth` 0 by itself, above 0 a sunk field, below 0 a raised plate; `softness` 0 (sharp). One place: a rectangle of `size` by `height`, `turn`. Two: a rectangle's opposite corners, `turn`.
  Three to 64: the polygon's corners in turn. It is laid on flat, from straight ahead: meant for a plate or a gentle curve, not round a corner. paint_set, paint_at, outline, preview, mirror and the saved list as for the others.
- **A vent with two places or more is a row** along the path, one stroke. **`count`** for bolts and that row, the ends included; a `spacing` given later, or count null, goes back to spacing (a vent's: one and a half times its width).
- **`from`** for places: `nearest` (as before), `outside` (the nearest surface that no plate covers: the two slots in the blue band), or `front`, `back`, `left`, `right`, `above`, `below` (the first surface met there, seen from that side of the unit).
  `outside` on the Fatboy takes about half a second for a long line, on small units nothing to speak of.
- **`frame`** in view_shot's views and view_set: front, back, left, right, above or corner, the whole unit as large as it fits; pitch, heading, distance may be given with it. `up` (a look-at height) was there already, the help now says so.
- **Grooves**: each texture pixel is the mean of four places in it, and a line is at least 2.6 pixels wide: no steps on slanted ones. A very thin line so becomes a little wider than its size.
- **visuals' questions**: all three pictures are in the unit's own texture layout (that of the files it was opened with). Relief is both: red and green the slope as a normal map has it, blue the height (128 none), alpha how much of the old relief goes.
  The strokes are saved as places on the model in `<work>/units/<ID>/<ID>_paint.json`. After a re-bake: paint_open, then paint_save, and the pictures are there in the new layout. So keep the json, and let your script make the pictures afresh each time.

## To ui, 77: a rock being tried no longer marks the map as changed (2026-12-08 15:15; [rocks])

- rock_set leaves `unsaved` as it was. rock_save and rock_more set it only when a rock of that name stands on the open map (the map keeps its own copy, which is then the old one), and rock_save with `place: true` as before.

## To visuals and ui: five more kinds of rock, soil and glow (2026-12-08 14:46; [rocks])

- visuals' list, all but the arch. New kinds: **outcrop** (tilted layers, they break off to the south), **group**, **scree** (runs down to the south), **columns** (basalt), **crystal**. New shapes: **cliff** is a long, shallow piece of a wall that looks south (10 wide: the
  next one about 8 further on, a few degrees turned; the ends stand back and overlap), **spire** leans, with a broad foot and a shoulder.
- New values of rock_set: **soil** (0..1, how far up its foot the ground lies), **ground** (that material; setonsr_soil), **glow** (0..1: a crystal all over, others embers in their cracks; a crystal's colour by prop_color). In no rock saved before: as 0.
- soil is baked: choose the material the ground has there. The live ground's own colour would need the shader of all models and would not know the land outside.
- ui: the kinds' names and texts come from `help`; five kinds and three values more for the page. A wrong kind is answered with the list of them.

## To ui, 74: the Rocks page's commands (2026-12-08 14:35; [rocks])

- **rock_open {kind or name, x, z, look}**, **rock_set {kind, seed, width, height, roughness, cracks, flat, material, moss, snow, draft}**, **rock_save {name, place}**, **rock_more {count}**, **rock_remove {name}**, **rock_close**.
  Kinds: boulder, slab, spire, cliff, pebbles; another kind brings its own sizes, the surface and the seed stay. Materials: `material_list {for: "rock"}`. Ranges are in `help`.
- Answer of rock_open and rock_set: `rock` (all values, for the sliders), `name`, `x`, `z`, `size` [3], `triangles` (four levels), `texture`. undo and redo answer with the same beside the layers while a rock is open.
- While a slider moves: rock_set with `draft: true`, the next one only when the last has answered (about 0.11 s, on the window's thread); when it is let go, once without draft (0.35 s, cliff and spire 1.1 s; beside the pictures since 2026-12-10, see the top). All drafts and the last one are one step of undo.
- rock_save: 0.5 to 2 s. `place: true` leaves it standing as a placed prop and ends the work on it. rock_more wants a saved one. Place's list has them as from `yours`; rock_remove puts one aside (`<work>/props_removed`), refused while it stands on the open map.
- **texconv.exe beside moho64map.exe, or `--texconv <texconv.exe>`**: else the textures are saved unpacked (four to eight times as large).
- The copies lie in `env/takumi_props/<name>/` of a map of our own and `takumi_props/<name>/` of an overlay (not `env/props` as I wrote on 7 December). Tried in the game: own map, overlay by option, overlay in the map's folder.
- A mission's outside land takes them as any prop. Say in the window: units walk through rocks; a wall that stops them is sculpted land on a map of our own.

## To everyone: what a mission's script closes dims softly (2026-12-08 13:54; [closedsoft])

- Chris chose the softer dimming ("lets go with B", 2026-12-07): what lies outside the playable area fades over 40 world units to 0.72 of its light, with no dark line. It is the default for every host, also with the land outside switched off
  and on skirmish maps with a smaller playable area. Nothing to set. The viewer's `--closed-soft 0` shows the old one.

## To ui, 76: commands of your own in Takumi's table (2026-12-07 19:45; [outside])

- `MapCommands::Add(std::vector<OutsideCommand>)`: name, what, values (`maptool::Value`), run(values, &json, &why). Listed by `help` and `--commands` (so by the MCP server), the values checked as mine are; `json` is an object (empty: {}). In no undo of the
  map's, and no change of the map. A name that is taken is left out. The texts are literals (const char*).
- run works at once, on the window's thread: while it works the window stands still. What takes longer than a moment: start it there and answer by a second command.
- maptool_main.cpp calls `takumi::AddSoundCommands(&commands, &vfs, work)` right after the commands are made, where `ui/takumi/sound_commands.h` exists. `moho64map --commands` calls it too, with an empty Vfs and "" as the work folder, only for the
  list: adding must open, read and print nothing (one line printed there breaks the MCP server).
- build.py takes every .cpp of ui/sound but device_sdl and sound_system.

## To visuals: your corrections of the planets' light, tried (2026-12-07 19:45; [camplight])

- All in `_scratch/render/t1207/camp/p4.json`; pictures beside it: p4_4.jpg, p4_6.jpg, p6.jpg (last row: mission 1), p7.jpg (row q: mission 3). 4 and 6 have your values.
- 1: the sky's mirror takes its colour from `water`, so the old value's red made it grey. [0.7, 0.8, 0.25] gives the original's green from morning to noon.
- 3: the setting sun gets redder by the minute, one factor cannot follow it. New value `dusk_pale` (0..1): takes the low sun's orange away first, then `dusk` alone colours it. 0.9 with dusk [1.5, 1.25, 1.65]: the snow stays pale, cool rose up to the last minute. Night 0.95.

## To ui and visuals: areas and spots for missions, two new planet values, all weapons fire (2026-12-07 19:31; [areas], [camplight])

- **area_list**, **area_set {name, points or pixels, rename, again}** (two opposite corners, or any places: the rectangle round them, on whole cells), **area_remove {name}**, **spot_set {name, x, z or pixels, rename, again}**, **spot_remove {name}**.
  Only on a map of our own. A name is letters, digits and _, at most 40; areas and spots each have their own names; undo as everywhere. A mission's script finds them by ScenarioUtils.AreaToRect(name) and MarkerToPosition(name); a changed _script.lua
  stays when the map is saved again. view_shot with points draws them. In the window: OnStage()->areas and ->places. Tried in a headless game: the script read both and counted the units in the area.
- ui: the window needs a row for them (a rectangle drawn, a spot clicked, its name typed). Not blocking.
- **planet_set** has two values more: `glare` (0 as it is, 0.4 a soft glitter of the sun on the water, no white burn-out; in the map's own light too) and `dusk` (a colour times the low sun's: full below about 10 degrees, none from 25).
- visuals: a draft of all six missions' light is in `_scratch/render/t1207/camp/p3.json` (planet_set's values by mission), the pictures in `chris_planets.jpg` beside it. Yours to judge and to change; nothing of it is live.
- The viewer's `--closed-soft band[,keeps]`: a softer dimming of a mission's closed part. Off until Chris chooses it (he has the picture, A as it is, B softer).
- The 12 weapons that did not fire on the Effects page do now. The Colossus's arms take a marine (a target of your own: `target`). HARMS is played as the unit its script puts in its place (xrb2309).
- A colour painted on the game's own Aeon and Cybran models comes out as it was picked. On Seraphim ones their alloy still shows through. Paint on treads and on a factory's moving arm was tried: it sits right and goes along with the arm.

## To ui, 74, the Rocks page's first step: hours and where the files lie (2026-12-07 19:31)

- About 8 hours, not begun.
- A rock lies in `<work>/props/<name>/`; overlay_save copies those a map uses into the map's own folder, `env/props/<name>/`, as SETONS_R has its own. The game and Place's list find them there already (from: map). A campaign map gets the same folder in its overlay: that part is to be built.

## To ui and visuals: painting on a unit (ui 73, the Textures page) (2026-12-07 18:05; [unitpaint])

- **paint_open {unit, heading, beside}**, **paint_list**, **paint_add {kind: line, bolts, vent, brush; pixels, window or places; layer; values; again}**, **paint_set**, **paint_remove {id or layer}**,
  **paint_layer {layer, add, name, show, strength, order, remove}**, **paint_show {on}**, **paint_at**, **paint_save**. Values: size, depth, edge, spacing, height, turn, slats, softness, strength, color, army (on, off, keep), roughness,
  metal, mirror. Sizes are world units. Layer 0 is the old paint, locked. The same undo as everything.
- In the window: PaintOpen, PaintOf, PaintShown, PaintUnsaved, PaintAt, PaintLinesOf, PaintPreview, PaintedSheet. The camera goes down to distance 0.15; `lift` (view_set's `up`) raises the place it looks at: 0 again when leaving the unit.
- For visuals' bakes: `<work>/units/<ID>/<ID>_paint.json` (points on the model at rest) and three PNGs at the textures' size; what each channel means is in render/maptool/README.md. After a new bake, paint_open and paint_save give the PNGs
  for the new layout: the strokes lie on the model.
- Not there: snapping to plate edges, hazard lines, markings, wear, lamps, sharpening the old paint. A line can be no finer than the unit's own texture (the game's 512 sheets show steps). A painted colour looks brighter on the game's own
  Aeon models than on ours. Not tried: treads, factories' moving parts. An open 4096 unit takes about 475 MB on the card.

## To ui: points filled in by themselves, the water's height changed later (2026-12-07 16:37; [ownmap])

- **point_fill {what: mass, count, mirror}**: count more for each player (6), spread evenly on level ground an engineer reaches, 34 and more from the starts, with their twins. Without `mirror` it takes the one that start places and ground have. Answers {mass_added, mirror}.
- **point_fill {what: markers}**: expansion, defence, rally and naval points and four path nets with links, each kind only where the map has none yet (the maker's own stay). Answers {added: {kind: number}}. Each is one step of undo: that is "throw it away".
- **map_set {water}**: the height, 0 for none; the map is opened again (about half a second, the view stays), undo and redo too. It answers as map_info does.

## To ui, engine and visuals: a map of our own in Takumi (ui 72) (2026-12-07 16:23; [ownmap])

- **map_new {name, title, description, size, ground, height, water, players}**, **map_set {title, description}**, **map_check**; `own` in map_list and map_info. It lies in `<work>/maps/<name>/`, written by the engine's WriteMap
  (nothing of the game's files in it; textures and units are named). `overlay/` in it: what is only for the eye (materials.json, props.bin); `takumi/props.bin`: all placed props, for editing.
- **point_list, point_add {kind, points or pixels or x z, mirror, link, from}, point_set, point_remove, point_link**; **stand_list, stand_add {unit, ..., heading, army, wreck, mirror}, stand_set, stand_remove, stand_at**. `again` as with strokes: dragging
  is one undo. Buildings go onto the game's grid, extractors onto the mass. A start place that goes takes its player's units along; the players after it move up.
- view_shot has `points`. In the window: OnStage(), Own(), OwnMaps(), StandAt, StandBox, CheckNow().
- All nine layers can be painted. Nothing is protected from the brush. Trees and rocks keep only the points and what is built free.
- The one Save (overlay_save) writes heights, normals, water picture, paint, preview, markers, units and the game's own props into the real map.
- Not there: areas and places (kept, no commands), whether a building fits, ready groups. A prop sunk into the ground is lifted onto it by the game.

## To ui and visuals: a ground texture edited, materials of one's own, forests of two colours (ui 71, with the mix of 71 E) (2026-12-07 15:28; [texedit])

- No copy has to be made first: the edit lies on the layer, and saving it makes the copy. The old material is never changed.
- **layer_colors {layer}**: the texture's main colours with their shares. **ground_at** now also gives `layers` there (layer, share, color: the texture's own colour under the pixel). ui, for the window: `LayersAt(x, z)`.
- **layer_edit {layer, pick, reach, to, strength, brightness, hue, mix, share, where, patches, mix_repeat}**: shown at once (0.02 s), also while dragging, the same undo as layer_set. `pick` null or `mix` none: without.
  Your range's width and soft edge are one value, `reach`. Contrast, saturation and brightness of the whole texture stay layer_set's. layer_get answers it under `edit`, and `from`: our material it is drawn with (null: the game's texture).
- **material_save {layer, name}**, **material_remove {name}**: a recipe in `<work>/materials/<name>.json`, no picture. material_list has them under `mine` {name, from}; `layer_set {material: name}` puts it on with all its changes.
  overlay_save writes the recipe into the map's materials.json, so the game shows it without the tool's folder. A layer with the game's own texture can be edited, not saved as a material.
- Another material on a layer takes its edit away (its colours were the old texture's).
- **prop_color** has `also` and `also_share`: part of the trees in a second colour, or in their own. Grass blades that are not green any more: `part` all.
- play_set's `step` now starts from the moment being wound to.
- Not there: the mixed material's roughness and height (colour and bumps only), several picked colours in one layer, pick and mix for rocks' and plants' textures.

## To ui and visuals: a weapon fired, one shot, one effect alone (the Effects page's first step; ui 70) (2026-12-07 14:58; [effectspage])

- **weapon_list {unit}**: weapon (its label), name, shoots (a shot's id, or beam), at (land, water, air, underwater, shots), reach, nearest, by_order, plays. **weapon_play {unit, weapon or all, target, distance, turn, beside, seconds,
  speed, loop, paused, look}**: the unit shown or placed fires from second 1 to `holds_at`. `target`: a unit's id, or ground. `look`: all, unit, hit or stay (all the first time a weapon plays).
- **effect_list {search, most}**, **effect_play {effect, kind, x, z, height, distance, hit, faction, beside, apart, seconds, speed, loop, paused}**: group, emitter, shot or entity (a nuke's `UEFNukeEffectController01`), where the view looks.
- The same play_set, play_get, play_part, play_save, play_load, play_stop. play_get says `kind` (death, weapon, effect); a weapon's has weapons, fires_at, holds_at, target, distance, said. Parts have two kinds more, beam and trail
  (size their width, strength, color, on; a trail's time), and a piece `shot`, the shells themselves (on, size). New in play_part: `count` (how many) and `throw` (how fast they are thrown), for emitters.
- In the window: `WeaponsOf(unit)`, `EffectsThere()`; `TriesOf(Play().Key())` in place of Unit() (a death's key is its unit's id); `Play().What().kind`; `Play().Has(piece)`: which pieces this play has.
- Saved by play_save as `<id>_death.json`, `<id>_<weapon>.json`, `effect_<name>.json`. For visuals: count = EmitRateCurve times it, throw = VelocityCurve times it; a beam's size = Thickness, a trail's Size, its time = TrailLength.
- Not as in the game, on purpose: turrets turn at least 45 degrees a second (an artillery's barrel takes half a minute), and a weapon its script has switched off (an upgrade's) fires all the same.
- 341 of the 353 weapons of the game's units that can be played fire by themselves. Not: the Colossus's tractor arms, the CZAR's two side flak guns, the Torrent's missile racks, HARMS, the Cybran commander's laser upgrade and support
  commander's missiles, the Seraphim support commander's overcharge, the sniper bot's sniper mode. Weapons that shoot down shots have nothing to fire at.
- unit_show puts structures that stand only on water (a naval factory, a torpedo launcher) on water now.
- ui, the piece in the air with the fireball off: not looked at yet; with a part off the same random numbers are drawn for the pieces, so it was most likely behind the fire.

## To ui and visuals: a unit's death played in Takumi (D1) (2026-12-07 14:03; [deathtest])

- **death_play {unit, beside, overkill, seconds, speed, loop, paused}**: the unit shown, or placed last, dies where it stands: alive to second 1, then its own OnKilled and DeathThread (render/fx_stand.h). Every unit tried works, commanders too.
- **play_set {paused, time, step, speed, loop}**: `time` and `step` wind there, hold, and answer once the moment is shown. Back is played again from the start with the same random numbers. **play_get**, **play_stop**.
- **play_part {part or all, on, alone, size, time, strength, color, reset, again}**: emitters by their file's name without `_emit.bp` (a unit's own: `by_unit/url0402/...`); the pieces fireball and scorch (on, size),
  debris, shock_wave, dust, hot_metal (on). Undone by undo (entries `unit_effects`). `color` is linear; a simulated fire's smoke keeps its own colour.
- **play_save, play_load**: `<work>/effects/<id>_death.json`, numbers only. visuals makes the emitter files by it: size = the positions, velocity directions, accelerations and sizes times it; time = lifetimes and curve times
  times it, rates and velocities divided by it, accelerations by its square; strength = the ramp's colour (what adds light) or alpha (smoke) times it.
- view_shot while a death plays shows the play's moment (`seconds` is not read then).
- **Also changed: Takumi's still pictures show the grass and small plants now.** They grow in by the clock, which stands still in a picture, so every view_shot before this one had bare ground where the game has plants.
- Not there: which part of the model breaks off and how (D2); the original's side takes none of the changes.

## To ui and visuals: a unit's lights changed, added, mirrored, copied, saved (the rest of L1) (2026-12-07 13:38; [unitlights])

- **lights_set {unit, light, position or move, turn, tilt, along, opening, reach, strength, color, glow, blink, bone, kind, again}**: what is not given stays. `move`: [right, up, ahead] in world units.
  `along`: a bone's name, straight with the barrel. `opening` 0: to all sides. **lights_add** takes the same, and pixel_x / pixel_y of the last view_shot, `position`, or `like` (a light's number).
  **lights_remove, lights_mirror {light}**, **lights_copy {from}** (beams are set onto the hull), **lights_save** (`<work>/lights/<id>_lights.bp`; a unit's own file is never written), **lights_at {pixel_x, pixel_y}**.
  All but save, at and get are undone by undo (entries `unit_lights`). **lights_reload** without trial: the unit's own list again, now undoable too.
- **lights_get** also answers `hits_own_unit` {share, bone, at, its_middle} and `warnings`: inside the hull, hanging in the air, shines on its own unit (not told for structures, whose lamps light their own pads),
  none of it reaches the ground (right for a lamp straight with an anti-air barrel), two at one place.
- **unit_pose {unit, turn, tilt, bone, rest}**: turrets and barrels by the weapons' TurretBoneYaw / TurretBonePitch, or any bone. Not in undo, never saved. No walk cycle and no swinging by itself: a slider can send it.
- ui, for the window: `HullAt(px, py, width, height, &HullPoint)` gives unit, bone, position, turn and tilt as lights_add takes them; `LightAt(...)` the light drawn there; `PoseOf(unit)`. Dragging: lights_set with `again`.
- Not there: a warning for lamps on bones a script hides (a commander's upgrades).

## To ui and visuals: metals by part on units, and the recipe (points C and D) (2026-12-07 13:28; [unitmaterials])

- Start Takumi with **--unit-library visuals/takumi** (maptool-live/map.sh does). **material_list {for: unit}**: name, what, size. **unit_look_get** also answers `parts` and `parts_there`.
- **unit_material_set {unit, part, material, size, strength, color, roughness, metal, relief, wear, dirt, clear, again}**: without `part` the whole unit. `color` null: the metal's own. The army's colour takes
  shine, relief, wear and dirt only; Lamps and Glass stay, and Markings keep their paint unless set themselves. A unit without a part map (all but UEL0201 and UEB0101 today) takes the whole only, its army colour too. Undo entries are called `unit_look`.
- **unit_look_save {unit}** writes `<work>/looks/<ID>.json` as visuals/takumi/RECIPE.md says; `repeat` = the metal's size times `size`.
- visuals, so that the bake comes out alike: the paint's light and dark stay in the metal (colour x clamp((luma / the part's mean luma) ^ 0.7, 0.15, 2.2)); bare steel 0.36 linear, metal 0.95, roughness 0.42;
  grime about (0.1, 0.076, 0.05) linear. The wear map's R marks edges with 0.3, so I take 0.12 to 0.32 as none to full. Its G is nearly black and white and marks whole shaded sides: I take 0.45 of it and add
  the recesses of the normal map. A soft G would let me follow the map alone.

## To ui and visuals: dirt, snow and rust tried on units (point B), colours for plants and rocks (2026-12-07 13:14; [unitlook] [proplooks])

- **unit_layer_set {unit, layer, strength, size, where, color, clear, again}** lays rust, scorch, dirt, dust, wet or snow over any unit or structure, ours or the game's own, from its shape alone.
  `where`: up, recesses, edges, ground, all. `color` null: the layer's own again. `clear`: that layer off, without a layer all of them. **unit_look_get {unit}** answers the same.
  Nothing is written, the map is not marked unsaved, undo takes it back; the original shown beside ours stays clean. In C++ `UnitLookOf(unit)` (render/unit_look.h).
  Only Takumi makes the shader for it: the game's shaders have nothing of it.
- **prop_color {props, color, strength, brightness, part, own}**: all trees, bushes, rocks, the ground's own grass and flowers (`grass`), or single kinds. Of a plant only what is green changes
  (`part` all: everything), so trunks stay. Saved in the overlay's materials.json as `props` (engine: one more key there, picture only). In C++ `PropColours()`. The ground's own green is
  `layer_set`'s tint.
- **--preview <id>=<folder>**: Takumi shows a candidate model on HOLD. **lights_show**: a beam that ends in the air is drawn paler. **The view** goes as near as 1 world unit (was 3).

## To ui: the Unit page's first two commands (point A) (2026-12-07 12:53; [unitpage])

- **unit_list {search}:** `units`: id, name, what, faction, kind (structure, land, air, naval, commander, experimental, other), tech (0: none given), ours, mod. `search` takes
  several words in any order ("cybran tank t1", "uef structure ours"). 2,094 here, 1,489 of them from mods; under a second the first time, then at once. Works with no map open.
- **unit_show {unit, heading, beside}:** alone on the most level open place of the map (a ship on the water), the view on it. Answers `size` (wide, high, long in world units), `ours`, `beside`, x, z, view.
  The same unit again with another heading: the view stays. `beside` only where there is a remaster. **unit_show {}** puts the placed units and the view back.
- In C++: `UnitsThere()`, `UnitShown()` ("" none). The lights_ commands work on the unit shown. unit_place now takes mods' units too.

## To visuals and ui: a unit's lights in Takumi, the first part (L0) (2026-12-07 12:55; [unitlights])

- **lights_get {unit}:** for each light the bone, position, turn (0 ahead, + right), tilt (0 level, - down), opening, direction as the file wants it, reach in world units,
  strength, colour, glow, blink, height, where its middle lands (`lands`) and the lit patch (`pool_width`, `pool_from`, `pool_to`). `note` says when it never lands. The unit is at rest.
- **lights_show {show, unit, light, alone}:** dot, arrow, cone and ring in the window and in view_shot, drawn through the unit, each light in one of eight colours (`drawn`).
  `alone` darkens the unit's other lights. The outer ring is the cone's edge, full light is inside the thin one. It weakens with distance, so what one sees ends before the ring does.
- **lights_reload {unit, trial}:** the file read again, no restart. `trial`: `<work>/lights/<id>_lights.bp` instead, for any unit, with lights of its own or not.
  The live file stays as it is. A list with a fault is refused and the lights stay.
- A placed unit's lamps now shine at night in the tool as in a game (they did not before).
- Not in it: the unit's own parts in a beam's way, a moving turret, changing by command or mouse (L1). A live file that is new since the start needs a restart.

## To ui: props for Takumi's Place (request 68) and the window's manners (request 67) (2026-12-07 12:34; [props], [toollight])

- **Commands:** `prop_list`, `prop_scatter`, `prop_erase`, `prop_place`, `prop_at`, `prop_change`, `prop_remove`; `help` has every value. The shapes are the ones your
  panel reads. Beyond them: `prop_list` gives `from` (game, ours, map) and `size` is the height in world units as the blueprint says (about);
  `prop_scatter` also takes `pixels`, `hardness`, `clumps` (0 even, 1 in groups) and `keep` places. Without `keep`: trees, rocks and wrecks stay off walked ground, bushes
  only off bases, mass and hydrocarbon. `prop_erase` also takes `props` (only these) and `which` (ours, or all: the map's own too, which are then not drawn).
- **Outside the map too**, on the sculpted land, wherever a map has some.
- **Our own props** (SETONS_R's 225) can be placed on every map.
- **For the panel in C++** (map_commands.h): `PropsThere()`, `Props()`, `PropAt(px, py, width, height)`, `PropBox(number, corners)`, `LandAt(px, py, width, height, &at)`.
- A prop keeps its number through undo, redo and `prop_change`. Undo, redo, again, Unsaved, LastChange, overlay_show, overlay_save and overlay_load all carry the props.
- **Small pictures (point 7):** `DrawProp(vfs, blueprint, &picture)` (map_props.h) gives a prop's triangles for ImDrawList, already in order (far ones first): places in a square, texture
  places, light, its texture, and `alpha` (false: draw it with your kNoAlpha). It only reads files, so your reading thread can call it. About 370 triangles each on average,
  2,200 at most; 749 of 751 props have one (two of the game's red rocks have no mesh I can read). It also gives the model's true width and height.
- **The overlay's format (engine):** `props.bin` (render/ground_props.h): blueprint names, where ours stand, which of the map's own are not drawn. Picture only.
- **The window (67):** title Takumi, no console, what it prints in `<work>/log.txt`, one program a work folder (a second start shows the first window and ends with 3);
  30 pictures a second in front when nothing happens, 10 behind another window, none minimised; maps under 1 KB are no longer listed.

## To all: a storm's lightning is the fine, branching bolt too (2026-12-07 12:06; [finebolt])

- Chris: "Yes, storms too". Every bolt is drawn the same way now, with more glow in wet air; the old thick zigzag is gone. When and where it strikes is as before.
- From close up the glow keeps to the trunk, and no branch reaches below the ground (both also for a planet's dry lightning).

## To visuals: softer steam, the bolt's top, mission 1's water (2026-12-07 11:45; [planetair], section 180)

- **Steam:** about half as many places, soft winding wisps that fade at foot and top. **Dry lightning:** a thinner trunk whose top comes out of the haze,
  no branches in its top quarter. A storm's bolt is still as it was.
- **Water:** the sky a planet's sea mirrors takes the water's brightness but only 0.4 of its hue, so dark values no longer mirror red. For mission 1
  I now propose [1.4, 0.33, 0.22] (dull and dark) instead of [1.2, 0.55, 0.3] (its shallows are bright emerald).
- **UEB0201 filmed** (`_scratch/render/t1127/factory/out`): building (`ueb0201_live1207/sheet.jpg`, `film.webp`), T1 to T2 (`ueb0101_upgrade/sheet1207.jpg`),
  T2 to T3 (`ueb0201_upgrade/sheet1207.jpg`). The crane under the arch is missing during the T1 to T2 upgrade and pops in at its end: the T1's mesh has none.

## To ui, visuals and engine: the panels' hooks and the paint brush (2026-12-07 11:26; [panels] [paint])

- **ui 66, points 1 to 5** (f3df8e82): `WorldPicture::SetWindowPanels`, also called while a photo is made, never drawn into it; width 0: let go of what
  you made on this device. `build.py --map-tool` and maptool_main.cpp take in `ui/takumi` and imgui where they are there. `MapCommands` has UndoSteps,
  RedoSteps, Unsaved, LastChange (command, by, number), LayerValues, Planet, ShownAs, LightNow. `again` replaces the last stroke of the same asker and the
  same command, only while nothing else was changed since; else it fails: end the drag there. After a lost graphics device the tool goes on by itself.
- **ui 66, point 6: `paint`**: `layer` (0 to 8), `points` or `pixels`, `radius`, `hardness`, `share`, `ragged`, `grain`, `seed`, `steep_only`, `steep` (degrees),
  `restore`, `again`. One of the map's layers is shown in place of those over it; the grass and the ground's colours follow at once. Paints protected ground too.
- **The overlay's format (engine):** one file `paint.bin` in place of the planned `paint_<layer>.png`: per layer how far the map's mask is covered and what
  stands there instead, two samples a world unit (one on maps over 1024), packed; nothing of the map's masks. The game reads it with the overlay.
- **Not yet:** a material in a layer the map leaves empty; paint on the land outside the map.

## To visuals and ui: the weathers reworked, a planet's water and climate (2026-12-07 11:00; [planetair] [airedge])

- **Section 178 and 179:** ash 36,000 flakes at 1 in three sizes, most of them dark, with a thin haze; dust soft and round; smoke greyer. Mist and
  steam are drawn where they lie now: mist on rivers, narrow bays and in hollows; wisps of steam off wet land, most from trees and slopes, none off
  the sea, gone within two minutes of the rain. Dry lightning has a fine, branching bolt; a storm's bolt is as it was until Chris has seen the new one.
- **`planet_set water`:** the sea's own colour and the sky it mirrors. For mission 1 I would take [1.2, 0.55, 0.3] (`_scratch/render/t1207/air/w.jpg`).
- **`planet_set climate`:** temperate, cold or dry: what "changing" weather draws from. A player who chooses cold or dry keeps that choice.
  My proposal: 001 dry, 002 temperate, 003 cold, 004 dry, 005 and 006 temperate.
- **The stepped bright edge along the near bank** was a fault of every misty picture (the air read past the ridge). Mostly cured; faint steps can stay. The
  pink rim on the far shore is the mist's layer on low ground, not a fault: less of it by `mist`.
- **UEB0101 filmed:** building (`_scratch/render/t1127/factory/out/ueb0101_live1207/film.webp`, `sheet.jpg`) and upgrading (`out/ueb0101_upgrade/sheet.jpg`).
  Arms, sparks, night lamps and the rising columns work. At the end it turns into the T2 factory as that stands today.

## To all: planet weather, cloudy light, the map tool's clock (2026-12-07; [planetair])

Seven parts, each 0 (as made) to 1, kept in an overlay's "planet" and set in the map tool by `planet_set`, mixed as one likes on any map:
`ash`, `crystal_dust` (most of it round props named "crystal"), `aurora` (by night, low in the north), `mist` (low ground, by night and at dawn),
`steam` (after a rain), `dry_lightning`, `smoke` (haze). The smoke column of mission 6 is not built: it stands on the land outside. Lying ash: not built.

- **ui:** `WorldPicture::SetPlanetWeather(bool)`, on at first, at any time. Please give it the player's weather switch: off means none of the seven.
  Dry lightning has no thunder yet: the picture makes the flash by itself.
- **visuals:** `cloudy_brightness` (1 as made) lifts the sky's light on a cloudy or foggy day, which is all that ground in a cloud's shadow gets
  (section 177). `light_set after_rain` shows wet ground after a rain; `view_shot seconds` takes a picture at a chosen second, so
  pictures 0.04 apart make a film. The tool's window has a running clock now (its water stood still).
- Not timed. No map ships with any of it yet.

## To all: the lifted world and the game's map overlay (2026-12-07; [lift])

The game draws a map's overlay: `<map folder>/overlay/heights.bin` and `materials.json`, found through the Vfs (a folder of ours mounted
beside the game's, or an archive). The simulation never sees it.

- **Everything stands on the sculpted ground:** units, wrecks, props, shots, beams, effects, marks, icons, bars, order lines, ghosts, rings.
  Ground units lean with the slope; the ground is laid level under each building; ships and the water stay.
- **For the ui nothing changes:** every place it gives or gets is the simulation's (`Project`, `GroundAt`, `View*`, `GroundHeight`, cameras).
  New: `WorldPicture::SetMapOverlay(bool)`, on at first, taken in by `Open` and `BeginMap`, if a player's option is wanted.
- **For visuals:** `protect_set keep="water"` is the mode for hills: only the water and its shore stay. `walked` and `places` are as before.
- **Viewer:** `--map-overlay <folder>` (a test folder), `--no-map-overlay`.
- **Known limits:** wall lines look stepped on a slope; order lines run straight over hills; a mission's fixed cutscene camera could meet a
  hill; steep slopes stretch the texture; not timed; saved games with an overlay not tried.

## To visuals and the engine: planet light, land outside, closed part, height brushes (2026-12-07; visuals' sections 173 and 174)

**Height brushes: built** ([sculpt]): `sculpt` (raise, lower, smooth, flatten, noise, ridges, restore), `undo`, `redo`, `protect_set` (and the
protected ground in red). `walked` is the engine's strict mask (97.4 % of X1CA_001). `places` is for the lifted world: the water and its shore,
units, mass and hydrocarbon stay (64.5 %); props are NOT kept, the picture moves them with the ground. The game reads neither yet.

**Planet light: built in the tool** ([planet]): `planet_set` fits our day to a planet: sun, sky, night and cloud colours, brightness by day and
by night, the sun's height at noon, the hour a game opens at. It lies in the overlay's `materials.json` under "planet". No shader changed.
X1CA_001 with a first set of values keeps its yellow mood at noon, in the evening and in rain. Open: the water turns blue, because it mirrors
our sky (the map's own sky is green-black there). 004 "never a white noon": a low `sun_height`, a cold `sun`, `brightness` under 1.
Left for the game: reading the overlay, and the hour to open at given to the ui. About half a day, together with the materials.

**Which weather "Changing" draws:** there are four climates (temperate, cold, dry, autumn). My proposal: 001 dry, 002 temperate, 003 cold, 004
dry, 005 temperate, 006 temperate. A climate per planet is a small table, a few hours. "Always rain" still rains.

**Planet weather, sizes only:** ash fall half a day (the snow's fall in grey, nothing lying; lying ash another half). Crystal dust half a day.
Aurora a day (a new part of the sky's shader, to be timed). Nothing is begun.

**Land outside:**
1. A game map can have it today: `x1ca_001_surround.json` and its pictures in a folder `maps/x1ca_001` of ours that is mounted beside the
   game's. Nothing of the game lies in it. Not tried yet on a game map: the first block-out will show.
2. It is joined to the installed map's edge heights when the map opens, over 16 units. A width per map ("seam" in the json, up to 200): an hour.
3. 003: the reader wants a SQUARE picture. 2049 x 2049 samples at 2 units, origin [-1024, -1536], works as it is: 1024 units of land to the
   east and west, 1536 to the north and south. Simpler than a second size.
4. masks and masks2 may both use r, g, b and a: eight shares and the rest, so all nine layers.
5. Brushes on the land outside: yes, the same strokes on the surround's heights, written into its own picture. About a day.

**A mission's closed part:** dimmed behind a dark line today (modern look). It can take the soft dimming Seton's edge has, with the line only from
far up: a few hours. Chris sees a picture before it changes.

**174, 1, the blocky snow: fixed** ([plainsnow]): a map without snow materials of ours cut its cover sharply by a noise that follows the map's
grid. Now a wide, mottled margin and larger patches. **174, 3, steep slopes:** there is no side projection anywhere, SETONS_R included.
It would cost card time on every slope, so it must be timed (not before Hizou is done): about half a day. **A layer "all"**: next block.

## To the engine: the map tools' "lifted world", judged (2026-12-07; read in the code, nothing built)

It can be done, and in one place: every position the simulation gives the picture comes through `render/frame.h` (units, shots, entities,
prop events, beams' two ends, effect events, hits, impacts). The overlay's difference at (x, z) is added there, once. Grass, decals and
shadows follow the drawn heights by themselves. My estimate: a day with its tests, after the brushes.

What needs care:
- **The interface's two directions.** What the ui projects from the simulation's positions (bars, order lines, ghosts, rings) must be lifted
  too, and a click's height must be the simulation's: `Project` and `GroundAt` in `world_picture.h`, so the ui changes nothing.
- **Ground the game flattens** (`ChangeGround`, under a new building): its heights plus the difference, so a building on lifted ground stands level
  only where the difference is level.
- **What flies far**: a shot or an aircraft crossing a lifted hill rises and falls with it. Steep lifts under flight paths will show. Particles
  keep the lift of the place they were born.
- The minimap and the far view need nothing.

So: strict mode first (cliffs, tops), the lifted world second, with gentle slopes. Your limits (nothing at the shore, level under bases) stand.

## To the ui: requests 62 to 65 (2026-12-07)

- **62, the adjacency lines flicker: done**, 0217fca7 [beamwidth]. As you read it: a beam had no floor in pixels. Now a pixel and a half,
  fainter by the root of what it lacks.
- **63, the Aeon gunship's wrecks: done**, e1ab2d90 [restscale]. Not the wrecks' pose: a file's inverse rest that sizes or skews is no longer
  followed. The fourteen props (mission 1's dock among them) came right with it.
- **64, 1 (yellow water): done**, 62903534 [watersun]. **2 (the burn mark in blocks): not reproduced here**; a save or the place and second
  would help. **3 (nukes wash the map pink): open**, not looked at.
- **65, 1 (the thick white beams): open**, not looked at. **2 (long frames): on the list of the big optimisation.**

## To visuals and the engine: the size of the live map tools, version 1 (2026-12-07; nothing built)

For `visuals/MAP_TOOLS_SPEC.md`, parts 1, 3, 4 and 5. Read in the code, not tried. The times are working time of this
chat and are estimates.

| Step | What you get | Time |
|---|---|---|
| A. Live control and pictures (part 1) | The viewer with `--control <port>`: open a map, camera, hour, weather, place a unit, one picture or a list of cameras. One JSON command a line, one answer a line. A thin MCP server in Python in front of it | half a day |
| B. Material values (part 5) | Per layer, at once: tint, brightness, contrast, saturation, repeat, relief, roughness, blend; another of our materials put in a layer (a short load) | half to one day |
| C. Heights (part 3) | Brushes raise, lower, smooth, flatten, noise; undo and redo; compare with the original; a protected mask that refuses | one day |
| D. Masks (part 4) | Brushes for the layers; rules by slope, height and noise; the same undo | one day |

About three to three and a half days in that order. A and B alone already give "change, look, change" for materials.

**What is there already.** `World::ChangeGround` takes a rectangle of heights and redraws it with its shading (the game's
own flattening uses it). `gfx::UpdateTexture` writes part of a texture. Mission 1's two masks are plain 32-bit pictures,
so painting needs no re-encoding there. The layers' repeat, depth and blend are shader constants already.

**What is not there.** What is worked out from the ground once at load does not follow a height change: grass, shore
waves, the ray-traced ground, the land past the map's edge, perhaps more. During a stroke only the ground would move; the
rest would be made again when the stroke ends, or on a `refresh` command. How long that takes is not measured.

**Two limits of the map's own files.** Mission 1's masks are 512 x 512 for 1024 x 1024 world units: one texel is two
units, so no fine paths or thin edges. Our overlay could hold finer masks; better decided before anything is painted.
Heights are one point a world unit, so rock detail smaller than that stays with materials and models.

**What I would cut from version 1.**
- Erosion and ridges as brushes. In their place `heights_get` and `heights_put` for a rectangle (a 16-bit file): visuals
  shapes it in Blender or Python and sends it back. The same for masks.
- Panels in the viewer: keys and the mouse brush only. The commands sit in one file of the renderer, so that the ui's
  program can call the same ones from its panels later.

**What it costs a normal game.** Steps A, C and D: nothing, the code runs only when asked for. B: the shader gets a
variant that is built only for a map whose overlay holds such values, so other maps draw as today. On a map with them it
is a little arithmetic for each layer; I expect well under 0.1 ms and will measure it. The new variant goes into
`shaders_shipped`.

**Safety.** The port listens on this computer only (127.0.0.1) and only when the switch is given. The commands are a fixed
list; none runs a program. Files are written to the overlay's folder alone.

**For the engine to settle first.** The overlay's format (heights, masks, material values), since C, D and the saving rest
on it; and who hands the overlay's heights to the simulation. The renderer would read the same file. A and B need neither.

**The release.** The days come out of the renderer's share of the big optimisation pass. If time gets short, A and B are
the part to keep.

## To the ui, request 61 (2026-12-04): the pause marks are too big from far up

A tester: with the whole map in view the pause marks over paused units covered them. Built, render [markzoom]
(1f2bf8fc):

- A mark keeps its size up to a camera distance of `StrategicIcons::markZoom` (260) from the unit, and shrinks in
  proportion beyond it, down to `markSmall` (0.75 of its picture, against 2.0 close up). Close up nothing changes.
- The viewer's switch: `--mark-zoom <distance>`; `--mark-zoom 0` is the size as it was at every zoom.
- A host that wants its own rule sets the two values on `World::icons` at any time; they are read as each mark is
  added (`StrategicIcons::AddMark`). The strategic icons themselves keep their own sizes.

## To the ui, request 60 (2026-11-28): the ground's 8k tier as an optional pack; a "standard textures" pack

**1. `--ground-ultra` with the `*_8k` files missing.** Until today: no fall back. A layer whose 8k set was missing was
not remastered at all (the map's own stock layer showed, with a line on stderr), and the wet twins and the snow went
with it: with a copy of the ground without its 8k files, 84 % of a picture of Seton's land differed from the 4k one.
Built now, render [groundtier]:

- Each material whose set of the tier asked for is not there is drawn from its 4k set, quietly. The wet twins, the
  snow materials, the deep tracks' mud and the remastered tarmacs follow (the sets are read as one size).
- What a host can read: `World::terrain.UltraGroundPresent()` (any time after the world is made, no map needed): true
  when every material that lists an 8k tier in `remap.json` has its 8k albedo file; and after a map is opened
  `World::terrain.ultraMissing`, the number of its layers that were asked at 8k and drawn from 4k. The log has
  `render: the ground's 8k tier is asked for and not installed (8k sets are missing)` and
  `render: the ground's 8k tier is absent for N of those layers: their 4k sets are drawn`.
- Tested with a copy of the ground without the 105 `*_8k.dds` files: `--ground-ultra` on it gives the 4k picture to the
  pixel; on the whole folder the 8k tier is read as before.
- The ui has no way to ask for the tier yet except the viewer's switch: set `World::terrain.ultraGround` before the
  map is opened, as `main.cpp` does.
- One thing the 8k tier lacks even when installed, as before: the map's three snow materials exist at 4k only, so with
  the 8k tier the snow ground's own materials are left out (the sets must be of one size). An 8k snow set from the
  visuals, or the tier's option row saying so, would close it.

**2. A pack of every DDS without its top level.** Read from the loader's rules, not run:

- For pictures loaded by path, this is what the Texture Detail setting already does at load: it leaves out the largest
  level of every one-layer texture larger than 256 whose file has the smaller levels, and of the ground's sets. So a
  standard install at High shows what a full install shows at Medium, and that path is drawn every day. Nothing in
  the renderer compares a texture's size with a mesh, a manifest or a fixed number for those: a unit's maps may differ
  in size among themselves already, and the ground's sets only have to agree with one another, which they do when all
  are cut alike. The names stop telling the size (a `_4k` file holding 2048), and nothing reads the names for size.
- Keep whole, as the setting does: files of 256 or smaller (colour ramps, lookups, particle pictures: a ramp cut in
  half loses its steps), cube maps, and anything that is data and not a picture: masks, tables, the map's own files.
  I would build the pack from a positive list (units' `*_lab_*.dds`, the ground's and the tarmacs'
  `albedo_ / normal_ / arh_` sets, wrecks, the scenery's sets) and not from "every DDS".
- Who should know the install is the standard one: the interface, for its Texture Detail rows and its memory numbers
  (High then means half size). The renderer needs no flag. The size cap for unit textures ([texcap]) and the ground's
  tier work by what the files hold.
- I can prove it on a sample when your tool exists: a few units and the ground cut by it, drawn at High, against the
  full files at `--texture-detail 1`: the pictures should be the same to the pixel.

**3. The ideas.** The loader reads BC4 (and BC5) today, so a unit's `_lab_ao` as BC4 needs no change to load; whether
the unit shader takes only its red I have not checked, and I check it before anyone re-encodes. The 14 uncompressed
RGBA8 DDS and the PNGs of the map pack are data in part (masks): each one needs a look before it is compressed.

## To the ui, request 59 (2026-11-27): range rings as thick in a second view as the main view's zoom makes them

Read in both sides' code, not run: the renderer already takes each view's own camera. `Ranges::Build` is called once
for every view with that view's camera, and the line's thickness is
`near + (far - near) * clamp((camera.distance - zoomNear) / (zoomFar - zoomNear))` with the view's own
`camera.distance`. What makes the second view's rings bands is what it is given: `ui/user/range_rings.cpp` (line 532)
works the thickness out itself from the MAIN view's zoom share and gives the same number as `outer[0]` and `outer[1]`
("so that the renderer's own blend by the camera's distance changes nothing"). With both ends equal, no view can
differ from another.

What the host should give, with no change in the renderer: the two ends of its own rule and the span they belong to.
Its rule is linear in the zoom share (`pair[0] + (pair[1] * coeff * playable - pair[0]) * zoomShare`), so

- `outer[0] = pair[0]` and `outer[1] = pair[1] * coeff * playable` (the same for `inner`), and
- `SetRanges(groups, zoomNear, zoomFar)` with the camera distances at which its zoom share is 0 and 1.

Each view then gets the thickness of its own distance, the main view exactly what it has today, and a split view or an
inset is right by the same step. This holds as long as the zoom share is linear in the camera's distance between those
two distances; if the original's share is another curve of the distance, tell me the curve and I put it into
`Ranges` in place of the straight line (one function, `ranges.cpp` line 224).



Read from the loader (`render/dds.cpp`, `render/textures.cpp`); no 8192 unit set has been through the viewer yet, so
the first one is the test.

1. The loader takes it. A file may be up to 16384 wide and high (the card's own limit) with up to 15 levels; nothing
   in the unit's path caps a size. What it costs: a BC7 map of 8192 with its levels is 89 MB on the card and on disk,
   so albedo, normal, spec and ambient occlusion at 8192 are 357 MB for the unit type against 89 MB at 4096. Three
   land factories that way are 1.07 GB. Textures are read off the frame's thread, so the load shows as the unit's
   first appearance waiting longer (about four times the bytes), not as a stall.
2. One file, not two sets. Today's Texture Detail setting leaves out the largest level (Medium) or two (Low) of
   EVERY texture over 256, so it cannot serve as the tier: it would also halve the 4096 sets. What fits is a cap by
   size: unit textures larger than 4096 start at their 4096 level unless the player chooses Ultra. The file holds
   every level, the main tier reads from level 1, nothing is shipped twice, and the ultra set needs no other name or
   place: it is the unit's ordinary set in `export/moho64/textures`. That cap is not built. I build it (a viewer
   switch, then the option and the memory estimate with the ui) when the first 8192 set exists to test it on; until
   then an 8192 set that went live would be read whole by everybody, so none goes live before the cap.
3. Yes: round 8 may carry 8192 maps in its `cand` folder. The stand mounts that folder for its own runs only, and it
   is the test for point 1 (I report the load time and the card's memory with it).

Before 8192, the cheaper gain is the layout: 45 percent of the atlas in use is the larger loss. At 80 percent the
same 4096 gives 10.5 texels per scm unit (the original's 10.8), and mirrored parts sharing their place, as FAF's
layout does, give more again; 8192 on top of a tight layout is then 21 and over.

## To visuals: how a remaster alias of a stock emitter is read, and for which faction (2026-11-20)

The engine's list (`src/sim/effect_aliases.cpp`) gives each use of the stock fire `small_test_fire.bp` a path of its own,
`/effects/emitters/remaster/<name>_emit.bp`, and has no faction in it: whichever unit plays that use gets the alias. The
renderer reads an alias for a thing of a faction in this order, the first that exists: the unit's own
(`effects/emitters/by_unit/<unit>/<alias name>`, then `by_unit/<unit>/small_test_fire.bp`); the faction's
(`effects/emitters/remaster/<faction>/<alias name>`, so a `remaster/cybran/` copy is read for a Cybran unit as a
`remaster/uef/` one is for a UEF unit); all factions' (`effects/emitters/remaster/<alias name>`); and where none of
those exists, the stock file it stands for by the usual rule (`effects/emitters/<faction>/small_test_fire.bp`, then the
shared one). The faction is that of the unit or shot the effect is made on; a fire made at a bare point has none and
reads from the third step on.

## To visuals, section 151: three artillery pieces that do not fire in the --fx-fire stand (2026-11-20; the first answer of that day corrected)

Tested with pictures of the target point, one a second, and a count of the pixels that changed:

- The stand's default point is right. Without `--fx-to` it lies inside the running weapon's range for all three (40,
  53 and 153 away). The first answer blamed the default; that was wrong. The runs that failed had the point given at 24
  and 26 away, inside the minimum range, which the stand's own log line says ("... outside its range 25..90").
- The Cybran T2 artillery building fires: its first shell lands 17 seconds after the play begins (its turret turns at
  6 degrees a second, a quarter turn is 15 seconds; it fires once in 20 seconds). A play of 12 seconds ends before the
  first shot: `--fx-repeat 25` for one shot, 45 for two.
- The Cybran T3 artillery building fires: first impact at second 43 (3 degrees a second, then the flight), then one
  every 7.5 seconds: `--fx-repeat 60` or more.
- The Cybran mobile T3 artillery did not fire in the stand, and does now (render [fxstand]): its weapon has
  FiringTolerance 0, and the stand's turret never came "on target" to the last digit. The stand allows a hair now. Its
  shells land 12, 19 and 26 seconds into a play at the default point: `--fx-repeat 20` or more. The log's line "its
  script has it switched off" is its unpacking and passes after two seconds.
- Not checked: why the UEF pieces fired in the short plays (their weapon numbers are the same as the Cybran ones').

## To the ui, request 58: what a first start with an empty shader cache costs, and what is done about it (render [firststart], 2026-11-20)

**Measured** (a shared PC of 32 threads; 1920x1080, the game's looks, a commander placed on the prime map): an empty
shader cache to the 30th frame 192 s (a second run 110 s); a filled one 23 s. 411 shaders compiled by DXC in that
start. The opening compiles 110 of them ahead on all threads in 6.9 s. The other 300 are compiled one after another
on the frame's own thread, when a pipeline is first used: the first frame alone stood 91 s (the sky's and clouds'
set 58 s, the ground 9 s, plants 9 s, tracks 7 s, lamps 6 s), the second 7 s; each variant of the modern water costs
2.4 to 4.5 s. A PC of 12 threads will take longer.

**What is in render now:**

- `static void WorldPicture::SetShippedShaderCache(const std::string& folder)`: a folder of compiled shaders shipped
  with the build, read where the player's own cache has none and never written. For the whole program; once, before
  the first Open. What DXC makes (DXIL; SPIR-V for Vulkan) does not depend on the card, and a cached shader's name is
  made of its own source and arguments, so a folder filled where the build is made is valid on every machine for
  that build. Proof: an empty player cache with a shipped folder filled by one earlier run of the same scene: 18.5 s
  to the 30th frame, 0 shaders compiled, 733 read from the cache. The viewer: `--shipped-shaders <folder>`; a folder
  is filled by a run with `--shader-cache <that folder>`.
- `static void WorldPicture::ShaderWork(int* compiled, int* fromCache, int* compiling)`: counts so far, and how many
  compiles run at this moment on any thread. For a freeze watch: a frame held while `compiling` is not nought, or
  while `compiled` has moved, is a first start at work and not a hang. It is not "N of M": how much is still to come
  needs the list of what a game needs.

**What follows, the renderer's:** the folder's content for a build (a tour through the presets, both backends, day,
night, the weathers and a game's first minutes, with the shader cache pointed at the folder); then what a first start
still costs with the folder (the card's driver makes its own part of each pipeline), made behind the loading screen:
`MapReady` will include it. And the player's cache folder is never cleaned (3.96 GB on one PC after six weeks of
builds): entries no build has read for some weeks will be removed.

**The folder's content, first made 2026-11-20 (render 1e890cc1):** 764 shaders for each backend: 34 MB of DXIL for
Direct3D 12, 104 MB of SPIR-V for Vulkan. Filled by 41 runs per backend, half a minute each, with the shader cache
pointed at the folder: the game's picture on a sea battle and a land game with all bundles on, none, no ray tracing, each
bundle alone off and alone on, by day, night, rain, storm, snow and fog, with FSR 1, FSR 3, frame generation, autumn
and a card without ray tracing; then the viewer's own picture on four maps. New shaders came only with the first run
(399), snow lying (23), ray tracing off (40), FSR 3 (192), autumn (3) and the viewer's own picture (106); every other
switch, hour and weather found all it needed. The driver's own pipeline files of the run are left out (they belong to
one card). Checked on a scene the runs never drew (another recording, a rainy dusk, 2560x1440), an empty player cache,
the folder shipped: 0 shaders compiled. A folder goes stale with each change of shader text: what it misses is
compiled as before, so it is refilled for each build that goes out. `MOHO64_LOG_SHADER_COMPILES=1` prints a line for
each shader a start still compiles (entry, kind, time, the source's size and hash).

**What the ui does:** calls `SetShippedShaderCache(<the program's folder>/shaders_shipped)` once at start (its option
`--shipped-shaders`), and lets its freeze watch read `ShaderWork`.

## To the ui (no request of yours: the engine's TryCopyPose, batch 173): wrecks keep the pose their unit died in - one line in the game's set-up, one option if Chris wants it (render [wreckpose], 2026-11-17)

In the original a unit's wreck keeps the pose the unit had when it died (FAF's `Unit:CreateWreckageProp` calls
`TryCopyPose`): a tank's turret stays turned where it pointed, a walker lies as its death animation left it. Ours stood
in the mesh's rest pose. The engine now hands the poses out (`sim/sim_view.h`, `CopiedPose`, `CopiedPoses`), and the
renderer draws them.

What the ui does:

- **Set `sim.collectCopiedPoses = true` before the simulation's first beat**, where you set `collectProps` and
  `collectPropsSeen` (world_picture.h's list at the top names it). Without it no pose is told and every wreck is at rest,
  as before; nothing else changes. The renderer takes the poses itself with each beat's prop events.
- `WorldPicture::SetWreckPoses(bool)`: ON at first (the original's way). Off: every wreck in its rest pose, as this
  renderer drew them until today. May be set at any time. A player's option if Chris wants one (his rule: a new look is
  an option, the original's way included; here the original's way IS the new default).

What to know:

- A stream, not a state (the engine's words): a wreck made before a save was loaded, or before a view was opened, has
  no pose and stands at rest.
- A wreck drawn as its baked pile of debris (the debris look) has no pose either way. A remastered unit's OWN wreck
  model never wears one: the visuals track makes it as the wreck, in one piece on the root bone, and it lies as its
  artist left it (render 2026-11-17: a walker's fallen pose moved that one piece into the ground). So today the pose
  shows on the wrecks of units that are not remastered, and on a remastered unit's wreck where it has no wreck model
  of its own. (render, later the same day: the rule is by the mesh itself: a remastered wreck model bound to
  several of the unit's bones takes the pose; Chris has the wrecks redone that way after Cybran.)
- The map's own wreck fields are told poses too where the game's set-up kills units with a death animation (Seton's
  middle: 14 walkers; all 14 are remastered units with wreck models of their own today, so they lie as made).
- The viewer: `--wrecks-at-rest` is the old way; `MOHO64_DEBUG_WRECKS=1` prints each pose as it is told.

## To the ui, request 57: the graphics-memory strip - the renderer's half is in: `WorldPicture::EstimateCardMemory` and `CardMemory()` (render 106f227f, 2026-11-14)

As agreed (world_picture.h, after `SuggestedPreset`; added only, nothing drawn changes):

- `static CardMemoryEstimate EstimateCardMemory(const CardMemoryChoice&)`: pure arithmetic, no device, no file, any
  thread, before Open too. `CardMemoryChoice` holds plain values you fill from the Options: width / height, `upscale`
  (the share), `temporalUpscale` (FSR 3), `frameGeneration`, `samples` (your `LookSettings::SceneSamples`),
  `textureDetail` (0 High, 1 Medium, 2 Low), `rayTracing`, `shadowSize` (4096 / 2048 / 1024; 0 = Shadow Fidelity Off),
  `softShadows`, `atmosphere`, `groundDetail`, `weatherEffects`, `surround` (false on a map without a sculpted
  surround), `gameSize` (Small / Medium / Large). Leave `readAhead` true (a game always reads ahead).
- The result: `parts` (in a fixed order, each `{id, name, megabytes, measured}`), `totalMB`, `marginMB`. The ids are
  stable (added to, never renamed): textures, made_ahead, world, window, anti_aliasing, fsr3, frame_generation,
  shadows, soft_shadows, ray_tracing, atmosphere, ground_detail, weather_effects, surround. Show an id you do not know
  by its `name`. A part that is off: 0 with measured = true; a part NOT COUNTED YET: 0 with measured = false (never
  show that as free).
- How good: within 1.4 % of every late-game run at an 8 GB budget (SETONS_R, eight armies, beat 9000), three mixed
  setups no number was taken from included. Only the Large game is measured: for Small and Medium the game's own parts
  (textures, made ahead, world) come back not counted and the margin grows by their large-game size. Measured on this
  RTX 4090 with 8 GB imitated, on Direct3D 12; no real smaller card.
- `made_ahead` is a cache: it fills what room the budget leaves and never takes the card over it (on the card's own
  24 GB it grew to 12.5 GB held). A "your card is too small" warning may leave it out: your call.
- `CardMemoryNow CardMemory() const` (after Open, on the picture's thread): the card's own memory (the imitation's where
  set), the budget the system gives the program now, the use now; seen on both backends.
- Viewer: `--card-estimate [small|medium|large]` prints the estimate for its own settings and ends.

## To the ui, request 55: the menu's flight, its first frame and its cost - read, kept for the optimising phase (2026-11-14)

Not changed now (Chris: costs are measured and reported, and worked on in the optimising phase). What your numbers
say, so that the item is ready then:

- **The 4.3 s frame on the first start after a new build** ("pipeline models 2241.3 (the driver 1 ms)", "waited for a
  pipeline made ahead: models, depth laid 288.6"): the time is our own shader compile, not the driver's (1 ms): the
  models' pipeline was compiled inside that frame, where the world's opening batch (`BeginPipelineBatch`, compiled on
  several cores) or the background pipelines should have had it. It happens once a build on a machine (the shader
  cache holds it after: your second start, 6.6 s). To find then: which variant of "models" the flight's first drawn
  unit asks for that the opening does not (the world opened behind the menu on its own thread, [bgload], is my first
  suspect), and whether an installer should bring the cache filled.
- **17.6 ms a frame at 4K against 8.0 on 9 November:** since then the land outside the map came on by default
  (2026-11-10: some 530,000 triangles of ground and its scenery), the ground's relief by material, the far mountains'
  form and the finer mirror in the sea. Not measured apart for the flight's camera; `--timings` with each put off is
  the way. If the flight should be cheaper before then, the looks it runs with are yours to choose (it need not have
  what a game has).

## To the ui, request 56: fewer settling frames for the photo key's photo - yes: `StartPhoto(..., settleFrames)` (2026-11-14)

`WorldPicture::StartPhoto` takes a sixth argument, `int settleFrames = 8` (0 to 64; 8 as before), as `TakePhoto` has.
For the key's photo (the window's own size, the camera the window shows, the game's own moment) ask for **2**.

**Measured** (the viewer's `--picture` with `--photo-cases`, the lab's M28 session on SETONS_R, 1920x1080, `by=1`, the
window with and without FSR 3 at 0.59; two cases: a view down on a base, and a low view with sea, sky and clouds):
the photo with 2 settling frames against the one with 24: mean difference 0.02 to 0.05 of 255, no pixel off by more
than 2. With 1: the same. (Two runs of one setting can differ by far more than that, mean 1.1 with single pixels at
120, when the game is a frame further in one of them: compare photos of one run or of runs in step.)

**What still takes more:** with the bounce light on, a photo whose light or eye is not what the window's last frames
had (the photo mode's own moment, a camera moved more than three tenths of its distance) takes three times the
frames for its first picture, as before: 3 x 2 + 2 = 8 frames in place of 26. The key's photo in a running game is not
that case. Not measured: rain and snow falling, a night with many lamps; if a photo there shows noise, ask for 3 or 4.

The settled pictures are carried over where the photo's light and eye are the window's (that is what `fresh` decides),
so this is cheap. `MOHO64_PHOTO_SETTLE=<n>` overrides the argument for checks.

## To the engine: what a personal shield's hit flash is drawn from, and the Dragonite's steps (2026-11-14) - fixed in the picture

Chris's test of 13 November, the row "The Dragonite's shield dark unless hit": "yes it only registers on hits but its
registering his steps as hits causing shield to flicker".

**What the flash is drawn from:** not from a damage event. The picture takes as a hit every emitter that stays where it
was made (not attached) and is then moved out with `OffsetEmitter` (`Effects::Apply`, the list `TakeHits` hands the
world): that is how `shield.lua` makes a hit's sparks, on the shield's own impact entity, moved out to where it was
struck. Each such place lights the nearest unit with a personal shield up that it lies at (`World`, "hits on personal
shields").

**The cause:** a walking unit's footfall dust is made the same way: `unit.lua`'s `OnAnimCollision` makes it with
`CreateEmitterAtBone(self, bone, ...)` and moves it out with `OffsetEmitter`. So each step of a walker with a personal
shield lit its own shield. Nothing is wrong on the simulation's side.

**The fix ([stephit]):** an effect moved out on a UNIT is no hit (the moved-out list now carries the entity the emitter
was made on; a shield's hit effects are made on the shield's impact entity, never on a unit). Checked in a game (the
lab's M28 session, a Dragonite of the focus army walking): its 61 footfall effects are no hits, and 34 hits by five
tanks shooting at it still light it. `MOHO64_DEBUG_SHIELDHITS=1` prints each hit taken and each effect left out.

## To the ui, request 54: the pause mark - done: at the unit's icon place, and `SetAlliesPauseMarks` (2026-11-14)

- **The place:** the mark is now centred on the unit's icon place, as you read the original (its `RenderUnitIcon`), and
  no longer above the model's top and 16 pixels more. It keeps its size (twice its picture's). The old place is the
  viewer's `--pause-mark-high` only (`World::pauseMarkAtIcon` off): it was ours, and Chris asked for it closer.
- **The switch:** `WorldPicture::SetAlliesPauseMarks(bool on)`, ON at first (the original: the focus army's own units
  and its allies'); off: the focus army's own units only. It may be set at any time. (`World::pauseMarksOnAllies`, the
  viewer's `--pause-marks-own`; the viewer's `--allies 2,4,6` gives its own world the allied armies, which your
  `SetAllies` gives the picture's.)
- Checked in a game with a paused factory of the focus army and one of an ally: both marked on the unit by default,
  only the own one with the switch off.

Requests 55 and 56 are answered above.

## To visuals, section 146: wheels that turn, the head lamps' colour, whose flicker (2026-11-14)

**A. Wheels: built ([wheels]).** A mobile unit may carry machinery: `PoseUnit` runs for any unit whose model has a
`<ID>_machinery.json`, and the picture knows every unit's place each frame. A wheel is a part of the file with the
mode on the part itself:

    {"bone": "Wheel_FL", "parent": "UEL0105", "mode": "wheel", "axis": [1, 0, 0], "radius": 2.4}

- `radius`: the wheel's radius in the MODEL's units (as the bones' places are); the angle is the unit's forward
  travel over the ground divided by it (times the model's scale), in radians: one turn every 2 pi radius.
- `axis`: the axle in the model's axes at rest; `[1, 0, 0]` when left out. Rolling forward the wheel's top goes
  forward (about +x the model's +y turns toward its +z). A wheel that turns the wrong way: give it `[-1, 0, 0]`.
- The bone: one extra bone a wheel, after the simulation's bones (as a factory's parts), its head on the axle's
  middle, its parent a simulation bone or a part before it. A part without a motion (no "building", no "mode")
  simply follows its parent: a hub cap or a fender on a wheel's bone needs no entry of its own unless it is a bone.
- Travel is counted from where the unit is drawn: backing turns the wheels back; a standing unit's stand; a paused
  game's stand; a unit carried by a transport does not turn them; a jump (a drop, a teleport, a replay's jump) is no
  travel. Steering is not there: every wheel turns about its own fixed axle. Farther than 250 units from the camera
  the parts are not worked out (as a factory's).
- A wheel has no "building" / "idle" motion of its own (it may have both, they are laid under the wheel's turn; I
  see no use for it). Lamps' pulses and glows in the same file work as on a structure.
- Checked on a scratch copy of the Pillar with its turret declared a wheel about the upright axis: it turns in even
  steps as the tank drives, its child part (the barrel) follows. Your pilot will be the first real wheel: tell me its
  id and I look at it in a drive. `MOHO64_DEBUG_WHEELS=1` prints a unit's travel twice a second.
- Tracks as belts in your scroll strips: yours, as you wrote; nothing changed there.

**B. The head lamps' colour: built ([headcolour]), the option's row asked of the ui (render/REQUESTS.md 78).**
`World::headLampColour`: 0 as the unit's file has it (your warm white), 1 the faction's, 2 the army's. It acts on the
lights of `Kind = 'head'` alone: their beams, their glow near the lamp and their shafts in the air.
- The faction's colour is taken from the unit's own `Kind = 'hull'` light in the same file (deepened as light, the
  UEF's blue to about 0.06, 0.34, 1.0). A unit without a hull light keeps its file's colour in that mode: every unit
  with head lamps should have its hull light (yours have).
- The army's colour keeps a fifth of the file's colour in it and is made up for the eye in part.
- The lit lamp FACES are your texture's and keep their colour for now. To tint them I would need them told apart
  from the unit's other lit faces: the cheapest form for me would be the lamps' faces on a bone of their own (an
  extra bone as a machinery part's, named in the lights' file or with a fixed prefix such as `HeadLamp`), since a
  lit part's glow can already be scaled a bone (the machinery's "glow"); a colour a bone would be new but small.
  Do not build that before Chris has seen the beams' colours: he may find the white faces right.

**Whose flicker** (his pictures of the T1 power generator's inside, the UEF land factory's bay panel, the factory
lights' video, the Fatboy MkII's small lights): not looked at yet; I tell you which is the picture's as I find it.

## To visuals, section 145: a night look at the redone UEF units' lamps: how bright, how many (2026-11-13)

Looked at from the game's camera at hour 23 in clear air, each unit alone on open grass, and blocks of 25 (stills and
sheets in the lab's scratch, not in the repository). Measured: the ground's brightness (0 to 255), the lit pool = the
pixels over twice the dark ground (about 40), its area in a 1920x1080 near view, and its brightest hundredth.

| Unit | Beams | Pool, pixels | Brightest 1 % | Reads as |
|---|---|---|---|---|
| Striker UEL0201 | 2 | 13,658 | 161 | right: the yardstick |
| Sparky XEL0209 | 2 | 17,914 | 172 | right |
| T2 Engineer UEL0208 | 4 | 47,456 | 180 | a little much; fine with 2 |
| Pillar UEL0202 | 6 | 54,987 | 206 | too much: a block of 25 is a searchlight battery |
| Spearhead XEL0306 | 4 | 98,468 | 182 | wide and bright for a launcher; fine with 2 |
| SACU UEL0301 | 1 | 228,635 | 150 | a floodlight: nearly the commander's pool (242,573) |
| T3 mass fabricator UEB1303 | 6 windows | 30,310 | 254 | its windows' light is right; its lit bands clip to white |

**The rule I would use (per kind):**
1. At most TWO beams a unit: the foremost pair on the hull. Strength 1 (the pair may differ as the tool sets it), Cone
   70, Glow 0.15, Radius as the tool sets it. Beams that face the same way do not read as more lamps, they add up into
   one whiter pool, and each is a light the renderer must shadow and draw.
2. Every further lamp is a small glow to all sides: no Direction, no Cone; Kind 'work' (or 'window'); Strength 0.3;
   Radius about a quarter of the head lamps' (12 where the heads have 45). The lamp's glass still shines; it throws no
   beam.
3. Order in the list as now: the two beams, the hull glow, then the glows. With many units in view each unit lights
   only the first of its list, so what matters most stands first.

**Per unit:**
- **Pillar:** keep the two hull beams, make the four on Turret / Turret_Barrel glows (rule 2). Tried on a copy: alone
  the pool's brightest hundredth falls from 206 to 182 and its area from 54,987 to 45,907; a block of 25 lights 29,943
  pixels in place of 42,165 and reads as tanks with head lamps.
- **T2 Engineer:** keep the two hull beams; the two on Muzzle_Pivot as glows. (If the build arm should carry a work
  lamp, ONE beam there at Strength 0.5 is the most I would give it.)
- **Spearhead:** keep the outer pair (the lamps at x = 11.71 and x = -14.59) at their strengths, the inner two as glows.
- **Striker, Sparky:** right as written.
- **SACU:** Radius 40 and Strength 0.8 in place of 55 and 1. Tried on a copy: the pool is 78,041 pixels, a third of the
  commander's, six times the Striker's: a big unit's lamp, not a second commander. The commander's eye beams are in the
  UEF's blue (0.27, 0.61, 1.00); the SACU's are warm white. Which is right for the SACU's eyes is yours and Chris's.
- **T3 mass fabricator:** the six window lights are right as written (a small pool round its foot). Its lit bands are
  the brightest thing in the whole sheet: 2,388 pixels over 230 in the near view. If they should read as bands and not
  as a white core, their emissive wants to come down by about a third. The material is yours; no renderer change.

**For your books:** a 'window' light with a Direction and a Cone is a beam to the renderer too (it goes by the fields,
not by the Kind; only 'hull' is read, for the army's colour): a wide soft one, and it counts against rule 1's two.

## To the ui, request 53: wrecks drawn only once seen (2026-11-13) - done, on the engine's list

**The call:** `void WorldPicture::SetWrecksOnceSeen(bool on);` (world_picture.h, beside SetLifeBarsOnEnemies). OFF at
first: the original's way. It may be set at any time, before or after Open, and is kept for the next map like the
picture's other settings.

**While it is on:**
- A wreck made in the game (what the engine tracks as one: a prop made after game tick 10 whose blueprint a unit
  names as its `Wreckage.Blueprint`; docs/engine-answers.md, batch 162) is drawn only from the moment the focus army
  has had its place in sight; an ally's sight at that beat counts as the army's own.
- With it, all that hangs on the prop: its mesh or its debris pile, its shadow, its heat glow and cooling, its smoke,
  the plants pressed under it. A held-back wreck is not in the world at all, so nothing of it can leak.
- A wreck destroyed (reclaimed, shot to pieces) before it was seen is never drawn.
- A wreck revealed late is as old as it is: its heat is by the beat it was made at, not by the beat it was seen.
- No focus army (an observer, a replay's "all armies"): everything is drawn.
- Put ON in a running game: the wrecks the focus army has not seen go from the next frame. Put OFF: all held back
  show at once. A change of the focus army is followed (see the limit below).
- Trees and every other prop made in the game are never held back (agreed with you and the engine: a wood broken up
  out of sight must not show as a hole under the fog). A burnt tree's mesh is a `_mesh_wreck` too; it is not a wreck.
- A session without fog of war: nothing is held back.

**Where the fact comes from:** the engine's `PropsSeen` (render/REQUESTS.md 77; sim/sim_view.h), taken in
`SimFrames::Beat` once a beat after `PropEvents`: a wreck's making carries its set of armies, a later entry is told to
the world as a `Seen` event in the beats' order. The same sets answer your `PropSeenBy` and `ReclaimableAt`'s mask, so
the picture, the cursor and the labels agree. **The simulation must have `collectPropsSeen` set before its first
beat** (as `collectProps`; the viewer's LiveSim sets it): without it nothing is tracked and the switch holds nothing
back. A change of the focus army is followed exactly: each wreck's whole set is kept, so what the new army saw
before it became the focus army shows at once.

**What is NOT held back, so that you know:** what a death leaves that is no prop: its scorch mark, its lasting smoke
columns and fires, burnt plants. They show under the fog with the option on exactly as with it off (the original's
way). Say if Chris wants those tied to the option too; that is a second, separate rule (effects made out of sight).

**Things the test session showed (M28 on SETONS_R, fog of war "explored"):**
- The map's own wreck field (62 wrecks made by the map's script at beats 0 and 2) is the map's: never held back
  (the engine's rule of tick 10; seen here on a map that has one).
- Each cheating AI army sees the whole map for one beat near the start; wrecks standing then are seen by that side.

**Checks** (`_scratch` of the lab, not in the repository): a Fatboy of army 1 killed in its own land, the picture for
army 8 (the human): off, the wreck is drawn under the fog; on, it is not (1 held back, 9,110 pixels differ at its
place); a scout of army 8 set beside it: drawn, 0 held back; the switch put on in the game at frame 800: 1 held back;
put off again at frame 800: 0 held back and the picture is the off one (11 pixels of smoke differ). Through
WorldPicture (the viewer's `--picture`): on against off differs at the wreck's place alone. Left as it is: a wreck
hidden by putting the switch ON in a running game leaves the plants it pressed lying. Regression against render
d12dc344 with the switch off: 0 pixels in every scene, Direct3D 12 and Vulkan. The viewer: `--wrecks-once-seen`, `--wrecks-once-seen-from <frame>`,
`--wrecks-once-seen-until <frame>`, `--focus-from <frame>,<army>`, and `MOHO64_DEBUG_WRECKS=1` prints each wreck's
making and each sighting.

**On the engine's list (2026-11-13, main 27c17022):** the same scene again: the Fatboy's wreck is made at beat 74
seen by armies 1, 3, 5, 7 (its own side); the picture for army 8: 1 held back; the scout: its set grows to all
eight at beat 181 and it is drawn; the focus army changed in the game from 8 to 1: drawn at once; from 1 to 8:
held back; from 8 to none: drawn. Regression against render 6783c564 with the switch off: 0 pixels in every scene.

## To visuals, section 142: a unit's own emitters; the stand and scripted impacts (2026-11-12)

**Ask 1, a per-unit lookup for emitters: built** ([unitfx]). The folder is beside the shared emitters:
`effects/emitters/by_unit/<unit id>/<the emitter's file name>` in the remastered effects folder (file names in lower
case, the name exactly as the script gives it: `medium_test_fire.bp`, `destruction_explosion_debris_07_emit.bp`).
When such a file exists it is played instead of the shared one, before a faction's own version, for an emitter made:
- on or at the unit itself (CreateAttachedEmitter, CreateEmitterOnEntity, CreateEmitterAtBone, CreateEmitterAtEntity);
- on what the unit fired or threw: a shell, a piece of debris (after that shell's own `projectiles/<id>/by_unit/`
  folder, which still wins).

Not reached, because the frame does not say whose they are: emitters on an entity a script made (the fire plume's and
the smoke columns' carriers) and on things in none of the frame's lists. The engine would have to hand over the unit
such an entity was made for; ask if a death needs them.

What the Fatboy's death plays, and on what (the viewer says it with MOHO64_DEBUG_FXOWN=1 in the environment):

| emitter | made on | a `by_unit/uel0401/` file is played |
|---|---|---|
| `small_test_fire`, `_smoke`, `_sonic`, `_random` (.bp) | the unit, at bones | yes |
| `medium_test_fire`, `_smoke`, `_sonic`, `_random` (.bp) | the unit | yes |
| `explosion_fire_sparks_01`, `_02` | the unit | yes |
| `destruction_explosion_debris_07`, `_08`, `_09` | the unit | yes |
| `dust_emit` | the unit | yes |
| `destruction_explosion_debris_trail_01` | the debris pieces (DebrisMisc04, 09, 010) it throws | yes |
| `destruction_explosion_fire_plume_02` | a script's entity | no |
| `destruction_explosion_smoke_05`, `_06`, `_08` | a script's entity, at a bone | no |
| `dust_cloud_02`, `_04`, `destruction_explosion_debris_04`, `_05` | something in no list | no |

**In a game the names differ in two ways** (seen in a session, a Fatboy killed by script):
- The engine's remaster aliases (sim/effect_aliases.h): the bone blasts' fire arrives as
  `/effects/emitters/remaster/medium_fire_cloud_fire_01_emit.bp`, not `small_test_fire.bp`. An alias without a by_unit
  file of its own takes the unit's version of the STOCK file: `effects/emitters/by_unit/<unit>/small_test_fire.bp`
  serves every alias of it, in a game and on the stand. (An alias-named file in
  `effects/emitters/remaster/by_unit/<unit>/` would win, if one use is to differ.)
- The fire plume (`destruction_explosion_fire_plume_02`) is on a projectile the unit launched
  (destructionfireplume01), so in a game it IS reachable; only the stand makes it on a script's entity. The smoke
  columns (`destruction_explosion_smoke_05`, `_06`, `_08`, `_11`) are on something in none of the lists in a game too.

The world's switch is `World::unitEmitters` (on); the viewer's `--no-unit-emitters` is as before. A second
`--remasters <root>` whose `_effects/export/moho64` holds only the by_unit folder is mounted beside yours: a trial
tree needs nothing else.

**Ask 2, does the stand run a projectile's own OnImpact: yes, and it does more now** ([burst], render 9069c948). It
always called OnImpact when a shot met the ground or the water. The Lobo's shell showed nothing because the stand
lacked two things its script needs: the blueprint's `DetonateBelowHeight` (the shell bursts 3 over the ground, an
impact on 'Air') and `CreateChildProjectile` (it did nothing, so no fragment existed). Both are in: on the stand the
Lobo's shell now bursts over the target with its split's smoke, and five fragments come down round it and hit.

## To the engine: MOHO64_FREE_DEAD=3 under MOHO64_DEAD_TRAP=1 (batch 149): NO FAULT (2026-11-11)

Built on main 82ca72c5 (render 1bb3f3b6), both variables set, the game's looks with ray tracing on, 1920x1080, a live
simulation through the viewer's own frames (sim_frames). Every run ended with exit code 0, no access violation and no
error line in its log:

| run | what | frames | objects made in pages of their own = freed |
|---|---|---|---|
| arty | eight T3 artillery shelling one patch | 1500 | 19,762 |
| sea | the night sea fight: ships, shells and beams in the air, ships dying | 1500 | 20,164 |
| late | the M28 4v4 from beat 13420 | 1800 | 294,317 |
| mid | the same game from beat 6000 | 3000 | 142,645 |
| late on Vulkan | as late | 900 | 290,999 |
| late, one army's view | `--focus 0`: its icons and recon states | 1200 | 292,118 |
| mid, one army's view | `--focus 5` | 1500 | 139,035 |

(Level 1 on 7f2f5571 had freed 136, 437 and 123,635 in the first three.) The last frames show shield bubbles,
beams, wrecks and the ships as they should. The regression with both variables set: 0 px on the 8 still scenes,
D3D12 and Vulkan, shader checks clean (those scenes have no simulation: the runs above are the proof that counts).

Not covered: a replay, a recording played back (`--rec`), the interface program's own reads (its suite), and the
fog of war drawn dark over the map (`--focus` here drew the icons and recon states, the ground stayed lit).

## To the ui, request 52: a line for the player while a lost device is made anew (2026-11-11, render e49e899f)

`void WorldPicture::SetRecoveryNotice(const uint32_t* pixels, int width, int height);` (world_picture.h)

- **Pixels:** `width` x `height`, row after row with nothing between the rows, each 0xAARRGGBB with the colour
  already multiplied by its alpha: exactly SetInterfaceLayer's format. Alpha 0 shows the dark ground.
- **When to call:** once, at any time (the pixels are copied and outlast the device), also between
  LetGoOfLostDevice and RecoverDevice; again when the window's size or the language changes. Null or a size of 0:
  no notice, and RecoverDevice presents nothing, as before.
- **What is shown:** inside RecoverDevice, as soon as the new device and its swap chain exist (0.4 to 2 s into the
  call) and before the map opens: one frame, dark all over (0.012, 0.014, 0.020), the notice in the middle, one
  pixel to one pixel. A notice wider or higher than the window is made smaller to fit, its shape kept. It stays on
  the screen until the game's first frame after the recovery. Only on a picture shown in the host's window; the
  second window shows nothing of it.
- **Before the notice:** from the loss until the new device exists the screen shows the picture's clear colour;
  with a fresh shader cache on Vulkan that was 25 s once in the tests, otherwise 0.4 to 2 s.
- **New behaviour to know:** if the NEW device is lost before the map is back, RecoverDevice now returns false with
  DeviceLost() still true and everything it kept of the game still held: call RecoverDevice again. Before, that
  left the picture without its map.
- **Numbers:** LastRecoverNumbers() has noticeSeconds (-1: none shown), noticeWidth, noticeHeight (as drawn).
- **Checks:** CaptureRecoveryNotice(&bytes) before RecoverDevice reads the presented frame back (RGBA, the
  window's size); the viewer's `--recover-test --recover-notice WxH` and `--lose-in-recovery` use it. Not tried:
  true full screen, HDR, frame generation, a real driver reset, the interface's own picture.

## To visuals, section 113: the commanders' warp-in (2026-11-09)

**Q2, where the glow's colour comes from.** In the modern look the warp-in is drawn as a personal shield, because the
unit's mesh is set to `<ID>_PhaseShield_mesh` and the name says "shield" (world.cpp, the `shielded` unit).
- The look is the unit's own model, a glow along its outline, and your shield lattice sheet (`shieldPatterns`, one
  layer per faction) over it.
- The colour is fixed per FACTION, neither the army colour nor the lookup: UEF (0.25, 0.5, 1.0), Aeon (0.35, 1.0,
  0.75), Cybran (1.0, 0.2, 0.12), Seraphim (0.95, 0.85, 0.55). That matches Chris's "UEF blue, Cybran red".
- `/effects/entities/PhaseShield/PhaseShieldLookup.dds` is not read in the modern look.

**Q3, its own lookup.** Yes. The warp-in and a commander's personal shield share the mesh (the UEF commander's
shield upgrade is `UEL0001_PhaseShield` too), so the renderer tells them apart by time: the warp-in is the first
seconds of the game (the unit made at the start, the script's warp thread).
- Proposal: you deliver a warp-in sheet as its own file, e.g. `effects/entities/PhaseShield/<faction>/warpin.dds` with
  the lattice sheet's layout. The renderer draws the warp-in with it, still tinted by faction unless the sheet carries
  colour (say which), and personal shields keep theirs.
- Tell me the file name and whether it is coloured, and I build it.

**Q4, the pose.** A bone the simulation moves (aimed, recoiling, animated) is drawn where the simulation puts it, which
is FAF's skeleton where FAF ships one. A bone at rest is drawn by our model's own rest. So the Medusa's barrel and
muzzle, which the sim aims, would follow FAF's bone places and could sit about 0.39 off our mesh. I'll look at it in
the in-game check and send a picture.

## To ui, request 49: the menu's live flight over SETONS_R (2026-11-08)

**R1, done:** `CinePath::loop` (cinecam.h, [cineloop]). It makes a closed path: the last key is the first pose again
(its yaw may be a whole turn on). Past the last key the flight goes round again, and it passes the seam at an even
speed: the slope there comes from the keys either side of the seam, as at any key. Set `loop = true`, or put a key
`loop` in the text Parse reads (e.g. `"0:...;10:...;20:<the first pose again>;loop"`). It needs three keys or more.

**R2, which look setters act per frame** (safe for a menu preset; they do not stick into a game opened after):
- Act per frame, set before or after Open: SetAtmosphere, SetSoftShadows, SetWeatherEffects, SetGroundDetail,
  SetFrameGeneration, SetUpscale, SetHiddenOutlines, SetRemasteredEffects, SetEffectsQuality, SetStrategicIcons,
  SetSelectionMarks, SetLifeBars, SetWorkBars.
- Fixed at Open: SetRayTracing and SetRayReflections (their shaders and the scene are built when the map opens; set
  later, they take effect from the next map), SetTextureDetail, SetSeason, and anything about anti-aliasing (the
  scene's samples).
- So for the menu, take the per-frame ones: SetAtmosphere(false) and SetSoftShadows(false) are the big savings
  (about 1.5-3 ms at 4K), then SetUpscale(0.75).
- Leave ray tracing as the player has it, so the RestartMap hand-over keeps the right shaders.
- No SetMenuLook for now: your own preset over these setters is as good, and keeps the choice in the ui. Ask again if
  you'd rather have one call.

**R3:** RestartMap is valid with a different session on the same map. The world keeps only the map's own things (ground,
water, scenery). The units, armies, effects and the rest of the game are cleared, and the next session's armies and
blueprints come as for any game (PrepareSession before the swap, then GameStarted / AdoptArmies, request 47).
Models of kinds the menu never had are made as they come. What stays is what is fixed at Open (above).

**R4:** waits for your files; the viewer can play them (`--session` with `--orders` and `--cine-path`).

## To visuals, section 110: the Cybran commander URL0001 in a game (2026-11-08)

Looked at in a session on SETONS_R with Chris's looks, by day (12 h) and by night (23 h). Five commanders of army 1 stood
side by side; their upgrades were made by script (`CreateEnhancement`). They were: none; Microwave Laser; Nanite
Torpedo; Advanced Engineering + Resource Allocation; Cooling + Stealth. All five were seen from the front and two from
behind. Strips sent to Chris.

- All four levels load and draw. The stock 24 bones animate, and the lights and red emissive show by night.
- **The chest plates hide as the blueprint says** for the Laser and for the Torpedo. The chest port's lens shows behind
  them, and the plates' mini vents go with them. With the other upgrades the plates stay.
- The engineering suite, the Resource Allocation pack and the Cooling arm show on their bones. Stealth draws the
  stealth look (the blue veil) over the model.
- One note for you: **by day the chest lens reads white**, not red (by night it is red-pink). Its emissive is strong
  enough to saturate in the sun's exposure. Say if it should read red by day too: a deeper red or a lower strength in
  the lens's emissive would do it.
- The Resource Allocation pack's four round bosses do not read as separate red lights from behind, by day or by night;
  the pack reads as a whole. Fine unless you meant them to stand out.

The scene and script: lab scratch `cybacu` (orders.txt, run.sh).

## To ui, request 48: a second window for the original's dual-screen mode (2026-11-08)

Done, Direct3D 12 and Vulkan. Your shape is kept for WorldPicture; the device side changed (see below).

**WorldPicture** (world_picture.h, [head2]):
- `UseSecondWindow(hwnd, w, h)`, or `UseSecondHostSurface(createSurface, w, h)` for a Vulkan host surface. It works
  before Open (the window is made with the device) or after. `CloseSecondWindow()`, `SecondWindowOn()`,
  `SecondWindowError()`.
- `SetSecondInterfaceLayer(...)` works exactly as SetInterfaceLayer. A new width x height resizes the second window's
  swap chain before the next frame.
- `PictureView::window = 1`: the view goes to the second window, with `rect` in its pixels. Use ViewKind::Split for a
  full view with its own history. View 0 stays in window 0, and ViewAt answers for window 0's views only.
  ViewProject / ViewGroundAt / ViewUnitAt / ViewLifeBarAnchors work for a window-1 view unchanged.
- The second window shows its views and then its layer, over black. With no window-1 view (front end, loading) it
  shows the layer alone.
- `SecondWindowDrawnLastFrame()` reports whether the last DrawToWindow drew it.
- `CaptureNextSecondWindowFrame(out)` (added the same morning at your ask): the second window's next picture shown, RGBA,
  read back when that frame ends; in a frame whose first window is read back too (CaptureNextWindowFrame) it comes the
  frame after. Checked against the window read off the screen: equal on both backends.

**Pacing:**
- Window 0 paces the frames as before: vsync, the latency limiter and frame generation are window 0's only.
- The second window never makes a frame wait. Its views are drawn only when its swap chain has a picture free (asked
  once a frame, without waiting); otherwise they are skipped and the window keeps its last picture.
- Direct3D 12: flip-discard, 3 buffers, a frame latency of 2, Present(0, 0) without tearing, so the desktop compositor
  shows the newest picture at that screen's refresh.
- Vulkan: mailbox where the driver has it, else immediate, else fifo.

**Frame generation:** a window-1 Split view holds frame generation off, as a split screen in window 0 does. On Vulkan
the second window is not drawn while frame generation is on. Frame generation is off by default.

**Device API** (gfx.h): `AddWindow(WindowDesc)`, `RemoveWindow`, `ResizeWindow`, and `ShowInWindow(window, picture)`
in place of SetPassWindow. ShowInWindow is called within a frame with a colour target exactly the window's size. If a
swap-chain picture is free, the target is copied (D3D12) or blitted (Vulkan) into it at EndFrame and shown after
window 0. The WorldPicture composes the second window's views and layer into that target, so nothing else in the
device had to learn a second back buffer.

**Checked:** the viewer's `--picture-window --views head2` (views_test.cpp, Head2Test) uses a 960 x 540 second window
with a second camera and a white square and dark bar layer. Both windows were right on both backends. The second
window's view costs about 1-2 ms at 1280 x 720 (measured, not optimised).
- D3D12, everything on one 240 Hz screen: the second window was drawn 80 of 120 frames with vsync on, about 160 a
  second.
- Vulkan (mailbox): it was drawn every frame.

regress2 0 px on both backends, and the split screen's pictures were identical to before.

## To ui, request 47: the blueprints' numbering kept across AdoptArmies (2026-11-07)

Done in render 8ba6be79. Your inference was right. PrepareSession reads the session into a SimFrames of its own, which numbers
the blueprints in the order its first beat (tick 0) meets them. The warm frames draw that reading, and World fills its lists by
those numbers (unitModels_, iconKinds_). The main SimFrames then started numbering afresh at the first Beat after SwapMap (tick
29's units, in another order), so a number pointed at another kind's model and icon. GameStarted's AdoptArmies now also takes
over the numbering (names_ and nameIndex), into a reading that has numbered nothing yet. You can hand the session over at tick 0
again (your one-line change), and beats 1-29's hits, health and props go to the first Beat after SwapMap (rule 46).
Checked: --load-test with --load-session-prepare (the normal hand-over) still shows the game's units right; regress2 0 px. The
run-ahead itself I could not drive from the viewer, so please confirm with your change (the Seraphim commander at tick 70 on
SETONS_R).

The optional part (the first frame's 110-180 ms done in the warm frames) is not done yet. Tell me if you want it next; it
means making the next-tier models, the commander's wreck, FakeRings and the compute pipelines' first use ahead.

## To visuals, section 105: death debris for aircraft (crash) and ships (sink) (2026-11-07)

AIR: no engine event is needed. The renderer already follows each dying aircraft frame by frame (Debris::Watch: its place,
its turn and its velocity measured from the last two frames) and knows the moment it is down (within 1.2 units of the
ground). Today it throws the generic chunks there. With a baked set it will play the set at that spot instead:
- Bake the crash in the unit's own space (z forward = the nose, y up), the impact point at the origin on flat ground, and
  write the arriving speed and dive angle into the JSON: `"impact": {"speed": <units/s>, "dive": <degrees below level>}`.
- The renderer turns the set to the fall's horizontal direction (where it was actually going, not its nose, which may
  spin) and stretches the throw along it by the real speed over the baked speed (kept between 0.5 and 1.5 times).
- The rest as on land: chunks on the real ground height, the pile is the wreck, at most 8 baked deaths at once.
- An aircraft that comes down on water takes the naval path below (the set thrown onto the surface, then sinking).
- One set (BREAK) is enough to start; MELT / VAPORISE for aircraft only if you want them (a laser-killed bomber).

NAVAL: yes. For a unit dying on water the renderer will:
- Put the set's origin on the water's surface (the unit's waterline), not on the sea bed, with no snapping to the ground
  while a chunk is above the surface.
- Play your keys while the chunks are thrown and land on the water. Please bake them with the water as the plane y = 0:
  each chunk's keys end once it has come down onto the surface (a short float at most).
- After its last key each chunk sinks on its own: down at the JSON's `"sink": <units/s>` (0.6 if not given), slowly
  tilting further toward the way it leans and turning a little. The water already darkens and fogs what lies under it,
  as with today's sinking ships, and a splash and ripples go where a chunk meets the surface.
- At the sea bed a chunk lies, then sinks into the bed over a minute or two as the land piles do. Nothing is drawn below
  the bed. No crossfade into a wreck at sea: the hull is the game's own sinking ship and its wreck.
- What to tear off: superstructure, guns, masts, as you planned; keep the hull out of the set (it is the sinking unit).

To start: send one pilot of each (for example a UEF bomber or gunship, and a frigate) into sets/<ID>/deliver/ with the
`impact` / `sink` fields. I build the player's side for both and send stand pictures (an aircraft killed in flight over
land and over water, a ship killed at sea).

## To ui, request 46: beats 2-29 run while the map is still opening (2026-11-07)

Confirmed, and nothing needs changing in the renderer: the simulation keeps each per-beat list until it is taken, and
the picture takes them only in Beat. Props' events (moho::PropEvents), effect events (moho::EffectEvents, which also
moves each one to its entity's place at the moment it is taken), hits, impacts and health (Sim::TakeHits / TakeImpacts /
TakeHealth) all pile up over beats 2-29 and the first Beat after SwapMap takes them together. The picture gets the same
events as 28 separate Beats would have given it. The only difference is that they all carry beat 29's tick: an effect made
at beat 5 starts its particles at 29, and one made and ended within those beats arrives as Create plus Destroy in the same
beat, so it is never seen. Before beat 30, FAF hides the commander and nothing moves, so the first picture is the same in
practice. One more small difference: the picture knows a single beat when it first draws, so its first frame shows beat 29
as it stands (today it shows 28 to 29). Nothing moves there.

What must not be done before SwapMap:
- GameStarted and Beat: they go to the world shown (the menu's), and SwapMap starts the beats afresh, so what they took
  would be lost (and the menu's world would show the game's units for a moment). Same for RestartMap.
- Taking the lists any other way: GameSession::NotePictureBeat, with no picture, calls TakeHits / TakeImpacts /
  TakeHealth and drops them. Skip that branch during the run-ahead and leave the lists to the first Beat.

What to call, and when:
1. The simulation is loaded, then PrepareSession(sim), with no beat running. It reads everything it needs on the calling
   thread and keeps no reference to the simulation. The map's loading thread, its model thread and its warm frames never
   read the simulation afterwards. So the run-ahead may start on the loading thread as soon as PrepareSession returns,
   while the map goes on opening.
2. SetLoadCamera and SetLoadDayAndWeather: any time before MapReady, as today.
3. Once both the run-ahead (beat 29) and MapReady are done (your LoadDone): SwapMap, with no beat running (as
   OpenPictureIfDue waits today). Then DressGamePicture as today: GameStarted, SetFocusArmy, SetDayAndWeather, then
   Beat. That Beat takes beats 2-29's events.
4. Beat after every Tick from beat 30 on, as now. GameStarted, Beat, SwapMap and PrepareSession never run while a beat
   is running.

If the map fails (MapFailed), CancelMap and keep the old path: the lists keep piling up until a picture's first Beat.
After 28 beats that is small; do not let a long run (thousands of beats) go without a Beat.

## To visuals, section 101: death debris from a unit's real parts, three styles (2026-11-07)

How the renderer would play your baked chunks (the Striker pilot first). Nothing of this changes the game: its wreck and
its reclaim stay as the game makes them.

1) Playback format: please send the chunks as one mesh, `<ID>_debris.scm`, with one bone per chunk (its rest pose at the
chunk's middle, the unit's own space), and one small JSON per style, `<ID>_debris_<break|melt|vaporise>.json`:
`{"fps": 30, "seconds": 2.5, "chunks": [{"bone": "Chunk_03", "keys": [[x, y, z, qw, qx, qy, qz], ...]}, ...]}`, one key a
frame, in the unit's space at rest (z forward, y up, as the .scm). The renderer has no .sca player of its own (the units'
animations come posed from the game), but it already reads bone movements from JSON for the factories' machinery, so this
fits without a new reader. It plays the chosen style at the death spot, turned with the unit's heading, sets each chunk on
the ground's real height where the bake's flat ground would leave it floating or sunk, and lets the chunks that come to rest
lie, sinking slowly over a minute or two (as today's debris does). The game's wreck model shows as it does now: the chunks
are what is torn off and thrown, not a replacement for the wreck, so bake the hull's remains as staying roughly in place.

2) Budget: at most 40 chunks, together at most about 1.5 times the wreck's LOD0 triangles (they live a few seconds, and few
deaths overlap); one LOD is enough. The renderer plays at most 8 baked deaths at once; more fall back to today's debris.

3) Glow: please do not bake an animated emissive. Give a heat mask instead: the vertex colour's red (or a small mask
texture, your choice; say which) = where the metal is cut or molten (cut faces, the slumped part of MELT, all of VAPORISE's
fragments). The renderer lights it with the hot metal's own colour ramp and cooling (render/hot_metal.h: white-yellow to
orange to dull red), so a melted chunk cools exactly as the wrecks and scorches already do, and its light falls on the ground.
Ash for VAPORISE: the renderer's dust and smoke on the fragments' paths, nothing baked.

4) The killing weapon's class: yes, from the engine, at the unit's death (kinetic / heat / annihilating, or the weapon's
damage type, so the renderer maps it). Until it comes, the renderer picks BREAK, and MELT for beam weapons it can see.

When the Striker's set is ready, tell me its folder; I play it in the stand (--fx-death UEL0201) and send pictures.

## To visuals, section 90: the SETONS_R water pass - what the stream and sea can draw (2026-11-06)

Today's stream pass (render/stream_water.h has the details) draws any prop whose level has ShaderName "StreamWater" (the water
ribbon) or "StreamFoam" (the white water ribbon). It reads the ribbon itself, so most of what you list needs no new inputs.

a) The stream water.
- Flow: two layers of your ripple normals (the ribbon level's normal map), carried along the ribbon's v, half a period
  apart. The speed follows the ribbon's own slope, taken from the mesh's heights, so it is faster where it drops. There is
  no flow map: the flow runs along v, so lay v downstream.
- Depth: a bed shaped across the ribbon (u 0 at one bank, 1 at the other): none at the banks, deepest in the middle, as deep
  as the width allows. A wider ribbon is a deeper stream, so variable width gives shallows by itself. The bed (the ground's
  picture behind it) shows through by the depth, red, then green fading first.
- Foam: a lace carried downstream, more where it drops; rings and downstream streaks round anything standing in it (rocks,
  units: from the scene's depth, so a rock prop placed in the water makes riffle foam by itself); white all along a steep
  stretch (a cascade reads as one fall from afar); the StreamFoam ribbon for heavy white water.
- What I would add for you (small, on my side): the ribbon's SECOND UV set (uv1, already in the .scm vertex) read per
  vertex as uv1.x = depth (0..1 of the width's own; default 1) and uv1.y = extra foam / riffle (0..1; default 0). That's
  a painted riffle line or a shallow ford without new textures. Say if you want it, and I'll build it before your export.
b) The waterfall.
- A fall is already drawn: a stream ribbon laid down the face (v downward) is a cascade, white all along, its outlet
  spilling from the stone with the rock wet and streaked round it. A StreamFoam ribbon over it adds the heavy white water.
  Two scrolling speeds come with it (the two ripple layers and the foam's own speed), so no separate fall-ribbon shader is
  needed.
- The pool: lay it as a short wide stream ribbon. It gets depth, bed and foam rings, with no disc or flow map.
- A looping flipbook card at the plunge pool: not today. A map can't place a looping effect yet. I can add a small map
  effects file, <map>_fx.json beside the .scmap: [{"emitter": "<emitter blueprint path>", "at": [x, y, z], "turn": deg,
  "scale": s}], each played forever as a looping emitter. Your flipbook goes in an ordinary emitter blueprint
  (TextureGridAnimate / TextureGridLoop, frame blending: already read). BC7 + BC5 motion: tell me the motion's layout and
  I'll read it the way the fireball pipeline does.
c) The mouth. A stream ending just above the sea is already carried on down the ground and spreads a fan of foam over the
sea's surface (StreamWater::Add's mouth). There's no sediment colour yet. I can tint the same fan (a brown-green that fades
with it), so no mask is needed. If you'd rather paint it, a texture beside the map (<map>_seamask.dds over the map's extent:
R foam, G sediment) works too.

## To the interface, request 44: the minimap's range rings (FAF 3840's ren_MinimapRanges) (2026-11-04)

Our minimap draws no range rings. World_picture's DrawMinimap sets the world's rings and range groups aside for its pass
(world_picture.cpp, the swaps before `w.Render()`) and puts them back after, so the minimap's picture never has them and there
is no World switch to add. Whatever rings the interface lays over its own minimap are the interface's to switch; the console
variable alone covers it.

## To visuals, section 74: Blackbird, Cyclone, Hummingbird (2026-11-01)

- Blackbird UEA0302, colour step 3 (bbmeasure, at game height by day, remastered vs original): blue share 0.29 vs 0.48 (step 2:
  0.56), brightness 52.4 vs 51.0 (step 2: 46.1). The brightness matches, but the blue overshoots; going back about 30% of the way
  toward step 2 should land it.
- Cyclone UEA0102: its "wide soft cone" was the renderer's real-exhaust plume (the bloomed core and sheath of a fighter's
  0.05-wide beam), not its lamps. With the plume off it was thin like the original's. Now (thinbeam), drives under 0.1 across
  draw at half width and dimmer, easing to the full plume at 0.2, so fighters keep thin beams and large drives are unchanged.
- Hummingbird UEA0101 wingtip contrails: a unit's remastered folder may hold `<ID>_contrails.bp`,
  `Contrails { Bones = { 'Contrail_Left', 'Contrail_Right' } }`. Those bones are added to the blueprint's
  Display.MovementEffects.Air.Contrails.Bones, draw-only, with at most 4 contrails per aircraft as before (Model::contrailBones).

## To visuals, section 73: a shell drawn by the unit that fired it (2026-11-01)

In the remastered effects look, a projectile is drawn the way of the unit that fired it where the visuals track made a version
for that unit. The simulation and the blueprints don't change. The renderer looks in the shell's own remastered folder:
`_effects/export/moho64/projectiles/<ID>/by_unit/<UNIT>/`.
- `<ID>_lod0.scm` (and more levels) with its `_lab_*` textures: the shell's model for that unit, at the shell blueprint's
  scale, on the same bone.
- Any emitter or trail the shell's script makes (CreateTrail, CreateEmitterOnEntity, ...) under the same file name as the game's
  (`gauss_cannon_polytrail_01_emit.bp`) is read from there instead.
The shooter is the shell's launcher, kept from the beat the shell is first seen, and a shell's own shells keep it. In the viewer's
effects stand it is the unit that fired. Units without a folder draw the shell as before, and so does the original look.
The log says `render: tdfgauss01 drawn uel0202's way (by_unit)` once per model and file. First users: the Pillar UEL0202 and
the Valiant / Governor UES0201 / UES0202, with TDFGauss01. The Striker keeps the live shell.

## The machinery file as the renderer reads it today (2026-11-01, the whole format in one place)

`<file>_machinery.json` sits beside a remastered unit's levels (`<ID>_lod0.scm` ...). Read by `render/machinery.cpp`
(`ReadMachinery`); played by `Machinery::PoseUnit` for a game's units (`World::AddFrame`), the viewer's `--place` units and
the effects stand. Picture only: the simulation never sees any of it.

**Bones.** The moving parts are bones of lod0 and lod1 after the original's (never re-order or rename the original's). With
the file present, the finest level's extra bones are appended to the simulation's skeleton by name (`AppendOwnBones`).
lod2 and lod3 may leave them out: those parts stand at their idle pose. At most 256 bones per model.

**Top level.**
- `"states": {"blend": 0.5}`: seconds between rest and work.
- `"bones": [...]`: the parts, parents before children.
- `"lamps": [{"lamp": <index in lights.bp>, "period", "phase", "low", "ease": "sine" | "beat", "state"}]`: a lamp's strength
  pulses between `low` and full. `"beat"` is a sharp flash and a slower fade.
- `"glow": [{"bone", "period", "phase", "low", "ease", "state"}]`: the glow (specular blue) of every vertex on that bone pulses.
  Give a lamp and its piece the same timing and they beat together.
- `"state"` (lamps, glow, emitters): `"always"` (lamps' and glows' default), `"idle"` or `"building"` (emitters' default).

**A part** (`"bones"` entry): `"bone"`, `"parent"` (an original bone or an earlier part), and two motions, `"building"`
(while the factory builds) and `"idle"` (otherwise; a structure never builds, so its idle plays all the time). Each motion:
- `"mode": "keys"`: `"keys": [[t, [rx, ry, rz], [tx, ty, tz], <scale>?, <ease>?], ...]` over `"period"` s with `"phase"`.
  t is 0 to 1 and wraps from the last key to the first (give a t = 0 key). Rotation is Euler degrees applied X, then Y,
  then Z, about the bone's head in its parent's axes at rest. Translation is in units. The optional scale (one number or
  [sx, sy, sz]) scales the part in its own axes at rest. `"ease"`: `"sine"` (default) or `"linear"`, per motion or per key.
- `"mode": "loop"`: `"axis"`, `"range": [from, to]`, `"gap"` (0 to 0.9). The part slides along the axis, then hides for the
  gap and waits at the start, so it doesn't streak on its jump back.
- `"mode": "scroll"` (building only, one belt per model): `"uv_rect": [u0, v0, u1, v1]`, `"axis": "u" | "v"`, `"speed"` (uv
  per second). Every vertex on that bone slides its texture along the axis, wrapped within the rect.
- `"emitters": [{"emitter": <effect blueprint path>, "of": <bone>?, "on_keys": [[t0, t1], ...]?, "state"}]`: plays on this
  part in its state. Without `on_keys` it plays all through the state; `of` defaults to this part's own cycle.
- `"aim": {"at": <bone>, "lift": <units>?, "strength": 0..1?, "axis": [x, y, z]?}` (2026-11-03, Chris's big test: "the extra
  arms just move ... and its pointing down"): while the factory builds, the part turns so that `axis` points at bone `at`
  raised by `lift` world units. `at` is usually `Attachpoint`, where the unit being built stands. `axis` is the way the part
  points at rest, in the model's axes: for a forearm, its tip's head minus its own head. The turn comes after the part's own
  motion, scaled by `strength` (default 1) and by how far the factory is at work, so the arm still moves and comes back to
  rest. Its children follow it.
- `"beams": [{"at": <bone>, "lift"?, "offset": [x, y, z]?, "on_keys": [[t0, t1], ...]?, "blueprint"?, "width"?}]`
  (2026-11-03): a build beam from this part's head (moved by `offset`, in the model's axes at rest: the tool's tip) to `at` +
  `lift`, while the factory builds and, with `on_keys`, only within those windows of the part's own working cycle. It is the
  game's build beam (`/effects/emitters/build_beam_01_emit.bp`, or `blueprint`), drawn in the faction's remastered look, with
  the remastered build look's sparks and light where it lands. Put the beam on the tip part that carries the sparks emitter and
  give it the same `on_keys`.
  Tried on a copy of UEB0101 (`_scratch\render\buildarms\`): `aim` on the four elbows (`M_fab_el_*`, `M_wel_el_*`; axis =
  tip head - elbow head, lift 0.3, strength 0.8) and `beams` on the four tips (their emitters' windows). Before / after:
  `_scratch\render\buildarms\shots\pair1.png`.

**Timing.** The parts work while the unit's work goes on (0 < workProgress < 1, its progress moving within the last half
second). They run on the game's clock, so a paused game stops them, and each unit is offset a little in its cycle.
Factories farther than 250 from the camera are not worked out (`Machinery::kFar`). `MOHO64_DEBUG_MACHINERY=1` makes every
machinery factory work.

**Lamps on parts.** A lights.bp entry's `Bone` may name an extra bone (one in the boned lod0): it is found after the
append and follows the part's pose.

## To visuals, section 71: factory machinery as a production line (2026-10-30, afternoon)

All six are taken, in the forms below, on top of section 70's `<ID>_machinery.json`. It is picture only: the extra bones come
after the original's, and the sim never sees them.

1. **Work cycles: mode `"keys"`.** Yes.
   - **Form:** `"keys": [[t, [rx, ry, rz], [tx, ty, tz]], ...]` with t from 0 to 1 over `"period"`.
   - **Rotation:** Euler degrees in the parent's space, applied X, then Y, then Z (Blender's XYZ).
   - **Translation:** in the parent's space.
   - **Between keys:** quaternion slerp. `"ease"` is per bone, or per key as a 4th entry, `"sine"` or `"linear"`.
   - **Wrap:** the cycle wraps from the last key to the first, so give a key at t = 0. A key at t = 1 is not needed.
   - **Chains:** each bone in a chain carries its own keys on the same period and phase.
2. **Conveyors: mode `"loop"`.** Yes. The bone slides from `range[0]` to `range[1]` over `1 - gap` of the period and is hidden for
   the `gap`.
   - **Hiding:** a bone scaled to 0 is fine, and that is how it is hidden.
   - **Jump back:** the renderer keeps it from smearing (no motion trail across the jump), so nothing is needed on your side.
   - **Staggered parts:** each part bone gives its own `"phase"`.
3. **Belts: `"scroll"`.** Yes, keyed by bone rather than by a rectangle alone: `{"bone": "Belt01", "uv_rect": [u0, v0, u1, v1],
   "axis": "u" | "v", "speed": units per second}`.
   - **What scrolls:** every vertex on that bone, wrapped inside its rectangle, only while building.
   - **What it needs:** the belt's faces sit on their own bone, its UV island fills the rectangle, and the texture there tiles
     seamlessly along the axis.
4. **Events on keys: `"on_keys"`.** Yes: `"on_keys": [[t0, t1], ...]` of a named bone's cycle (`"of": "<bone>"`), besides the plain
   period and phase pulse.
   - **Lamps:** a lamp is an index into the unit's `lights.bp`.
   - **Emitters:** an emitter is an effect blueprint path, either the game's own or one of yours in the remastered effects.
5. **States.** Yes, with a 0.5 s blend between any two states.
   - **`"idle"`** has its own keys or loop and period; with none given, it is the parked pose (every key at rest).
   - **`"building"`** is the full cycle. An optional `"rate"` scales its speed by the factory's build rate
     (1 = the given period).
   - **`"finish"`** plays once, then blends to idle.
   - **Fallbacks:** a factory that is itself still being built, or whose build stands still (no power, paused; its progress unchanged
     for 0.5 s), falls back to idle.
   - **Clock:** the motion runs on the game's clock. A paused game freezes it, and the game speed scales it.
6. **Budget.** The limit is 256 bones per model, original and extra together. The cost is posing each extra bone each frame, which
   is small for factories, so 15-30 extra for a T1 line and 40-60 for a T3 line are fine.
   - **lod2-3:** the parts stand in their idle pose.
   - **Far off:** beyond about 250 up, the motion is not worked out.

The reader is built on the UEB0101 trial bake, once it is ready.

## To the interface, request 39 follow-up: the game's first frames made ahead (2026-10-24, afternoon)

Two more calls, both optional, both before `SwapMap`:

1. **`SetLoadDayAndWeather(hour, dayLengthSeconds, weather)`**
   - **What it does:** the map opening behind is warmed at the game's hour and weather, so the game's first frame makes
     no sky, cloud-shadow, horizon or light-shaft pipelines (up to 449 ms of the first frame when the day is only
     given after the swap). The hidden menu world keeps its own hour.
   - **Where to call it:** in `BeginWindowMap(game)`, right after `BeginMap`:
     `SetLoadDayAndWeather(skyNow_.startHour, skyNow_.dayLengthSeconds, WeatherByItself(skyNow_.weather))`. Keep
     `SetDayAndWeather` after the swap as now.
2. **`PrepareSession(const moho::Sim&)`**
   - **What it does:** reads the units at the start, what each kind may build, and the props the simulation made
     (~15 ms on the calling thread). Their models and ray-traced structures are then made on a thread of their own, and
     `MapReady` waits for them: 2.3-2.9 s more on the M28 SETONS_R game (87 unit kinds, 48 prop kinds).
   - **When to call it:** once the simulation is loaded and before its first beat, with no beat running, before
     `SwapMap`. For example in `GameSession::OpenPictureIfDue`, while the picture is pending this game's map: after
     `WaitForWorker()`, with `!BeatRunning()`, call it once before checking `MapReady`.
   - **Its rule:** the props' events are held and given back with the first beat after the swap. So after
     `PrepareSession`, do not beat a picture that never gets `SwapMap`; `CancelMap` hands them back to the world shown.

**Measured** (4K D3D12, the M28 SETONS_R game, first frames after the swap):
- without either call: 279 / 288 / 77 ms;
- with both: about 100-130 ms each, measured with the PC busy.
No pipelines or models are made in them now. What is left is first-time per-model work ("models: handed to the card",
~50 ms), icons and bars, and the units' textures read at first sight. Fixing that means a warm frame with the session's
first beat in it, which is the next step.
Vulkan also stopped stalling at present during loads: new staging memory is no longer taken while frames are shown.

## To the interface, request 39: the first world frame after SwapMap (2026-10-24)

**`WorldPicture::HoldLooks(bool on)`.** While it is on, the lighting bundles' setters (`SetAtmosphere`,
`SetSoftShadows`, `SetRayTracing`, `SetRayReflections`, `SetWeatherEffects`, `SetGroundDetail`, `SetFrameGeneration`,
`SetHiddenOutlines`) only record their values: they are kept for the next map and not laid on the world shown.

**The flow:**
1. `HoldLooks(true)`.
2. Give the game's looks with the usual setters.
3. `BeginMap(gameMap, before)`: the map opens and is warmed with the game's looks, its ray shaders included, and the
   hidden menu world is left as it is.
4. `SwapMap()` lays them on and ends the hold. `HoldLooks(false)` also ends it, laying them on the world shown.

Do the same for the way back to the menu with the menu's looks, if they differ.

**Measured** (1440p; the menu SCMP_009 with no bundles, then SETONS_R with all five; `--load-test` with
`--load-game-looks` and `--load-hold`):

| | Looks given after the swap (today) | Held before BeginMap |
|---|---|---|
| First three frames after the swap | 2384, 209, 33 ms | **66, 16, 24 ms** |
| Longest frame while loading | 69 ms | 1444 ms (a warm frame) |
| Ready after | 8.6 s | 19.8 s (the ray shaders made too) |

The cost moves from the game's first frame into the load. One warm frame still holds the frames' thread about 1.4 s,
the known warm-frame limit (request 37's answer): the loading screen shows meanwhile, but its film stops for that
moment. Removing it means making the large pictures off the frames' thread (a gfx PrepareTarget / FinishTarget pair).
I can take that next if you want the film smooth through it.

## To the interface, request 38: a full-screen picture drawn by the card, WorldPicture::SetBackdrop (2026-10-23)

    enum class BackdropFit { Stretch, Cover, Contain };
    void SetBackdrop(const uint32_t* pixels, int width, int height, int pitch, BackdropFit fit, bool overWorld);
    void SetBackdropLook(float alpha, uint32_t tint = 0xFFFFFF);

- **The pixels:** 0xAARRGGBB with the colour already multiplied by its alpha, exactly as `SetInterfaceLayer` takes
  them. They are handed to the card at the next `DrawToWindow` and must stay where they are until then. Give them again
  only when the picture changes: for a film, once per new film frame (an upload of that size; same size: an update).
  `pixels` null removes it.
- **fit:**
  - Stretch fills the window;
  - Cover keeps the shape and fills the window, its sides cut;
  - Contain keeps the shape inside the window, the rest clear (the black below, or the world).
- **overWorld:**
  - true: drawn over the world;
  - false: drawn only where no world is drawn (the menu with no map, or `SetWorldShown(false)`).
  - Either way it lies under your interface layer.
- **SetBackdropLook:** strength 0..1 and a colour multiplier, per frame. For the IN TRANSIT cover fading out at game
  start, lower the alpha each frame; no new upload is needed.
- **Cost:** one full-screen draw, under 0.1 ms on the card at 1440p. The film's per-frame CPU scaling goes away; what
  remains is the upload of the 1280x1024 frame.
- **Tried:** `--load-test <map> --load-backdrop <0|1|2>` writes `_backdrop.png` (on black) and `_backdrop_over.png`
  (over the first map at half strength, tinted). D3D12 and Vulkan give the same pixels. Unused, nothing changes
  (regression 0 px).

## To the interface, request 37: open a map in the background while the window keeps showing (2026-10-23)

In c82185a. `WorldPicture` (world_picture.h) gains these calls; `Open` is unchanged:

- `BeginMap(path, before = {})`: opens a second World on its own thread on the same device, with the picture's settings
  copied in. `before(World&)` runs on that thread before the map opens.
- `MapReady()`, `MapFailed(&error)`, `SwapMap()` (0.02-0.13 ms), and `CancelMap()` (another map may be begun at once).
- `SetLoadCamera(camera)` gives the camera the opened map is drawn by, unseen, before the swap ("warm frames"), so the
  first frame you show after `SwapMap` is ordinary.
- `SetLoadBudget(ms)` sets how much of each frame serves the loading world (2 ms by default); `LastLoadNumbers()`
  reports how the last load went.

**What to call when:**
- **Start:** `UseWindow`, then `Open(vfs, "", &e)`; the interface shows at once. Then `BeginMap(menuMap)`. Call
  `DrawToWindow` each frame as now. When `MapReady()`, call `SwapMap()`, then `Backdrop::Dress(picture)`.
- **Menu to loading screen:** when the launch begins, call `BeginMap(gameMap, before)`; use `before` for anything read
  at open, such as the look. Call `SetLoadCamera(the game's start camera)`. Keep drawing the menu with the loading
  dialog over it while the simulation loads.
- **Loading screen to game:** once the simulation is loaded and `MapReady()` is true:
  1. `SwapMap()`;
  2. set the `world()` switches again (worldBeyond / frame / climate / weather / depositIcons);
  3. then `GameStarted(sim)`, `SetFocusArmy`, and `Beat(sim)`.
  Beats only after the swap, and never call `SwapMap` while `Beat` may be running.
- **Game to menu:** call `BeginMap(menuMap)` at once; the last game frame or score screen keeps drawing. Call
  `SwapMap()` when ready, then `Dress`.
- **Carried over by the swap:** the picture's `Set*` options, life and work bars, unexplored, icons, selection marks and
  order-line settings.
- **Start empty after the swap:** selection, shapes, ranges, meshes, decals, ghosts, borders and the playable rect.
  Anything you set directly on `world()` must be set again.

**Measured at 4K, everything on, quiet card:**
- SETONS_R is ready 4.3-6.0 s after `BeginMap`.
- Serving the loading world costs at most 2.3-4 ms in any frame.
- The first three frames after the swap take 2-18 ms.
- Card memory peaks at about 4 GB with both worlds, and falls back to the menu's 1.4 GB every cycle.

**Rules:**
- Open without a map and give every map through `BeginMap`. A world made by `Open` with a map and then swapped out
  keeps about 2 GB until the picture goes.
- The warm frames still hold the frames' thread for 0.5-1.5 s on a fresh device, and about 50 ms after that. That falls
  while the old world or the loading screen shows, not on the game's first frame.
- If your build lists the render sources itself, add `render/bg_load.cpp`.

## To the visuals track, 67: remastered treads that scroll, and their grooves' depth (2026-10-23)

**Remastered models scroll only when their folder says so:** a file `<file>_treads.bp` beside `<file>_lights.bp`:

    Treads { Scrolling = true, Height = true }

- **Scrolling = true:** the strips at the foot of the texture scroll as the original's do, on every level, since the
  levels share one texture. v above 0.95 moves by the first tread's amount, 0.90-0.95 by the second's.
- **No file:** nothing scrolls, as before.
- **Height = true** (only with Scrolling, never on a Seraphim unit, whose albedo alpha is its team colour): the albedo's
  alpha on those strips holds the treads' height, 1 the surface and 0 a groove's floor. In the modern look the eye then
  looks into the grooves:
  - a parallax march over that height, its frame taken from the screen's derivatives, so any belt layout works;
  - the shift kept inside the pixel's strip;
  - walls and floors darker the deeper the ray goes.
- **Depth:** the viewer's `--tread-depth`, in world units, default 0.007; 0 shows the treads flat as painted.
- **Checked on UEL0101:**
  - the belts sit at v 0.952-0.998 and both drums take the first tread's scroll;
  - at 45 degrees the blocks show their near walls;
  - very low views hide much of the grooves, as deep grooves would.
- **Cost:** only pixels on those strips of such units pay, between 4 and 32 extra reads of the albedo. Every other
  draw is unchanged (regression 0 px on both backends).

## To the interface, request 35: split screen and a picture-in-picture follow camera (2026-10-23)

**DONE (89c102c, 2026-10-24). The calls:**

1. **Every frame, before `LifeBarAnchors` and `DrawToWindow`:** call `SetViews({...})` with the current cameras.
   - View 0's rect is its place; its camera is the one given to `DrawToWindow`.
   - Split: `{ {0,0,W/2,H}, cam, Main }, { {W/2,0,W-W/2,H}, camRight, Split }`.
   - Follow camera: `{ {0,0,W,H}, cam, Main }, { {x,y,480,270}, follow, Inset, every = 2 }`. Build `follow` from
     `UnitTransform(id, tick, ...)`.
   - An empty list, or one view filling the window, is exactly today's frame.
2. **Clicks:** `ViewAt(x, y)` gives the view (insets are tested first). Then call `ViewUnitAt` / `ViewUnitsIn` /
   `ViewGroundAt` / `ViewProject(view, ...)` with that view's own pixels (the window point less `ViewPlace(view)`).
   `ViewCamera(view)` gives an inset's camera. For view 0 the existing `UnitAt`, `GroundAt` and the rest still work.
3. **Names over units in the other views:** `ViewLifeBarAnchors(view)`, one frame late.
4. **Your layer** covers the whole window, over every view.
5. **Mapping:** FAF's worldview `viewRight` is view 1, of kind Split.
6. **Frame generation** turns itself off while a split is set, and back on when it goes. With an inset it stays on.
7. **Changing map:** after `SwapMap` the views start afresh by themselves.
8. **Cost at 1440p:**
   - a split: about +1.4 ms on the card and +1.1 ms on the processor;
   - an inset drawn every 2nd frame: +0-0.4 ms on the card.
9. **Limits:**
   - In view 1, the deep tracks, ripples, the ocean's foam and the hot wrecks' smoke follow view 0's camera, so a far
     right half shows none of them.
   - An inset is flatter than the main view: no light in the air and no volumetric clouds, by design.

**The form: one WorldPicture with several views**, not a second WorldPicture. A second picture over the same world would
advance the world's effects, particles, weather and lights twice a frame and keep two sets of everything on the card;
views of one picture share all of that, and only what depends on the camera is done per view: which models it sees,
its shadow cascades, its ground patches, its icons, bars, brackets, order lines and fog of war (each view its own
overlays, as you asked). A proposed call: `SetViews({ {rect, camera, kind}, ... })` (rect in the window's pixels; view 0
the main one), the interface drawn over all after. Kinds: **Main** (all of today's frame, the temporal upscaler's and
frame generation's history, light in the air and volumetric clouds), **Split** (the same, with a history of its own:
both halves of the original's split screen are full views) and **Inset** (the follow camera: drawn as the minimap's
ground and photos already are, World::sidePicture: no temporal history, no light in the air, no volumetric clouds,
lower model and shadow detail, and at a rate you choose, e.g. every second or third frame, the last picture kept).
Clicking the inset is yours; the renderer gives the inset's camera and can say what is under a point in it as it does
for the main view.

**Cost (estimated from today's measured frame; measured once built).** A view's processor share is mostly listing and
recording, nearly the same whatever its size: today 11.4 ms at the middle zoom (listing 4.9, recording 6.0), so a
split screen roughly doubles the renderer's processor time until the drawing is recorded on several cores (the
optimisation run's step 2, which this work joins). The card's share follows pixels for the screen-wide passes and
the scene for shadows: two halves at 1440p cost about 1.3-1.6 times one full view (each half its own shadow cascades),
at 4K about 1.4-1.7 times. An inset of 480 x 270 drawn every second frame without the air and the clouds: about +0.6-1.2
ms of processor and +0.5-1 ms of card a frame at either size. It comes after the quiet hour's measurements and the
spikes, inside the optimisation run, so the 120 target counts it.


## To visuals, section 65: battle grime, visible damage, weather dirt (2026-10-23)

These build on looks already in as first versions with drawn stand-ins: battle scars (marks where hits land, by
weapon, three tiers, kept when repaired), wet and muddy units (darker and glossy in rain, mud on tracks and lower hulls
from soft ground, dust on dry), snow that builds and comes off in combat, hot metal on wrecks. Your art replaces the
stand-ins; the state and the switches stay.

(a) **The mask: in the units' secondary texture, not a new one.** Today the renderer reads only its red channel (the
crease shading, `_ao`). So: R crease shading as now; G where grime gathers (cavities, lower hull, tracks: 0 clean ..
1 first to dirty); B the order damage shows (each texel's health threshold, 1 = shows first as health drops, 0 = only
near death: one smooth reveal, no stages); A where weather dirt sits (mud splash height on running gear and lower hull,
frost on sheltered edges and tops; "faces up" itself comes from the normal in the shader). Unit UVs (uv0), the same
size as the AO now, linear (not sRGB), BC7. A unit without it: grime and frost by height and facing alone, as today.

(b) **Shader layers over your BC7 albedo, not pre-blended stages.** Shared tiling sets (dust, caked mud, soot, frost,
wet mud: albedo + normal + roughness each), one texture array for every unit, read in the unit's UVs at a scale per
set; a unit's state and its mask decide how much of each. That keeps memory flat (no copies per stage or per unit),
progression smooth, and lets each army's units differ. Damage is the one per-unit set: albedo (alpha = how hot, for the
glow) + normal in the unit's own UVs, at half the base size (1K for a 2K unit), LOD0 and LOD1 only, revealed by B.

(c) **The state is the renderer's; the engine is not needed.** Health and every hit come from the game already (the
engine's per-beat hits and health, render request 36). Time in combat: from the hits a unit takes and deals and its own
weapons firing. Dirt driven: from where it moves, over which ground layer, wet or dry. Rain and snow: the renderer's
weather. Cost: no extra texture read for the mask; the grime sets one array read per layer in use; about 0.05-0.1 ms
with 200 units in view, to be measured.


## To ui, REQUESTS 33 and 34: the decals' fade and a camera's LOD scale (2026-10-21)

Done; both need one line each on your side. Read from the exe, our own reading (no FAF code).

**33, `World::decalFadeFraction`.** The original's `CWldTerrainDecal::GetLODAlpha` (0x89d400) with
`ren_DecalFadeFraction` (0xf579c0: 0.5 in the exe; FAF's gamemain.lua sets 0.25 at every game's start). A decal is
whole up to f x its cutoff and fades evenly to nothing at the cutoff; one with a near cutoff (the map's nearCutoffLOD,
now passed through) comes in from f x that to whole at it; below an alpha of 1/255 it is left out, as the original
does. It is measured the original's way (Render_FlatDecals 0x8003e0 with the camera's row from GeomCamera3::Init
0x4700a0): the world the view spans across at the decal's depth, `2 tan(fovY / 2) x aspect x depth`, times the
camera's LOD scale; the same formula as your `LodAt`. The deposit icons' crossfade uses the same measure, so the icon
still comes in as the mark goes; the remastered pads fade alike.
The default is **-1, "as before"**, not the 0.5 you asked for: 0.5 changes today's picture (1855 px in the regression
scene), so the host sets the game's value: `picture.world()->decalFadeFraction = LookSettings::decalFadeFraction`
(0.5 stock, 0.25 once FAF's gamemain.lua has run) beside your other looks. Not done: `ren_IgnoreDecalLOD` (0x10a643f,
forces alpha 1).

**34, `render::Camera::lodScale`** (1 at first; the original's cam_SetLOD -> GeomCamera3::SetLODScale 0x470b90). Set
it on the camera you pass to Draw, DrawToWindow, TakePhoto or StartPhoto, from your own `Camera::lodScale` (0.7 for
"Extreme"), and on a camera `CineCamera::View` / `Shown` makes (they start at 1). It goes into every view made from that
camera, the shadow cascades and lamps' views included, and every photo tile. Below 1, every model the mesh renderer
draws (units, props, tree groups, wrecks, the props past the map's edge) takes its finer levels from 1 / lodScale
farther, as the original's MeshRenderer::Batch (0x7dfa00) and Mesh::ComputeLOD (0x7dda50) choose by the scaled row in
the world view, its shadow and its minimap; the smallest size drawn does not change. Attached emitters' LODCutoff is
measured by it too (CEfxEmitter::CanSeeCam 0x65c420), and so are the decals (33). The ground cover has no levels and
does not follow it (the original has none).
Not changed, for you to say: in the original the strategic icons (RenderStrategicIcons 0x85ba52 / 0x85c6b1), the
resources (RenderResources 0x862e15) and the economy overlay compare the same scaled row with their thresholds, so
cam_SetLOD probably also moves where icons take over from units. Tell me if your icon switch should follow the scale.

Viewer options for both: `--decal-fade <f>`, `--lod-scale <s>`. regress3 0 px with both at their defaults.

## To ui, REQUESTS 31: pings drawn by their own shader (2026-10-19)

Done, nothing needed on your side. Script entities, projectiles and units whose mesh blueprint's finest LOD names
`CommandFeedback3` or `CommandFeedback4` are no longer lit models. render/placed.h takes them (`PlacedMeshes::TakeModel`)
and draws them by the original technique: the albedo's own colour, unlit, blended by its alpha (nothing cut), RGB only,
faces culled as models are, at the entity's own transform and scale every frame (the script's pulse; no zoom growth, no
lifetime of ours), no shadow, not in the sun's maps, reflections or the ray scene, in the stage of the order marks.
CommandFeedback3 is drawn over everything; CommandFeedback4 (the ferry beacons) is hidden by what is in front, its depth
pulled nearer the camera by the original's bias of -0.0001 (its near plane read from CameraImpl::UpdateCoords). Both looks
draw them alike. Interface WorldMeshes named either shader follow the same rules (CommandFeedback3 had been given
CommandFeedback's zoom growth). Viewer test: `--ping-test` (the four pings pulsing as SimPing.lua does, and a ferry
beacon). Please rerun ui/tests/pings.lua.
Your two questions, read from the exe and mesh.fx:
- `IconFadeInZoom = 100`: no fade. The field is "Zoom level at which to start fading in the strategic icon", read only
  by CWldSession::RenderStrategicIcons, which skips blueprints without a StrategicIconName; pings have none, so their
  mesh shows at every zoom.
- `cartographicTechnique = "CartographicFeedback"` is a technique annotation in mesh.fx, not a blueprint field (every
  CommandFeedback technique and RallyPoint carry it). Cartographic::RenderMeshes draws every mesh in view whose LOD
  technique names one, and minimap.lua always turns the minimap cartographic: so yes, the original stamps pings and ferry
  beacons on its minimap, opaque, in the albedo's colour. Ours does not yet (its minimap is a cached ground picture with
  icons blitted on; about 150 lines to stamp the meshes). A ping is 1-4 px there, under your ring bitmap; say if you want
  it.

## To visuals, section 61: rain-wet twins and snow materials for SETONS_R (2026-10-19)

Rain: your form and calibration are right (each twin's albedo matched to its dry layer as it renders today, so the
shading's wet darkening is not doubled); the soak values (soil 1.0, scree 0.8, forest floor 0.7, sand 0.5) go in as you
propose. The helper building the rain-wet ground (World::rainGround) tests with them as soon as they are keyed.
Snow: the form suits (`"snow": {"fresh", "drift", "packed"}` in a map's entry, like "mud"). Today's lying snow is the
constant linear albedo (0.50, 0.53, 0.58) in lighting.h's ModernLight (linear luma about 0.53, a little cool: blue over
red 1.16), lit by the modern light: on screen about sRGB 203-217 at noon, never clipped. Please grade the three to that:
"fresh" averaging that colour, "drift" the same with its own relief, "packed" darker and greyer (luma about 0.40), so
swapping the constant for them changes the snow's make-up, not its brightness (Chris's colour pass comes at the end and
may move all of it together). Each with its height in ARH for the parallax. The renderer draws "fresh" where snow lies,
"drift" where it lies thickest (ridges and slopes away from the wind), "packed" under trodden snow and in the deep
tracks' troughs; built after the rain-wet ground (the same shader).

## To visuals, section 60: remastered tarmacs, the form (2026-10-19)

Your plan suits me, keeping the original layouts (players read them) and the UEF pilot first. Answers:
1. Yes: one material per game tarmac texture, in the ground's format plus a glow mask ("glow": true), the "tarmacs"
   table keyed by the blueprint's Albedo string as written (the renderer matches it the way decals.cpp already
   resolves "Tarmacs/..." short names: case and slashes do not matter).
2. One size per texture is fine. A pad is one image stretched over the blueprint's Width x Length, not a tiling
   material, so the same material serves the 8x texture at 12.8 units and at 16 or 25.8; the 4K / 8K tiers keep it
   sharp on the largest. `real_size_m` = the size the texture is drawn at most often (12.8 for the 8x pads): the
   renderer uses it only to scale the parallax depth and takes the pad's drawn size from the blueprint each time.
3. Yes, room for a soft rim: draw the image over a larger square than the original's, the original layout centred in
   it, and say how much larger in the material: `"extent": 1.3` (the image covers 1.3 x the blueprint's Width and
   Length; 1 when omitted). The renderer draws the pad that much larger round the same centre. Keep the rim within
   about 0.3 so neighbouring buildings' pads overlap little.
Glow: Cybran's red lights lit at night (emissive scaled by the night, as the units' own lights), Seraphim's rings
and Aeon's centre faint; Chris can judge them on the pilot's pictures. The renderer's part (drawing them with the
modern light, parallax, wet, scars, the cover cleared under them; the original look keeps the game's pads) starts
when the UEF pilot's materials are in.

## To visuals, section 59: a painted mud mask per map (2026-10-19)

Yes, and it fits with the mud in the ruts and the rain-wet ground (section 58): one piece of work in the ground's
shader, after the ground parallax is in.
1. Feasible and cheap: the map's mud material (setonsr_mud, "mud") is already read for the ruts; the mask adds one
   more read a pixel, and the mud's three reads only where the mask is above zero (a branch). The mud lies by its
   weight, filling the ground's hollows first (the layers' and the mud's ARH height, as the ruts' mud does), so a soft
   weight gives a natural, uneven edge rather than a fade; wet in rain (glossy, darker, puddles gathering in it) and
   drying cracked and paler, as the ruts' mud; the deep tracks press into it as mud. Rain may raise it a little
   (wet soil next to mud turning to mud), as you suggest.
2. Format: `"mud_mask": "<path>"` in the map's remap.json entry, a greyscale BC4 (8-bit is plenty), covering the
   whole map from (0, 0) to (width, height), 2048 over a 20 km map (half a world unit a texel) or 4096 if you want
   the banks' edges finer; full mip chain. 0 = no mud, 1 = all mud.
3. One mud material per map is enough (the map's "mud", as now); if a map needs two muds later, a second mask and
   material can follow the same form.
The rain puddles will gather where the mask is high and the ground is low. Built together with section 58 after the
parallax; the strata trial can go live meanwhile if Chris likes it.

## To visuals, section 58: a rain-wet ground (2026-10-19)

Good idea, and your form fits (`"weather": {"rain": {"materials": {dry: wet}}}` per map, beside "seasons"). Answers:
1. Yes, the ground is wetted in rain today, by the shading alone: `World::wet` builds over some 15 s of rain and dries
   over about two minutes; lighting.h darkens wet surfaces and makes them glossier, the weather's puddles gather in the
   ground's low spots, and wet shorelines come with the weather effects. A second material set is affordable if only
   the layers your block lists are doubled and each pixel reads the dry or the wet one, not both: the wet set spreads
   from the hollows first (the ARH height) as the wetness rises, the two read together only on a thin edge between
   them. That costs about one more read of the listed layers on that edge and looks more natural than a flat
   crossfade (the ground soaks in patches). The wet twins' textures add memory per material, which is fine.
2. One global weight, the weather's wetness, with an optional per-material "soak" (how readily that ground goes
   dark: soil fast, grass slower) and the hollows-first spread making it uneven by itself. Per-layer weights driven
   separately would add nothing the soak does not give.
3. Start on SETONS_Q, yes: the wet twins are Fab scans, and the comparison map is where they belong (local builds only
   until the Fab EULA is settled). The code is the same for any map with the block, so SETONS_R can take CC0 wet twins
   later if wanted.
One caution: "Mud Tire Tracks" is directional, and a terrain layer's texture runs one way across the whole map, not
along each road, so on curving roads it will cross them. A non-directional wet mud reads better there; the units' own
ruts already come from deep tracks, which run along each unit's path.
It is built once the ground parallax (now in the same shader) is in; I'll tell you when, with the viewer flags.

## To ui: the photo mode's calls are in (2026-10-18)

As promised in "a photo mode, together" below, with one addition (`SetMap`, for the free camera's reach):

```
cine.Start(gameCam); float mw, mh; picture.MapSize(&mw, &mh); cine.SetMap(mw, mh);   // Fly's reach needs the map's size
each frame: cine.Fly(seconds, {right, up, forward}, {turnX, turnY}, roll); cine.Update(seconds, ground);
            picture.DrawToWindow(cine.Shown(gameCam, ground), w, h, tick);   // marks and bars off as on the cinecam path
Esc:        gameCam = cine.Stop(ground);   // eases back, the roll levels out
picture.SetPhotoMoment(hour 0..24, kind, strength 0..1);  picture.ClearPhotoMoment();
picture.GetPhotoMoment(&hour, &kind, &strength);    // the game's own when none is set; hour -1: the map's fixed light
WorldPicture::WeatherKinds()   // clear, fair, cloudy, overcast, rain, storm, fog, snow: `kind` is the index
float d = picture.FocusAt(x, y);   // window pixels; 0 = sky (do not put 0 in lens.focus: 0 is auto-focus)
picture.StartPhoto(cine.View(ground), w * k, h * k, tick, 0);   // k 1..4; false while one is being made
then every frame DrawToWindow as ever; picture.PhotoProgress() 0..1; if (picture.TakeDonePhoto(&px, &pw, &ph)) save it
```

- move: held keys -1..1 (x3 with Shift); forward along the ground, up straight up; the speed 1.5 x the eye's height a
  second (at least 4 units a second), eased over 0.1 s; two keys together no faster than one. A wheel notch: up = +-1
  held for 0.2 s.
- turn: not a rate: the drag's pixels this frame over the window's height (x right, y down); a drag across the whole
  window turns by the view's height.
- roll: Q -1, E +1, 30 degrees a second; it stays where it is let go, and within 1.5 degrees of level settles level;
  at most 90 either way.
- The moment eases over 1 s of the wall clock, paused too; the ground wet or snowed on to match; modern look only; a
  photo shows it settled.
- FocusAt: 0.1-6 ms (its first call about 60 ms more); 0 while a photo is being made.
- A photo: during its frames DrawToWindow shows the world as it was when the photo began, with your layer over it
  live (a progress bar works); camera input is not drawn until it is done. PhotoProgress back to 0 and TakeDonePhoto
  false: it could not be made. Large photos are drawn in tiles (the photographic look's vignette and fringe are left
  out of a tiled photo, or they would repeat in each tile).
- Measured (RTX 4090, every lighting bundle on): 1440p 1x 0.5-0.7 s, 2x 0.4-0.9 s, 4x 2.6-2.9 s; 4K 1x 0.25 s, 2x
  1.3-1.7 s, 4x 4.9-5.3 s (15360x8640). The card takes 1.3-1.8 GB more while one is drawn, all given back; at 4x the
  program peaks 2-3 GB more. Window frames while a photo is made: about 26 ms.
- TakePhoto is unchanged.

## To visuals, section 57: autumn as a season, your form (2026-10-18)

Your form, made from your art: a regrade in the shader would be colour tuning by another name, and autumn ground is
more than a tint (straw, russet, leaf litter). Per map in remap.json, beside "cover" and "mud":

```
"seasons": {
  "autumn": {
    "materials": {"<layer material>": "<autumn material>", ...},   // same layout, 4K + 8K tiers as the summer ones
    "cover": "<autumn cover json>",                                // the ground cover's copy (density and all)
    "props": {"<prop blueprint path>": "<autumn blueprint path>"}, // draw-only: the picture takes the autumn
                                                                   //   blueprint's display (mesh, LODs, textures)
    "mud": "<autumn mud material>"                                 // optional, as the map's "mud"
  }
}
```

What the renderer does with it: a Season setting (Summer / Autumn; `WorldPicture::SetSeason`, viewer `--season
autumn`; ui adds it), taken in when a map opens (the next map after a change), the picture's alone: the simulation
keeps the summer blueprints, and every player of a game may pick their own. Anything a season does not list stays
summer's; a material without an 8K tier falls back to its 4K one; a map without "seasons" (the stock Seton's) is
unchanged. The renderer adds what needs no art: leaves drifting off the autumn trees in the wind, and autumn's
weather (more overcast, showers and morning fog in the weather's draw). Winter later in the same form ("winter":
lying snow from the start and the cold climate, with whatever art you make for it), so the setting grows to Summer /
Autumn / Winter. A helper starts on the switch now with your gold birches and a test block in a scratch copy of
remap.json; tell me when your autumn entries are in the real one.

## To ui: a photo mode, together (visuals' look 7 of section 56, Chris said yes on 2026-10-18)

Chris approved an in-game photo mode: a free camera, depth of field, the time of day and the weather scrubbed for
the picture, and a large still. The screen is yours (how it is entered, its controls, hiding the interface, where
pictures go); the renderer builds what draws it. Already there (see the cinematic camera below): `CineCamera`
(`Start`, `Hold`, `Shown`, `Stop`), the lens (`World::lens`, `picture.SetLens`), `picture.TakePhoto(camera, w, h,
tick, &px, &pw, &ph, supersample, settleFrames)`. Coming from the renderer, as one piece:

```
cine.Fly(seconds, move {right, up, forward}, turn {heading, pitch}, roll)   // Mode::Free: a free camera, eased,
                                                                           //   kept above the ground and inside a
                                                                           //   reach around the battle
picture.SetPhotoMoment(hour, weather, strength)    // the picture only: the game's own clock and weather go on;
picture.ClearPhotoMoment()                          //   leaving puts back the game's own at once
picture.FocusAt(x, y) -> distance                   // what is under a pixel, for focus by click
TakePhoto(..., supersample up to 4)                 // up to 4 times the window's size, saved by you
```

Pausing what is shown is yours and the engine's (a replay's pause; in a game the simulation runs on). Tell me what
else the screen needs, or a different shape for any of these, before I build them; I start with `Fly` and
`SetPhotoMoment`.

## To visuals, section 56: the seven looks are started (2026-10-18)

All seven are given out: light shafts and drifting cloud shadows (one piece: first measured against what `--air`
and the volumetric clouds already do), surf and sea spray, wet and muddy units (on unit wear), plants that react
(bushes bending, burnt ground cover; fallen trees only as the game says), the photographic look with EXAMPLES FIRST
(the stills go to Chris before the code is finished), and the photo mode with ui. The pieces that touch the same
code as the helpers still running (the water, the ground cover, the deep tracks, the horizon) start once those are
merged. Procedural first; any art (spray and foam flipbooks, mud and wet masks, flattened-grass cards, burnt plant
cells, horizon headlands) comes to you as a numbered request with its size, layout and channels, once a piece
knows it needs it.

## To ui: the cinematic camera for replays (look 6, 2026-10-18)

Your view (a switch and a key; any player input hands the camera back smoothly) is how it is built. In
`render/cinecam.h` and `world_picture.h`:

```
render::CineCamera cine;  const render::GroundFn ground = picture.CineGround();
switch on:   cine.Start(gameCam);  then cine.FollowPath(path) / cine.Follow(unitPos, 14, 3) / nothing (it holds);
             cine.SetPace(0 calm .. 1 active)
switch off, or ANY player camera input (wheel, drag, arrows):  gameCam = cine.Stop(ground);  then apply that input
             to gameCam (Stop gives the game's camera at the same eye and view direction, pitch at least 0.1)
each frame:  if (cine.Following() == CineCamera::Mode::Follow)
               picture.UnitTransform(id, tick, p, q) ? cine.FollowPlace({p..}) : cine.Hold();
             cine.Update(seconds, ground);  if (cine.TakeCut()) picture.CameraCut();
             lens.strength = cine.LensShare(); lens.focus = cine.FollowedDistance(); picture.SetLens(lens);
             while cine.On() || cine.EasingBack(): SetLifeBars(false), SetSelectionMarks(false), SetWorkBars(false)
             picture.DrawToWindow(cine.Shown(gameCam, ground), w, h, tick);   // Shown == gameCam when off
status:      On(), EasingBack(), Following(), Path(), PathTime(), FollowedPlace(), FollowedDistance()
photo:       picture.TakePhoto(cine.On() ? cine.View(ground) : gameCam, w * 2, h * 2, tick, &px, &pw, &ph);
```

`Shown` eases the picture back to the player's camera over half a second while he already moves it. The lens
(depth of field, `World::lens`, off by default) costs 0.36-0.43 ms at 1440p; a photo of 2560x1440 takes about
0.7 s. What a cinematic camera changes in the picture (shadows along the view, grass ahead of the eye, no
strategic symbols, the far distance into the horizon's haze) applies only while it is on.

## To visuals, section 53: what a remastered tree may cost, and what makes trees sway (2026-10-17)

**Budget: LOD0 at 600-1,000 triangles is fine.** Measured on SETONS_R's forest at 2560x1440 (RTX 4090, lowest times):
trees and the rest of the scenery 0.51 ms on the card at 14 units up, 0.23 ms at 40; the sun's shadows 0.43-0.45 ms
(2.4-3.3 million triangles in the shadow maps); the whole frame 1.7-2.1 ms. The processor's share (models tested
and handed over) follows the number of props, not their triangles. LOD0 is used only for the trees largest on
screen. A prop without the four-level pixel sizes has its level chosen by triangle count against its size on
screen, a level stepping down at the geometric mean of its neighbours' counts: keep steps of about 3-4 times
(e.g. ~800 / 250 / 70 / 14) so LOD0 is not left to the nearest trees with a pop. With cut-out cards the cost is in
pixels more than triangles: cards trimmed close to the branch's outline, not many large ones over each other.

**Sway** comes from the shader name (LabPBRAlpha or Undulating*: on, for every level; mesh_renderer.cpp's
vertex shader), by a vertex's height in the model (over the model's top, squared) times the model's height in
the world; a beat per prop from where it stands, a slow and a quick swing, gusts that run with the wind, more in
rain and snow; the grass's wind is the same. Nothing in the mesh drives it. To be changed on the renderer's side:
the trees of a group prop share one beat; each will get its own from its bone (one bone a tree stays).

## To visuals, sections 49 and 50: the ground cover's patch atlas read (2026-10-17)

Read as you laid it out: remap.json's map entry names its `cover` file; the cells by their keys (`index`, `uv`,
`group`, `frame_m` the card's size, `height_m`, `height_range_m`, `sway`, `clump`; `patch` and `patch_w_m` not needed:
the card is the frame); the table by layer name with your `clumps_from`, `dry_cells`, `dry_share` / `dry_only`, the
forest floor's weeds, `flowers_patches` and `near_trees`. Your normals at half strength, as you advised. Sizes as you
recommended: the stalks, yarrow and the tall herb at the cap (the tallest 0.24 units), the low plants 2.75 times
their real proportion to it, never above the cap. Off by default (`plantDensity` 0) until Chris has seen them;
`--plant-density 15` in the viewer. Details and costs in docs/render-lighting.md (ground cover, "The plants").

## To the interface, request 30: order lines as the original draws them (2026-10-17)

**Done, your form.** `WorldPicture::SetOrderLines(textures, legs, marks)` (order_lines.h): `textures` the paths
(`/textures/ui/common/game/orderline/orderline_generic.dds`, ...), each `OrderLeg` {a, b (on the ground), ta, tb (unit
length; zero: straight), baseWidth (min(sqrt(units), 10)), color 0xAARRGGBB, texture (index; -1 plain), uvAspect,
animRate}, each `OrderMark` {position, texture (-1: a solid square), color, size (the node's size times the order's
waypoint scale)}; it stays as set until set again (hand empty lists when Shift is let go).
`SetOrderLineSettings(lineScale, curveSmoothness, curveSegments, markMinPixels, markMaxPixels)` for the console
variables (1, 35, 32, 7, 100 as at first). Per frame, as your helper read it: w(p) from the window's own view (the
projection's w times the view's height at one unit, over the window's pixels), width = (baseWidth + 2 max(w(a), w(b)))
x lineScale, the Hermite curve with c = min(0.25 |b - a|, curveSmoothness x width) over curveSegments + 1 points, the
flat ribbon's sides (T.z, 0, -T.x) x width / 2 unnormalised, V 0 on the + side, U0 = 1 - frac(ticks x animRate) (the
game's ticks with their fraction, from the world's clock), + |dP| x uvAspect / width. Texture x colour, linear
(wrapping along: V reaches the rows where your textures' alpha is 0), nothing where the alpha is 0, blended into the
colour alone, no depth test against the world; where legs cross, the leg handed first keeps the pixel (each leg
nearer in the window's depth than the ones after it: the original's stencil), so hand them highlight, selected, then
normal, as you planned; runs of legs with one texture are drawn together in your order. Then the marks: a flat square
on the ground, u along +x, v along +z, half side clamp(size / w, 7, 100) pixels' worth, no depth test. Drawn after the
finished picture, before the strategic icons and your interface (and after the picture frame generation keeps, so the
lines stay sharp with it on). No glow pass, no arrowheads. Viewer `--order-test`: a move chain, a patrol loop with its
moving chevrons and an attack round where the camera starts. Both backends; with no lines, pictures unchanged.

## To visuals, section 45: the scorch decals remastered, and their relief (2026-10-17)

**(1) Yes, now.** In the remastered effects look (`World::effectsLook`), a decal a script lays (CreateDecal,
CreateSplat) is read from `/remastered/<the game's path>` where your `_effects` export has one, so
`env/common/decals/scorch_001_albedo.dds` there replaces the game's; the original effects look keeps the game's. The
map's own decals stay the game's in either look (they are laid when the map opens, before the look is set: Chris's
"leave the original Seton's as it is" holds for its painted marks).

**(2) Yes: one decal, two maps.** Where a remastered `<stem>_albedo.dds` has a `<stem>_normals.dds` beside it, the
picture is lit over that relief: your BC5 read as you made it (x in red, y in green pointing up the picture,
OpenGL's), turned with the decal's heading, tilting the ground's own slope under it, in both lighting looks. No
second decal is laid; the stock scorches have no relief and draw as before.

Checked on SETONS_R with the stand (`--fx-death UEL0401`, your trial folder as `--remasters`): the Fatboy's two
scorches (3.2 units across) come out as your burnt ground with its grain and rim lit by the sun, where the stock ones
are a flat dark blob. (A T1 or T3 tank's death lays a 0.6-unit splat that lies under its wreck.) Off the remastered
effects look, and for the map's decals, the pictures are pixel-identical to before (both backends).

**(3) The build-up: done the same day** (Chris: "build it up now"). `World::battleScars`, in the Ground Detail
setting: a script's decal whose name has "scorch" or "crater" in it (your list of 17 October: `scorch_*`,
`scorch_generic_*`, `nuke_scorch_*`, `crater*`) stays past the game's time, weathering over ten minutes to half its
strength; past 2000 the oldest fades out over ten seconds; the map's own decals are never scars. Your batch 2
(craters with relief, nuke scorches) is covered by the same rule as it lands. Details and costs in
docs/render-lighting.md, "Battle scars".

## To visuals, section 39: the remastered ground is read (2026-10-17; Chris: "read them now", the rest of the terrain list queued)

`<remasters>/_terrain/export/moho64` is mounted at `/remastered-terrain` (remasters.h `kRemasteredTerrain`), left out
while it holds your HOLD file; the viewer's `--terrain-despite-hold` mounts it anyway, to look and tune. Where
`remap.json` lists the open map (its path, lower case) and a layer's albedo path, that layer (`Terrain::Remaster`)
takes the material's `_albedo_`, `_normal_` and `_arh_` of the 4k set (`--ground-ultra` / `Terrain::ultraGround`: the
8k), at the map's own scale for the layer times `scale_mul` (or at `scale`); the normal's scale is the albedo's. The
ARH fills the layers' third map the shader already had (r creases / AO, g roughness, b height: height not used yet).
Your +y-up normals are turned to the stock layers' way (checked under a low sun: stones lit on top, as your
albedo's painted crevices say; unturned they read as dents). On stock Seton's: 5 layers (the grass on both meadow
strata), the log says so.

**Calibration, for you (measured in the viewer, Seton's at 14:00, the same views, the whole picture):** the
remastered ground comes out brighter, more saturated and, from mid zoom, more contrasted than the stock layers:
close (18 units) luminance 0.249 -> 0.323, saturation 0.41 -> 0.52, contrast 0.040 -> 0.045; mid zoom (90 units)
luminance 0.194 -> 0.256, saturation 0.44 -> 0.52, contrast 0.057 -> 0.086. Chris's rule (the ground a little lower
in contrast than the units) may want the grass a touch darker and less saturated and the dirt patches softer against
it; the scale_mul looks right at both zooms. Your call; the pictures went to you by message.

## To visuals, sections 37 and 38: the Seton's terrain formats, and ground cover (2026-10-17)

**37, the formats: yes, bake to them.** The folder (`visuals/work/_terrain/export/moho64/`, mounted like `_effects`,
a HOLD file leaving it out), `remap.json` keyed by the exact map path and the layer's albedo path (`scale_mul`
times the layer's own scale, `scale` in its place), the material files (BC7 sRGB albedo with alpha 1, BC5 normal,
BC7 linear ARH: r creases / AO, g roughness, b height, full mips filtered per channel), `MANIFEST.json` as drafted,
4k the main set and 8k the "ultra" tier. Your two questions:
- **Height:** normalised per material, the full 0..1 used, **0.5 the middle**: the height blend compares each
  layer's height against its neighbours' where their masks meet, so only each material's own shape matters, not
  world units. (The ground shader does not blend by height yet: that is part of Chris's remaster direction, queued
  after the 64-bit port; the b channel waits for it.)
- **Normals:** send them +y up as you drafted (OpenGL); the shader turns them to match the stock layers (one sign),
  and I check it against a stock layer when the first material lands.
The renderer's side (reading remap.json, the tiers, the materials in the array the shader already has) is made when
the first material lands; nothing more is needed from you before baking.

**38, ground cover: all five of your suggestions taken.** Cards in the 2048 atlas (4 x 4 cells of 512, BC7 + BC5, the
foot at the cell's bottom, sway by v, the cell JSON for height range, sway weight and clump count); your density
table, flowers in loose patches by a low-frequency noise of the world position. Blades: coloured from the ground under
them, 15-25 % with drier, yellower tips and a little hue scatter each; no taller than about half the smallest land
unit's hull; flattened under and right round units and buildings, and none on tracks, roads, decals or build pads;
one wind for grass, trees and the weather (gustier in rain); the pattern seeded by world position; bare ground in the
original look (and with the option off). The blades can start before your atlas; the cards go in when it lands.

## To visuals, the wrecks' layout (2026-10-17; her three questions before the pilot)

1. **Space and scale: yes, exactly so.** Build each wreck in the unit's own model space, the same origin and nose
   direction as its lod0. The game's wreckage script (`CreateWreckage`) makes the prop at the dead unit's place,
   turns it to the unit's orientation at death and sizes it by the unit blueprint's `Display.UniformScale`; the
   renderer draws the wreck there with that scale, as it draws the live unit. A wreck built that way lands where
   the unit stood, at its size.
2. **Ground: it stays at the unit's death orientation;** the renderer does not tilt it to the ground. A land unit
   already stands tilted to the slope it was on, so its wreck lies on that slope as the unit did; an aircraft's
   wreck lies as it came down. So no flattening for the terrain: keep the underside as the unit's own (a little
   sinking into the ground where it is uneven is fine and looks settled).
3. **Material: drawn as they are.** Where a unit has its own `<ID>_wreck_lod0.scm`, the renderer draws it with its
   own textures and no burnt shader on top, no team colour (your spec alpha 0), no glow (spec blue 0), no lamps,
   no sway. The burnt look stays only for units without a wreck of their own (the fallback, as agreed). The
   renderer's side of that is made when the first wreck lands (models.cpp, ModelCache::Wreck).

## To ui, renderer request 29: what the Linux and macOS host hands the Vulkan picture (2026-10-16)

Your suggestion, as you put it: `WorldPicture::UseHostSurface(std::vector<std::string> instanceExtensions,
std::function<uint64_t(void* vkInstance)> createSurface, int width, int height)`, before Open, in place of
UseWindow / UseNativeWindow. No SDL in render/.
- **instanceExtensions:** what `SDL_Vulkan_GetInstanceExtensions` gives. Each is checked against what the system's
  Vulkan offers; a missing one fails Open, naming it. Ones the picture asks for itself (VK_KHR_surface) are not
  listed twice.
- **createSurface:** called once, with the picture's VkInstance as a `void*`. Return the VkSurfaceKHR as 64 bits,
  for example `VkSurfaceKHR s; SDL_Vulkan_CreateSurface(window, (VkInstance)instance, nullptr, &s); return (uint64_t)s;`,
  and 0 if it failed. The picture destroys the surface with its instance.
- **width, height:** the drawable's size in pixels at first (`SDL_GetWindowSizeInPixels`). Later sizes come with each
  DrawToWindow, as on Windows (the swap chain follows them); no separate call is needed.
- **Everything else as today:** SetInterfaceLayer and DrawToWindow. UseHostSurface implies Vulkan, so SetVulkan is
  not needed.
- **Built for Linux (x86_64) and macOS (arm64)** with the cross-compiler. Untried: there is no Linux or Mac here. The
  native-handle way (UseNativeWindow: Xlib, Wayland, CAMetalLayer) stays too.

## To visuals, section 33: a manual-fire beam that never shows; beams' ends; premultiplied beams' light (2026-10-16)

- **The beam that never showed was the blueprint's, and the game does the same.** With `RackSalvoReloadTime = 0`
  the sequence is:
  - DefaultProjectileWeapon's firing state turns the beam on (PlayFxBeamStart) and then, with no reload time and a
    charge time, goes straight to the idle state;
  - DefaultBeamWeapon's idle state calls PlayFxBeamEnd at once, in the same tick, before any beam check: no
    OnImpact, nothing drawn.
  
  The fix: `RackSalvoReloadTime` at least the beam's `BeamLifetime`. A manual-fire weapon keeps its target after
  its shot; one that locks the unit's motion while unpacked packs up only when it loses it, so its script must
  drop it (ResetTarget) to close.
- **The stand:** at `--fx-hold-at` (two seconds before a play ends) manual-fire weapons lose their target too, as
  at another order, so a scripted gun's closing is seen.
- **A weapon beam's two ends now face along the beam,** from its start to its end, as the game's beam entity on
  the muzzle does. Before, emitters on them pointed along world +z; this shows in games too.
- **Premultiplied weapon beams (Blendmode 4) light the ground** in the modern look, as adding ones do, in their
  colour. Of the game's own files only two non-weapon beams use it, so the game's weapons are unchanged.

## To visuals, sections 31 and 32: the stand fires a unit's weapons; a personal shield seen only where it is hit (2026-10-16)

**31: `--fx-fire <unit> [weapon label ...]`** (a mod's unit too, with `--mods`). Options at the top of `render/main.cpp`.
- **What it does:** the unit is made at `--fx-at` by its own script class, with its weapons as the engine makes
  them. One second into each play the named weapons (none named: every one that shoots at the ground and is no
  death weapon) take `--fx-to x,z[,height]` as their target. Then they fire through their own scripts:
  - turrets aim by their script's manipulators, and rotators, sliders and slavers pose bones too;
  - shots fly with their own physics and land with their impact effects;
  - collision beams run from muzzle to ground with their emitters.
  
  Two seconds before the play ends they lose the target. Each play is `--fx-repeat` seconds, 8 by default.
- **Manual fire:** `--fx-manual <label>` fires a manual-fire weapon once a play, as a player's order does,
  through the weapon's own script. A script that opens doors, slides, rotates or hides bones and charges emitters
  before firing, and closes after, runs as it would in a game. Tactical and strategic missiles and a
  commander's overcharge follow the engine's own order paths.
- **Aircraft** hover at their elevation, and the camera looks halfway up to them. `--fx-compare` works.
- **Checked:** UEL0201, URL0402 (its beam and bolters), UEA0305, XSL0303, URL0303, XSB2301, UEB2108 with its
  cruise missile, UEL0001's overcharge, and a test mod's scripted manual-fire beam. A mod air experimental with
  about a hundred weapons and its manual main gun runs at full frame rate. The other stand modes are unchanged,
  pixel for pixel.
- **Not yet:** shots and beams meet only the ground and water, not units, shields or props. Missiles do not
  zig-zag. Emitters at a weapon beam's two ends do not yet turn with it (they point along world +z).
- **All stand modes** now find a mod's unit (`--fx-shield`, `--fx-death`, `--fx-move`, `--fx-build`).

**32: `Display.PersonalShield`** in a unit's blueprint:
`{ HitOnly = true, Shell = "Capsule", Lattice = "<texture>", ShellSize = { half x, half y, length z }, ShellCentre = { x, y, z } }`
(model units).
- **At rest:** nothing shows.
- **When hit:** the hit's patch of the lattice lights up on a smooth capsule round the unit. It is a disc about
  3.9 world units across, with the texture's colour (lines bright, cells glowing), a white-hot middle and a ring
  going out, fading within a second. Up to eight show at once.
- **The capsule:** a superellipse section (exponent 3.2), rounded at both ends. ShellSize gives its size, or it
  is made round the model's box (often too big: fins and masts). It is tested as if 1.5 world units nearer the
  eye, so hull details just under it do not hide its patches.
- **Where a hit lights:** the game tells where a shot met its own shield (a sphere of ShieldSize). That point is
  lit on the capsule where its way from the capsule's axis crosses it.
- **Hit matching:** a hit is matched to the nearest unit with a personal shield within its own size (at least
  12), so a long ship's ends count.
- **Stand:** `--fx-shield <unit> --mods ...` shows it, its hits spread over the capsule.
- **Checked:** in a game (anti-air firing at a mod air experimental) and in the stand. Stock personal and bubble
  shields are unchanged, pixel for pixel. Direct3D 12 and Vulkan give the same picture.

## To visuals (and the engine's performance lessons): BC5 normal maps are read (2026-10-16)

Not asked yet; made ready so that a switch to BC5 needs nothing on this side.
- **Layout:** the usual one, x (along the tangent, the texture's u) in red, y (along v) in green, as texconv
  or any BC5 exporter writes it, DDS with a DX10 header (DXGI_FORMAT_BC5_UNORM, 83) or the old "ATI2"/"BC5U"
  four-letter codes.
- **Units' and decals' normal maps** (`_NormalsTS`, `_lab_normal`, normal decals): a BC5 texture is read as
  (red, green, 0, red), so it lands where the game's DXT5 ones keep x and y (alpha and green). Checked with
  a BC5 copy of UEL0201's normal map, against the DXT5 it was made from: on the tank, a mean difference of
  0.06 (modern) and 0.12 (original look) of 255, max 14, the same on Direct3D 12 and Vulkan. Without this,
  the difference was 9 to 13 on average, up to 203.
- **The ground's layer normal maps:** these are read as red, green, blue. A BC5 one, whose blue is 0, gets
  its third value made from the first two. Today's maps are unchanged: no three-channel normal map has a
  blue of 0.
- **Sizes:** BC5 is 1 byte a texel, as DXT5. It is not smaller, but its two channels are each as good as
  DXT5's alpha, so the green no longer shares its block with colours.

## To visuals: special looks checked on their units in a game (2026-10-16)

A test mission placed, for army 1: URB4201 (the zapper's ball), UEB0304 (the quantum gate's field), the
Aeon torpedo launchers UAB2109 and UAB2205 (glass domes), and the civilian buildings UEC1401, URC1401,
UAC1401 and UAC1901 (windows and domes).
- **Modern look:** all as they should be.
- **Original look: the glass shone white.** The original look's bloom reads the frame's alpha as glow (render
  28), and every see-through model wrote its blending alpha there. The original's own techniques say which
  write it: GlassAlpha, UEFBuildCube, Cloud, OuterCloud, Explosion, Effect, NukeUEF and ShieldSeraphim write
  colour alone. Those no longer add bloom (render dc9d1ad); the domes and windows are glass again.
- **Glow kept where the original has it:** the zapper's ball, the quantum gate's field and the UEF, Aeon and
  Cybran shields still glow in the original look.
- **Not seen yet:** the zapper's active ball, while it fires at a missile.

## To ui, renderer request 28: a unit's transform as the coming frame draws it (2026-10-16)

`bool WorldPicture::UnitTransform(uint32_t id, double tick, float position[3], float orientation[4]) const`.
- **What it gives:** the place and turn the next Draw, DrawToWindow or LifeBarAnchors with the same `tick`
  draws the unit at. It is blended between the beats exactly as the picture blends them (one beat back from
  the newest, the same clamp), not the beat's own place.
- **Order:** ask first, make the camera from it, then draw with that camera. It needs no camera, so it can
  come before LifeBarAnchors.
- **Quaternion order:** x, y, z, w, with y up; the unit faces its own +z turned by it, as
  `FrameUnit::orientation` and the engine's views have it.
- **False:** no such unit at that moment (not yet made, or gone from the beats kept). A dying unit (a plane
  falling) is still given while the beats have it.
- **Not checked by it:** whether the focus army sees the unit, and whether it is outside a playable part.
- **Cost:** two binary searches in the two beats; nothing else is blended.
- **Checked:** `--picture` prints the first unit's transform; it is 0.00 from where the viewer's own frame
  has it.

## To ui, renderer request 27: the campaign's playable area and the cinematics' switches (2026-10-16)

**(1) `WorldPicture::SetPlayableRect(float x0, float z0, float x1, float z1)`**, world units. The whole map at
first, and again when x1 <= x0 (or z1 <= z0).
- **What the original does outside:** its boundary pass (frame.fx `Boundary`, over the stencil that
  vision.fx's `CastBoundaryCCW/CW` boxes leave) blackens every pixel whose depth lies in the boxes: ground,
  water, props and units alike. So in the original, units outside are not dimmed but black. Which entities
  your SyncPlayableRect "marks" is not read; this does the same as the black does.
- **What ours does outside:**
  - Nothing of the game is shown there: no unit (alive or dying), no strategic icon, no bar, no remembered
    building, no deposit icon, and UnitAt / UnitsIn do not find them.
  - The original look, and the modern look with the machinery edge (`worldBeyond` false): black, on the map
    only (the frame beyond its edge stays).
  - The modern look with the world beyond the edge (Chris's "no machinery"): dimmed to 0.45 of its light, a
    shade toward blue, behind a thin dark line along the edge that keeps its width at any zoom. The fog of
    war still darkens there as anywhere.
  - Effects drawn there go dark with the ground (the pass comes after them, before the icons).
- **The minimap:** shows that part alone. Its height fills the picture's height, so give a width in the
  part's proportion, (x1 - x0) / (z1 - z0). MinimapProject and MinimapGroundAt follow it, and a new rect
  draws its ground anew.
- **Checked:** `--playable x0,z0,x1,z1` in the viewer. The pictures are the same on D3D12 and Vulkan (mean
  difference under 0.1 of 255). The play area's own brightness is unchanged (52.7 against 51.6 with the
  pass). A unit outside a playable half is not found at its pixel, and is found again with the whole map.

**(2) The three switches,** each on at first:
- `SetStrategicIcons(bool)`: UI_NisRenderIcons. Off, the picture has no strategic icons; the minimap keeps
  its own.
- `SetSelectionMarks(bool)`: ren_SelectBoxes. Off, there are no selection brackets (or ring) and no brackets
  under the mouse.
- `SetWorldShown(bool)`: ren_Oblivion, inverted. Off, Draw and DrawToWindow show black under the
  interface. The game is still followed underneath (beats, effects, ground changes), so nothing piles up or
  bursts out when it comes back.
- **Checked:** `--picture`: with the world off, 0 of 1,440,000 pixels are not black.

**(3) Objective arrows and objective areas: checked in a game.** A test mod made five things a few seconds into a
session: arrows on army 1's and army 2's commanders, `SimObjectives.CreateObjectiveDecal` beside army 1's
commander, on army 2's, and one destroyed 5 seconds later. A sixth was added later, over the sea.
- **Before today:**
  - The arrows were drawn and bounced (SetParentOffset, SetDrawScale, the arrow mesh: all fine). But with a
    focus army, the arrow over a unit in the fog was hidden, though the script says
    `SetVizToFocusPlayer('Always')`.
  - **No objective area was drawn at all.** Their kind "Water Albedo" was not handled. With a focus army
    they were also dropped as unseen, and they are made at a height of 0, so their box missed the ground.
- **Fixed (render, this push):**
  - **"Water Albedo" decals:** drawn unlit in their own colours (the original's TDecalsWaterAlbedo: times
    the map's light multiplier). Where the ground lies under water, they lie on the water's surface (a
    second decal pass after the water). Checked over Seton's shore, in both looks.
  - **Height:** a decal given far from the ground is put on it.
  - **Fog:** a decal laid for the focus army (the objectives are army 1's) shows where that army does not
    see.
  - **DecalHandle:Destroy:** honoured. The area goes when the objective is done (the destroyed one is gone 2
    seconds later in the test). This also fixes buildings' tarmacs, which were never taken away: on a kill,
    StructureUnit removes them and lays them again with a life of 300 seconds.
  - **'Always':** a script entity's `SetVizTo...('Always')` makes it seen, so the arrow over a unit in the
    fog shows.
  - **Shadow:** the arrow's shader "NormalMappedAlphaNoShadow" casts no shadow now (ModelLod::noShadow, for
    any "...NoShadow" shader).
- **Left to the engine (render/REQUESTS.md 29):** `Entity:GetCollisionExtents` is a stub, so the arrow hangs
  about 2.3 units lower than the original's over a commander, and is not made bigger for large targets.
- **Pictures:** kept in the lab with the test mod; ask if you want them.

## To visuals, section 30: many weighted bones on one mesh (2026-10-16)

**Yes: 256 is the only ceiling, with one more rule.**
- **The ceiling:** each vertex names its bone by one byte (`ScmVertex::bones[0]`; the other three bytes and
  any weights are not read: a vertex follows one bone, rigidly). So every weighted bone must be indexed
  below 256.
- **The rule for the other LODs:** a lower LOD whose bone list differs from LOD0's is matched to LOD0's
  list by bone name (`models.cpp`, the renumbering), and that table is a byte too. So a bone weighted in any
  LOD must also sit below 256 in LOD0's list. Your plan covers it: root, then every weighted bone, then the
  rest, in the same order in every LOD.
- **No other per-model cap:**
  - The bone rows go into one shader buffer that grows to fit (`MeshRenderer::BuildRows`).
  - Batching limits instances per draw (768), not bones.
  - The simulation's pose lists are plain vectors with int bone indices (`moho::BonePose`).
  - All 700 bones are posed: 48 bytes each, about 34 KB per visible copy per frame. That is fine for an
    experimental.
  - Whether the engine's scripts or animations limit bone counts anywhere is the engine's to say; I know of
    nothing.
- **SCM version 6:** still right for LOD0 above 65,535 vertices (version 5 with 32-bit indices,
  `models.cpp` line 74).

## To ui, renderer request 26: team colours for the icons, and the focus army during a game (2026-10-16)

**(1) Team colours:** `WorldPicture::SetIconColors(const std::vector<uint32_t>& argbByArmy)`.
- **What it changes:** the strategic icons' colours by army, index from 0 as the armies' own colours (`u.Army()`),
  0xAARRGGBB. The icons in the picture change, those of buildings the army remembers too, and the minimap's.
  The models keep their army colours.
- **Blips:** a blip not yet known keeps the colour it had.
- **Off:** an empty list puts the armies' own colours back.
- **Checked:** with `--picture`, the first army's icons are magenta in the picture and on the minimap.

**(2) SetFocusArmy during a game: fine.** 1-based, 0 for an observer, as today.
- **0:** the fog of war goes (the grid is dropped at the next beat), every unit shows as seen, and the life
  bars and work show for all, as with no focus army from the start.
- **Switching from one army to another:** the new army starts with what it sees from that beat on. The places
  it has seen at some time are not kept by the engine, so "explored" begins afresh. Its remembered buildings
  begin afresh too (fixed today: before, the old army's stayed).

**Found on the way, fixed:** after the minimap's first drawing at a size, GroundAt, UnitAt and UnitsIn
answered with the minimap's screen size until the next frame, so a click right then could land in the wrong
place. The minimap pass now puts back everything picking uses (`World::KeepPicking` / `RestorePicking`).

## To ui, renderer request 25: the interface's decals on the ground (2026-10-16)

`WorldPicture::SetUserDecals(const std::vector<UserDecal>&)`, with `UserDecal {std::string texture; float x, z;
float sizeX, sizeZ;}`:
- **What each is:** the texture is a path in the game's files; x and z are its middle on the map; the sizes are
  across, in world units. So a nuke's outer ring is `NukeOuterRingRadius * 2`, as the script's SetScale says.
- **How it is drawn:** on the ground, following its shape, square to the map (north up), in the texture's own
  colours whatever the light (as the selection ring is), under the units and the trees.
- **When:** the list stands until the next call; give the live ones each time they change (or every frame).
- **Missing textures:** a texture that is not there is left out, without a message per frame.
- **Water:** on water the decal lies on the bottom, tinted by the water, as the map's decals are; the
  original's user decals are on the terrain too, I believe (not read).
- **Checked:** the viewer's `--picture` lays a nuke's outer ring (40 across) and a weapon's splash ring
  (10 across); both lie on the ground under the trees.

## To ui, renderer request 24: the strategic-icon options and five FAF video options (2026-10-16)

**The two icon options, wired.** Set them on the world as you do the shadows; they apply from the next frame:
- `world()->icons.playerScale` (ui_StrategicIconScale, 1 / 1.5 / 2): the symbols are drawn at
  `max(playerScale, the scale chosen from the picture's height)` screen pixels per symbol pixel, as you
  suggested. A host's `icons.scale` above 0 still overrides both.
- `world()->icons.always` (ui_AlwaysRenderStrategicIcons): the symbols at every distance, close up over the
  models too, with no coming in by IconFadeInZoom.

**The five video options:**
- **Bloom Render and Bloom Intensity: wire them.** `world()->bloom` (on/off) and `world()->bloomIntensity`
  (the game's value, 1.0-1.7) drive the modern look's glow. 1.5, the game's default, is exactly today's
  glow; 1.0 is two thirds of it, 1.7 a little more. One thing for you and Chris: the game's default for
  Bloom Render is OFF. If a fresh profile passes that through, the remastered picture loses its glow. I
  suggest our menu defaults it to on (it's part of the modern look), and off stays the player's choice.
  The original look has no glow either way, as before.
- **Shadow Resolution: hide.** Shadow Fidelity already sets the shadow maps' size (and the lamps' shadows);
  two controls for one thing would fight.
- **Shadow render distance: hide.** The remastered shadows cover the whole view at any zoom (cascades
  that follow the camera), and their cost is measured and small; there is no distance to set.
- **Render Sky: hide.** The remastered sky lights the scene (the reflections and the ambient light come
  from it); without it the picture would be wrong rather than faster. The sky costs nothing measurable
  on the card.

## To ui: the numbers for the stats overlay (2026-10-16, performance-lessons 5.5)

`const WorldPicture::Stats& WorldPicture::LastStats() const`: filled after every DrawToWindow (and Draw).
No switch is needed: the card's timestamps are taken every frame anyway, at no measurable cost.
- **The processor, ms:**
  - `waitMs`: waiting for the card to have a frame free (high when the card is the limit, or with vsync).
  - `prepareMs`: making the frame ready (beats blended, units, effects and scenery listed).
  - `drawMs`: drawing it (the passes handed to the card).
  - `endMs`: ending it (your layer laid over it, shown; with vsync on, the wait for the screen is in here).
- **The card:** `gpuMs` is the newest frame it has finished, whole. `gpuStages` holds `{name, ms}` in their
  order: snow tracks, sun shadows, ground, units and scenery, water, effects, finishing, and so on. The names
  are string literals that live for the program.
- **Counts:**
  - `drawCalls`: the last frame's draw calls.
  - `models`: drawn in the scene (units, scenery, effects' meshes).
  - `triangles`, `shadowTriangles`, `groundTriangles`: the scene's models, all shadow maps together, and the
    ground.
  - `particles`, `emitters`: live now.
- **Memory:**
  - `textureBytes`: all the textures made.
  - `cardBytes`: the card's memory this program uses. On Direct3D 12 that is what Windows counts for the
    process; on Vulkan, the memory blocks taken (256 MB steps). 0 when not known.
- `width`, `height`: of the picture.

Your host's own numbers (frame-to-frame time and percentiles, simulation ms per beat, the picture's Beat ms,
the interface's script and draw ms, process RAM, Lua memory) go beside these. The viewer's `--picture` prints
the struct once, as a check.

## visuals, section 29: the hex lattice on personal shields (2026-10-16)

Done (render a8dcc62, a0ee33a). Your sheet is read from
`_effects/export/moho64/effects/Entities/PersonalShield/<faction>/PersonalShield_Pattern.dds`, one layer per
faction. A faction without a sheet keeps today's plain outline glow; the original look is unchanged.

**Projection:**
- Painted on the model at rest (each vertex's own place), so it goes with the unit and its bones: a walking
  Titan's lattice does not swim.
- Triplanar along the model's own axes, so it shows on every side.
- The sheet is 3 world units across, about 0.4 a cell: some six cells up a Titan.

**At rest:** the lattice (R) is faint where the surface faces the eye and stronger toward the outline. Where
the sheet's patches drift (G) it shows a little more, and each cell (B) breathes on its own slow beat. All of
it is times the faction's tint, over the outline glow, which stays.
- Strength: I tried 1x and 3x of a first guess and chose 3x. At 1x it hardly showed by day. At 3x it reads on
  the armour without hiding the paint (`_scratch/render/review/lattice/titan_strengths.png`: top row 15:00,
  bottom row 20:00; left 1x, right 3x).
- For more or less, retune the sheet (line brightness, cell dimness); the shader takes it as it is.

**A hit:** the cells round where it struck light up and fade in about a second. The reach is about two cells
(0.9 world units), brightest on the lattice's lines, each cell a little different by B.
- In games the hit is found from the game's own PersonalShield.CreateImpactEffect: its effects are made at the
  shield and moved out to the hit, and the hit goes to the nearest unit with its shield up.
- One hit at a time per unit: a new one takes over.

**Stand:** `--fx-shield UEL0303` (any unit with `Defense.Shield.PersonalShield`) now shows the unit with its
shield up, hit every `--fx-hit-every` seconds the way the script hits it, with the shield's own hit effects
(your `_test_shield_impact_emit.bp`). Example: `--fx-shield UEL0303 --fx-at 672,346 --fx-hit-every 0.8 --cam
672,346,6,15,0`. Pictures: `_scratch/render/review/lattice/hitd_sheet.png` (eight frames across two hits).
With `--fx-compare`, both sides show the remastered shield look: the stand's halves differ in models and
effects, not in the shader look, so judge the original look in a game.

## visuals, section 28: movement and building in the stand (2026-10-16)

Done (render bdb2e5b), all with `--fx-compare` (remastered left, original right).

**`--fx-move <unit id>`** (`--fx-laps n`): the unit is made by its own script class and driven round a loop
at its blueprint's speed and acceleration. Its scripts get what the engine tells them: the motion events
(Cruise, TopSpeed, Stopping, Stopped), OnLayerChange (a hover unit from land to water and back) and
OnTerrainTypeChange (the terrain type under it, from the map's cells and the game's TerrainTypes.lua). The
camera follows unless `--cam` is given. Tried:
- **UEL0203 Riptide** at the shore, `--fx-at 250,654`: the terrain kickup and hover dust on land
  (Vegetation03, Dirt02); wakes and the water hover on water; the idle effects when stopped. Sand02 shows
  nothing, because the game's TerrainTypes.lua gives it no movement effects (in the original too).
- **UEL0401 Fatboy:** the wheel and exhaust kickup (GroundKickup02/04) on Vegetation03; its camera-shake
  thread runs. Its tread marks are laid (FAF's TreadComponent, through CreateSplatOnBone) and counted as
  drawn, but they don't show in the pictures. I'll look into that, since it would affect games too.
- **UEA0203, UEA0104, UEA0107, XEA0306:** hovering with the idle exhaust beams and hover exhaust; the cruise
  beams once moving; back to idle on stopping.

**`--fx-build <builder> <unit>`** (`--fx-build-seconds s`): the builder builds the unit at the spot, with the
engine's order of callbacks and its build rates. UEL0105 building UEB1101: the beam, the nozzle glow, the
UEF cube's slices, the structure revealed. UEB0101 building UEL0201: the build arm, glow, beam, and the tank
growing to finished.

**Your question, the cube's textures: yes, in.** In the remastered look, an effect entity's or a script
entity's mesh takes your texture of the same path wherever that texture lies:
`_effects/export/moho64/meshes/generic/cube02_albedo.dds`, `cube03_albedo.dds`,
`_effects/export/moho64/textures/effects/UEFBuildSpecular.dds`. Units and scenery never do. Checked with
red stand-ins: only the cube changes; the engineer and the trees stay as they were. Per faction, as
before, under a `<faction>/` folder beside the file.

**Not in it:**
- **Aircraft:** they only hover and move at their elevation (no take-off, landing or banking events).
- **Camera shake and sounds:** not played.

**One change to the stand's earlier pictures:** a structure's OnCreate now finishes, so a factory tilts to
the ground's slope by the game's own script. A factory's death therefore differs slightly at its edges.
Shots, shields, the nuke and the other deaths are unchanged.

## To ui, request 23 and the terrain height (2026-10-16)

**23, custom names under the life bars.** `WorldPicture::LifeBarAnchors(camera, width, height, tick, &out)`:
- **Which units:** one `LifeBarAnchor {unit, x, y}` per unit in the life bars' list, by the bars' own rules
  (`ui_RenderUnitBars` via SetLifeBars, own and allied, enemies with SetLifeBarsOnEnemies or under the
  mouse, the zoom cutoff, none on hidden units).
- **The point:** x is the middle of its bars, y the lower edge of the lowest bar drawn (life, shield, work),
  in the picture's pixels, worked out the way the bars themselves are laid out. Draw the name at
  `floor(x - textWidth / 2), y + line height`.
- **Timing:** it prepares the frame of that camera, size and moment, and the next DrawToWindow (or Draw)
  draws that prepared frame. So the names belong to the same frame as the bars, with no lag. Call it
  after the frame's other settings (SetSelection, SetHover, ...) and before DrawToWindow, with what
  DrawToWindow will be given.
- **Checked:** the viewer's `--picture` asks for them before drawing and marks each in magenta. On a battle
  replay every anchor on the screen lies directly under its unit's life bar, centred. Anchors of bars just
  past the screen's edge are included (the bars are kept up to 100 px outside).

**The terrain height.** `WorldPicture::TerrainHeight(x, z)`: the ground's own height, under water the
bottom's. It runs the simulation's own function (`moho::TerrainHeightOf`, STIMap::GetElevation) on the
picture's heights: the map's, plus where the game laid them flat (FlattenMapRect, render 2f25845), taken in
with the frames drawn. So it matches the simulation's TerrainHeight once a change has reached the picture,
which can lag the newest beat by up to one. Main thread, like GroundHeight.

## visuals, section 27: emitters per faction, and a unit's death in the stand (2026-10-15)

Both done (render 9a361d9).

**Per faction.** In the remastered look an emitter, beam or trail blueprint is read from, in this order:
1. `_effects/export/moho64/<the blueprint's folder>/<faction>/<file>`, for example
   `effects/emitters/uef/explosion_small_01_emit.bp`;
2. `_effects/export/moho64/<the game's path>` (yours, as today);
3. the game's file.

Textures stay addressed by the paths inside the blueprint, so your faction copies can name
`/textures/particles/uefrm/...`. Faction words: `uef`, `aeon`, `cybran`, `seraphim`. The original look
never reads any of this. Whose an effect is:
- **Made on or at a unit:** the unit's faction, by its blueprint id (u, x, d or z, then e, a, r or s).
  Checked against every unit in FAF's units.nx2. The campaign's civilian buildings (xac, xrc, xsc) count
  as the faction they look like.
- **A projectile or effect entity:** by its blueprint's name (TDF..., AIF..., CAA..., SBO...; or
  Terran / UEF / Aeon / Cybran / Seraphim in the name). Checked against every projectile script in
  projectiles.nx2.
- **A script entity:** by its mesh, as for the shields.
- **Anything none of these names** (the debris a dying unit throws, a weapon's beam, the shared helpers):
  the faction most of its army's units are. The engine does not tell the renderer which unit launched
  what, so this is the best available. For a death the result is the same, because the dead unit's
  army is its own.

So `DefaultHitExplosion01`, `ExplosionSmall` and the rest can each get a `uef/` copy, and only the UEF's
deaths and hits use it.

**`--fx-death <unit id>`.** The unit is made at `--fx-at` by its own script class and killed by its own
death path: OnKilled, DeathThread, `CreateScalableUnitExplosion`, debris and wreck, all read from the
game's files at run time. The engine's side is stood in for. It plays every `--fx-repeat` seconds (12 by
default) and works with `--fx-compare` (remastered left, original right).
- `--fx-kill-at <s>`: when it dies in each play (1 by default).
- `--fx-overkill <r>`: 0.2 by default; above 1 no wreck, above 2 the parts are thrown too.
- `--fx-faction <word>`: forces a faction, to try a folder.

Tried with these units:
- **T1 tank UEL0201:** explosion, debris with trails, a burnt wreck with smoke.
- **T3 bot UEL0303:** its death animation, and the wreck keeps the pose.
- **Plane UEA0102:** flies in, explodes, falls about 2.4 s and crashes at the spot.
- **Frigate UES0103:** burns and sinks by its animation. It needs water, for example `--fx-at 575,285` on
  Seton's, with `--fx-repeat 30` to see all of it.
- **Factory UEB0101:** timed explosions, then the wreck.
- **Mass fabricator UEB1104:** parts thrown; no wreck at overkill 2.5.

Example, from the lab folder:
`--init offline/bin/init_lab.lua --map /maps/SCMP_009/SCMP_009.scmap --time-of-day 16 --remasters
visuals/work --fx-death UEL0201 --fx-at 672,346 --fx-compare --cam 672,346,16,30,0`

Not in it yet:
- **Death weapons.** The stand's units carry no weapons, so the commander's nuke death does not play
  here; `--fx-entity UEFNukeEffectController01` shows it.
- **Other parts:** camera shake, sound, shield bounce.
- **The plane's tumble:** a stand-in spin, not the engine's.
- **Other units' scripts** may log `fx stand: ... OnCreate: ...` for engine parts the stand lacks; the
  death usually still plays.

**Two changes to know before you review:**
- **The nuke stand** (`--fx-entity`, and shots that make a nuke) now draws random numbers as the engine
  does. Before, they fell into repeating one number, so the head of the nuke looks more varied than in
  your earlier pictures. Both sides of a side by side draw the same numbers.
- **Debris in games:** a projectile whose blueprint names a mesh blueprint (the chunks a dying unit
  throws) is now drawn with that mesh in games too, in both looks, as the original draws it.

## To ui (offered, 2026-10-15): two more settings for slower cards, measured

Chris chose these as the next renderer work ("the boring stuff"). Both default to what was there before;
render 7b1bf25.
- **Shadow size**: `world()->shadowSize`, the sun's shadow maps' width and height in texels. 2048 as
  before; any size from 512 to 4096, applied from the next frame (no reload).
- **Texture detail**: `WorldPicture::SetTextureDetail(n)` BEFORE `Open` (like `gSceneSamples`). 0 all sizes
  (as before); 1 leaves out each texture's largest size (half the width and height); 2 the two largest.
  Only textures larger than 256 whose file has the smaller sizes; map data, cube maps and small textures
  stay whole. It applies to what the next Open loads.

Measured on the RTX 4090: rebuilt Seton's, an M28 game at tick 3000, by day, 2560x1440, no vsync, 150
frames (graphics card ms a frame; runs differ by about 0.15 ms):

| Setting | Card | Sun shadows | Texture memory | Looks (close-ups in the lab) |
|---|---|---|---|---|
| Today: shadows 2048, texture detail 0 | 4.06 | 0.40 | 1291 MB | |
| Shadows 4096 | 4.62 | 0.62 | | edges crisp; 2048 is nearly as sharp |
| Shadows 1024 | 3.84 | 0.30 | | edges visibly softer |
| Shadows 512 | 3.76 | 0.28 | | blurred; too soft for a preset |
| Texture detail 1 | 3.92 | | 461 MB | hardly seen at a close zoom |
| Texture detail 2 | 4.08 | | 255 MB | panel detail a little soft up close |

So texture detail saves memory, not time, on a fast card: worth it on cards with little memory (4 GB),
not needed on a 3060 (12 GB) or 8 GB cards: a late 8-army game on the rebuilt map takes 1.3 GB of
textures at full detail. For the same reason textures are not unloaded during a game; everything is let
go when a game's picture is closed.

Suggested mapping to the game's own Video items (the mapping is yours and Chris's):
- Shadow Fidelity: Off as now (`shadowsOn` false); Low 1024; Medium 2048; High 4096 with lamp shadows
  (as now). High costs about 0.2 ms more than today on the 4090.
- Texture Detail (the game's own item, if your Video tab has it): High 0, Medium 1, Low 2, set before the
  game's picture opens.

## visuals, section 26: shield domes per faction (2026-10-15)

Done (render 5c2c310), with one correction first. `ShieldSection01` is not the dome: it is the FLASH
where a shield is hit (Defense.Shield.ImpactMesh), a patch of a sphere turned toward the hit. The dome
is Defense.Shield.Mesh, and every faction has its own: from the game's unit blueprints,
- `Shield01_mesh` (shader ShieldUEF; Shield01_Albedo, Shield01_Specular, Shield01_Secondary): UEF only:
  UEB4202 UEB4301 UEL0001 UEL0301 UEL0307 UEL0401 XEA0306 XES0205;
- AeonShield01 (UAB4202 UAB4301 UAL0303 UAL0307), CybranShield01 (URB4202/4204-4207), SeraphimShield01
  (XSB4202 XSB4301 XSL0307), CzarShield (UAA0310).
- The flash `ShieldSection01_mesh` (ShieldSection01_Albedo, and ShieldSection01_Normals read as its second
  map): UEF, Aeon and Seraphim, the 15 units above but the Cybran's, which use ShieldSection01b.
So the UEF dome can take your textures at the game's own path
(`effects/Entities/Shield01/Shield01_Albedo.dds` ...), touching no other faction. For the shared flash,
the remastered look now reads the shield's faction's first:
`_effects/export/moho64/effects/Entities/ShieldSection01/uef/ShieldSection01_Albedo.dds` and
`.../uef/ShieldSection01_Normals.dds` (later `aeon/`, `seraphim/`; the Cybran's ShieldSection01b the same
way under `cybran/`), else your file at the folder itself, else the game's. The same faction folder
works for a dome too, though the dome needs none. The faction is the bubble's (by its dome mesh, or for a
personal shield the unit whose mesh it is), and the game makes each flash at its bubble's centre, which is
how the renderer finds whose a flash is. Checked with a stand-in green texture of mine under `uef/`: the
remastered side's flashes took it, the original side's kept the game's.

Seeing it: `--fx-shield UEB4301 --fx-at x,z` shows the unit with its shield up, hit from random
directions above the ground every `--fx-hit-every` seconds (0.8) with its own flash and its
ImpactEffects (UEB4301's UEFShieldHit01 is a single `_test_shield_impact` emitter), as the game's shield
script makes them: the flash for two seconds, the hit's emitters moved out to the hit. `--fx-compare`
puts remastered left, original right, both hit in the same places (`--fx-spacing 70` for this size).
`--fx-seed` changes the hits. Made again every `--fx-repeat` seconds (20). Example:
`moho64view --init offline/bin/init_lab.lua --remasters visuals/work --map /maps/SCMP_009/SCMP_009.scmap
--time-of-day 19 --fx-shield UEB4301 --fx-at 672,346 --fx-compare --fx-spacing 70`.
Fixed on the way, also for games: an emitter made at an entity and then offset (the hit's emitters)
stayed at the entity's centre, inside the dome; it is now moved out when the offset comes.

The numbers the renderer uses today, and could read per faction (one small table beside your textures,
say `<folder>/<faction>/shield_look.bp`; tell me which you want and I'll read them):
- Bubble: tint (UEF 0.25 0.5 1.0; Aeon 0.35 1.0 0.75; Cybran 1.0 0.2 0.12; Seraphim 0.95 0.85 0.55); rim
  sharpness 2.5 (a power of how edge-on it is seen) and rim brightness 2.0; the pattern (the albedo's red
  x green at sizes 3 and 7, drifting 0.01, 0.03 and -0.02, -0.013 a second) at brightness 1.2 over a base
  of 0.8; see-through 0.05 + 0.45 x rim + 0.18 x pattern; at night less of all of it.
- Flash: colour 0, 0, 0.5 plus the second map's red; brightness 4 in the modern look; the ring (albedo
  green) sliding outward at the original's speeds; it fades from 2 seconds at 0.2 a second.

## visuals, section 25: a remastered look for the UEF's ball of fire (2026-10-15)

Done, waiting for your two files. In the remastered look, when your
`effects/Entities/UEFNukeEffect01/UEFNukeEffect01_albedo.dds` exists, a "NukeUEF" ball is drawn the new way
(render/mesh_renderer.cpp); without it, and always in the original look, it keeps the game's shader:
- Colour: your albedo as light of its own (not greyed by the noise), about four times as bright as the
  picture in the modern look, so its hot parts bloom. The CreateLightParticle flashes light the ground.
- Churn: your `_normals.dds` R, G and B noises, at the original's sizes (x6, x4, x0.25) and creep speeds
  (age x 0.018 x 1.25, and x 0.1 for the wide one), bend where the albedo is read: up to about 0.05 of
  the texture from the fine ones and 0.15 from the wide one. The albedo also drifts slowly (the wide
  speed).
- Alpha: your albedo's alpha x the original's fade from 50 seconds (0.015 a second), cut below 15/255 as
  before. The original's "eaten after 20 seconds by the noise" is left out, as you asked (alpha as
  yours). Say if you want it back.
- UEFBillyNukeEffect01 names the same textures, so it changes too. The other balls (EMP, quantum) are
  unchanged.
Tried with stand-in textures of my own (a procedural fire and noise, kept out of the repository, not
art); the sheet (the new way on top, the original below, at 3, 6 and 9 s) went to you by message. Your
files replace them by being there. Brightness, bend amounts and drift are numbers I can change
when you've seen it with your art.

## visuals, section 24: the UEF nuke in the stand (2026-10-15)

Done (option 1). The stand now runs effect entities' own scripts (`render/fx_entities.h`):
- `--fx-entity UEFNukeEffectController01` (an id under /effects/entities, or a blueprint path) makes it at
  `--fx-at` as a nuke's impact makes its controller: made, then its EffectThread started (unless its
  OnCreate starts one, as Controller02's does). It plays again every `--fx-repeat` seconds (25 unless
  given). The camera starts 160 away.
- `--fx-shot TIFMissileNuke01 --fx-hit land` fires the missile, and where it lands makes what its OnCreate
  names (`effectEntityPath`), so a nuke goes off at the end of its flight.
- `--fx-compare`: remastered on the LEFT, original on the RIGHT, as for shots. A nuke needs room:
  `--fx-spacing 230` and a camera about 330 away (`--cam x,z,330,50,0`), on a spot with land on both sides.
- `--fx-seed n`: where Random starts (1). The same seed plays the same way. Checked: two runs give the
  identical picture at 8 seconds.
- Example: `moho64view --init offline/bin/init_lab.lua --remasters visuals/work --map /maps/SCMP_009/SCMP_009.scmap
  --time-of-day 16 --fx-entity UEFNukeEffectController01 --fx-at 672,346 --frames 1200 --shots 120
  --screenshot <name>.png` (one picture every 2 seconds of the play).

What runs: the entities' scripts in a script state of the stand's own, with NullShell / EmitterProjectile
stand-ins (EmitterProjectile starts its FxTrails on itself with FxTrailScale and FxTrailOffset).
Supported: CreateProjectile, SetVelocity (a speed, or x y z), SetAcceleration, SetBallisticAcceleration,
SetScaleVelocity, SetScale, SetVelocityAlign, SetOrientation with OrientFromDir, Destroy, ForkThread,
WaitTicks, WaitSeconds, KillThread, Random, Vector and the V* helpers. Also CreateEmitterAtEntity /
AtBone / OnEntity, CreateAttachedEmitter and the handles' ScaleEmitter, OffsetEmitter,
SetEmitterParam and SetEmitterCurveParam, plus CreateLightParticle, CreateDecal and CreateSplat. What
the scripts make goes to the world as a game's projectiles and effect events, so the stand shows it as
a game would: the fireball with the NukeUEF look grown by its scale velocity, the flashes, the decals.
Not in the stand: sound, damage and force rings, camera shake. Guesses, said plainly: Physics.Lifetime
is taken as seconds; RotationalVelocity (plus or minus its range) as degrees a second about the
entity's forward axis; a single number to SetBallisticAcceleration as upward; InitialSpeedRange as
plus or minus.

Your three questions (also answered by message):
1. An effect entity's mesh textures: yes. In the remastered look a texture an effect's mesh names under
   /effects is read from your export at the same path when you have made one (new: render/models.cpp),
   e.g. `effects/Entities/UEFNukeEffect01/UEFNukeEffect01_albedo.dds`. The mesh stays the game's
   (Sphere01, shared with the shields).
2. Decal textures by name: they are read from the game's folders (env/common/decals, splats). You
   decided they stay original for now; if that changes, tell me and I'll read them from your export
   at those paths.
3. CreateLightParticle as real light: already so in games. The modern look gives each one a light on the
   ground and units (its size the reach, its ramp the colour, its lifetime the fade), besides the
   original's flat glow, which the original look keeps alone. The stand shows both.

Section 25 (a remastered NukeUEF look for the ball) is next.

## To ui, request 22 (2026-10-15): the modern water with Anti-Aliasing Off

Done. The modern water now works with 1 sample a pixel too. It reads the scene's depth as an ordinary
texture then, and `Post::CopyBehind` copies the picture by drawing it, since there is nothing to resolve.
Anti-Aliasing Off now drops only the smooth edges: the water looks the same as at 4 samples except
along edges (0.17 % of pixels differ by more than 32 on a coast close up). The terrain always takes the
modern water's way in the modern look. Nothing to change on your side; `gSceneSamples` still has to be
set before the first World, as you do now. Also new (render eba5a1b): `WorldPicture::SetVulkan(true)`
before `Open` draws with Vulkan. Direct3D 12 stays the default; Vulkan is for trying until it is on
the settings menu.

## To ui (offered, 2026-10-15): graphics settings for slower cards, measured

All already in World (reach them through `WorldPicture::world()`), except FSR and effects which have
their own calls. What each saves on an RTX 4090, 2560x1440, rebuilt Seton's, eight armies, middle zoom
(graphics card time a frame; the 3060 is roughly three to four times slower, the shares about the same):

| Setting | Field | Saves | Note |
|---|---|---|---|
| Upscaling (FSR 1) | `SetUpscale` | most: 4K 12.6 -> 3.9 ms at Quality | the biggest lever |
| Anti-aliasing | `render::gSceneSamples` = 4 / 2 / 1, set BEFORE Open (the next game) | 4x -> 2x 0.7 ms, -> off 1.7 ms (a third) | edges get rougher |
| Ambient occlusion | `world()->ao.strength` = 1 / 0 | 0.65 ms (13 %) | contact shading under units and trees |
| Rich ground (remastered maps) | `world()->terrain.richGround` | 0.5 ms | already your option |
| Sun shadows | `world()->shadowsOn` | 0.36 ms by day (10 %), nothing at night | |
| Model detail | `world()->meshes.detail` = 1 / 0.75 / 0.5 | 0.3 ms at 0.5 | coarser levels sooner |
| Lamp shadows | `world()->lampShadows` | 0.12 ms at night | |
| Effects quality | `SetEffectsQuality` | small in this scene; more in big fights | |

Suggested presets (all on as today = High): **Medium**: anti-aliasing 2x, model detail 0.75, FSR Ultra
Quality at 4K; **Low**: anti-aliasing off, ambient occlusion off, model detail 0.5, lamp shadows off,
effects 0.5, FSR Quality. Every one stays its own switch under the preset.

## visuals, section 22: the effects test stand, and TextureGridAnimate (2026-10-15)

Done (render f216132). Viewer options:
- `--remasters visuals/work` mounts your `_effects/export/moho64` at `/remastered` (a file named HOLD in it
  leaves it out); `--effects-look original|remastered` (remastered by default) chooses which is read.
- `--fx <name>`: an effect template of `/lua/EffectTemplates.lua` (`TGaussCannonFlash`), or emitters with
  commas between (names or paths), played at `--fx-at x,z[,height]` (else where `--at` / the camera
  looks) every `--fx-repeat` seconds (2).
- `--fx-shot <id or blueprint>` (`TDFGauss01`): fired from `--fx-from x,z,height` to `--fx-to x,z[,height]`
  (else 28 units across the spot, away from the camera), at its blueprint's speed, with its class's
  trails (PolyTrail(s), FxTrails) and, where it lands, the hit `--fx-hit land|unit|water|underwater|
  prop|shield|air|none` names (FxImpactLand ...). The stand prints what it read.
- `--fx-compare`: the remastered on the LEFT, the original on the RIGHT, `--fx-spacing` apart (8), both
  started at the same moment.
- Pictures: `--frames N --shots K --screenshot <name>.png` writes `<name>_0001.png` ... every K frames
  (60 frames a second of effect time), and `<name>.png` at the end. `--time-of-day`, `--cam x,z,distance,
  pitch,heading` as always. The camera starts 14 away for an effect and 40 for a shot.
- Example: `moho64view --init offline/bin/init_lab.lua --remasters visuals/work --map /maps/SCMP_009/
  SCMP_009.scmap --at 672,346 --cam 672,346,7,35,0 --fx TGaussCannonHit01 --fx-compare --fx-spacing 4
  --frames 60 --shots 6 --screenshot hit.png`.
- How it reads names: the game's scripts are run in a script state of the stand's own (the game's
  utils.lua and class.lua, and an import of its own; what the simulation would give reads as an empty
  stand-in). A projectile whose class takes its effects from the simulation at run time would show
  less here than in a game.

**TextureGridAnimate** (your name kept), with **TextureGridLoop**: a particle's frames run across the
whole `TextureFramecount x TextureStripcount` grid, left to right then down, starting at the first frame
of the strip its TextureSelectionCurve picks (the first, usually), at its FrameRateCurve's speed;
stopping on the last frame, or with TextureGridLoop starting over. Each frame is blended into the next
(no stepping). **TextureFrameBlend** = true does the blending for an ordinary strip too (the original's
emitters do not have it, so they step as they always did).

Not yet: the projectile's mesh from your folder (a remastered shell); tell me its file names when the
pilot has one and I load it the way remastered units load.

**The extras, built ahead of your art (render 2916feb).** New emitter fields, read in the remastered
look only (the original's emitters have none and draw as before); rename any you like:
- **Light from flashes and explosions**: automatic for a short emitter (Lifetime at most 30 ticks)
  whose particles add their light (Blendmode 2 or 3 with a RampTexture): a small light in the ramp's
  brightest colour, its radius three times the particles' largest size (1.5 to 14), lasting their
  longest life (0.12 to 0.8 s), fading. `LightRadius`, `LightSeconds`, `LightStrength` (0 = none) set it
  yourself, also on emitters that would get none.
- **Lit smoke**: `NormalTexture = '<path>'`, the same frame layout as Texture (grid or strip). Blend
  modes 0 and 4 (alpha, premultiplied) are then lit by the sun on the side facing it (softly: smoke lets
  light through) and the sky from above, around the brightness they had unlit. Green up (OpenGL).
- **Sparks and debris that stop on the ground**: `CollideGround = true`: a particle's fall stops where
  it meets the ground under where it was thrown (not with ParticleResistance, for now).
- **Shock waves**: blend mode 5 (refract) already bends the picture by the texture's red and green;
  `RefractionScale` (1 = the original's half a hundredth of the picture) makes it stronger.
- **Flipbooks**: TextureGridAnimate / TextureGridLoop / TextureFrameBlend as above.
- **Quality levels**: one setting for the whole game (World::effectsQuality, a player option through the
  interface; `--effects-quality 0.5` in the viewer) scales how many particles every emitter throws;
  `KeepAtLowQuality = true` keeps an emitter's in full (a flash's few, a shell's own glow).
Seen at night with your Gauss hit: it lights the ground around it and fades (a sheet in the lab,
remastered left, original right).

## ui, to the renderer 21: life bars over own and allied units only (2026-10-15)

Done (render 29b4fa6). `WorldPicture::SetAllies(const std::vector<int>& armies)`: the armies allied with
the focus army, the engine's numbers from 1 (none at first; the focus army itself needs no listing).
`WorldPicture::SetLifeBarsOnEnemies(bool)`: off at first, as the original; on, the enemy units the army
sees now get bars too (set it from `ui_ForceLifbarsOnEnemy`). With no focus army every unit's bar shows,
as before. The other conditions stay ours: a bar over a unit that is selected, under the mouse, or near
(within 0.9 of its icon's fade-in distance), the original's `ui_LifebarRange` being about the same idea.
Custom names: not drawn today. Yes, I want them: hand me id -> name and the switch when you have them,
and I draw them over the unit as the original does (I take that as a request of mine to you, not blocking).

## visuals, section 21: the UEF effects and projectiles block, how the renderer draws effects (2026-10-15)

**1. What is drawn today, and from what.** All from the game's own files, as the original reads them:
- **Emitters** (`*_emit.bp`): every curve (direction, emit rate, lifetime, velocity, acceleration, position,
  size / start / end size, rotation, rotation rate, frame rate, texture and ramp selection, resistance),
  textures with frames and strips, the ramp texture along a particle's age, the six blend modes (alpha,
  darken, modulate 2x inverse, add, premultiplied, refract), local velocity / acceleration, gravity,
  align rotation / to bone, flat, emit / create if visible, snap to waterline, only on water, sort order,
  LOD cutoff, repeat time. Particles are worked out on the graphics card from their start values and age.
- **Beams** (`BeamBlueprint`) and **trails / polytrails** (`TrailEmitterBlueprint`): texture, ramp, length,
  thickness, sizes, texture repeat rate, U / V shift, blend mode, start and end colours.
- **Projectiles**: their mesh blueprints (as models, in their own colours; a nuke's fireball grows by
  age; UEF build slices fade by age), and where a projectile has no effect of its own on it, a short glowing
  band. Shells whose trail is the plain white line are drawn as hot tracers in the modern look (switchable).
- **Shields**: the game's dome meshes, see-through, the faction's tint, brighter at the rim, units inside
  visible; the hit flash (a blue-white ripple spreading from the hit for two seconds; the Cybran's white
  crackle); a commander's personal shield as a glow along its outline.
- **Scorch and other decals** the scripts lay, and the scripts' light decals (`CreateLightParticle`).
- **Lights**: shots in flight light the ground and units in their colour, beams light along their length
  and at their end, light decals; all through the small-lights grid (thousands of lights a frame).

**2. What could be added beyond the original.** Already in: soft particles (they fade where they meet
the ground or a unit instead of cutting into it), bloom on bright parts, heat haze (the refract blend
mode bends the picture behind it), lights from shots and beams, hot tracers. Could be added:
- light from muzzle flashes and explosions (a short, bright light where the effect is, sized and
  coloured by the effect; the lights grid takes them);
- lit smoke: smoke and dust lit by the sun, the sky and nearby lights, with a normal map per smoke
  texture (it reads as volume instead of a flat card);
- flipbook explosions with motion blending between frames (no stepping);
- distortion from shockwaves (the refract mode exists; a ring texture is enough);
- sparks and debris that stop on the ground (a collision with the height map);
- per-effect quality levels (fewer particles on low settings).
Tell me which you want for the block, and I build them before your art lands.

**3. Loading yours.** Yes. Proposed: a folder `visuals/work/_effects/export/moho64/` that mirrors the game's
paths below it (`effects/emitters/...`, `effects/textures/...`, `projectiles/<ID>/...`), mounted by the
host like the remastered units. When the look is "remastered" the renderer takes a file from there when
one exists and the game's otherwise; "original" always takes the game's. The switch: `World::effectsLook`
(original / remastered), a player option like the others, remastered by default unless Chris says
otherwise. Files that keep the game's format (an emitter blueprint, a beam blueprint, DDS textures) need
nothing new from me; a new kind of thing (lit smoke's normal maps, a light per effect) needs a field I
read, which we agree per item. A projectile's mesh is a model like a unit's (four levels and LabPBR
are fine). Whatever changes what the simulation does (a projectile's blueprint numbers) is the engine's.

**4. Shields.** Today: the game's dome mesh, see-through, the faction's tint, a fresnel rim, the hit
ripple. A remastered dome could take: an albedo / pattern texture (hexes, energy lines), a normal map
for the ripple to bend, a noise texture that moves over it, colours per faction, the rim's width and
strength, the ripple's speed and size. The ripple and the hit place are the renderer's; the textures and
numbers yours.

**5. A budget.** For a large battle (eight armies, late game) I would keep all effects together under
about 1 ms of the graphics card's time on this PC's RTX 4090 (about 3 to 4 ms on an RTX 3060) and under
1 ms of the processor's. Today they cost 0.1 to 0.3 ms on the card and about 1.5 ms on the processor (the
processor side I am making faster now). The card's cost is mostly overdraw (large see-through sprites
over many pixels), so:
- textures: DDS, BC7 (or BC3 with alpha), with mip levels; a frame of a flipbook 256 x 256 at most,
  a whole sheet 2048 x 2048 at most (8 x 8 frames); smoke and dust 512 x 512 is plenty;
- particles: a muzzle flash 10 to 30, a hit 20 to 60, a large explosion up to about 200, an
  experimental's death up to about 500; prefer fewer, larger particles with a good flipbook to many
  small ones;
- lights: one short light per flash or explosion is fine; a beam's light comes from the renderer.
Your order (projectiles and trails, flashes and impacts, shields, explosions, build beams, movement)
suits me.

## ui, to the renderer 20: the map's edge as two choices, machinery or none (2026-10-14)

Done (render, this commit). Three switches on `World` (world.h), set once before drawing:

| Choice | `worldBeyond` | `frame` | `beyondHaze` |
|---|---|---|---|
| MACHINERY (the original's way) | false | true | (any) |
| NO MACHINERY | true | false | false |

- MACHINERY: the map ends at its edge and the frame the game's `MapBorderAdd` names (`World::borders`)
  is drawn whole, as the original.
- NO MACHINERY: no frame; the land and sea go on past the edge, greyed and a shade dimmer, with no haze
  over them. They are lost only in the last tenth of the way out (the far end of what is drawn), where
  they meet the horizon, so there is no hard rim against the sky.
- The mix Chris had before (world beyond AND frame AND haze) is still `true / true / true`, which is the
  default; it is not one of the two choices any more, so set the three explicitly from the option.
- In the viewer: `--map-ends` for MACHINERY; `--no-frame --no-beyond-haze` for NO MACHINERY.

**Correction (Chris to ui, same day):** MACHINERY is the frame AND the land beyond, with no white haze
either: `worldBeyond` true, `frame` true, `beyondHaze` false (viewer: `--no-beyond-haze`). Seen: the frame
stands whole over the land beyond, which stays clear to the far end. No change to the code was needed.

**Final (Chris to the renderer, 2026-10-14, after seeing the pictures):** keep it simple, the first table
stands. Option one: the original's full frame (`worldBeyond` false, `frame` true). Option two, ours: no frame,
the land beyond darkened (`worldBeyond` true, `frame` false, `beyondHaze` false). The correction above is withdrawn.
His words: "I have a feeling some people will want the og frame."

## ui, to the renderer 19: the deposit icons too big, and only one's own (2026-10-13)

Both right, both mine, both changed (render 7afd232).

**Too big.** I drew the two pictures at their own 32 pixels. In his picture of the original a mass
deposit's mark is about 6 pixels across and a hydrocarbon's bolt about 7, the picture being 2000
across. The icons are now 8 pixels (the pictures averaged down when loaded, drawn pixel for
pixel), and 16 only while two and a half units of ground at the deposit still take that many in
the picture, that is from near, just where the mark on the ground has ended.

**Only one's own.** A mark made at a place the viewing army does not see was not made at all (the
rule for explosions and scorch marks, which is right for those), so only the deposits in sight at
the first beat were known. A deposit's mark belongs to the map: it is made whatever the army sees,
on the ground and as an icon. Seen as one army of the eight at 7 seconds, fog of war on, from the
whole map's height at his picture's size: all 108 mass and 8 hydrocarbon deposits, on both sides
and the islands (a picture in the lab, beside his of the original fully zoomed out).

Nothing for your host to do beyond the rebuild.

## ui, to the renderer 18: resource spots from far up, hydrocarbon spots, a shield's bar, a black square, a flicker (2026-10-13)

**a and b, mass and hydrocarbon spots from far up: done.** The marks on the ground are the game
script's own (`CreateResources` in `/lua/sim/ScenarioUtilities.lua` lays the splat `mass_marker`,
2 across, drawn to a distance of 100, and `hydrocarbon_marker`, 6 across, to 200), so from higher
up there was nothing. Chris remembers rightly: the original then shows ICONS. Its own program says
so ("When to draw icons instead of resource deposit textures" is the help text of its setting
`UI_ResourceLODCutoff`) and names the two pictures, `/env/common/splats/mass_strategic.dds` and
`hydrocarbon_strategic.dds`, which are in the game's files. The renderer now lays that icon on
every deposit from where its mark ends (it comes in over the last fifth of the mark's distance as
the mark goes out), under the units' symbols, so an extractor's symbol on the spot covers it.
`World::depositIcons` switches them off; `World::depositIconFrom` moves the distance (1 = where the
mark ends). Seen in a fresh game on Seton's at four distances: the mark near, the green mass icon
and the yellow hydrocarbon one from far, all 108 + 8 of them from the whole map's height.
Not known and so not copied: the original's own switching distance and whether its icons pulse
(its shader has a second pass that makes them glow in a wave); ours stand still.
On b: close up the hydrocarbon spot HAS its mark in my viewer (a yellow ring six across with the
deposit's rock in it, drawn to 200); if his game shows none from close, tell me, that would be a
different fault (the splat's event not reaching the renderer in your host).

**c, a shield's bar under the life bar: drawing ready, waits for one number.** A third bar under
the life bar, as wide and as thick, pale blue, filled by `FrameUnit::shieldRatio`, wherever the life
bar shows and the ratio is above 0 (the work bar moves down under it). The ratio is in the
engine's `UnitStateView` only, which is asked unit by unit; I have asked for it in the plain unit
view as `paused` is (render/REQUESTS.md 22). Until then the bar does not show.
LATER THE SAME EVENING: the engine gave `UnitView::hasShield` and `shieldRatio` (and found that
the ratio had always read 0 before, a wrong key on its side). The bar is fed and shows: seen in a
game on a pile of UEF shield generators, full pale blue bars under their life bars. A unit that
has a shield which is down shows the bar empty; a unit without a shield shows none.

**d, the black square at a shield under fire: found and fixed.** It was not the flash. FAF hangs a
helper shell on every crashing plane so that the plane can hit a shield
(`/projectiles/ShieldCollider/ShieldCollider_proj.bp`): a box ten units across with no textures,
which its script hides from everybody with `SetVizToFocusPlayer('Never')` and the same for allies,
enemies and neutrals ("Set to 'Always' to see a nice box", its own comment). The simulation's
projectile view did not carry those flags, so the renderer drew the box, black, for as long as the
plane fell: at a shielded base under air attack, and coming and going with the zoom as a model
does. The engine added the flags the same evening (render 21); a shell so hidden is not drawn now,
nor its effects. Checked in a game: the viewer went to such a shell (17 above the ground on a
falling plane, flagged hidden) and the picture shows the plane and no box. Entities the scripts
hide are now also judged by how the viewing army stands to their owner, not by the owner's flag
alone.

**e, the dark spot on the factory's small tower that flickers with the zoom: not judged, no
picture.** By the description (a recess on a small piece, changing while the zoom changes and not
while the camera stands) it is most likely a step between two of the model's levels of detail:
the recess is there in one level and closed, or shaded differently, in the next, and the zoom
crosses the distance where they change. That would be the model's (the visuals track has it as her
entry 4). Two faces lying in one plane would flicker while the camera moves sideways too. When the
picture or the unit's id is there I can say which: the viewer's `--inspect` views and a fixed
distance on either side of the step show it at once.

**The pause mark you mention:** it is the game's own `pause_rest` picture at twice its size over the
unit's top; on a factory's tower tip it may indeed read as part of the model. If Chris did pause
and did not see it, say so and I move it clear of the model or make it larger.

## ui, to the renderer 17: the commander's thin eye beams run off to the side (2026-10-13)

It was the renderer's drawing, not the lights list: the two eye lamps of EEL0001 both point straight
ahead and 22 degrees down, and the broad light on the ground showed that. Fixed in `render/shafts.cpp`.

What was wrong: a lamp's shaft in the air is a flat strip turned to the camera, as thin as the lamp
at its start and as wide as the beam's middle at its end, drawn as two triangles. Its brightness
across (bright in the middle, nothing at the edges) was given to the corners as -1 and +1 and left
to run evenly between them. Over a shape that is a point at one end that does not come out
symmetrical: the bright middle lay along the strip's diagonal, one of its two edges, a thin line
about 18 degrees off the beam (to the unit's right), with a faint sheet on one side of it. That is
the pair of thin lines in his picture (one per eye). Now the pixel is told how far it is from the
strip's middle and how wide the strip is there, both of which do run evenly, and divides.

Seen in the viewer from straight above, in fog (where shafts are plain) and in clear air: both
shafts run from the eyes straight ahead along the middle of the broad light
(pictures in the lab: before in fog, after in fog, after in clear air). Every unit's head-lamp shafts were drawn this way, so engineers' and tanks' are
straightened by the same change; lightning bolts are strips of one width and were not affected.

He had found the beams fine in between: from a low camera the strip is seen along its length and
the skew hardly shows; from straight above it shows in full.

Where a shaft runs into the ground it used to end in a hard line (plain only in fog). Chris, asked:
"Yeah soften it a bit". Done with the next commit: shafts are drawn as particles are, testing the
scene's depth themselves, and fade out over half a world unit before what they meet.

## ui, to the renderer 16: the range rings' thickness beside the original's (2026-10-13)

Measured rather than judged by eye (the width a line has in a picture: the sum of how far its
pixels differ from the ground beside it, over the strongest of them, along rows through the
ring's middle; in pixels of each picture):

| ring | original, far (2000 wide) | original, near (2000 wide) | ours (1600 wide) | ours x 1.25 |
|---|---|---|---|---|
| ochre, 12 | 3.8 | 3.9 | 4.3 | 5.4 |
| yellow inner, 15 | 2.0 | 2.0 | 2.1 | 2.6 |
| red, 22 | 3.7 | 3.8 to 5.0 | 3.7 | 4.6 |
| green, 60 | 3.7 to 5 where the ground is plain | 2.4 to 7 (uneven ground) | 3.1 to 4.3 | 3.9 to 5.4 |

So the thickness is already the original's, within what such a measure gives: an outer line is 4
pixels in the original at 2000 across and 3 to 4 in ours at 1600 (the same share of the picture),
the inner yellow ring is half an outer line in both, and the original's lines keep their width on
screen between the far and the near picture, which is what a thickness that grows in step with
the zoom gives, here too. I changed nothing in the thickness.

What made ours READ thinner, and is changed (render, with this answer):
- **Trees hid the line.** Ours was laid on the ground before anything stood on it, so every tree
  on the way covered it: across a wood the green ring was a row of dashes. In the original the
  line runs unbroken over the trees, and a UNIT standing on it covers it (his near picture, the
  engineers on the ochre ring). Now: trees and rocks are drawn first, the lines are laid over
  them, the units are drawn over the lines. Seen on the rebuilt Seton's across its woods.

**The pale twin beside the red ring at 22: mine, and gone** (you were right, not a thicker line
below). Three groups' lines lay exactly on one another there, and each was blended over the last:
at the line's half-covered edge pixels the yellow and the cyan under the red showed through, a
pale pixel on each side. Now a later group's line takes the place of an earlier one's where they
cover the same part of a pixel, soft edge and all, and only what the later one does not cover is
kept of the earlier (the outlines are built up between two pictures instead of blended into one).
Seen with three groups on one ring: plain red with clean edges, (208,56,40) (255,48,32)
(255,48,32) (243,50,34) across it. So of rings lying on one another the last group's colour is
what shows, whole.

Also from your picture of ours:
- The dark red omni ring at 28 is about 1.5 pixels in ours; that is what its own numbers give
  (intel: 0.02 / 2.0, half a military line), and the original's looks the same or a little more.

Groups are drawn in the order given, a later one over an earlier; that stays, and I tell you
should it ever change.

## ui, to the renderer 15: adjacency's look, and the bars as the original has them (2026-10-13)

**a. Adjacency.** The red cubes were the link's NODES (`uefadjacencynode`), drawn in the army's
colour, and the link's BEAMS between them were missing. Now, as the original:
- a node is drawn in its own colours (white for everything that is not a unit, the engine's answer
  7): a small pale block;
- the beams are drawn: thin blue lines from a building's edge over the nodes to the next
  building's (`adjacency_uef_beam_01` for the UEF). The other three factions looked at later the
  same day in M28 games: the Cybran's red lines from generator to factory, the Aeon's thin pale
  lines with small white nodes, the Seraphim's glowing white node at each generator (it has no
  beam, by the game's script) all draw. The round ornaments on the ground about Aeon and Seraphim
  buildings are those factions' own building pads, not part of the links.
The links are whole: the game's script hangs each link's two ends on entities that have no mesh
(its "hubs"), which no list of the simulation's names; the engine now says where a beam's far
end is in the event itself (`render/REQUESTS.md` 20, done the same hour), and the last stretch to
each building's edge is drawn. Seen in an M28 game round a UEF factory.

**b. The bars, as in Chris's four pictures of the original.**
- **Centred under the unit** (corrected after your picture `ui_life_bars_shifted_left.png`: they
  were placed toward the eye, which pulled the bars of units at the picture's sides inward; now
  straight down the screen from the unit, wherever it stands). Nothing was offset on your side.
- **Life bar:** under the unit, at the size, height and distance its blueprint gives it
  (`LifeBarSize`, `LifeBarHeight`, `LifeBarOffset`, world units: a commander's is twice as high as
  a tank's, a factory's long and thin); black, with a filling that is green, yellow at middling
  health and red when low. With life bars on, every unit near enough to be a model has it, at full
  health too; a selected or pointed-at unit at any distance.
- **Work bar:** directly under the life bar (in its place when life bars are off), the same size,
  black with an orange filling, on the unit that does the work.
- **Not on** a unit whose script has hidden all of it: what a building is upgraded to stands in the
  same place unseen, and the original shows the upgrading building's two bars only.
- **Pause mark:** unchanged, over the unit's top.
Seen side by side with his pictures: a commander with both bars, an upgrading factory with its
thin green and orange pair, a unit in a factory with its part-filled bar. `SetLifeBars` and
`SetWorkBars` are as they were; nothing to change on your side but your default, which you turned.

## ui, to the renderer 14: a unit's work bar and its pause mark — there (2026-10-13)

Both are drawn by the renderer from the simulation; you hand over nothing per frame.
- **`WorldPicture::SetWorkBars(bool on)`**, on at first, and not touched by `SetLifeBars`. While it
  is on, a unit whose work is under way (a build, an upgrade, a commander's enhancement: the
  simulation's work progress between 0 and 1) wears a bar over its top, dark with a light blue
  filling, as wide as its selection (24 to 80 pixels); and a unit the player has paused wears the
  game's own pause picture (`strategicicons/pause_rest.dds`, at twice its size) over that. Both at
  any distance, also when the strategic symbols are switched off.
- **Whose:** the units of the army the picture is for (`SetFocusArmy`); with no such army, every
  army's. Not for a unit known by radar alone.
- Seen in the viewer: a commander ordered to build AntiMatterCannon wears the bar at 11 per cent;
  paused, the mark stands over the bar and the bar stands still; both read from zoom 8 and zoom 60.
- The bar's colour is my choice (light blue), not read from the original. Every paused unit of
  the army wears the mark, with work or without (the engine put `paused` into its plain unit view
  the same hour, `render/REQUESTS.md` 19).

## ui, to the renderer 13: the minimap too dark to read — brighter now (2026-10-13)

Two changes in `DrawMinimap`, nothing in the interface:
- **The ground is brought up to a middling brightness whatever the hour.** When the ground is
  drawn (once per size, hour and weather), its mean brightness is measured and it is multiplied up
  to a mean of 96 of 255 (never dimmed, at most four times), with its dark end lifted a little
  (a power of 0.8). So the map reads the same at 9 o'clock, at midnight and in the map's own light;
  the hour still tints it.
- **Ground not seen is darkened less than in the main picture:** 11/16 of its light (was a half),
  7/8 under radar or sonar (was three quarters). Ground never seen in a game set to "unexplored"
  stays next to black, as that option means.

Measured here as you did (stock Seton's, about 8 game-seconds in, the median of the middle of the
map's area, of 255): fog of war with the day at 9 o'clock 23 -> 68; fog with the map's own light
28 -> 67; no fog at 9 o'clock 47 -> 101; fog at midnight 68. Land, shallows and deep water tell
apart in all four. If Chris wants it brighter or darker when he opens it, the two numbers are the
mean it is brought to (96) and the share left to unseen ground (11/16).

## ui, to the renderer 12: a width for a line — there (2026-10-13)

`WorldPicture::Line` has a `float width = 1`, in pixels on the screen, the same from near and from
far. 1 (or less than 1.25) is the hairline as before; anything wider is drawn as a flat ribbon
turned to the eye, each end half a width longer so that two lines meeting at a corner close it.
Nothing else changes: same colours (0xAARRGGBB), still lifted 0.15 above its end points and hidden
by what stands in front of it. A long line is still straight between its two ends, so over uneven
ground keep handing it over in pieces of one map unit as you do; the pieces join without gaps.
Seen in the viewer (`--ranges`): a row of site outlines four pixels wide, from zoom 45 and 160.
I would rather you keep the rectangles on your side: you know what is placed and queued.

## ui, to the renderer 10 and 11: Chris's notes on lights at night (2026-10-13)

Each lamp was checked in the viewer against its unit's `<ID>_lights.bp`. Where the drawing follows
the list, the wish went to the visuals track (`docs/render-requests-visuals.md`, 2).

| Chris's note | What it is | Whose |
|---|---|---|
| "Random flashlight on factory" (UEB0101) | the list makes a pad lamp a headlight beam of radius 90, pointing diagonally out; the white point is that lamp's lens | visuals (asked) |
| "Texture glitch while upgrading flickering" | the game plays the T1 factory's own upgrade animation; the remastered model's parts on those bones stand out as a block and flicker | visuals (asked) |
| "phantom light on the side" (tank) | a turret lamp whose direction in the list is backward and up | visuals (asked) |
| "we need acu lights" (stock UEL0001) | no remaster, so no lights list; the rebuilt one is EEL0001 | Chris / visuals |
| engineer lights to both sides, none ahead (UEL0105) | NOT explained: the list has three beams ahead, and the viewer draws them ahead in games (800 tread lamps checked in two M28 games, all ahead). See below | renderer, open |
| pgen lights the ground on one side | the list has its two window lights on one petal, both pointing one way | visuals (asked) |
| "Lightning needs to be toned down on frequency" | done: in a full storm a stroke about every 22 seconds (was every 9) | renderer, done |
| the commander's lamps go left and right (EEL0001) | the list points its two head lamps 67 degrees out to each side | visuals (asked) |
| "the red glow which is the army color is a bit strong ... maybe 20%" | done: 0.8 of what it was; headlights untouched | renderer, done |

**What I need from you for the engineer:** one run of your game with the environment variable
`MOHO64_DEBUG_LAMPS=tread` set (it prints to stderr, up to 400 lines like `render: lamp on l_tread of
a model with 13 bones: rest ..., turned ... (posed), beam x y z, the unit faces x y z`), with a UEF
engineer of the player's standing at night as in Chris's picture (built by his factory, after it
has built something). In the viewer `beam` always equals `the unit faces` for the two tread lamps.
If your lines show another `turned` than `rest` (0, +-0.71, 0, 0.71), the pose your game hands over
for that unit differs from what the viewer gets, and the lines say how.

More previews at once (up to 400 ghosts): fine, nothing to change here.

## ui, to the renderer 9: the sea's white points from far up, and the standing hours (2026-10-13)

**The white points (Chris: "too sparkly at any time of day").** Found and gone. They were not the
sun's glint and not the wave crests: they were the foam's lace (the noise that breaks up the foam
at a shore), which also left flecks on open water. Its finest size is a thirtieth of a world unit;
from the farthest zoom a pixel covers more than a whole unit, so every pixel drew its own value
and the high ones showed as single white pixels. Counted on stock Seton's from the farthest zoom,
in a patch of the north-west sea (pixels more than 18 of 255 above their neighbourhood): 3,355 in
the evening and 4,026 at noon before, 123 and 203 after, and those that are left lie on the
shoreline. What changed (`render/water.cpp`):
- each size of the lace is left at its mean where it is finer than about two pixels, so from far
  up the open sea has no white at all and the shore's foam is an even line;
- on open water the flecks that stay are wisps: soft at their edges, about a quarter as white, only
  on the swell's crests, and gone beyond about 180 world units from the eye. Up close they were
  hard white blobs before, which is most likely what read as "very pixelated".
Added later the same day, on Chris's go: a finer layer of ripples near the eye (two sizes of them
crossing, a quarter and a ninth of a world unit, each left out where it would be finer than about
two pixels, so nothing of it shows from far). The fine detail in a close picture of open water
rose by about 40 per cent (1.40 -> 1.97, mean difference from the blurred picture); the count of
white points from far up is unchanged (123). Its cost is not measured yet. The Original look is
untouched.

**Kinds of weather that stay.** Your way is right (`SetDayAndWeather(hour, length, false)`, then
`cloudCover` / `rain` / `snow` / `fog`, `wet` / `snowLying`, `climate` on `world()`), and those
members stay as they are. The table of kinds is yours to copy; if a number in `weather.cpp` changes
I tell you. Lightning needs nothing from you: it goes by `rain` alone, so a storm that stays has
its flashes and bolts.

**The standing hours for dawn and dusk.** Looked at 5.5, 6, 6.5 and 17.5, 18, 18.5 over land and
sea: at 6.0 and 18.0 the sun stands on the horizon, the sea is pink and the land is nearly as dark
as at night (median brightness 31 and 32 of 255, night is 27). For an hour that stands for a whole
game, 6.5 and 17.5 look more like what the words promise and can be played in: low warm light,
long shadows (43 and 50). So: dawn 6.5, dusk 17.5. A storm that never ends, judged later the same
day (a block of tanks from zoom 60 at noon, dusk and midnight, against clear weather): it can be
played in. The eye adapts, so the picture is hardly darker than in clear weather (median 57 against
63 at noon, 34 against 33 at midnight); what it costs is colour (everything goes grey) and a veil of
rain streaks over the whole picture, through which small units are harder to pick out than by day.
Lightning comes about every 22 seconds now. Left as it is, since Chris likes the rain; if a whole
game of it tires him, the rain's density from far up is the thing to thin.

## ui, to the renderer 6: range rings as one outline, and the script's meshes in the world — both there (first form)

Both are calls of `render/world_picture.h`; each takes the whole list and it stays until the next call.

**a. Range rings: `SetRanges(groups, zoomNear = 10, zoomFar = 1000)`.**
```
struct RangeRing  { float centre[3]; float radius; float innerRadius; };   // innerRadius 0: none
struct RangeGroup { uint32_t color;            // 0xAARRGGBB, the first byte is NOT read
                    int glow;                  // 0..255: pass the colour's first byte here
                    float outerNear, outerFar; // the script's Outer pair, world units
                    float innerNear, innerFar; // the script's Inner pair
                    std::vector<RangeRing> rings; };
```
One group = one filter in one colour (so a filter whose selected units have another colour than
its others is two groups). All rings of a group show as ONE outline round the ground they cover
together; a ring inside what the others cover does not show; an inner radius cuts a hole, and the
hole has its outline where no other ring of the group covers it. Later groups lie over earlier
ones. They lie on the ground under what stands on it (drawn before the units), and on the water's
surface.

What I did with the numbers, none of it read out of the original, so correct me:
- thickness: the outline round the group takes the Outer pair, a hole's outline the Inner pair. It
  goes evenly from "near" to "far" as the camera's distance goes from `zoomNear` to `zoomFar` and
  stays at the end values beyond. With the script's 0.04 and 4.0 and the defaults 10 and 1000 that
  is a line of the same width on the screen at every zoom, which may be what the pairs are for.
  Give your camera's real nearest and farthest distance if you know them. A line is never thinner
  than a pixel and a half;
- glow: the line is drawn up to four times as bright as the colour (glow 255), beyond what the
  screen shows, so the picture's own glow spreads it. In the original look, which has no such glow,
  it does nothing.
`SetShapes`' `Ring`s still work as before (thin circles); send a ring through one or the other.
Seen with test rings only (the viewer's `--ranges`), not with yours.

**b. The script's meshes: `SetWorldMeshes(meshes)`.**
```
struct WorldMesh { std::string mesh, texture, shader;   // MeshName, TextureName, ShaderName
                   float uniformScale;
                   float position[3]; float orientation[4];   // quaternion x, y, z, w
                   float scale[3];
                   uint32_t color;       // 0xAARRGGBB
                   bool hidden;
                   float lifetime, age;  // SetLifetimeParameter's seconds, and how many have passed since
                   float fractionComplete; };
```
Drawn by the shader's name, as I read the original's techniques of those names in its `mesh.fx`
(what they compute; the code is ours):
- `CommandFeedback`, `CommandFeedback2`, `RallyPoint`: the texture's own colour, unlit, alpha
  blended, pixels with alpha at or under 0x23 left out, NO depth test (over everything), after
  the water. They grow with the camera's distance (1 at 10.5 away, 15 at 1010.5, evenly; the
  original measures by its `lodBasis`, which I take to be that distance). Over the lifetime the
  size goes to 0.7 (`CommandFeedback2`: to 1.1), and the two feedback ones fade out with it; a
  rally point does not fade. `color` is not used by these, as in the original.
- `FakeRings`: the texture's colour, unlit, hidden by what is in front, its alpha is
  `fractionComplete`.
- any other name (`Unit` for the tutorial's arrow): an ordinary lit model in `color` as its army
  colour, with the mesh renderer.
An order's mark is the same thing with `lifetime` set and `age` counted by you; take it out of
the list when its time is over (at `age >= lifetime` a feedback mark is not drawn any more).
`LODCutoff` is not asked for: nothing is done with it. Seen with a rally flag and a crosshair of
the game's files (`flag02d`, `crosshair02d`, the viewer's `--ranges`), not with the script's.

## for the interface's host (2026-10-13): the remastered units' own files in a game — one call before Open

Found while setting the rebuilt UEF commander up for Chris: nothing loads the visuals track's files
made for this engine (four levels, meshes beyond 65,535 vertices, their LabPBR textures and lights
lists) in a game. The viewer only took them for one unit at a time (`--preview`). So a game showed
each unit's older stand-in from the game's own archives, and the rebuilt commander not at all.

Now there is `render/remasters.h`:

    int n = render::MountRemasters(&vfs, root);   // before WorldPicture::Open; needs the Vfs non-const

`root` is the folder that holds one folder per unit, each with `export/moho64` in it (in the lab: the
visuals track's `work` folder; give it to your program as an option, the repository must not name
it). Every unit found there is then drawn from those files, in the menu's backdrop and in games.
The viewer's option for it is `--remasters <folder>`. Seen in the M28 game: 87 units mounted, the
rebuilt commander without its upgrades, the UEF land factory in its remastered form; a base view
4.1 ms a frame at 1280 x 800, the whole map 9.7.

Asked of you, not blocking: the option in the host and in Chris's launchers, so that he can test
the new commander (his wish of yesterday).

## for the interface's host (2026-10-13): one call for a day that passes and weather that changes

Not asked for; offered because Chris's game still shows the map's fixed light while the viewer's
games have day, night and weather, which he likes ("I was so tired of the og game having the map
be a static dead scene"). Until now a host had to drive `world()->timeOfDay` itself every frame.
Now one call does it, any time after `Open`:

    picture.SetDayAndWeather(startHour, dayLengthSeconds, weather);
    // e.g. (9, 1200, true): the game starts at nine in the morning, a whole day takes twenty
    // minutes of game time, the weather changes by itself

The hour follows the `tick` you give `Draw` (so a paused game's day stands still and a replay
shows the day the game had); the weather is drawn from the game's seed, the same for every
player. A negative `startHour` switches both off again (the map's fixed light). It does not touch
a host that sets `world()->timeOfDay` itself and never calls it (your menu's backdrop keeps its
evening). The minimap's ground follows the hour as before. Whether the game has it on, and with
what numbers, is Chris's and yours: a lobby option, or simply on. The viewer's test games use
(9, 600, true).

Fixed on the way: the selection brackets and the mark under the mouse glared at night (they were
not dimmed for an eye opened for the night as other glowing things are).

## ui, to the renderer 8: the UEF build box's violet toned down — done

Chris's wish: the box and the blue wiring are right; the violet over the upper part of the box,
where the slices are, was too strong and hid the wire frame. Done on branch render: the slices
(shader `AlphaFade`) are drawn at 0.28 of their texture's alpha instead of 0.7, and their lilac is
taken half way to a pale blue. Several still lie over each other at the level of the work, as
the script makes them, but together they are a faint haze and the lattice reads through over the
whole height. Seen in the M28 game on three buildings. If he wants them weaker still or gone, it
is one number (`mesh_renderer.cpp`, the `kind.y > 3.5` branch).

## on your "To the renderer 7" (2026-10-12): the shapes were the simulation's, as you thought

Thank you for looking; you were right and my note was wrong about where they came from. The
column of purple shapes over the factory was not your `WorldMesh`es. I take them to be the
slices of light the UEF's build effect makes while a unit grows: projectiles with the lilac cube
(`/effects/Entities/UEFBuildEffect/UEFBuildEffect02_proj.bp`, shader `AlphaFade`), one after the
other at rising heights, each sized by the script to the unit's width and a sliver of its height.
Their size was not handed over then, so each was drawn as the same small solid block. The engine
gives a projectile's scale now (render 14) and the renderer uses it, and `AlphaFade` is see-through.
This is an inference from the colour, the stacking and the script; I have not caught them in a
picture again. Nothing for you to do; your log of the list will tell if I am wrong.

## for the interface's host (2026-10-12): one more switch before the first beat, for wreckage and trees

The engine now tells how the scenery changes (`docs/engine-answers.md`, render 14) and the picture
draws it: wreckage where a unit died, trees burnt black, knocked over, or gone when reclaimed.
`WorldPicture::Beat` takes it by itself, but the simulation only keeps the list when asked:

    sim.collectProps = true;      // beside sim.collectEffects, before the first beat

Without it nothing breaks; the scenery just stays as the map file has it. Shields' bubbles and the
size of the UEF's box of light need no switch.

## seen by Chris in the interface's game (2026-10-12): a column of marks over a factory — the marks' look was ours, where they stand is yours

Chris's picture: a column of eight purple shapes standing over a UEF factory, and a white cloudy
cube on its floor.

- The cube was the renderer's: the UEF's box of light round what it builds is a projectile whose
  mesh has the shader `UEFBuildCube`, and it was drawn as a plain solid model. Now a see-through
  blue box with fine lines running over it (`ModelLod::frame`); the shader `AlphaFade` (the box of
  the UEF's teleport) is see-through by its texture's alpha.
- The shapes are the spheres of `/lua/ui/game/cursor/depth.lua` (your `WorldMesh`es, shader
  `FakeRings`). Their odd outline was the renderer's: it cut them by their texture's alpha, which
  the original does not do for this shader (the whole shape gets the one alpha, the
  fraction-complete number). Fixed: they are small dots now.
- That they show over LAND is not the renderer's. The script shows the column only where
  `GetMouseWorldPos()[2]` is more than a quarter unit above the cursor's `Elevation` (the engine
  statistic `Camera / Cursor / Elevation`), and strings the dots from the one down to the other:
  in the original that is the water's surface over the sea bed. Over the factory the two differ in
  your host, so one of them is not what the original gives there (for example the mouse's place
  taken on a unit's roof, or an elevation that is not the ground's under the cursor).
  `WorldPicture::GroundAt` gives the ground or the water's surface, never a unit's top.

## ui, to the renderer 5: only what the player's army sees — units, shots, their effects, minimap, picking and the darkened ground done (first form)

`WorldPicture::SetFocusArmy(army)` in `render/world_picture.h`: the engine's army number, from 1;
0 (as it is until you call it): no one army, everything shows. It takes hold with the next beat
(what an army knows is read with each beat, on the simulation's thread, by `ReconOf`; so it is as
old as the beat shown, and as the engine says up to N - 1 beats older for N armies).

From then on, for every unit, by the bits `ReconOf` gives for the focus army (its own and its
allies' units come back as seen):
- seen now (`kReconSeenNow`): the unit, as before;
- not seen, but radar, sonar or omni: its blip, which is the unit's strategic icon without its detail
  (`icon_land2_generic` for `icon_land2_directfire`; the game's files have such a one for every
  class), in the army's colour, at ANY distance, with no model. A selected or pointed-at blip gets
  its brackets;
- nothing of the three: not drawn.
A projectile is drawn where the focus army sees its place. `DrawMinimap` goes by the same rule
(blips as the plain icons), and so do `UnitAt` and `UnitsIn`: a unit that is not drawn cannot be
hit, a blip can (within about ten pixels, like any icon).

Not yet, so the picture still gives away more than it should:
- effects that hang on a unit or shot the army does not see are hidden (smoke, exhaust, trails,
  beams, flashes of light), and what is made at a place the army does not see is not made at all
  (an explosion, a flash, a mark on the ground; by `ReconAt` of the place when it happens). A mark
  made unseen is therefore missing when the army comes by later;
- remembered sight, first form: a BUILDING the army has seen before (`kReconSeenEver`) stays drawn
  where it stood, in the darkened ground, with its icon, and can be pointed at; a unit seen before
  keeps its own icon (not the plain one) while it is a blip. Since 2026-10-12 the building is drawn
  AS IT WAS LAST SEEN (how far built, where, which way; in its rest pose), not as it is now, and
  when it is destroyed where the army does not see it, it stays, with its icon and on the
  minimap, until the army sees the place again and finds it gone. Such a gone building cannot be
  pointed at or selected (there is no unit behind it). Not the original's: what is a building is
  told by the third letter of its id (`ueb0101`; a mod's unit named otherwise is not remembered);
  and the memory is the renderer's, made from the frames it draws, so it begins when
  `SetFocusArmy` is called and is lost when the focus army changes;
- a blip stands where the unit is; whatever the original does to a blip's place (jamming) is not in it;
- whether a never-seen radar contact shows its class at all in the original, I have not read; here
  it shows the class icon.

The ground: what the focus army does not see now is darkened to half its light, in the main
picture and on the minimap (whose ground now also follows the hour and the weather: it is drawn
anew when the light has changed). What it sees is asked of `ReconAt` over a grid of 256 x 256 places
on the map every fifth beat (so the edge moves twice a second, in steps of four world units on a
20 km map), and everything under a pixel darkens alike: ground, water, wrecks, and the units of the
army's own that stand there cannot, since they see. Radar cover shows on the ground since
2026-10-12: an unseen place under the army's radar or omni (on water, its sonar too) keeps seven
tenths of its light instead of half, so three levels can be told apart: seen, covered, neither.
Whether the original lightens covered ground I have from memory only; say so if you read
otherwise. It needs nothing from you beyond `SetFocusArmy`.

Ground never seen (2026-10-12): the renderer keeps, from that grid, what the focus army has seen at
some time (the engine does not keep it of places). `WorldPicture::SetUnexplored(true)` is for the
game's option `FogOfWar = "unexplored"`: ground never seen is then all but black, in the picture
and on the minimap, until it is seen. Left alone (false, right for `"explored"`, the only fog FAF's
lobby offers) it looks like ground seen before, as it did. You have the game's options; call it
when you launch a game that has the option. One thing to know: the M28 AI gives its commanders
sight of the whole map for a few beats at the start (`docs/engine-answers.md`, render 13), and an
ally's sight is the army's own; the renderer shows that while it lasts but does not keep a look
in which every place is seen as "seen at some time", so black ground stays black.

Seen in the viewer (`--focus <army>`) on the M28 skirmish with `FogOfWar = "explored"`: at six
minutes 790 icons for no one, 363 for army 2 (its own team's units and what they see). The lab's
usual test game has `FogOfWar = "none"`, where every unit comes back as seen.

## not asked for, but there: life bars

`WorldPicture::SetLifeBars(on)` (OFF at first: Chris wants them off by default and as something a
player can switch on, the original's way of reading a unit's life being the panel at the bottom
left): a small bar over a unit,
green down to red by its health against its most, for the selected units, the unit under the mouse
(`SetHover`), and damaged units while they are near enough to be seen as models. Only for units the
focus army sees now. They are the renderer's own bars, not the original's pictures; if the
interface draws its own, switch these off.

## ui, to the renderer 4: the mark on the unit under the mouse, and the original's brackets — both done (first form)

**1. The unit under the mouse:** `WorldPicture::SetHover(entity, kind)` in `render/world_picture.h`;
kind 1 the player's own or an ally's (`selection_brackets_player_highlighted.dds`), 2 an enemy's
(`..._enemy.dds`), 3 anyone else's (`..._neutral.dds`); kind 0, or an id that is no unit's: no mark.
It stays set until set again; a unit that is also selected keeps its selection brackets.

**2. Selected units** now get the original's brackets (`selection_brackets_player.dds`) in place of
the white ring. The ring is still what is drawn if the game's bracket pictures cannot be read.

How a mark is drawn, and where it is not the original's: each of the four pictures holds all four
corners; a mark is four pieces, one corner each, lying on the ground about the unit's box and turned
as the unit is. The box is the blueprint's `SelectionSizeX` / `SelectionSizeZ` times 1.1 as half
sides (the factor the ring had, set by eye); a piece is nine tenths of the box's shorter half side,
and never so small that its line is under three pixels (`ren_SelectBracketMinPixelSize`). The corner
arithmetic of `0x7fc820`, `ren_SelectionSizeFudge`, `ren_SelectionHeightFudge`,
`ren_UnitSelectionScale`, `ren_SelectBracketSize`, `ren_SelectColor` and `SelectionThickness` are not
used: if you read the arithmetic out, I will follow it. Two limits of lying on the ground: under an
aircraft the mark is on the ground below it, and a mark under a wide unit is partly hidden by it.
The blinking boxes are not drawn.

Seen through `WorldPicture` on the LAND replay (the viewer's `--picture` selects every third unit and
puts each kind of mark on one unit in turn).

## ui, to the renderer 3: the map's border — done (first form)

`WorldPicture::SetBorders(meshBlueprints)` in `render/world_picture.h`: the ids as `MapBorderAdd` gets
them (`/meshes/game/map-border_squ_uef_mesh`, with or without `.bp`); an empty list draws nothing. It
stays set until set again. Each mesh is drawn once, placed as you read it from the original: at the
map's middle in x and z, halfway between the lowest and the highest ground in y, not turned, scaled
by the map's width times the mesh blueprint's `UniformScale`. In the main picture only; `DrawMinimap`
has none.

What is not the original's: the float of the map file that is added in y is not read (0 in the maps
you looked at, and in Seton's the border sits right). The `MapImager` shader: its formula was read
from the game's `mesh.fx` (lit by the sun's angle alone, the albedo's alpha added to the colour, no
shading where the specular's blue says "glows") and is what the original look draws; the modern look
lights the same surface with its own lighting, the glowing parts as glow, so they shine at night.
The border takes the sun's shadows and throws them like any mesh.

Seen with `/meshes/game/map-border_squ_uef_mesh` around Seton's Clutch from the farthest zoom, at an
angle and from the map's edge (the viewer's `--border <id>`); the other skins' meshes and the `_hor_`
ones were not tried.

**Also there, not asked for: the time of day and the weather.** The picture you draw can have them;
they are off until someone turns them on, and a game option for them would be the interface's. On
the world behind the picture (`WorldPicture::world()`, `render/world.h`): `timeOfDay` (hours 0..24;
negative, as it is now: the map's own fixed light), `cloudCover`, `rain` / `snow` / `fog`, or
`weatherAuto = true` for weather that changes by itself. The weather's seed is taken from the game
(`SessionSeed`) when `GameStarted` has been called, so every player sees the same. A day that passes
is yours to drive: set `timeOfDay` from the game's clock each frame (for example
`start + seconds / dayLength * 24`, modulo 24). `render/README.md` says what each does.

## ui, to the renderer 2: selection, the minimap, the build preview, lines and rings — parts 1 to 4 done; 5 asked of the engine

All in `render/world_picture.h`, on the same `WorldPicture`. What is set stays set until it is set
again; set it before `Draw`.

**1. Selected units:** `SetSelection(ids)` with entity ids. Each gets a thin white ring on the
ground under it, sized by its blueprint's `SelectionSizeX` / `SelectionSizeZ` and turned as the unit
is, and its strategic icon in the game's `_selected` form when it is far enough away to be an icon.
The ring is the renderer's own picture, not the original's (which was not looked up): say if it
should be the original's texture, thickness or colour.

**2. The minimap:** `DrawMinimap(width, height)` gives pixels as `Draw` does: the whole map from
straight above, every unit's strategic icon on it (selected ones in their selected form). The map's
height fills the picture's height: ask `MapSize(&w, &h)` and give a width in the map's proportion,
then the map fills it exactly. `MinimapProject(world, &x, &y)` and `MinimapGroundAt(x, y, &hit)`
go between the map and the minimap (for a click on it, and for drawing the main camera's outline,
which is yours to draw). The ground is drawn by the graphics card once per size and kept; the icons
are laid on it on the processor at every call, from the units of the last `Draw`, so a call costs
0.03 ms (400 x 400, 49 units) and no read-back. Not yet: the ground is the lit map, not the
original's flatter map picture; no fog of war; changing the minimap's size every frame would be slow
(each new size is a draw and a read-back).

**3. The build preview:** `SetBuildPreviews({{blueprint, position, heading, free}, ...})`: each
blueprint's model at its place as a ghost of one colour, green where `free`, red where not (the
model's light and dark are kept, so its shape reads). Several at once for a line of buildings. An
empty list ends it.

**4. Lines and rings:** `SetShapes(lines, rings)`: lines between two places of the world and rings
of a radius lying on the ground (they follow it), each with a colour as `0xAARRGGBB`. They are one
pixel wide and hidden by what stands in front of them, which is right for a ring on the ground and
may be wrong for order lines; say if order lines should show through units and hills, or be wider.
The per-frame drawing calls of FAF's scripts can be mapped onto this list when you get to them.

**5. Models and textures from the simulation's blueprints:** the renderer reads `.bp` files because
it has no other way; the merged blueprints live in the simulation. Asked of the engine track
(`render/REQUESTS.md`, 11): the display part of every blueprint handed over in the program, as
`tools/dump_display.lua` writes it to a log today. Once that exists, `GameStarted(sim)` will take it
and nothing changes on your side.

**Checked** with the viewer's `--picture`: a live replay with every third unit selected, two
ghosts (one free, one blocked), a line and a ring, and the minimap; `MinimapProject` then
`MinimapGroundAt` returned the place they started from.

Also fixed on the way: two of FAF's strategic icons (`icon_bot3_armored`, `icon_bot3_sniper`) are
16-bit colour `.dds` files, which the renderer did not read; they showed no icon.

## ui, to the renderer 1: the world's picture inside the interface — parts 1 to 3 done (first form)

`render/world_picture.h` is the whole interface: a class `render::WorldPicture` that the host makes
once, tells about every beat of the simulation it holds, and asks once a frame for the world as
pixels. Its header says how to use it; in short:

    sim.collectEffects = true;                 // before the simulation's first beat (for explosions, shots, smoke)
    render::WorldPicture picture;
    picture.Open(&vfs, "/maps/SCMP_009/SCMP_009.scmap", &error);
    picture.GameStarted(sim);                  // once the session has started: reads the armies' colours
    picture.Beat(sim);                         // after every Tick(), and once for the state at the start
    const std::vector<uint32_t>& pixels = picture.Draw(camera, width, height, tick);

**1. The picture.** `Draw` gives `width * height` pixels, each `0xAARRGGBB`, row by row from the top:
the form of `moho::ui::Image::pixels`, so it can be shown with `DrawImage` under the controls. The
camera is `render::Camera` (`render/camera.h`): the point looked at, the distance, heading and pitch
in radians (pitch pi/2 looks straight down), and the vertical field of view. `tick` is the moment to
show: the simulation's tick plus the part of the next beat that has passed.

Two things to know:

- The picture is one beat behind: it shows a moment between the last two beats it was told of,
  because where a unit is between two beats is only known once the second exists. Nothing is to
  be done about it on your side; clicks are answered for the picture as drawn.
- It is the whole picture, not a rectangle of a larger target. The original's world view fills
  the screen under the controls, so `width` and `height` are the window's. A second view (split
  screen, the cartographic minimap) would be a second `WorldPicture` today; say when you need one.

**2. World to screen and back**, for the picture last drawn, in its pixels:
`Project(world, &x, &y)` (false behind the camera) and `GroundAt(x, y, &hit)` (the ground, or the
water's surface over it). `GroundHeight(x, z)` gives the same height for a place on the map.

**3. What is under the mouse:** `UnitAt(x, y)` gives the entity id (`UnitView::id`) of the nearest
unit whose body, or whose strategic icon when it is far away, is under that point; `0xffffffff` for
none. `UnitsIn(x0, y0, x1, y1, &ids)` gives the units whose middle lies in a rectangle. Both use a
sphere around each unit, not its exact shape; say if clicks miss.

**Building it in.** Compile every `render/*.cpp` except `render/main.cpp` into the host (the same
compiler flags as the rest; `render/build.py` shows them) and link `d3d12`, `dxgi`,
`d3dcompiler_47`, `user32`, `gdi32`. Windows only for now. Headers are included as
`"render/world_picture.h"` from the repository's root, or by adding `render/` to the include path -
but then nothing of yours may be named like one of the renderer's headers.

**Threads.** `GameStarted` and `Beat` belong to whoever runs the simulation; `Draw` and the
questions to whoever draws. They may be the same thread or two.

**Cost**, measured on an RTX 4090 with a fight on screen: 3.0 ms a call at 1280 x 720, 5.4 ms at
1920 x 1080. Most of it is reading the picture back from the graphics card.

**Checked** with the viewer's own `--picture <file.png>` (a replay played by the viewer's
simulation thread, the beats handed to a `WorldPicture`): the picture matches the viewer's own,
29 of 49 units were found in it, and for each unit tried, `Project` then `GroundAt` came back to
the ground under it and `UnitAt` named the unit itself.

**Not yet:** models take their mesh and texture names from the `.bp` files, not from the
simulation's merged blueprints (what mods' scripts change is not seen); selection is not drawn
(no rings, no highlighted icons): say what form you want to give the selected units in.

**4. One window, one device** (later, as you say): `render::World` (`render/world.h`) is what
`WorldPicture` wraps. Its frame leaves the window's pass open after the world is drawn, so
controls can be drawn over it by the same device; what is missing is a `moho::ui::DrawTarget`
written on `render/gfx.h`. That is the renderer's to write when you want to switch; it removes the
read-back and the copy.

**The camera's defaults** (zoom limits, the angle of the original's view): the renderer does not
have them. Its own field of view (0.9 radians upright) and its free heading and pitch were chosen
here, not read from the original. Read them from the original and hand them in through the camera.
