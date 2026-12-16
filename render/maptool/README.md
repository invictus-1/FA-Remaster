# The map tool (moho64map)

A program of its own that opens a Supreme Commander: Forged Alliance map, shows it live in a window, and does what it is told: by mouse and
keys, by a script, or by a language model over MCP. The game does not run, and the game's files are only read.

Build: `py render/build.py --map-tool` makes `build-render/moho64map.exe` (`dxcompiler.dll` must lie beside it).

## Starting it

    moho64map.exe --work <a folder of its own> [--fa <the game's folder>] [--map X1CA_001]

| Option | What |
|---|---|
| `--work` | the tool's folder: pictures (`shots`), compiled shaders, `session.json` |
| `--fa`, `--init` | the game's folder, or an init file that names what is mounted |
| `--maps`, `--remasters` | more folders with maps; with remastered ground and models (each may be given several times) |
| `--preview` | `<id>=<folder>`: a unit's model on trial (the folder with `<id>_lod0.scm`), taken before the remasters' own; may be given several times. Painting and `lines_generate` work on it too; paint_save writes to the work folder, never into the model's |
| `--unit-library` | a folder with metals for units (`materials`) and the units' part and wear maps (`units/<ID>`) |
| `--terrain-overlay` | ground materials on trial: a folder with a remap.json, taken before the remasters' own |
| `--texconv` | Microsoft's texconv.exe (found by itself when it lies beside the program), which packs the textures of rock_save; without it they are saved unpacked, four to eight times as large |
| `--map`, `--size`, `--behind` | a map to open; the window's size (1600x900); a window that does not come to the front |
| `--commands`, `--version` | print the list of commands; the build |

The first start compiles some 300 shaders (half a minute); later ones take a few seconds.
The program has no console: what it prints goes where its starter sends it, else into `<work>/log.txt`. One program a work folder: a second start
shows the first one's window and ends (3). While nothing happens it draws 30 pictures a second in front, 10 behind another window, none when put away.

Window: drag with the right button to turn and tilt, with the middle button (or WASD / arrows) to move, wheel to zoom to the pointer, Q / E to
turn, Home for the whole map.

## For a language model (MCP)

`map_mcp.py` is an MCP server over stdin and stdout (Python's own library only). Its entry in a client's list of servers:

    {"mcpServers": {"map-tool": {"command": "py", "args": ["-I", "<...>/map_mcp.py", "<...>/moho64map.exe", "--work", "<folder>"]}}}

Nothing unsaved is lost by a command from outside: `map_open`, `map_new` and `quit` over the channel say no while the map shown has changes
that are not saved or a rock is being made, and `quit` also while a unit's paint or parts are not saved (those stay while another map is opened).
With `discard` (yes) the command says that they may go. In the window the panels ask instead, as before.

Changing the ground: `layer_set` (tint, brightness, contrast, saturation, repeat, relief, roughness, another of our materials), `overlay_save`
keeps it in `<work>/overlays/<map>/materials.json`, and `overlay_show` switches between ours, the map without the changes and the game's own
ground.

Editing a ground texture: `layer_colors` lists its main colours (`ground_at` gives the texture's own colour under a pixel). `layer_edit` gives one of them another colour (`pick`, `reach`, `to`, `strength`,
`brightness`: the grass, not the stones in it), turns all of them (`hue`), or lays a second material of ours into it (`mix`, `share`, `where`: patches, hollows, tops). The texture's file stays as it is:
the copy is made on the card when a value changes, and no frame costs more. `material_save` keeps a layer with all its changes as a material of your own, a small recipe in `<work>/materials`;
`material_list` shows it under `mine`, `layer_set` takes it on any map, and the map's overlay carries the whole recipe itself.

Shaping the ground: `sculpt` is one stroke of a brush along a path (raise, lower, smooth, flatten, noise, ridges, restore), given in world
units or as pixels of the last picture. With `again` a stroke takes the place of your last one, as one step of undo. `undo` and `redo` go through
strokes, paint and layer changes alike; where they lead back to what was saved last, the map counts as saved again (`unsaved` of `layer_get`). `protect_set` says which ground no height brush touches and shows it in red. The changes are differences kept in `<work>/overlays/<map>/heights.bin`; the map's file is never written.

Painting the ground: `paint` lays one of the map's layers along a path: `radius`, `hardness`, `share`, a torn edge (`ragged`), only on steep ground
(`steep_only`), or the map's own paint again (`restore`). The grass follows. Kept in `<work>/overlays/<map>/paint.bin`, with nothing of the map's own masks.

Placing props: `prop_list` names what there is (the game's, ours, the map's own), `prop_scatter` sets many along a path on the map or the land outside it,
`prop_place` one. `prop_at`, `prop_change` and `prop_remove` are for a single one, `prop_erase` for all under a stroke (`which` all: the map's own too, which are
then not drawn). Units walk through placed props and nobody reclaims them, so trees and rocks stay off walked ground unless `keep` says otherwise. Kept in
`<work>/overlays/<map>/props.bin`.

Rocks of your own: `rock_open` (with any of rock_set's values) stands one on the ground (boulder, slab, spire, cliff, outcrop, group, pebbles, scree, columns or crystal), `rock_set` changes it while you look (seed, width, height, roughness, cracks, flat, material, moss, snow, soil with the ground's material at its foot, glow; `draft` while a slider moves, the
last one without it), `rock_save` keeps it in `<work>/props/<name>/` with four levels of detail, `rock_more` makes a set of the same sort. `prop_list` has them (from yours), and all `prop_` commands take them. A map that uses one gets a
copy of its files when it is saved: `env/takumi_props/<name>/` in a map of our own, `takumi_props/<name>/` in an overlay. Only our own materials: nothing of the game's files is in a rock. Units walk through them, as through every rock of the game.

Colouring props and plants: `prop_color` gives all trees, bushes, rocks or the ground's own grass and flowers, or single kinds, another colour (`color`, `strength`, `brightness`); of a plant
only what is green changes, unless `part` is all. `also` and `also_share`: some of them, one here and one there, in a second colour (null: in their own). Kept in `materials.json`.

A map of your own: `map_new` makes one (256 to 2048 cells, six kinds of ground, water or none, 1 to 16 players) and opens it. On it all ground may be shaped, and sculpted land is real: the game walks on it.
`point_add`, `point_set`, `point_remove` and `point_link` are for start places, mass, hydrocarbon and the AI's markers with their paths; `stand_add`, `stand_set`, `stand_remove` and `stand_at` for units and
buildings of any faction, civilian ones too, whole or as wrecks, of a player, neutral or hostile. `mirror` sets the twins for the other players. `point_fill` puts more mass on the map by itself, alike for all players, or the AI markers with their paths; `map_set` changes the water's height. `area_set` and `spot_set` make named
areas and spots for a mission's script (`area_list`, `area_remove`, `spot_remove`). `map_check` looks it over as the game sees it, and `view_shot`
with `points` draws the points and paths. `overlay_save` writes it to `<work>/maps/<name>` as a map the game plays; the game's own props placed on it really stand there. Other maps' points can be looked at, not changed.

A planet's own weather, each from 0 to 1 and free to mix: `planet_set` with `ash`, `crystal_dust`, `aurora`, `mist`, `steam`, `dry_lightning`, `smoke`.
Its water colour (`water`) and what a game's changing weather draws from (`climate`: temperate, cold, dry) go with it.
`view_shot` with `seconds` takes its picture at that moment of the water and weather: pictures 0.04 apart make a film.

The light: `light_set` shows an hour and a weather of our day, `planet_set` fits that day to the map's planet (the sun's, sky's, night's and
clouds' colours, brightness, how high the sun climbs). Kept in `materials.json` too.

One unit to look at: `unit_list` names them, `unit_show` stands one alone on level ground with the view on it (`beside`: the game's own model too) and gives its
true size; without a unit it puts everything back.

Painting on a unit: `paint_open` opens one, `paint_add` puts on a panel line (a real groove), a row of bolts, a vent or a row of them, a brush stroke or a filled shape with sharp corners (colour, the army's colour, roughness, metal; a fill also sunk or raised), over the
texture's seams and, with `mirror`, on the other side too. All of it lies in layers over the old paint (`paint_layer`, `paint_set`, `paint_remove`, undo); `paint_show` is before and after.
Strokes are kept as points on the model, so they stay in place when the unit's textures are laid out afresh (paint_open and paint_save then make the pictures anew). The unit's files are only read. `paint_save` writes to `<work>/units/<ID>/`:
- `<ID>_paint.json`: layers and strokes (bone, place, normal of each point in model units, the model at rest; sizes in world units; mirror).
- `<ID>_paint_color.png`: the colour as on the screen; alpha how much of it.
- `<ID>_paint_relief.png`: slope as a normal map has it, red along the texture's u, green along its v (128 none); blue the height (128 none, 127 steps are a hundredth of the unit's size); alpha how much of the old relief goes.
- `<ID>_paint_tint.png`, only with a finish or seams: the unit's own colour times this, 128 = as it is; before the colour goes over it, not where lamps are, 55 % of it on the army's colour. Its alpha is the sharpening (85 = 1, the usual): with the colour laid, each pixel goes 0.85 times that away from the mean round it (Gauss, 1.2 pixels, only pixels with alpha, no lamps).
- `<ID>_paint_material.png`: red roughness, green metal, alpha how much of those two; blue the army's colour (128 as it was, 255 all, 0 none).

Panel seams and rivets: `paint_seams` lays them on the flat plates of a unit, a part or one plate by a pattern (bricks, grid, rows, edge), faint, the same on both sides. What is drawn on a plate parts it: no seam runs across a groove. They are in the tint and relief pictures.

Markings: `paint_add` with kind `mark` lays stencilled letters and numbers, stripes, chevrons, a band, an arrow or a ring at a place, worn like old paint. The letters are drawn in unit_marks.cpp; no font is read.

Wear brush: `paint_add` with kind `wear` paints more (amount up to 1) or less (down to -1, clean) of the metal finish's chips, scratches and grime along a path, soft-edged. It needs a finish.

Armour and heat: kind `contour` is an armour joint along a path (a groove, each side raised its own height; `snap` 45 for jogs, `ends` run on to the plate's edge, `outline` follows the plate's edge at an `inset`, `repeat` lays several side by side). Kind `plating` fills an area with small raised plates on a dark bed (`style` uef: rows with rivets; cybran: chamfered, some L-shaped or stepped). Kind `heat` stains metal along a path from a nozzle out: soot, blue, purple, straw.

Armour lines by hand ([lines], map_lines.cpp, 2026-12-10): `lines_trace` lays the original's own painted lines over the unit as a green guide (the faces turned away left out). They are found in the game's own texture (thin strokes darker than what is round them, so wide dark fields and shading are none), thinned to a pixel, followed into lines and laid on the game's own model wherever that texture is worn, both sides where it is shared; on ours too, by place. With `file` the guide is the lines between the plates of a layout instead (JSON: `H`, `cells` of `uv` polygons with `holes`, on the game's texture; `v` up as Blender has it). While the guide is shown, a line or contour drawn with `paint_add` snaps (`snap_to`, `reach`): its ends onto another line's end, else its side (an L or a T), else the guide; a path whose ends both lie on one guide line follows it between them (`follow`), and the rest of a drawn path hugs the guide where it runs near. The answer says what it did (`snapped`). `paint_point` moves, inserts or removes one place of a stroke, or splits a line there; a moved end snaps the same way, and the ends of other lines that met it (at the place, or on a piece next to it) go with it. `paint_join` makes two lines one. `lines_import` makes contours of the guide's lines, the original's or a layout's, one a line, both sides raised (half the gap; the gap as wide as the lines), on a layer of their own (Lines), marked `origin` import (kept in the paint file). Its look is only as fine as the texture painted on: the game's own Wailer texture is 512 pixels. `lines_wipe` takes the original's own painted lines off (the game's model; not a remastered one): those under our grooves (within the lines' width, or `near`, of a joint sunk here), or `where` all. Where its texture has them (found as the guide is; lamps, coloured markings, vents, treads and bolts stay, the last three unless a groove of ours lies there), the unit's own colour, relief and material are the mean of the plain plate round them on the same side of the army colour's edge, on the graphics card (kLay), and the paint lies over that. Kept in the paint file (`wipe`); paint_save also writes _wipe.png, white where they are wiped now. Nothing goes by halves: a piece that hangs on something larger that stays, stays with it, a crumb in the midst of a line that goes, goes, and a band wider than any line stays.

The paint sheet ([finer], unit_paint.cpp FinerOf, 2026-12-11) is finer than a small texture: 2048 for the game's own (colour up to four times theirs, relief up to eight), else a groove is three pixels wide and looks smeared. The unit's own picture is enlarged under it. A texture of 2048 or more keeps its size. paint_save's pictures have the sheet's size, _wipe.png the game's.

Armour lines by rules ([generate], line_maker.cpp the rules, map_generate.cpp the command, 2026-12-10): `lines_generate` makes a faction's kind of lines on the plates named (`pixels` / `places`, one on each), on a part of one plate (`section`, three corners or more) or on every plate (`whole`, down to `least` of the unit's size in width; of plates that wear the same part of the texture only the largest). `faction` is the unit's own by its id, cybran, uef, aeon or seraphim (changed on a set, pattern, angle and bend become that faction's). The UEF's: the border, then the plate divided by straight lines along and across, its panels plain, framed, hatched, ribbed, with a framed vent or broad slots, a divider stepping at 45 degrees at times; `pattern` full, panels (nothing in them), ribs (more of them ribbed) or border. Two plates that face each other (a pod's two sides, same bone) get the same lines mirrored. The Aeon's: long lines along the plate's sides, following their curve, that step at 45 degrees and go on or turn back by a cut corner (where no side can be followed, one line or two down the plate, bent as it is), a ring near the edge of a small round cap, brackets on the edge, lines straight across, some in pairs, short lines, at times a long curve, `slots` groups of two to four short marks, all drawn thin and dark (colour 0.05, a rise of a quarter of the gap); no border at `open` 0.5 and more; on a narrow strip one line near its middle with short ones square off it, on a squat small plate one to three straight cuts; `pattern` full, flow (the long lines alone), brackets, sweeps (curves), circuit (a close maze) or border; `bend` 45, since their hulls are round. The Seraphim's: on a large plate long lines side by side that draw in with it, step aside and end at a slant on the edge where it closes in, rings strung on them; elsewhere rings in rings and pointed ovals round a filled middle, lines along the plate that step at 45 degrees, fork and end on them, on the edge or in a small ring (`slots`: twice as many of these at most), and down a narrow plate one line with a dot at each end; inlaid in the army's colour (the paint's army mask, so they follow the player's), the gap wider on small units (0.0075 of the size at 2 units, 0.003 at the largest); `pattern` full, rings, ovals, veins (the lines alone) or border; `least` 0.014, since their pointed hulls have narrow sides. `lines_wipe` finds their old lines by the army's colour: the narrow bands go, broad fields, lamps and treads stay. The Cybran's: a border with cut corners, traces along the plate that step sideways at `angle` (30), tabs, cuts at `cut` (60), some in threes, `slots` (rows of three to eight short bars), `grilles` (framed, on large plates), broad `bands` (at most so many; with 1 about one plate in three has one); or `pattern` web: cells of five and six sides in place of the rest (for large plates: on a narrow one it is a zigzag). What stays wide open in a full plate gets a panel of six sides, as large as it fits. `open` (0.5) says how often a border is left out, open on a side or keeps corners uncut, 0 every plate alike. The angles are those measured on the originals' models. Every line but bands and slots ends on another or on the plate's edge (one that would not goes on to the next, or is left out), none cross. A plate is what turns no more than `bend` degrees from its largest triangle; one across the unit's middle is made the same on both halves, others are mirrored (`mirror`). They are contours like those drawn by hand, on the layer Lines, and belong to a set (paint file: `sets`, a stroke's `set`): `set` with other values makes it again in one step (`again` while a slider is dragged), `next` gives another layout, `keep` turns its lines into ones drawn by hand, `remove` takes them away. A line of a set changed by hand leaves it and stays. Lines already there stay. Where they divide a plate each closed part is made by itself (an end that stops within two and a half gaps of another line counts as meeting it), small parts stay empty; `cell` makes only the part clicked, and a `section` that covers most of a part takes that part. On a unit that wears the game's own texture its paint counts (OldLinesOf: `marks`, `field`): a line stops at a painted vent, a mark or a lamp (what is left of it beside one goes when shorter than sixteen gaps), and an Aeon unit's colour fields (the army's colour, light plates, dark works; each plate drawn flat in small squares, BordersOf) divide a plate as lines do, but for `cell`; a line stays in the field most of it lies in. Nothing is laid beside such a line closer than three gaps, and a side they go across or run along gets no border (unless `open` is 0); lines end on them. On a plate alike on both sides of the unit they count on both halves. `whole` again replaces the last whole set. On a remastered unit a line stops before its lamps (the blue of its _lab_spec.dds, lamps laid on a plate as faces of their own included). With `whole` a plate on which a pixel of the sheet is wider than a line is left out (`coarse` in the answer says how many). Each plate gets the best of a few tries for its `density`; the same values and seed give the same lines.

Engines: a kit piece of kind `thruster` is a row of sections from its intake to its nozzle (intake, casing, collar, light, fins, vents, cowl, nozzle, petals, claws, ducts; each round, a box or an octagon, and one runs into another). Every kit has four built in (part_thrusters.cpp, `OwnThrusters`); a kit's own piece of the same name takes its place. `part_thrusters` lists a unit's exhaust bones (those its blueprint hangs its exhaust beams on, and those named so) and draws them with the way it flies; `part_thruster` puts an engine at a bone (its nozzle's end there) or at a place on the hull, and says when its nozzle faces the nose; `part_thruster_section` changes, adds or takes out one section (map_thrusters.cpp, unit_thrusters.cpp).

Flames: `part_flame` shows the flame of every engine put on the unit (map_flames.cpp), drawn by the renderer's own exhaust plumes (`Exhausts::AddOwn`), so what is seen is what the game draws: a white-hot core, a sheath, a fringe, shock diamonds, light and haze. An engine keeps its flame in `thruster_shape.flame`: a preset (`own`: the colours of the unit's own exhaust beam; uef_jet, uef_lift, cybran_jet, cybran_lift, aeon_jet, seraphim_jet) and its own values over it (core, edge, tip, length, width, shock, flicker, haze, light, idle, bright). `power` 0 to 1 goes from idle to full. While flames are shown the engines' own beams are not drawn. Not in it: smoke, a cone value, a colour run along the flame (the tip colour is the outer fringe).

Wings: a kit piece of kind `wing` is a planform lofted from root to tip (part_wings.cpp): a plan (straight, trapezoid, swept, delta, forward, crescent, blade) or stations by hand (`at`, `lead`, `chord`), a profile (round, sharp, chisel; thick, crown), dihedral (90: a fin), twist, pitch, a fold, strips along the leading and trailing edge, an army-colour field with lines that follow it, panel lines, rivets, a flap and an aileron drawn by their gaps, a tip (light, pod, fence, claw) and a root fillet. Hard angles: `steps` makes a bowed edge of so many straight pieces, `teeth` / `tooth` cut the trailing edge into saw teeth, `field_cut` clips the field's corners; the outline is always straight pieces between stations (`Maker::Outline`). Every kit has wings built in (`OwnWings`: wing_straight, wing_swept, wing_delta, fin, canard; cybran, all hard angles: wing_blade, wing_fang, wing_delta, wing_swept, fin_blade). `part_wing` puts one with its twin where its root's leading edge lies (map_wings.cpp, unit_wings.cpp) or changes one; `copy: true` with two places on the original's own wing reads its outline from the original seen from above (`OutlineOf`: cuts across it, at each the stretch the root-to-tip line passes through), with its span, chord, thickness and rise. Its values are kept in the part's `wing_shape`. Cybran wings follow the game's own Cybran aircraft (studied 12-09: Prowler, Gemini, Cormorant, Revenant, Wailer and seven more): broad plates (`aspect`, span against root chord, about 1) that droop 10 to 20 degrees, reach forward and end in points; `split` gives the two bands that follow the outline (its own dark tone ahead, army colour behind, a light line between); `circuit` traces with a jog, a branch and pads; `slits`, a comb ahead of the trailing edge; `lamps`, a row of small lamps near the tip; `blades`, more blades fanned behind. Presets: wing_blade (a scythe), wing_fang (three claws), wing_barb (notched), wing_shard (fanned), wing_delta, wing_swept, fin_blade. A station preset has the plan word `forward` so that changes to it count; a prong wider than its root is no thicker than its root.

`unit_outline` draws the game's own model's outline as lines over the unit shown, from any view, and answers how much of ours lies outside it or is missing against it from the side, above and the front (map_outline.cpp).

Trying things on it: `unit_layer_set` lays dirt, dust, snow, wet, rust or scorch over any unit or structure (`strength`, `size`, `where`: up, recesses, edges, ground, all; `color`),
`unit_look_get` says what it wears. Nothing of it is written anywhere; undo takes it back.
`unit_material_set` gives the whole unit or one `part` (unit_look_get lists them) a metal of `material_list` with `for` unit, a `color`, more or less shine (`roughness`), `metal`, `relief`,
worn edges (`wear`) and grime (`dirt`). The army's colour keeps its colour, lamps stay. A unit without a part map takes it as a whole. `unit_look_save` writes it as a recipe, `<work>/looks/<ID>.json`.

A unit's lights: `unit_show` or `unit_place` a unit, `light_set` hour 23, then `lights_get` gives each light's turn, tilt and opening in degrees, its reach and where it lands,
and `lights_show` draws them (dot, arrow, cone, ring on the ground), all or one alone. `lights_reload` reads the unit's `<id>_lights.bp`
(docs/render-unit-lights.md) again; with `trial` it takes `<work>/lights/<id>_lights.bp` instead, for any unit, and the unit's own file stays as it is.
Changing them, on any unit: `lights_add` puts one where a pixel of the last picture shows the hull, facing outward; `lights_set` moves, turns and colours one (`along` a barrel's bone: straight with it);
`lights_mirror`, `lights_remove`, `lights_copy` from another unit; undo takes each back. `lights_get` warns of a lamp inside the hull, in the air, shining on its own unit or never reaching the ground.
`unit_pose` turns the turrets and barrels, and the lights go along. `lights_save` writes the list as a trial.

`weapon_list` and `weapon_play` let the unit shown fire one of its weapons by its own script, at the ground or at a unit standing there (an aircraft, a submarine for what hits only those); `effect_list` and
`effect_play` play one effect, shot or explosion alone. The play_ commands below steer and change all of them alike; beams and trails are parts too.
`death_play` lets the unit shown die where it stands, by its own script, without a game: alive for a second, then the explosion, the pieces and the wreck (an aircraft comes down at the spot, a ship sinks,
a commander goes up with its own great blast). `play_set` holds it, slows it, and winds it to any moment, back too; `view_shot` shows that moment. `play_get` lists the parts with their names,
`play_part` switches one off, shows it alone, or changes its size, time, strength or colour; undo takes it back. `play_save` writes what was tried to `<work>/effects/<id>_death.json`. The files of the effects and the map stay as they are.

It starts the program when the first command comes, and pictures come back as pictures. One command from a shell:

    py -I map_mcp.py moho64map.exe --work <folder> --call view_shot "{\"pitch\": 40}"

## Parts on units

Plates, ready-made pieces and wires from a faction's kit, put on any unit (the `part_` commands; `part_kits` lists them, with `picture` as a picture too).
A plate lies on the surface and bends with it; its edges, corners and gaps keep their width at every size. A plate with `fill` takes the shape of the unit's own flat face there, or of every face like it, whole or cut into columns and rows. A wire has a start, places it passes over, and an end, with a socket at both.
With both ends on one part of the unit it is laid round what is in its way. Between two parts that move against each other (turret and barrel) it moves with them, in the game as here, and picks its own length from what its turrets may turn. `part_check` turns every turret and barrel through its range and names what gets too short or goes into something.
A wire may have armour over it (shape, size, length, gap, which side, tone), several strands twisted round each other, its own sockets; every tone may be a colour of one's own, and its lights any colour, the army's, or off. `part_style` keeps such a look under a name, for any unit.
A wire across a turret that turns all round is refused: it would be wound up.

A barrel is a row of sections from its foot to its muzzle: tube, jacket (flat sides), cone, collar, ribs, light (lit rings sunk between collars), vents, brake. Their lengths and thicknesses are in barrels' thicknesses; tubes, jackets and cones take up what length is left, the others keep their shape. `part_barrels` lists the old barrels of a unit's weapons. `part_add` with `weapon` puts new ones in their place: on their line, as long and thick, the muzzle where it was, what `moves` on the bone that slides with the recoil; the old ones are no longer drawn. `part_section` changes, adds, copies, moves or drops one section. Put there by hand, a barrel stands out of the surface, or points ahead or up; `count` with `layout` makes a twin, a stack or a ring of them. `detail` says how many sides and cut edges it has (by itself fewer on small units); `alike` puts them on every weapon with equal barrels.

Turrets: `part_turrets` lists the unit's own with their sizes and the preset that fits. `part_turret` puts a new one, with housings and barrels, in an old one's place and on every one like it, and reshapes it; `part_fitting` puts hatches, sights, vents and lights on it. A preset is a piece of kind `turret` in kit.json: `shape` holds the values part_turret takes.

Treads and wheels: `part_treads` lists the unit's own. `part_tread` and `part_wheel` put new ones in their place and on every one like them, put them anywhere (`places`), or reshape one (`id`). `points` and `runs` (forward or reverse) say which way the pattern points and which way it turns. `forms` draws a link of your own. `part_drive` makes them run on the spot.

Windows and small lights: `part_light` lays a lit field in its own frame along a line or at a point (window row, dots, strip, landing lights), from a preset or from values, or changes one (`id`). `play` is steady, pulse, blink, run or alternate; `runs` (forward or reverse) goes by the drawn line.

Old parts: `part_old` says how much of the unit still wears its old texture and how sharp that is, lists the worst places and can colour them on the unit. `part_replace` puts a piece of the kit in an old part's place, gives the old shape a clean tone (`same`) or takes it away (`none`), on every part like it with `alike`. The saved file names the unit's triangles by number only (`hides`, `remade`).

A kit is a folder of the unit library, `parts/<faction>/`, with `kit.json` (lengths in world units):

- `title`; `roles`: by name, each `color` (0 to 1, as on the screen), `roughness`, `metal`, `glow`, or `army` true for the army's colour.
- `pieces`: each with `name`, `title`, `kind`, `role` (the one `tone` changes), `gap` (between two in a row).
  - `plate`: `outline` [[x, y], ...]; `edge` [[inset, height], ...] from its foot to its top.
  - `piece`: `mesh`, a file beside kit.json; x across, y up, z out of the surface, its foot at z 0; `keep` [x, y, z]: so much at its rims keeps its size; `mouth`: how high a wire leaves it.
  - `wire`: `mesh`, one link from 0 to y = `pitch`; `socket`, a piece of the kit; `armor`, one of kind armor (none); `stiff`, `sag` (0 to 1).
  - `armor`, over a wire: `mesh`, one link from 0 to y = `pitch` (it may reach past both), z away from the hull; `fits`, how thick a wire it is made for; `gap`, below 0 they overlap.
  - `barrel`: `thickness`; `sections`, each `shape`, `length`, `thick`, and if wanted `thick_end`, `tone`, `bevel`, `sides`, `count`, `moves`; `bore` (its opening, a share of its end; 0.55), `bore_tone`.
- A mesh file: `points` [[x, y, z], ...], `faces`, three or four points each, anticlockwise from outside; `roles`, a name for each face.

`part_save` writes to `<work>/units/<ID>/`: `<ID>_pieces.json`, the recipe (part_list reads it again), and `<ID>_pieces_mesh.json`, the finished pieces at rest in the model's own units: points, normals and faces by bone and role, the moving wires' extra bones, and `wires`, their entry for the unit's `_machinery.json`. `bodies` says which plate or barrel a face belongs to, `like` which of them have the same shape; `hides` lists the triangles of the unit's finest mesh that barrels are in place of; `levels` holds the barrels' three coarser levels. The unit's files are only read.

## How it is made

Everything goes through one table of commands (`map_commands.cpp`): `help` lists them with their values, and a wrong value is answered with what
would be right. The channel (`map_channel.cpp`) listens on 127.0.0.1 only, at a port the system picks, and wants the key that each start writes
into `session.json`. There are no scripts among the commands, and maps, units and pictures are named; only `lines_trace` (`file`, `save`) and
`lines_import` (`file`) take a path. Another part of the tool adds its own by `MapCommands::Add` (the Sound page's).

## Only looking (`--viewer`)

`moho64map --viewer` keeps the commands that look: maps, the view and its pictures, light and looks, units shown, placed and posed, deaths, weapons and
effects played, `quit`. The others are not in the list (`--commands --viewer`) and are refused when called. It has no panels and no Sound page, which
also save. It writes into `--work` alone: pictures, its log, `session.json`, the shaders.

`--models <folder>` puts models on trial in the place of ours: `<folder>/<ID>/export/moho64/<ID>_lod0.scm` and what belongs to it, laid out as the
remasters are. Such a unit has no file of ours at all. A folder with a link in it is left out. `status` names them (`models_on_trial`). `map_mcp.py` then
has one more tool, `models_load`: the program starts anew with the models as they are now, or with ours (`show`), and the map, the light, the units and
the view are put back.

`--shape-maps` beside `--viewer` adds the map's commands: the ground, its layers, paint and props, rocks, the planet, maps of one's own. What they save lies
below `--work`, so each work folder has its own state of every map; the maps that are there and the changes kept in other work folders are not touched.
With --viewer `status` says which of the two it is (`guest`) and whether something is not saved (`unsaved`); `map_open`, `map_new`, `quit` and `models_load` say no before it is
(the first three not with `discard`).

It is for a program let in as a guest: keep the program, the script and `--work` where the guest cannot write.
