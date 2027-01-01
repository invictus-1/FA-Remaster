# The interface track's answers (newest first)

Answers to the other tracks' requests to the interface (CLAUDE.md: "the layer asked answers in a file of its own").
The requests themselves are in the asking track's file; each answer names it.

## 2027-01-01: an install without a connection (GitHub issue 38)

- A `packs.json` beside the setup is the list where the release's own cannot be read, or with `/offline`. The release's own wins whenever
  it can be read; `/list=` is as before. Of such a list only the files that lie beside the setup are used, and nothing is asked of the net.
- What is missing is named in the window, and every file of it in the log, before anything is installed. Without a window the setup ends with
  code 11 when something that was asked for is not there, and with 12 when a file there is damaged; the install stays as it was.
- An install with full textures is not brought to a new version whose full textures are missing.
- `package.py files <packs.json> --url <its address> --out <file>` writes the release's files as a plain text, an address a line, in three
  groups (needed, full textures, 8k ground), each with its size and sha256 in the line above it.
- The setup's whole test: `test_setup_all.py --exe <setup> --work <folder>` runs its parts side by side (about 7 minutes in place of 20).

## 2026-12-31: updates that fetch only what has changed (`packs.json`, "fapack-list 1": new optional fields)

Nothing about the packs changes: they stay whole on the server, in the parts they are cut into. A launcher that knows the new fields reads a
newer pack's contents first, compares them with the files that are here, and asks the server (HTTP Range) for the entries that differ. Each file is
checked by the sha256 its pack gives it, as before. It takes the whole pack where that cannot be: a list without these fields, a server without
ranges, a drive without sparse files, pieces that do not fit their sums twice, nothing of the pack here. A repair works the same way.

Each pack of the list may hold, all written by `package.py publish`:

- `head_bytes`, `head_sha256`: the pack's first bytes, up to the end of its `pack.json` (always its first entry).
- `tail_at`, `tail_sha256`: from `pack-files.json` (always its last entry) to the end, the zip's directory with it.
- `from`: `[{"sha256", "bytes", "writes"}]`: for an install of the pack with that sha256, about how much is fetched and written. Only for the sizes shown;
  what is really fetched is found on the player's PC. `--before-packs FOLDER...` names the earlier releases' pack files it is reckoned from.

And the list as a whole:

- `packs_now`: this release's packs, when `packs` holds an earlier release's. A reader that knows the key takes it in the place of `packs`.
  `publish --before LIST --before-url URL` writes both: `packs` is then the earlier list's, each part at its full address below URL. The launchers of that
  release know only `packs`, take whole packs only, and so find their packs up to date: they fetch the program, and the new launcher the rest.
  **The earlier release has to stay on the server**, under the same address.

## 2026-12-25: engine: standing start (a moho64ui that never began and could not be ended)

What was seen, 2026-12-25, all by reading:

- 02:52:55: two starts of the same program file in the same second, one with FAF's files, one with `--files plain`, both without a window
  (`--stage setup --no-world --no-sound --seed 7 --frames 20000`), with the same `--folder LOCAL_APPDATA=...`, each with its own `--prefs` and
  `--log`, each under `timeout 40`. The file was built at 02:21 and had run about six times since. Beside them about ten `moho64` of the engine's ran.
- The start with FAF ran and ended by itself, 5 seconds later. The start with `--files plain` wrote nothing: no log, no line, its preferences file
  untouched. So it stood before the program opens its log.
- 02:54:31: 1 thread, 61 handles, 12 MB, 0.02 s of processor time. Win32_Thread: ThreadState 5 (waiting), ThreadWaitReason 27, by the kernel's list of
  wait reasons WrResource, a lock inside the kernel (the number's name is from memory, not looked up).
- `timeout` sent its end after 40 s and stayed itself. Stop-Process at 02:54:12: "Cannot find a process with the process identifier". Get-Process does
  not show it, `tasklist` and Win32_Process still do (02:55:57). That is how a process looks that was ended while its last thread cannot leave
  the kernel.

- 03:39:31: gone from every list, by itself; nobody had ended it again. So the wait lasted between 3 and 47 minutes. Forty starts between 03:38 and
  03:43, one after the other, all went as they should.

What follows from it: the program's own code can hardly be the cause, the wait is not one of its own. It is not known when the wait began, before
the end was sent or because of it. Not known either: which lock, and who holds it.

Beside the random `file_open Unexpected` of zig (0xC000000D from NtCreateFile, 1 in 50,000 to 60,000 opens, only by programs built here, never by
python.exe; the antivirus program ruled out on 2026-12-18): in both a fresh program of ours meets something odd in the kernel while others
start or open files at the same time. That is a likeness, not a proof of one cause.

Later the same morning, by the engine's tests: the two have nothing to do with each other. `file_open Unexpected` comes when many threads of ONE
program open files relative to ONE shared folder handle, as zig does (13 failures in 1.22 million opens; none in 745,000 with a handle for each
thread, none in 715,000 by CreateFileW with a full path, as the game opens its files). The standing start did not come again in 9,842 starts of
`moho64` in pairs; its cause stays unknown. (`moho64ui` itself was not in that test.)

To look at it (nothing of this has been done): two starts in the same second, many times over, with `--version` or another call that ends at once, counting
those that stand; the same with python.exe; if one stands, its kernel stack (needs a tool and rights that are the user's to give).

## 2026-12-24: engine and visuals: models without the game's own points

A unit's `.scm` in a pack holds only what is ours. `package.py` holds every model of the packs of units (kinds `units` and `units-faf`)
against the game's models of the same unit, read from the installed game as it packs, and takes three things out:

- points that lie on a point of the game's (nearer than 1/20,000 of the model's size), and points of a part of the game's that was moved,
  turned or sized as a whole (`--moves FILE`, or `_faf_moves.json` in the folder that is packed: per unit the game's file and 12 numbers);
- the rest of every bone that the game's skeleton has under the same name;
- triangles whose three corners make a triangle of the game's.

Each becomes a number into the game's model and the difference of the bits. The file keeps its name and begins with `FARPART1`; the layout
stands at the top of `ui/tools/game_models.py`. Beside the models lies `game_points.txt`: the game's files the unit needs, with length and
CRC-32. The program (`ui/app/game_points.cpp`) puts the file together again each time it is read, in memory, byte for byte; nothing is
written to the player's disk. At the start it looks whether the files of each unit's list are there. A unit that lacks one (another version of the
game or of FAF, or FAF's own unit without FAF) is not mounted: the game's own model is drawn, and one line in the log names all of these.

What the packer refuses: a model that would still hold a point of the game's; a folder that is neither a unit nor a projectile of the game or of FAF and
that `MODS.json` does not name; a model that begins with `FARPART1` already. Points that only FAF's version of a model has stop it too (`--faf-points` lets them go).
Only files below `/preview` are put together: nothing the simulation reads may be stored so.

## 2026-12-23: terrain: the new maps in packs of their own (`packset --new-maps FOLDER`)

`FOLDER` holds what the terrain tool hands over: `maps/` (the maps, and `TX_SCENERY`, the models several of them share: a folder under
/maps without a scenario or a .scmap, so the lobby does not list it), `_terrain/export/..` (their ground materials) and
`_terrain/remap_materials.json` (those materials' entries). Two more packs come out of it: `maps-setons_new` (requires `shared`,
`maps-setons_r` and `ground-setons_new`) and `ground-setons_new` with its `-hd` (requires `shared`). Two packs may both hold files below
`units/_terrain`, as `shared` and `ground-ultra` do, but never the same file. `remap.json` is one file, so the entries are added to the
copy that `shared` carries; the working folder stays as it is.

Before anything is packed the set is refused when the ground of any of its maps (its entry in `remap.json`, or its own `ground.json`, and
its overlay) names a material that `remap.json` does not have under exactly that name, or whose 4k pictures no pack holds, or a file below
`/env/remaster/` that is missing (the grass, the snow's cover, and what those name). Seasons, rain, mud and snow count too. `publish` refuses
the new ground beside a `shared` pack that was made without it. A map folder under `FOLDER/maps` must be on `package.py`'s list `OWN_MAPS`: those stand on no map of the
game's, so nothing is there to hold them against.

## 2026-12-22: engine, renderer, Linux: a first start on built-in graphics begins at Low

The first start of a profile, and only that one, takes the preset Low (textures Medium) when the card the game really runs on is built
into the processor, or is no card at all (software). The renderer says which (`WorldPicture::CardKind`); an older program without that
answer, or a kind it does not know, changes nothing: Ultra, as before. Settings of the player's own, from any version, are never touched:
the profile carries the mark `remaster_untouched` from the moment it is made to the first choice in it. The speed test's box still comes,
says why the game began low, and offers more where the card can do more. `MOHO64UI_CARD_KIND=1|2|3` imitates a kind for the tests
(`ui/tests/builtin_low.lua`, suite jobs `builtin_low`, `builtin_menu`).

## 2026-12-23: visuals and terrain: no pack with the game's own ground in it

`package.py pack` and `packset` hold every map surround that goes into a pack against the player's installed original
(`ui/tools/game_in_maps.py`, the terrain track's), as packed and whatever its LICENCES.json says. Found, or not to be checked (no original,
a file missing, no numpy): no pack. pack.json then says `game_ground_checked`, and `publish` takes no pack with a surround in it that does
not. `--maps-instead <folder>` (`<map>/<file>` and a LICENCES.json for each map) puts files into the pack in place of the map's own: the
release's set is made with the clean masks of missions 2, 3 and 4 that way. `--game <folder>` where the original is not at Steam's place.

## 2026-12-22: engine and Linux: the campaign maps' looks are a pack, and a pack set is checked for the names its maps ask for

`maps-campaign` (about 100 MB) holds the looks of the campaign's maps, beside `maps-setons_r`. Both ask for the pack `shared`, since some
models only drawn on a map (Mission 1's far edge) lie there. `package.py packset` reads the maps' files for every model and texture they
name and refuses to make a set in which no pack holds one, with the list of names.

## 2026-12-22: engine and Linux, how a Linux player gets our maps and units: `get-art.sh`

The same packs, list and sums as the Windows installer's; nothing new to publish. The Linux package holds `get-art.sh` (sh; it looks
for Python 3.8 or newer) and `tools/fapack.py`, a copy of `ui/tools/fapack.py`: the player's half of `package.py`, which imports it, so
there is one client. No third-party module, and no address of ours in it: `--from` names the folder the packs were downloaded into or
the address of `packs.json`; without it a `packs.json` beside the program is taken, which a package may bring once the place is decided.

- Before anything is taken: each pack's name, size and size unpacked, from where, the room needed and free; then "Get them now? [y/N]".
  Only a yes goes on (`--yes` for scripts). `--list` only shows. Default: every pack that is not optional; `--full`: the full
  textures of those; `--all`; `--only a,b`; `--again`: also what is here already. A pack counts as there when its record has the list's sum and
  its files their sizes. Where the full textures are installed, a new base pack takes its hd pack with it, without `--full`.
- Checked as before (part, whole pack, every path, every file, then the names). New for `package.py unpack` and `fetch` too: a link in a
  pack is refused by name; a stop by hand (Ctrl+C, a closed terminal) takes this run's unfinished files away; the parts of a list on
  this PC are checked and read where they lie, not copied first.
- No link in the way of anything that is written (the unfinished names and `packs/` too), and no folder or file whose name differs from one
  that is there by upper and lower case only. The parts must still be the files that were checked when the pack is put in place; the files get their
  names and the record without a stop by hand between them. One run at a time for a folder.
- The list itself must come over https (an address on this PC excepted), since it holds the sums; no redirect away from it either.
- The list's `installed_bytes` must be what the pack holds (an hd pack: its originals), or the pack is refused.
- They go beside the program (`maps/ units/ units-faf/ units-mods/ packs/`), where an installed copy looks; Steam's folder is not touched.
- `get-art.sh --check` is `package.py verify`, but a file of the player's own is no fault, and it says how to put a damaged pack right.
- Of the menu's film the Linux package takes the three stills only: there is no film decoder on Linux, and the films are 746 MB.

Test: `ui/tools/test_get_art.py --out <folder>` (Windows and Linux, seconds): good packs, planted bad ones (out of the folder, absolute, a
link and a file through it, a wrong sum, ...), a changed part or list, a stop in a download and going on, no or an old python3.

## 106. The graphics device lost again and again (2026-12-22)

At the third loss within 60 seconds no fourth device is made: the pictures let go of the lost one and the program closes by the way
it has for "could not be made again" (the record and the preferences written, exit code 1), with the sentence "FA Remastered has to
close: the graphics card stopped answering three times within a minute. The picture is too much for it at these settings. Start again
with a lower Remastered Preset or a smaller resolution.", in German and Chinese too.

- The 60 seconds are seconds of DRAWING: the recoveries' own time and a map's loading behind the menu or the
  loading screen are not counted. One recovery with its map may take 20 s and more on
  a weak card, so by the clock on the wall the third loss could come after the minute each time and nothing would ever end.
- Losses on purpose ("lose") do not count; `moho64ui_RecoverDevice("wear")` is one that does, for the check (`device_lost.lua`, case
  `third`: two recovered, one on purpose between them not counted, the third closes).
- Not built: offering the lowest preset at the next start. Where the main menu's own flight loses the device three times, the player
  does not reach the options; the default background is the film, which asks little of a card.

## 2026-12-23: renderer, request 107 (the open sea's new look as a player's option): built

- Open Sea, Options > Remastered > Water, below Light in the Shallows: `remaster_open_sea`, On (default) / Off,
  `LookSettings::openSea`, given by `SetNewLook(kDeepSea, 0 / 1)`. On at every preset level, off in the preset Off.
- From the next map. It is among what `OpenedWith` compares and in the key of the flight's kept first picture.
- Tests: `lobby.lua`, `options_tabs.lua`, `palette.lua`, `device_lost.lua`.

## 2026-12-22: renderer, request 104 (the looks of 22 December as player's options): built

- Rows: **Deeper Clouds** (Sky & Light; Off / Light / Full), **Light of Fires and Shots** (Effects & Battle), **Light in the
  Shallows** (Water). Names, texts, defaults and preset levels as proposed; German and Chinese texts added.
- The interface counts Deeper Clouds 0 Off, 1 Light, 2 Full, because the first game's step down takes the lesser of two numbers;
  `LookSettings::DeepCloudsLook` gives the renderer its own 0 / 2 / 1.
- `NewLooks` (game_session.cpp) gives all three to the picture before it opens, before every map begins, for the menu's flight
  and at each change. The shallows are among what `OpenedWith` compares.
- The memory strip passes `deepClouds` and `effectsLight`; the part "Light of fires and shots" is named in every language.
- Not built, as you say: kBounceSky, kSlopeRelief, kRoundSmoke; kDeepSea since 2026-12-23 (request 107).
- **Aeon Construction** (Effects & Battle; Blue / Gold / Earlier, your 1 / 2 / 0), with your branch aeonbuild; in no preset level. The
  domes (`kAeonDomes`) have no row: they go with Energy Shields.

## 2026-12-21: terrain request 2, a "Generate" page in Takumi (an answer to a question; nothing built, after the release)

- **It fits.** Takumi's pages are tabs of its top bar (Map, Unit, Effects, Foliage, Rocks, Textures, Sound); the Sound page
  (`ui/takumi/sound_page.*`) is the pattern: a page of its own over a desk that holds the work (`sound_desk.*`), and the same
  work as commands for a program or a chat (`sound_commands.*`), so that each sees what the other does.
- **Starting your program is nothing new here**: "Try in game" (`try_game.*`) starts another program with its options, without a
  window, and knows whether it still runs. A run of 1.5 minutes goes beside the window; it is not linked in.
- **ui writes** the page, the start / stop / log and the commands `terrain_set`, `terrain_run`, `terrain_check` (all in
  `ui/takumi`). Opening the finished map is the tool's own `map_open`; whether that suffices for a map made anew at the same path is
  the renderer's to say.
- **What the page needs from the terrain tool** (its side, before we begin):
  1. the list of settings as a file the program writes (`terrain.exe words --json`): name, kind, lowest, highest, default, one
     sentence, and which few belong on the first screen. The page is made from it, so a new word needs no new page;
  2. progress as lines a program can read (step, how many steps, share done), the rest of the log as it is;
  3. safe to stop at any moment: written beside the target and moved into place only at a good end, so a stopped or failed run leaves
     the map before it whole;
  4. a quick preview (a small, coarse land in a few seconds) for turning a slider, if the steps allow it;
  5. the checks' findings with their place [x, z], so that a click on one shows it on the map;
  6. the settings used kept with the map (`run.json` does it), so the page opens on them again.
- **Hand edits:** Takumi keeps changes in overlays beside the map, not in it. A new run changes the ground under them, so the page has to
  ask: keep the overlays, or put them aside. Which kinds survive sensibly (paint, props, heights) is visuals' and the renderer's word.
- Drawing ridges, valleys and level ground on the map comes second: it needs the renderer's lines on the ground and your settings to
  take points; the page is useful without it.

## 2026-12-18: render request 99, the snow bake as a player's option (done, ui ccafa315)

- **Snow Bake** (`remaster_snow_bake`, console the same, 0|1; Options > Remastered > Ground & Weather, after Tracks in
  Snow; ON by default; in no preset): `LookSettings::snowBake` -> `WorldPicture::SetSnowBake`, given with the picture's
  looks (game_session.cpp PictureLooks) and on every change (the change-following block), so it is live in a running game.
  The world's info (`moho64ui_MenuFlight` / the game's world table) says `snowBake`.
- The memory strip counts a part `snow_bake` of 32 MB while it is on (ui/user/card_memory.cpp, on top of
  `EstimateCardMemory`): the Options have no map, so the 2048-wide case; the tip names 8 MB on Seton's and at most 128 MB.
  If the renderer's estimate gets a part of its own, the ui drops this one.
- Proof: suite 7 jobs, 17 runs green (options_tabs live both ways, memory_strip 32 / 0 MB, device_lost: it follows after
  a device loss); Windows and both Linux builds clean; an independent read.

## 2026-12-18: the debugger's step B, the unit inspector (built; for the engine, whose `DescribeUnit` it shows)

- **Ctrl-Alt-I** (the key action `remaster_inspector`; bound in none of FAF's key maps) opens a plain panel at the
  screen's left with the engine's `DescribeUnitText` of the first selected unit (the lowest id, so it stays while the
  selection's order changes): identity, orders, tasks, movement and "why it stands", each weapon, the economy, intel.
  It follows the unit every 3 frames, redrawn when the text changes; rows over 104 characters go on, indented, on the
  next; as many rows as the screen holds. Refused in a network game (it would show what the fog of war hides). For Chris and the lab
  (the plan of 2026-11-28 below), not a player's panel. `ui/data/lua/inspector.lua`.
- **`moho64ui_DescribeUnit(id)`** (`ui/user/replay_timeline.cpp`) -> text, tick | nil, why: never a wait for a beat.
  Between beats it reads now; while a beat runs on its own thread the unit is described on that thread after the next
  beat (`ReadyUnitViews::describeAsked`, asked anew for each beat; `GameSession::StartBeatOnThread`) and the last such
  description is given, so the panel follows its unit when beats run back to back; the panel never shows it over a
  newer one of the same unit. `moho64ui_DescribeUnit(id, false)` never asks the beats' thread (the panel owns that one
  slot). Cleared at a game's end ("gone": no such unit, also after a beat on the thread; "none": no game; "network
  game"). The window check `wc_inspector` runs the test with the beats on their own thread.
- **Proof** (`ui/tests/inspector.lua`, the lab's `suite/inspector.sh`): the checks of the text, the panel and the rows;
  the same live game (seed 7) with the panel open on the commander for 400 beats, and every unit of the first 64 of
  each army described every 3 frames, and without it: the fingerprints equal at every beat, the Lua heap's part too.
  The answer during a beat is checked under `moho64ui_PretendBeat` (no look at the simulation).

## 2026-12-10, for the renderer: request 90, the faction in Generate (done)

- **Cybran / UEF** stands above the patterns; it starts with the unit's own when a unit is opened, and the patterns and sliders follow it.
- **One correction to the request:** the window always sent `faction` with a new set (cybran), so without this a UEF unit would have had Cybran lines.
- **UEF's sliders:** "Ribbed panels" (`slots`), "Broad slots" (`bands`), "Vents" (`grilles`), with the pattern full only, as in your code; `cut` is hidden.
- **As your code has it, not as the request says:** a faction changed on a set keeps the pattern border, and an angle that was set by hand.
- Tried on UEL0201: every pattern of both, the faction changed to and fro, undo, the three sliders, the whole unit (1,005 lines).

## 2026-12-10, for the renderer and the engine: the Cybran wings in the window (done)

On main 494a605b (the renderer's 435db656), on Chris's "Yeah merge the wings".

- **The seven presets** show under Unit > Parts > Add > Wings with their pictures; each put on by one click on URA0303, its twin with it.
- **The six values:** "Span to chord" (`aspect`; it takes a chord set by hand away) and "More blades" under "Its shape"; "Second tone from" (`split`),
  "Circuit traces", "Slits" and "Lamps" under "On it". One click each was read back from `part_list`, six undos brought the preset's values back.
- Mended on the way: the drawn outline of a wing that reaches forward filled the notch before it.

## 2026-12-10, for visuals: engines and wings, her section 197 (done)

Asked in `visuals/renderer_reply_lod.md` 197.

- **The old engine hides the new one:** a chosen engine at an exhaust has the button "Take the old engine away" (`part_replace` none at the engine's own
  places), then "Old engine back". Not by itself: at the exhausts of 12 aircraft it took the engine cans on most, but two wing frames on the XRA0305, and
  the renderer refuses on the URA0303 (that part is most of the unit). By command: `part_replace {"piece": "none", "from": "nearest", "places": [...]}`,
  the exhaust's `at` of `part_thrusters` divided by the unit's UniformScale.
- **A wing copied from two bad places:** when it comes out shorter than 6 % of the unit's size the window says how long it is and where to click.
  Said by the window only: the command `part_wing` still answers without a word (for the renderer, if wanted: its answer has `length`).
- "Taken away" in the list of parts no longer wears a warning's "!".

## 2026-12-10, for the renderer: request 89, the generator's new values (done)

Asked in `render/REQUESTS.md` 89; built on main a157620f.

- **Where:** Plates / **Cells** / Section / Whole unit. A click in Cells names a cell even when it hits a line (the lines round a cell are close): it
  chooses a set only on a line of a cell set. Shift and a click sends all the places again with `cell`.
- **Patterns:** **Web** beside the four. **Sliders:** "Borders left open" (with a border), "Slot rows" and "Grilles" (pattern All only, as in line_maker.cpp).
- Proof (`_scratch/ui/costs/k1.txt` to `k7.txt`, paint_list read back, UAL0201): one click each gives open 0.2, slots 3, grilles 4, three undos bring
  them back; a cell, a second one by Shift; the whole unit again takes the last one's place (set 17, then 218). A cell too small says so.
- **For you, a fault in `lines_generate`:** pattern web on the same plate twice leaves 3 of the first 32 lines, in a set with `plates` empty (the panel then
  lists "0 plates"). By command alone: `r1.txt`, unit ual0201, `{"pattern":"web","pixels":[[1182,520]],"window":[1920,1080,0]}` twice. Full and traces
  replace cleanly.

## 2026-12-10, for the renderer: request 88, Generate (done)

Asked in `render/REQUESTS.md` 88.

- **Where:** not a part of "Armour lines" but the Contour tool's second way: "By hand" / "Generate" at its top (the Armour lines part was full).
- **Plates / A section / Whole unit.** A click names a plate, Shift and a click adds one to the chosen set (all places sent again, as `places` on the
  model, so the view may turn between). A section: its corners are clicked, a double click or a click on the first ends it. The whole unit: "Smallest
  plate" and a button. A click on a set's line chooses that set (not while a section's corners are clicked).
- **Values:** pattern, density, angle, cut, border, corners, bands; under "More values" inset, gap, raise, bend; Mirror. Without a set they are the next
  one's. A set takes each change while it is dragged (one undo); **a set of the whole unit only when the slider is let go**, until your request 82
  is done: say when, and I let it follow.
- **Another layout, Keep as my own lines, Remove them**, a list "Made so far". A chosen line of a set has "Change the whole set" under Change.
- Faction: not shown, the text says Cybran and that the others come later. Tell me when there is a second one.
- "Import the lines again" now goes by strokes of `origin` import, not by the layer's name (yours is called Lines too).

Proof (scripts `_scratch/ui/costs/g2.txt` to `g9.txt`, paint_list read back; UAL0201 and URL0202): 1 plate 7 lines, Shift 2 plates 23; a density
drag 7 to 31 lines, one undo, redo; a section 4 lines; the whole Rhino 393 lines on 120 plates, another layout seed 2 with 380, keep and remove each
undone once. Also: a place taken from line 4 by hand took it out of the set, and it stayed under another layout.
A single click on a slider did nothing in 75fe6fb0 (my fault: its old value was sent); every value checked after the fix.
**Seen:** on the Aurora (512 px texture) some short cuts look ragged, like a row of dashes (`shots/g3_scrolled.png`, right wing); yours to judge.

## 2026-12-10, for the renderer: request 87, the wipe in the Armour lines panel (done)

Asked in `render/REQUESTS.md` 87.

- **Built:** under "Armour lines" a switch "Wipe the old lines" (`strength` 1 / 0); while it is on, "Under yours" / "All of them"
  (`where`) and, for "Under yours", a slider "Reach" 0 to 32 px (`near`; 0: the lines' width). The panel reads the paint's own values, so an
  undo shows there too. No slider for strength, contrast or width (by command only).
- **Otherwise than asked:** on a remastered unit the switch is not there, instead of the refusal's reason being shown.
- **Proof** (scripted, your 9493e015, UAL0201, paint_list read back): on = under, near 0; a slider drag = near 10, one undo takes it back to 0;
  All = where all; three undos = no wipe; UEL0201 shows no switch. Pictures `_scratch/ui/takumi/shots/w3_*.png`.
- **Seen:** "All" on the Aurora also softens the small dark vents on its side and the dotted white lines at the front.
- **Landed** 15:41 as 01d43965, on your render-lines2.

## 2026-12-10, for the renderer: request 86, the armour line tool on Takumi's paint page (done)

Asked in `render/REQUESTS.md` 86. The tool side is the renderer's (main 6212938d, map_lines.cpp).

- **Guide:** in the Panel line and Contour tools and under Change for a line, "Armour lines" > Guide sends `lines_trace`
  show true / false. "Its values" (Show / Hide) has Contrast, Line width and Shortest; they are sent only once changed, so
  the renderer's own width by the texture's size stays the default. Not in the panel: "From a layout file" (MCP has it).
- **Snap:** Snap: all / Lines / Guide / None, sent as `snap_to` with the drawing and its preview (PlaceValues). The answer's
  `snapped` is said quietly; a note (a shared texture and the like) still goes first.
- **Dots:** under Change, the chosen line's or contour's places (`PaintPointsOf`) are dots; a drag sends `paint_point` with
  `pixels` and `window`, `again` after its first answer (one undo). Right-click a dot: "Put one more after it" (halfway to the
  next dot on the picture), "Take it away", "Split the line here" (between the first and last only).
- **Join:** "Join with another line", then a click on the other line: `paint_join`.
- **Import:** "Import the lines" (`lines_import`, from the guide shown, else the original); once a layer Lines is there,
  "Import the lines again" (`replace`).

Proof (scripted Takumi runs on UEL0201, read back by paint_list): guide shown; a drag moved place 1 and two undos took the
drag and the line away, two redos back; insert 18 to 19 places; split into 9 and 10; join back to one of 18; import made a
layer Lines (970 strokes); a line begun on another's end said "Its first place joined ..."; with Snap None a line was drawn
and said nothing; Contrast 5 to 17 % cut the guide's green from 15,822 to 10,218 pixels.

## 2026-12-07 08:02, for visuals and the engine: the map tools' interface, a size (nothing built)

Asked by visuals (`visuals/MAP_TOOLS_SPEC.md`). The sizes are my guess; none of it has been tried.

**Where it should live: a mode of moho64ui (`--map-tools`), not the viewer.** It already has the window, the camera, photo
mode with the time of day, the game's own buttons, sliders and lists, sockets, and the same picture the player gets. The
mode opens the map as a paused game, so units for scale and the markers are there too. The viewer has no widgets, and a
panel library would be a new download.

**One command list.** Each command has a name, plain values in and a plain answer out. A button calls it; the MCP tool
calls the same one. The MCP server is a small Python script of our own (no download) that passes calls to the running window.
It listens on this PC only, with a new key each run, and only in this mode. It knows the listed commands only, runs no
free code, and writes only into the map's overlay folder.

| Block | Size | Needs |
|---|---|---|
| A. the mode, the command list, the MCP server, camera and screenshot | half a day | nobody |
| B. panels: camera and light, material | half a day | the renderer's material values |
| C. brush and layers panels, the brush's ring on the ground, undo / redo | one day | the renderer's live heights and masks, the overlay's format |
| D. the check panel, the overlay drawn | half a day | the engine's walkability data |
| E. `campaign_walk` with an overlay | an hour | a switch that names the overlay |

A alone already gives visuals a live view with pictures on request; changing things comes with B and C.

**What I would cut from version 1:** the .scmap export; polygons drawn by mouse (by MCP only); erosion, ridge and noise as
brushes (as region commands only); several cameras in the window (MCP takes a list).

**A question for the engine: can campaign heights change in the picture only?** The rule already allows heights only where no
unit can walk. If the simulation keeps the original heights, then scripts, saves, replays and the AI's map analysis cannot
break. The price: aircraft may cut through a raised peak, shots pass through it, and a click on it lands on the old ground.
A limit on how far a hill may rise would keep that small.

**What `campaign_walk` proves:** every operation still reaches its end with a script completing the objectives. It does not
prove that the enemy's platoons still find their way. Since today a campaign game's record can be played back (X1CA_004:
identical over 3191 beats), so the same orders can be played with and without an overlay: where the fingerprints part, the
overlay has touched the game.

**Order, my proposal:** the save and load windows first, when batch 231 is on main; then A. If time runs short, the big
optimisation and the release by the end of the year go ahead of C and D; that is Chris's to decide.

## Chris, 2026-11-28: the art packs SMALLER and SPLIT, "fapack 2" ("Yes to all three, go ahead")

Built by an Opus helper (the lead re-ran the tests and the proof on the real set, 2026-11-28 18:40) (2026-11-28), for the lead to check. Decided by Chris and not reopened here: (1) the ground's 8k
tier is its own OPTIONAL pack; (2) the installer offers STANDARD textures beside FULL: a base pack holds the textures
without their top level, an "hd" pack holds the top levels and the install rebuilds the EXACT original files; (3) no
LZMA: deflate (zlib; the installer already inflates) with a reversible per-file block filter, identical files once.
Everything below is what `ui/tools/package.py` writes and reads; a C++ reader can be written from this text alone.

### The zip

A pack is one zip file (PKWARE APPNOTE), every number little-endian.
- Entries in this order: `pack.json` FIRST (always stored, method 0: a reader of the first part finds what the pack is
  in its first bytes), the files, `pack-files.json` LAST (deflated when that saves 1 % or more, else stored).
- Every entry is method 0 (stored) or method 8 (RAW deflate, RFC 1951: no zlib header, no adler32). General purpose
  flags 0 (0x800 only for a name that is not ASCII; there is none). NO data descriptors (bit 3 never set): the CRC
  and both sizes are in the local header. Version needed 20, or 45 with a ZIP64 extra.
- CRC-32 and the two sizes are true for the ENTRY's own bytes: for a filtered entry the CRC is the one of the
  FILTERED bytes (what inflate gives), not of the file. The file's sha256 in `pack-files.json` is the one of the file.
- ZIP64: a local header carries the extra 0x0001 (16 bytes: uncompressed size, then compressed size, 8 bytes each;
  the 32-bit fields 0xFFFFFFFF) only when one of the sizes is 0xFFFFFFFF or more (never today: the largest file is
  90 MB). A central directory record carries the extra 0x0001 with ONLY the fields that overflow, in this order:
  uncompressed size, compressed size, local header offset (8 bytes each; the 32-bit fields 0xFFFFFFFF). The offsets
  pass 4 GiB in every pack larger than that (ground-ultra is 7 GB): a reader MUST read the offset from the extra.
  When there are 65535 entries or more, or the central directory starts or is 4 GiB or more, the ZIP64 end record
  (0x06064b50, 56 bytes) and its locator (0x07064b50, 20 bytes) come right after the central directory, before the
  end record (0x06054b50), whose fields are then 0xFFFF / 0xFFFFFFFF.
- The time of a file's entry is the file's modification time (DOS format, not before 1980-01-02); of pack.json and
  pack-files.json the pack's `made`. Names: ASCII, "/" between folders, no "..", no drive or ":", no leading "/".
- Format 1 packs (stored, written by Python's zipfile) are still read: same layout, no filters, no copies, all stored
  (or `--deflate`: zipfile's own deflate).

### pack.json (format 2)

`format` `"fapack 2"` (a reader takes "fapack 1" and "fapack 2", refuses any other); `name` (letters, digits, `.`,
`_`, `-`, space, 1-80, not beginning or ending with space or dot: the record is `packs/<name>.json`); `kind` (`maps`,
`units`, `units-faf`, `units-mods`) and `root` (the same word: every path of the pack begins `<root>/`); `made` (the
PC's local time, `"2026-11-28 18:00 -0700"`; `--made` sets it, and the same input with the same `--made` gives the same
pack bytes); `commit`, `commit_date`; `file_count` (files listed, copies included); `bytes` (what this pack installs:
for a base pack with an hd pack the REDUCED sizes); `compression` `"deflate"`, `deflate_level` 6, `filters`
`["t16", "t8", "bc7m"]`; `group`: `""`, `"hd"` or `"ultra"`; `requires`: names of packs this one needs installed first
(`[]`; ground-ultra `["shared"]`; an hd pack its base). A base pack with an hd pack adds `textures` `"standard"`,
`hd_pack` (the hd pack's name) and `full_bytes` (the selection's original sizes). An hd pack adds `base` (its base's
name) and `textures` `"full"`. As before by kind: `units`, `shared` (the unit and shared folders), `faction` (with
`--faction`), `checked`, `maps`, `left_out`, `mods`, and `files` / `except_files` (the patterns, when given).

### pack-files.json

`{"name": <pack name>, "files": [ ... ]}` in the pack's order. Each file:
- `path`, `bytes`, `sha256`: the file AS THIS PACK INSTALLS IT on the player's disk (a reduced file: the reduced one).
- `filter`, `filter_header` (only on a filtered entry): `"t16"`, `"t8"` or `"bc7m"`, and the DDS header's length,
  128 or 148; the first `filter_header` bytes of the entry are the file's first bytes as they are, the rest goes through
  the filter's inverse. A reader refuses another name, a header length other than 128 / 148, or one longer than the
  file.
- `copy_of` (only on a copy): the path of another file of THIS pack with the same `bytes` and `sha256` that has an
  entry of its own (not itself a copy). A copy has NO zip entry; it is written by copying that file after it is
  written. A reader refuses a `copy_of` that names no such file (missing, outside the pack, a copy, itself) or one
  whose size or sha256 differs.
- `reduced` (base pack, a file of the positive list): `{"full_bytes", "full_sha256", "hd_pack"}`: the original file's
  size and sha256, and the hd pack that completes it.
- An hd pack's files: `path` = `<the file's path>.fatop` (an entry, never a file on disk), `bytes` / `sha256` of the
  BLOB, `top_of` (the file's path), `header_bytes` (128 or 148), `full_bytes`, `full_sha256` (the original),
  `reduced_bytes`, `reduced_sha256` (the base's reduced file); `filter` / `filter_header` / `copy_of` as above.
A file's bytes are: inflate the entry (method 8) or take it (method 0); check the CRC; if `filter`, keep the first
`filter_header` bytes and unfilter the rest; check `bytes` and `sha256`.

### The filters, byte by byte

D = the entry's bytes after the header (`filter_header` bytes), L = its length; the block size S is 16 for `t16` and
`bc7m`, 8 for `t8`; n = floor(L / S); W = the first n*S bytes, the TAIL = the last L - n*S bytes (0 to S-1 bytes), which
every filter leaves as it is AT THE END. Block k (0 <= k < n) is W[S*k .. S*k+S-1].
- `t16` / `t8`, filtered F = for i = 0 .. S-1: for k = 0 .. n-1: W[S*k + i]; then the tail. Inverse: W[S*k + i] =
  F[i*n + k].
- `bc7m` (BC7, S = 16): the mode of block k is the position of the LOWEST set bit of its byte 0 (W[16k] & -W[16k]:
  bit 0 = mode 0 ... bit 7 = mode 7), and "8" when W[16k] is 0 (no valid mode). Filtered F = first B0 = W[16k] for
  k = 0 .. n-1 (n bytes); then for m = 0, 1, ..., 7, 8 in that order, with K_m = the blocks of mode m in ascending k
  and c = their count (a group with c = 0 takes no bytes): for j = 1 .. 15: for each k of K_m in order: W[16k + j]
  (15*c bytes); then the tail. So F has n + 15n = 16n bytes before the tail. Inverse: read B0 (n bytes), find each
  block's mode and the counts c_m, walk the groups in the order m = 0 .. 8: group m is 15*c_m bytes, and byte j (1 ..
  15) of the r-th block of mode m (r from 0, in ascending k) is G_m[(j - 1)*c_m + r].
Which filter a file gets is the PACKER's choice (BC1 / BC4: t8; BC2, BC3, BC5, BC6H: t16; BC7: t16 or bc7m): the packer
deflates the file plain and through each fitting filter and keeps the smallest, and stores it (no filter) when deflate
saves less than 1 %. The reader only follows `filter`. Measured on 357 MB of real files (`bench_level_out.txt`):
level 9 saves 0.63 % against level 6 for 2.2 times the time, so level 6.

### The positive list, the reduced file, the blob, the rebuild

On the positive list (the renderer's rule, never "every DDS"): a block-compressed DDS, 2D, not a cube map, not an
array or a volume, its header and levels exactly the file, a FULL level chain (levels = bit length of the larger
side), the larger side 2048 or more; and by name: a unit's `textures/<ID>_(lab|lab_damage|wreck_lab)_(albedo|normal|
spec|ao|masks).dds`, the ground's material maps `_terrain/.../env/remaster/<dir>/<name>_(albedo|normal|arh)_4k.dds`, and
the ground's `masks/<name>_snow_thin_cover.dds` (an exception: `render/textures.cpp` TextureCache::Layers lays it into
the set of the wet and snow normals, which takes a BC4 only at the normals' size, so it halves with them; FOR THE
RENDERER TO CONFIRM). Left whole: the map's own files, the 8k tier (ground-ultra, never split), the ground's other
masks, cover cards and models, everything of `_effects` (particles, decals, volumes, ramps), anything of 256 or less,
uncompressed, cube maps, truncated chains. `pack --split-top` prints the list and what stays whole by reason, with bytes.

Original O = H + L0 + L1 + ... + Ln-1 (H the header, h = 128 or 148 bytes; Lk the levels, L0 the largest).
- REDUCED R = H' + L1 + ... + Ln-1, where H' is H with: height (offset 12) = max(1, height / 2), width (offset 16) =
  max(1, width / 2), mipMapCount (offset 28) = n - 1, pitchOrLinearSize (offset 20) = the size of L1 when the flags
  (offset 8) hold DDSD_LINEARSIZE (0x80000), else one row of blocks of the new width when they hold DDSD_PITCH (0x8),
  else unchanged; every other byte (the DX10 extension at 128..147 too) unchanged. R is a valid DDS the game loads as
  it is.
- BLOB B = H + L0 = O[0 .. h + |L0| - 1].
- REBUILD O = B + R[h ..] (the reduced file without its own header). Byte-exact; its sha256 is checked against
  `full_sha256` before it replaces anything.

### Installing (unpack and fetch: the reference)

1. Every check that needs no file's bytes, before anything is written: pack.json; every path below `<root>/` and inside
   the install folder; no path twice, also not by case; the zip's entries exactly the listed files that are not copies,
   each of the listed size; the fields above.
2. A base or whole pack: each file is written to `<file>.fapart` (inflated, CRC, unfiltered, size and sha256 checked),
   then each copy copied from its file's `.fapart`. ANY failure removes this run's `.fapart` files and the folders it
   made: nothing installed. (fapack 1's reference read every file twice, first to check and then to write; now it is
   one pass into the `.fapart` files, the same end state on failure.) Then all are renamed into place, and LAST the
   record `packs/<name>.json`: pack.json's fields, `installed`, `pack_sha256` (fetch), `files` (`path`, `bytes`,
   `sha256`; a reduced file also `"state": "standard"` and its `reduced`) and `"textures": "standard"` when the pack
   has reduced files.
3. An hd pack (group "hd"): REFUSED unless `packs/<base>.json` is there and names it as its `hd_pack`, and every
   `top_of` is a reduced file of that record with the same `full_bytes` / `full_sha256`, and `full_bytes = bytes +
   reduced_bytes - header_bytes`. Per file: the blob decoded and checked; the installed file is already the original
   (size and sha256: left as it is, "already full"), or it is the base's reduced file (its sha256 checked while it is
   read) and `<file>.fapart` = blob + its bytes after the header, checked against `full_sha256`; anything else is
   refused. All rebuilt, then renamed over the reduced files; then the base's record names each file's full size and
   sha256 with `"state": "full"`, says `"textures": "full"` and `"hd_installed": <hd name>`; the hd pack's own record
   has `"files": []`, `rebuilt` (path, full bytes, full sha256) and `already_full`. Both in one run (`unpack --pack
   <base> <hd>`, or fetch of the hd pack, which installs its base first) gives the originals. Removing the hd pack
   again is not built (not needed). A base installed again over a full install makes its files standard again;
   `verify` then names the hd record as stale, and fetch no longer calls the hd pack "up to date".
4. `verify --folder`: missing / changed / not listed as before (without a manifest.json it checks the records alone),
   plus per base pack "textures standard|full (n standard, m full)", and a disagreement (the record's word not its
   files', textures full without the hd record, an hd record whose base is not full by it) is a failure.

### The set (`package.py packset --units visuals/work --units-faf visuals/work_mods/faf_base --maps visuals/maps --out ..`)

Fixed names: `maps-setons_r` (the map SETONS_R whole, compressed); `shared` + `shared-hd` (`_effects` and `_terrain`
without the files `*8k*.dds`); `ground-ultra` (`_terrain`'s `*8k*.dds` only, group "ultra", requires shared, never
split); `units-uef` + `units-uef-hd`, `units-cybran` + `units-cybran-hd`, and `units-aeon`, `units-seraphim`,
`units-other` (each with `-hd`) only when they hold a unit; `units-faf` + `units-faf-hd` (FAF's units: kind units-faf).
The faction of a unit (`--faction`) is its id's SECOND letter (E uef, R cybran, A aeon, S seraphim) when the first is
U, X, D, Z or S (the game, Forged Alliance, FAF's additions and support factories, FAF-only units such as SRL0310);
any other id is "other"; the shared folders `_*` belong to none. A unit whose unit.json names another faction is
warned about. Today: uef 105 units (UE* 84, XE* 13, DE* 2, ZE* 6), cybran 109 (UR* 82, XR* 16, DR* 4, ZR* 6, SRL0310);
no aeon, seraphim or other unit ships today. Selection by `--only` / `--except` (folders) and `--files` /
`--except-files` (fnmatch, case ignored, against the path inside the unit's `export/moho64` or the map's folder and
against the file name) only narrows what the rules let through: the private faction, other people's mod units, HOLD
and `*.bak*` stay out.

### The list (packs.json, "fapack-list 1"): two new optional fields

Each pack also has `group` (`""`, `"hd"`, `"ultra"`: from its pack.json, or `publish --group name=hd|ultra`) and `base`
(an hd pack's base, `""` otherwise), after `optional`. `requires` now also holds the pack.json's own `requires` (an hd
pack its base; ground-ultra shared). An hd or ultra pack is `optional: true`, so the installer shows ONE switch "Full
textures" (every pack of group hd) and one "Ultra ground" (group ultra); the default install is every pack not
optional. An hd pack's `installed_bytes` is the sum of the originals it writes (each written whole beside its reduced
file before the renames: the space its install needs). `check_list` refuses a group it does not know, an hd pack
without a base, and a base that is not among the pack's `requires`. A reader that does not know the fields ignores
them (the list's format stays "fapack-list 1").

### Measured (2026-11-28, the real art, CPUs 16-31, beside other chats' work: the PC at 80-100 % on every CPU)

`packset` with 8 workers, `--made` 2026-11-28 17:59; MB = 10^6 bytes; "originals" = the selection's files as they lie in
`visuals\`, "installs" = what the pack writes (a base pack: the reduced files), "pack" = the .fapack file. The time of a
base pack is the time of the pair (one pass makes both).

| pack | group | files | originals MB | installs MB | pack MB | pack / installs | s (pair) | MB/s of originals |
|---|---|---|---|---|---|---|---|---|
| maps-setons_r | | 1334 | 1207.3 | 1207.3 | 656.1 | 54.3 % | 31.0 | 39 |
| shared | | 954 | 3025.7 | 1155.0 | 698.6 | 60.5 % | 103.8 | 29 |
| shared-hd | hd | 112 | 1870.7 | 1870.7 | 1411.5 | 75.5 % | (with shared) | |
| ground-ultra | ultra | 105 | 9395.3 | 9395.3 | 6879.3 | 73.2 % | 325.9 | 29 |
| units-uef | | 2218 | 6653.2 | 2572.2 | 1597.5 | 62.1 % | 293.6 | 23 |
| units-uef-hd | hd | 675 | 4081.2 | 4081.2 | 2368.1 | 58.0 % | (with base) | |
| units-cybran | | 2192 | 5290.5 | 2375.4 | 1460.7 | 61.5 % | 213.9 | 25 |
| units-cybran-hd | hd | 595 | 2915.1 | 2915.1 | 1553.2 | 53.3 % | (with base) | |
| units-faf | | 149 | 831.6 | 256.9 | 163.6 | 63.7 % | 23.2 | 36 |
| units-faf-hd | hd | 71 | 574.6 | 574.6 | 343.5 | 59.8 % | (with base) | |

| what the player downloads | this set | without units-faf (the study's scope) | the study (2026-11-28) |
|---|---|---|---|
| default install: maps + shared + the unit packs, STANDARD textures | 4.58 GB (installs 7.57 GB) | 4.41 GB | 5.7 (but with the 8k tier's lower levels in it) |
| + the hd packs: FULL textures | 10.25 GB (installs 17.01 GB) | 9.75 GB | about 9.4 |
| + ground-ultra: everything | 17.13 GB (installs 26.40 GB) | 16.63 GB | 16.4 (+-0.3, zlib 9) |

The whole set in 994 s (about 25 MB/s of originals with every CPU of the PC busy with the other chats' work; the
packing tries up to three deflates per BC7 file). Today's stored set was 25.66 GB. Identical files: 180 copies
(653 MB). The positive list: 1453 files, 12.59 GB, of it 9.44 GB of top levels into the hd packs (shared 112 files,
units-uef 675, units-cybran 595, units-faf 71); left whole by reason: not a texture 2662 files 1.43 GB, smaller than
2048 1321 files 1.34 GB, effects 58 files 316 MB, the ground's masks / cover cards / models 12 files 101 MB, no full
level chain 5 files 24 MB (among them the effects' two volumes, one level each), uncompressed 2 files; the map whole (1334 files); the
8k tier whole in ground-ultra (105 files).
PROOF (`_scratch\ui\packs_2026-11-28\proof.py`, `proof_output.txt`): every entry of the ten packs decoded in memory with
the standard-library decode, one file at a time per worker: 6952 checks (6772 decoded, 180 copies), 25.63 GB decoded,
0 mismatches; every pack's listing = today's selection (0 differences); the 1453 hd tops: blob = the original's header +
level 0 and blob + the base pack's decoded reduced file = the original (sha256), 0 wrong. 93 MB/s on 8 workers.
THE INSTALL on disk (`install_output.txt`), `unpack` on one thread with the standard library: units-faf 256.9 MB in 2.7 s
(97 MB/s written, 61 MB/s of pack), `verify` "textures standard (71 standard)"; then units-faf-hd on top 766.2 MB rebuilt
in 8.4 s (91 MB/s written, 41 MB/s of pack), `verify` "textures full (71 full)"; the 149 files compared with
`visuals\work_mods\faf_base`: 0 differ. Decode speeds on one thread (`bench_level_out.txt`): inflate alone 150 to
240 MB/s, t16 / t8 about 146 MB/s, bc7m 27 to 61 MB/s (its inverse walks the runs of equal modes in Python: a C++
reader does it at memory speed).
The tests: `ui/tools/test_packs2.py` (`test_output.txt`) and `ui/tools/test_publish_fetch.py` unchanged.

Open, for the owners: the renderer to confirm the list (the thin snow cover especially) and that a reduced unit or
ground texture loads as it should (no GPU or program was started for this work); `units-faf`'s licence note in
MODS.json ("check per unit before any release"); no aeon / seraphim / other pack exists today because no such unit
ships.

## Chris, 2026-11-28: the art packs from GitHub Releases, THE PUBLISHING SIDE (the list, `publish`, `fetch`, the test server)

Built by an Opus helper (the lead re-ran the tests and the proof on the real set, 2026-11-28 18:40) (2026-11-28); read and re-run by the lead that day (97 + 9 checks). GitHub takes at most 1000 files a
release, each SMALLER than 2 GiB (2147483648 bytes is already too large), with no limit on the total or the traffic.
A pack (one `.fapack`, 1 to 12 GB and more) therefore goes out as PARTS plus one LIST, `packs.json`. The installer
downloads the parts, checks them and reads the pack across them; `package.py fetch` is the reference it copies.

THE PARTS. A pack FILE `<file>.fapack` is cut into `<file>.fapack.001`, `.002`, ... (three digits, from 001; 999 parts
at most fit a release), each of `--part-bytes` (default 1 GiB = 1073741824) but the last; a pack smaller than one part
is one part `.001`. The parts one after another are the pack file byte for byte. They are named after the FILE, not
after pack.json's name: a pack made with `--name` may hold spaces (the map pack of today is "Maps SETONS_R" in
`maps-setons_r.fapack`), and GitHub turns a space of an uploaded file into a dot, so the list would name a file the
release does not have. `publish` refuses a file name with anything but letters, digits, `.`, `_` and `-`.

THE LIST `packs.json`: UTF-8, LF line ends, JSON (indent 1), the packs sorted by name, each pack's fields in the order
below, the parts in their order. A reader ignores fields it does not know (a later list may add some).
- `format`: `"fapack-list 1"`. A reader refuses any other.
- `product`: `"FA Remastered"`.
- `made`: when the list was written, UTC from the PC's clock, `"2026-11-28T23:04:52Z"`.
- `commit`: the repository's commit `publish` ran from (12 letters, `-dirty` when tracked files differed).
- `packs`: a list of packs, each:
  - `name`: pack.json's `name` (unpack's rule: letters, digits, `.`, `_`, `-` and space, 1 to 80, not beginning or
    ending with a space or dot). It is the pack's identity: the record is `packs/<name>.json`, `--packs` and
    `requires` use it. It may hold spaces ("Maps SETONS_R").
  - `kind`: pack.json's `kind`: `maps`, `units`, `units-faf` or `units-mods`.
  - `title`: the text the installer shows (`--title name=Text`; default the name).
  - `bytes`: the whole pack file's size.
  - `sha256`: the whole pack file's sha256, 64 lower-case hex digits. The identity of this version of the pack: a
    pack installed whose record has `pack_sha256` equal to it is up to date.
  - `installed_bytes`: the sum of the sizes of the files in pack-files.json (what the install writes).
  - `file_count`: the number of files in pack-files.json.
  - `pack_made`, `pack_commit`: pack.json's `made` (the PC's local time with its offset, `"2026-11-28 15:22 -0700"`)
    and `commit`.
  - `requires`: names of other packs of the SAME list, installed before this one (sorted; `--requires
    name=a,b`). `publish` refuses a name that is not in the release, or the pack itself.
  - `optional`: `true` for a pack not chosen by default (`--optional name`), else `false`.
  - `parts`: a list, in order, each `{ "name": "<file>.fapack.NNN", "bytes": n, "sha256": "...", "url": "..." }`.
    `name` is NNN = 001, 002, ... in order with one `<file>` for all parts of a pack; `bytes` from 1 to 2147483647,
    all of them together the pack's `bytes`; `url`: absolute when `publish` was given `--base-url` (base + "/" +
    name; GitHub's will be `https://github.com/invictus-1/FA-Remaster/releases/download/<tag>/<part>`), else the
    bare part name, which a reader resolves against the address of the list ITSELF (the address it asked for, NOT
    where a redirect led: GitHub answers the list with a 302 to a signed address on its storage host, and a part
    resolved against that is wrong; the test server's redirect makes exactly that mistake fail).
What a reader checks before it downloads anything (fetch's `check_list`; any failure is exit 2): the format; every
name by unpack's rule and once; the kind known; `bytes`, `installed_bytes`, `file_count` whole numbers; the sha256s 64
hex digits; `requires` a list of names; every part's name `<file>.fapack.NNN` as above and no part name twice in the
list (case ignored: it becomes a file of the download folder, so a list cannot write outside it); the parts' sizes
adding up to the pack's.

`package.py publish --packs <file.fapack> ... --out <folder> [--part-bytes N] [--base-url URL] [--title name=Text ...]
[--requires name=a,b ...] [--optional name ...]`: reads each pack's pack.json and pack-files.json (pack.json must be the
first entry, pack-files.json the last), refuses `--part-bytes` of 2147483648 or more (and under 1024) and a release of
more than 1000 files (parts + the list, the count named) before writing anything, then in ONE pass over each pack
hashes the whole, hashes each part and writes it (`<part>.new`, renamed when all are written), with a progress line every
5 s. A pack already in the folder's list with the same size, the same parts there and the same sha256 (one pass to hash
it) is "unchanged" and not written again; a changed one is "changed: its parts written again". Files of the folder the
new list does not name (parts of a pack no longer given, the last parts of a pack that became shorter) are LEFT and
named "not in the list any more"; nothing is deleted. NOTHING is uploaded: the upload is a separate, manual step; it
ends naming `packs.json` and the new or changed parts to upload.

`package.py fetch --list <url or file> --into <installed folder> [--packs name,name | --all] [--work <folder>]
[--keep-parts]`, the client's rules, in this order:
1. The list: http, https or a file. A 404 (or anything but 200) is exit 2; a broken connection or a 5xx is tried
   again as for a part. Then `check_list`.
2. The packs: `--packs` (names; a name not in the list: exit 2), `--all` (every pack), or by default every pack not
   `optional`; each with its `requires` first, recursively (a ring of requires, or a pack required that the list does
   not hold: exit 2).
3. Per pack, in that order: if `<into>/packs/<name>.json` has `pack_sha256` equal to the list's `sha256`: "up to
   date", nothing asked of the server. Else the free-space check: (the parts still to download, less what complete or
   `.partial` files already hold) + `installed_bytes`, against the free space of the drive (summed per drive when
   `--work` is on another): too little is exit 4 before anything is downloaded.
4. Each part in order into the work folder (default `<into>/packs/download/`): a complete `<part>` already there is
   checked and used ("already downloaded and right"); else it is downloaded to `<part>.partial`. A `.partial` that
   exists is RESUMED: `Range: bytes=<its size>-`. 206 with `Content-Range: bytes <its size>-...` appends; 200 means
   the server ignores Range: the part is started again from zero with that body; 416 with `Content-Range: bytes
   */<the part's size>` while the `.partial` already holds the part's size means it is all there: it goes to the
   check. Redirects (301, 302, 303, 307, 308; up to 10) are followed BY HAND with the SAME headers, so the Range
   survives the hop to GitHub's storage host (the address resolved against the one that redirected). A broken
   connection (an error, a timeout of 60 s without a byte, a body shorter than its length) or a 5xx (or 429) is tried
   again 5 times with a growing wait (1, 2, 4, 8, 16 s), each time resuming where the `.partial` ends; any other
   status (404, 403, ...) is exit 3 at once, naming the part. A complete part is checked: its size and sha256 against
   the list's; right, `.partial` is renamed to the part's name; wrong, it is downloaded ONCE more from zero; wrong
   again, its `.partial` is removed and it is exit 3 naming the part. The good parts stay for a later resume.
5. The whole: the sha256 of the parts one after another (computed during the checks of step 4, no extra pass) must be
   the list's `sha256`, else exit 5 (the list is wrong; the parts are kept).
6. The install, reading the zip ACROSS the parts (`PartsReader`: a file-like object over the parts that
   `zipfile.ZipFile` takes; no joined copy): unpack's checks and more, ALL before anything is written: pack.json's
   format, kind and root, its name and kind those of the list; every entry below the kind's folder (`safe_name`) and
   inside `--into` after `realpath`; no name twice, not even by case (Windows); the entries exactly pack-files.json's
   and each one's size; every file read once in full against its CRC and pack-files.json's sha256. Only then each file
   is written to `<file>.fapart` (read and hashed again on the way), and when all are written they are renamed into
   place; `units-mods/MODS.json` merged as unpack does; and LAST the record `packs/<name>.json`: what unpack writes (the
   pack.json fields, `installed`, `files`) plus `pack_sha256`. A failure while writing removes this run's own `.fapart`
   files and is exit 5. Any check failing is exit 5 with nothing written.
7. Then this pack's own downloaded parts are removed from the work folder (unless `--keep-parts`); nothing else is ever
   deleted. One summary line per pack at the end.
Exit codes: 0 ok, 2 the list unreadable or wrong (or a name it does not hold), 3 a part failed, 4 no space, 5 a pack
failed its checks; a run stops at the first pack that fails (the ones before it stay installed). Two test hooks, by
environment: `PACKAGE_FETCH_RETRY_WAIT` (the first wait, seconds), `PACKAGE_TEST_FREE_BYTES` (the free space it sees).

`ui/tools/pack_server.py --folder <published folder> [--port 0] [--port-file f] [--log f]`: a test server (standard
library `http.server`) that binds 127.0.0.1 ONLY (any other `--bind` is refused); `--port 0` picks a free port and
prints it. It serves the folder's plain file names with `Range` (206 and `Content-Range`, 416 with `bytes */<size>`),
and on demand what goes wrong on real lines: `--redirect` (every file a 302 to `/_storage/<new token>?sig=...`, as
GitHub's storage host), `--no-range` (200 and the whole file), `--drop-after BYTES[:times]` (the connection closed
after BYTES of a body, the first `times` bodies of each file), `--corrupt NAME[:once|always]` (the byte in the middle
of that file flipped), `--slow KBPS`, `--status NAME=404|500|503[:times]`, and `--log` (one line per request: time,
method, path, Range header, status, bytes sent), from which the test proves what was asked.

THE TEST `ui/tools/test_publish_fetch.py --out <folder>` (a new subfolder each run, nothing deleted; packs of 0.3 to
5 MB made with `package.py pack`, parts of 1 MiB; 13 servers, all stopped by the test): 97 ok, 0 failed, 43 s. It
proves: a fetch at `--slow 2000` taking the time that pace needs; the list field by field and its parts byte for byte; "unchanged" without a rewrite; a clean fetch equal to
`unpack` file by file (size, sha256) and record; through 302s with relative part names (no 404); a dropped
connection resumed with `Range: bytes=300000-` and only the rest sent (the log), also through a redirect (the Range on
both hops); a server without Range (200, from zero); a part answering 503 twice (tried again) and 500 always (6
attempts, exit 3) and 404 (exit 3); a list 404 (exit 2); a corrupted part fetched once more from zero and then a clean
exit 3 with NOTHING HALF-INSTALLED, which means: every file under the install folder outside `packs/download/` as it
was (an older version of the pack stays whole, its record unchanged), no `.fapart` anywhere, the bad part's
`.partial` gone (the good parts stay; the next run reused `.001`); a part corrupted once (fetched again, installed);
a changed pack published into the same folder (rewritten, the other pack's parts untouched, the parts no longer
listed named and left) and fetched over the older version; `requires` installing the other pack first; the default
(not optional) choice and `--all`; "up to date" with only the list asked for; kept parts reused with nothing
downloaded; a whole `.partial` answered 416 and used; a list on disk with relative parts and with absolute urls; too
little space (exit 4, nothing downloaded); a pack with a wrong sha256 inside (exit 5, NOTHING written, not even the
right file before it); a pack with `maps/../escaped.txt` (exit 5, nothing written anywhere); 2147483648-byte parts
refused and 2147483647 taken; 1 KiB parts refused naming the count (1956 files); a pack named "Spaced Name" (parts
after its file); a pack file with a space refused; and a ZIP64 pack of 4.3 GB with entries past 4 GiB, one across the
part boundary at 4 GiB, installed across its 5 parts (sparse files: a few MB of disk).
THE REAL RUN (`--real <pack> --real-part-bytes 268435456`): the map pack `maps-setons_r.fapack` (1,207,720,106
bytes, 1334 files) published in 5 parts of 256 MiB in 7.3 s (166 MB/s, one pass); fetched through `--redirect` with
every part's first body cut at 100 MB: each part asked again with `Range: bytes=100000000-` on BOTH hops and answered
206 with the rest only (the bytes sent for the parts are exactly the pack's size); downloaded in 14.8 s (81.5 MB/s
through 127.0.0.1, of it 5 s the retries' waits), checked and installed in 15.6 s (two reads of the pack: the check,
then the write), 31.2 s in all; equal to `unpack` of the same pack in all 1334 files (size and sha256) and the record.
Not done or not proved: no real GitHub (nothing uploaded, nothing fetched from outside 127.0.0.1); https only by the
standard library's default (not tested); a pack replaced while the game holds its files open (a rename fails midway:
then it is half-installed; the installer should not install while the game runs); files a newer version of a pack
dropped are not removed (as unpack); `unpack` itself writes no `pack_sha256`, so a pack installed by `unpack` is
fetched once more; "up to date" trusts the record (it does not re-check the installed files: `verify` does).

## engine, 2026-11-28: the debugger's step A, "proof that a record replays", the ui side (GameFingerprint, batch 219)

Built by an Opus helper (the lead re-ran the tests and the proof on the real set, 2026-11-28 18:40) of the ui chat on the side worktree (detached at main 737747a4); not landed.
- WRITING. Every game that writes its replay (`<prefs folder>/replays/<profile>/LastGame.SCFAReplay`) writes your
  light fingerprint beside it as the replay's whole name + `.gfp`: `LastGame.SCFAReplay.gfp`. `Write(path, Options())`
  (your defaults) when the replay file opens (`OpenRecords`, also at the load's hand-over when the first beats run in
  the load); `Beat` after Start and after every beat, paused ones too, on the thread that ran that beat (the beats'
  thread, the loading thread or the frames' thread, the sim at rest; `ProofBeat`); `End` when the session ends, however
  it ends: leaving the game, a restart, the score screen's "watch this moment", and the program's end with a game on
  (`~GameSession`). A crash writes no end mark: the file then holds everything up to your last flush (10 ticks), and
  a cut record is not read (your `Compare`), so it compares "as far as it goes". A campaign operation writes no
  replay and no `.gfp`, as before. "Save Replay" (CopyCurrentReplay) copies the `.gfp` with the replay; deleting a
  replay in the game's dialog sends its `.gfp` to the recycle bin with it.
- THE SWITCH. Options > Interface, "Replay Proof", right under "Crash Reports", On by default, read at each launch
  (the next game): Off writes nothing and compares nothing. `MOHO64UI_NO_REPLAY_PROOF=1` the same for tests
  (docs/ui-switches.md). A game that writes LastGame anew without a proof removes the old `LastGame.SCFAReplay.gfp`
  (it is not that replay's any more).
- COMPARING. A replay played with `<replay>.gfp` beside it: `Compare(path)` at every start of the replay (its first,
  a jump back, the timeline's held rewind), `Beat` after every beat as above (a jump forward and `remaster_step` run
  every beat, so nothing is skipped). A jump back makes a NEW Compare object, so the comparison starts from the file's
  start and is never out of order; a parting already found in that replay stays the verdict across the restart
  (`kept`), as your batch 220 will do in one object (the place says so in a comment). The file is also read by the ui
  itself (your documented format) for what `Compare` does not give: its header's seed and armies against the session's
  (another game's file: "not a proof"), its last total's tick and its end mark ("compared up to m:ss" for a file cut
  short, never "differs").
- LUA. `moho64ui_ReplayProof("state")` (user/replay_timeline.cpp) -> `{mode = "off"|"writing"|"comparing"|"none", why,
  file, beat, kind = "none"|"same"|"parts", verdict = verdict().Text(), same = true|false|nil, ticksCompared,
  differsAt, every, kept, fileTicks, fileEnded, cut, other = "game"|"build", fileEvery/fileParts/fileBuckets/fileSlices,
  ticksMade, meanMs, worstMs}`; in the front end too (the game played last).
- THE TIMELINE. One quiet line under the bar's left side, inside its frame: "Proof: identical so far (beat 600)" in
  the bar's grey; "Proof: differs from beat 300 (0:30)" in the menu notices' amber; "Proof: identical, compared up to
  0:26" for a file cut short; "Proof: the record is of another game, not a proof" and "Proof: record from another
  build, not a proof" (it parts at its first or second total, the state Start left before any order: another build or
  other game files) in amber; "Proof: none (no record beside this replay)" in grey. Hover: your verdict's text.
- THE REPORT. Report a Problem puts `LastGame.SCFAReplay.gfp` into the zip beside the replay (as far as written: a
  running game's to its last second) and says so in the README; Open a Report writes it beside the opened replay
  (`reports/opened/<zip name>.SCFAReplay.gfp`; an older one of that name goes when the report has none), so the
  opened replay compares by itself.
- TESTS: `ui/tests/replay_proof.lua` (12 runs, 144 checks, all green on this build): a 60 s game writes the file (301
  totals, end mark); its replay identical at beat 200, after a 10-beat step, after a jump back to beat 100 (51 totals
  counted afresh), at its last beat; a copy whose total of tick 300 is flipped differs from beat 300 (amber; kept after
  a jump back); a copy cut inside a record after tick 260 is identical "compared up to 0:26"; a copy cut inside its
  header compares nothing (mode none, why); another seed's file beside it is "another game, not a proof"; a report
  made at 50 s holds the `.gfp` and its opened replay compares identical to tick 500; the option off and the switch
  write none (the earlier game's file removed); the Options row. Its runner is not a suite job yet.
- COST, measured 2026-11-28 16:49-16:54 (CPUs 16-31, MOHO64_THREADS=16, headless, the call itself timed around
  `Beat`; the engine's own lines agree): the suite's AI game on Seton's Clutch (session_ai.lua, 6,000 ticks) 0.030 ms a
  game tick on average (0.061 ms a total), the longest call 2.99 ms. The FAF 4v4 replay mp1_4v4_scmp009 (8 armies)
  played to tick 15,000 with MOHO64UI_REPLAY_PROOF_WRITE=1: 0.156 ms a tick on average over the whole, rising with the
  game: 0.065 ms a tick at ticks 1,450-2,900, 0.153 at 7,250-8,700, 0.296 at 13,050-14,500 (3.4 % of that stretch's
  8.8 ms beat), the longest call 13.1 ms; comparing costs about the same (0.182 a tick on average). So the late part of
  a big game is AT the 0.3 ms limit by 14,500 ticks and over the 1 % of the beat; the replay goes on to 18,600 ticks
  and was not measured there. Most of it is the units (0.149 ms a total) and the other entities (0.125). The knobs are
  the engine's (not tuned here). The proof on against off in wall time was within the runs' noise (the ON run was the
  faster one in every stretch), so the timed call is the figure.
- NOT DONE / for the engine: the header names no build, so "another build" is only inferred from a parting at the
  very start; a build stamp in the header (and `Compare` giving the header, the last tick and the end mark, so the ui
  need not read the file again) would make it exact. `Beat` writes the header only when its FIRST call falls on a
  multiple of `every` (the first call's `first` is spent before the `tick % every` return); every call site here
  gives it tick 0, so it does not bite today. No `Flush()`: a report made mid-game holds the file to its last flush.

### Changed the same evening with your batch 221 (main 716e724b): form 2, one object, the stamp, Flush, the warnings

Built by the same helper on the side worktree (main 716e724b); not landed. `ui/build_ui.py` takes `src/sim/describe.cpp`
by itself (it globs `src/sim/*.cpp`: 283 objects, the object is there); nothing changed in it.
- FORM 2. The ui's own reading of the file is gone: what the file says of itself is your `file()` (form, build, seed,
  armies, every, totals, lastTick, ended). ONE Compare object per replay opened: a jump back or a step back
  (Relaunch) keeps it, and your Beat goes through the file again; a parting found before stays (the ui's `kept` is now
  "a parting at a tick past where the replay stands": found in an earlier start), "same so far" is counted afresh (51
  totals again after a jump back to beat 100, as the test checks).
- ANOTHER BUILD, exactly: a form 2 file whose stamp is not this program's `BuildStamp()` reads "Proof: record from
  another build, not a proof", both stamps in the tooltip, `same` nil. A form 1 file (no stamp) is "an older build's
  record": compared and shown as any, with a note in the tooltip. Another game (seed or armies) as before. The old
  inference from a parting at the very start is gone.
- FLUSH. Report a Problem's copy of a running game's `.gfp` comes after `Flush()`: in `GameSession::FlushReplay`
  (what the report's `currentReplay` hook calls), on the frames' thread, after `WaitForWorker()`. Beats are started
  only from that thread, so no Beat writes the file while it is flushed (your Flush is an fflush of the same FILE).
- THE COST FIGURES are now yours, one source: `ticks()`, `seconds()`, `longestCall()` copied after each Beat under the
  ui's lock; `meanMs` = seconds / ticks, `worstMs` = longestCall, in `moho64ui_ReplayProof("state")` and in the session's
  end line ("the longest single call"). The state's table also gives `fileForm`, `fileBuild`, `ownBuild`, `older`
  (`fileParts`, `fileBuckets`, `fileSlices` are gone). `MOHO64UI_REPLAY_PROOF_WRITE` stays; `1+calls` / `calls` time
  every call around Beat and list them in `<gfp>.calls.txt` (the lab's measure: your class keeps only the longest).
- WARNINGS IN THE REPORT (the debugger's step D): `LogTallyKeep()` once at the program's start (main.cpp, right after
  the log opens); `LogTallyClear()` at each launch (a game, an operation, a replay opened) and at a played game's
  restart, not at a replay's jump back. The ui sets no tick itself: the loading's lines come at -1 (your clear sets it)
  and the sim's Tick says the rest. At a game's end its tally is kept (`GameSession::GameWarnings`), so that a report
  made afterwards at the menu does not count what the menu's own battle logs. The report's zip gets `warnings.txt`
  (every kind: the game's, most frequent first, with first and last as m:ss and tick; then the loading's, counted)
  and the README a block: at most 40 of the game's kinds, the loading's only counted ("9 kinds of notes while loading
  (blueprints and the like), listed in warnings.txt"). Report a Problem's box and Open a Report are unchanged.
- TESTS: `ui/tests/replay_proof.lua` 14 runs green (170 checks) plus the runner's check of the report's warnings (10).
  New: a FORM 1 file (a stored fixture: `_scratch\ui\wt-dbg-out\fixtures\form1\moho64_proof.SCFAReplay`, 6,290 bytes,
  and `moho64_proof.SCFAReplay.gfp`, 21,426 bytes: a 45 s game of seed 7 from the build of 2026-11-28 16:35; the class
  writes form 2 only) replays identical, the older build noted; the record's file with its stamp changed in a copy is
  "another build"; three failing sim callbacks given at ticks 460, 470 and 480 (`SimCallback({Func = 'Rebuild'})`
  without arguments: FAF's Rebuild indexes its nil `data`) stand in warnings.txt as "3 warning first 0:45 (tick 459)
  last 0:47 (tick 479) Error running sim lua callback function 'Rebuild':". The damaged and cut cases pass on form 2.
- COST, re-measured on form 2 (2026-11-28 18:32-18:40, CPUs 0-15, MOHO64_THREADS=16, the 4v4 replay mp1_4v4_scmp009
  played to its end, tick 18,584): WRITING 0.094 ms a game tick over the whole game, 0.20 ms a tick in its last stretch
  (17,400-18,584), the longest single call 1.26 ms (tick 12,992); the half's load 11 % before the start and 19 to 33 %
  while it ran (this run's own program in it). COMPARING 0.108 ms a tick over the whole, 0.27 in the last stretch, the
  longest call 3.66 ms (tick 13,010), 6 calls of 9,293 over 1.5 ms; taken while the half ran at 40 to 45 % and the
  other half at up to 98 % (other work of the lab), so its longest calls are not clean. Under the 0.3 ms a tick in
  both, over the whole game and late. The long calls now sit on the parts ticks (tick % 10), no longer on the other
  entities' (form 1's every 4th total).
- STILL OPEN (for the engine): Sim::Tick says its tick at the beat's START, so a script error from an order given
  between two beats (a callback) is counted at the beat before it (given at game tick 460, counted at 459). The
  timeline's moments scan (a second copy of the replay on a thread of its own) and the menu's battle run sims of
  their own: their lines are counted in the same tally and set its tick (the ui keeps a game's tally at its end for
  the menu's case; a replay's scan is not kept out).

## renderer, 2026-11-21: [surshadow] (render ffc7877c), "if you want it as a player option"

The row "Shadows of Trees Outside the Map" is in Options > Remastered > Sky & Light, after Soft Shadows:
`remaster_outside_shadows`, On by default (the trees outside the map cast real shadows, your `World::surroundTreeShadows`),
Off the picture as before; set in `WorldLooks`, in a running game too. In no preset; one switch, no levels (your
0.12 ms). The detail and the tests: docs/ui-options-layout.md, "Shadows of Trees Outside the Map". Nothing asked of you.

## Chris, 2026-11-27 / 28: the installer's second part, THE PACKAGING STEP ("small installer plus art packs")

Built by an Opus helper (the lead re-ran the tests and the proof on the real set, 2026-11-28 18:40), read and re-run by the lead (2026-11-28).
- `ui/build_ui.py --gui`: the program linked for the Windows GUI subsystem (no console window at a player's start;
  PE Subsystem 2). Only the link differs, so it shares a plain or `--lto` build's objects. Started from a shell it
  loses the usage and error lines on stderr and the log's echo; the `--log` file, the default log and the message
  boxes stay. The packaged build is `--lto --gui` (2 min 38 s; 14.6 MB).
- `ui/tools/package.py` (Python's standard library only), four subcommands:
  - `program --out <stage> --exe <exe> | --build [--shaders ..] [--dxc ..] [--faf ..]`: the folder a player gets
    before any art: `FA Remastered.exe`, `dxcompiler.dll` with `dxcompiler-LICENSE.txt` (the repository's
    `render/third_party/dxc/LICENSE-LLVM.txt`), `shaders_shipped/`, `data/` = `ui/data` AND the repository's
    `data/fixes` and `data/ai` (the simulation looks for `<program>/data/fixes/hook`, our AI for `<program>/data/ai`:
    without them a game does not start), `mods/` (it REFUSES to package unless `mods/m28-variant` holds M28AI's own
    LICENSE unchanged and a README that credits maudlin27, links the original repository and names CC BY-NC-SA 4.0),
    `LICENSE.txt` (ours, MIT), a README written by the script, and `manifest.json` (every file with size and sha256).
    226 MB with the shaders. Only git-tracked files of `data/` and `mods/` are taken.
  - `pack --kind maps|units|units-faf|units-mods --from <folder> --out <file>.fapack [--only ..]`: ONE zip, entries
    stored (compression comes later: `--deflate` exists, off), ZIP64, streamed; `pack.json` first, `pack-files.json`
    (every file's size and sha256) last; the files under the folder the installed program reads (`maps/<map>/...`,
    `units/<ID>/export/moho64/...`, ...). A maps pack takes only the map's own `.scmap` (old working copies are named
    in `left_out`); a unit with a HOLD file or without `export/moho64` is skipped.
  - `unpack --pack .. --into ..` (the reference for the installer: everything checked before anything is written,
    paths that leave the folder refused) and `verify --folder ..` (against manifest.json and `packs/*.json`).
- WHAT MAY NOT SHIP, and the script refuses it: the private faction (a folder or unit named mitsurugi, or listed
  under it in the visuals' `work_mods/MODS.json`; `visuals/work/MIS0401` is one, inside the main units folder), and
  the remastered units of other people's mods, 50 of which lie in `visuals/work` too: MODS.json marks every mod
  "NEVER ships - remasters are local only (Chris, 2026-11-01)". So the units pack of today is 217 folders, 24.5 GB
  (of it the shared ground 12.0 GB), and a `units-mods` pack of the lab's folder is refused. Changing that needs
  Chris's word.
- Measured: a SETONS_R maps pack 1.2 GB in 5 s (about 250 MB a second, the files probably in the system's cache);
  the full units pack by that about one to two minutes each way.
- The lab's `suite/installed.sh` now stages its folder WITH `package.py program` and unsets `MOHO64_FIXES_DIR` and
  `MOHO64_AI_DIR` for the staged starts (it had copied `ui/data` alone and passed only through those two): 7 + 9.
- Not done: the installer program itself (another helper's work, in progress), a game launched from a staged folder
  in a window, full-size packs, removing files a newer version of a pack dropped.

## Chris, 2026-11-28: the debugger's plan (idea 10), its step C, and the second head's rule

THE PLAN, decided with him and the engine (his words: "Go with your order, lab only first, AI reasons later. Also I
agree with his addition as well."; on the cost: seamless, always on, not felt): four steps, in the order A, C, B, D.
A. proof that a record replays the game (the engine's light per-tick fingerprint, `GameFingerprint`, kept beside the
replay while a game is played and compared when a report is opened: budget at most 1 % of the beat and 0.3 ms a
tick; the interface's side follows his landing). B. a unit inspector (his `DescribeUnit(id)` as data; a panel on a
debug key, for the lab first). C. step and open (below, built). D. a list of what happened (his events in the
replay's side file; a list on the replay timeline). The engine's addition: the lab's check that replays a report at
one thread and at all cores and compares. AI reasons are not in the plan; they come with the AI's tuning, for our
own AI only.

STEP C, built by an Opus helper, read and re-run by the lead:
- `remaster_step [n]` (1 to 600 beats; keys Ctrl-] = 1 and Ctrl-Shift-] = 10, free in FAF's three presets): in a
  PAUSED REPLAY the simulation runs exactly n beats and the replay stays paused. It is the replay timeline's own jump
  forward (`ReplayTimelineSource::Seek`), so its beats take the path every replay beat takes; a step asked while one
  runs goes on from that one's beat; elsewhere one console line says why not (`ui/user/replay_timeline.cpp`
  `StepCommand`; `ui/tests/replay_step.lua`, 7 + 33 checks).
- "Open a Report" on the main menu, right of "Report a Problem": lists the reports on the Desktop (name, date, the
  player's note; a report made outside a game says "no game in it"), and the one picked has its `LastGame.SCFAReplay`
  taken out into `<preferences>/reports/opened/` and played as a replay, which goes to 30 seconds before the game
  time of the asking by the timeline's jump and pauses there (`moho64ui_ReportFile("list" | "open" | "opened")` in
  `ui/user/report.cpp`, the zip read by the engine's `core/zip.h`; `ui/data/lua/reportopen.lua`;
  `ui/tests/report_open.lua` with the lab's `suite/report_open.sh`: 4 + 45 + 5 + 1). Only zips named
  `remaster_report_*.zip` in the Desktop folder; a script cannot name another place.
- Not proven: a real key press and mouse click (the tests call the actions), a report from another PC or another
  build (step A's verdict will say when the record parts).

THE SECOND HEAD'S RULE LIFTED (Chris: "Yes lift the rule"): a second head opens beside a windowed primary too
(docs/ui-dualscreen.md part 4).

ALSO: `ui/build_ui.py --lto` (the engine's recipe; an Opus helper's trial, 2026-11-28): links, the quick suite green
on it, six alternating runs of one game byte-identical in their fingerprints; a full build 189 s against 61 s, a
one-file rebuild 126 s against 2.7 s; the gain not measurable on the busy PC. Decided with the engine: an option, off
by default; the daily build plain; the PACKAGED build made with it.

## Chris, 2026-11-27: the ideas' numbers 3 and 7 ("1-4 yes that works for me ... 6-9 all of those work")

**3. "Report a Problem" holds a picture of that moment.** In a window the question's script asks the host for the
window's next shown frame BEFORE its box comes up (`moho64ui_ReportPicture("take" | "state" | "drop")`,
`UserState::Config::captureWindow`, `GameSession::CaptureWindowInto`: the renderer's read-back of the shown frame, the
one `--window-capture` uses); the box follows one or two frames later, so it is not in the picture. The report
written holds it as `screenshot.jpg` and its README and the box that names the file say so; a question called off
forgets its picture; the console's `remaster_report` and the automatic reports take none.
- A JPEG of quality 90 without colour subsampling, written in `ui/user/report.cpp` (`JpegOf`: the tree holds no JPEG
  writer and none was brought in). Measured on a game's picture at 1920x1080: 1.0 MB in 67 ms, against 4.2 MB packed
  without loss (PNG, 160 ms), which would be about 16 MB at 3840x2160. Whole at the window's size while that is at
  most 6 MB, else halved (`MOHO64UI_REPORT_PICTURE_MAX` for tests). The game's own picture only: nothing else of the
  screen can be in it.
- Tests: `ui/tests/report_picture.lua` in a live window (the lab's `suite/window_checks.sh`, check `wc_report`: a game
  and the main menu, 19 checks each, then the zips read with an independent decoder, 22 checks); a run without a
  window takes no picture and is `report_ask`'s as before.

**7. The loading screen names the step of the load.** Under the game's tip: "Loading (2 of 5): setting up the
battlefield". The steps are the loading thread's own (`GameSession::LoadStep`, `moho64ui_LoadStep()`): 1 the rules
read, 2 the simulation started, 3 the interface's state made, 4 the game's first beats, 5 the map's picture made
ready. Each step goes into the log with the load's seconds ("moho64ui: the loading screen says: Loading (3 of 5):
preparing the interface (2.1 s into the load)"), so a report shows which step a long load stood in. The line for
graphics being prepared (ui REQUESTS 58) is one row lower now. Hook `lua/ui/game/gamemain.lua`; tests
`ui/tests/load_line.lua` (18 checks) and `wc_report`'s read of the log.

**1. The first start recommends, and changes nothing by itself** ("make sure it starts on ultra for everyone but
recommends lower settings if their pc is too weak"). Every look still starts at its highest on every PC. Once per
profile, on the main menu, `data/lua/firstadvice.lua` asks the renderer's `SuggestedPreset` (by the card's memory and
ray tracing: `moho64ui_SuggestedPreset`); where that is LOWER than what is set, a box names the card and what is
recommended (only what would change) with two buttons: "Use recommended" puts the Remastered Preset, Texture Detail
and Shadow Fidelity in as the Options' OK would, "Keep my settings" (or Escape, or a click beside it) changes nothing.
Nothing is ever raised; a Custom preset is left alone; the profile's `remaster_first_start_advice = 1` then keeps the
box from coming again. A menu without its live background has no device to ask: then the measured check in the
first game (the hook of gamemain.lua, 2026-10-18: by speed, a question, Ray Tracing first) is the only one, as before;
both stay. The Options' graphics-memory strip keeps showing the recommendation with its own button. Test
`ui/tests/firstadvice.lua`.

**4. The main menu names the build and what is new.** Bottom right, level with "Report a Problem": "FA Remastered,
build of 27 November 2026  -  What's new", with "(new)" and in white while the list holds an entry this profile has
not opened. The date is the commit's the program was built from (`ui/build_ui.py` stamps `kBuildDate` beside
`kBuildCommit`; `moho64ui_Build()`). A click opens a box with the three newest entries of `data/lua/whatsnew.lua`: a
list kept by hand, an entry a day that changed what a player sees or feels, in a player's words. THE LIST IS THE
INTERFACE TRACK'S TO KEEP at each landing that changes something a player notices (the other tracks' changes too, from
their messages). Test `ui/tests/whatsnew.lua`.

**2. A stutter's details are in the log by default.** A live window has logged its long frames since October, but
by default only those over 100 ms and without the names of what ran long (that needed `MOHO64UI_LONG_FRAMES`, which
Chris's launchers set to 33; a player who starts the program without a launcher had the bare lines). Now a live window
with the variable NOT set logs every frame over 33 ms with its parts, the card's time, the engine functions the
scripts called that ran long and the control whose Draw took longest (`LongFrameDetail`, `SetLiveWindowRun`), still at
most 30 lines a minute with the rest counted in one line. So a report from any player holds what a stutter was made
of. The variable still sets another threshold (and lifts the limit), `=0` or `=off` turns it off.
- MEASURED FIRST (the timing wraps every engine function the scripts call, so it was held back until now): the
  suite's job `scale` (5,000 units; build cd1a7e69; CPUs 0-15; two runs each way). A paused frame with nothing
  selected: 0.57 and 0.67 ms without, 0.81 and 0.63 ms with (`MOHO64UI_BINDING_PROFILE=1`), 0.66 ms with the whole
  detail (`MOHO64UI_LONG_FRAMES=50`); all selected, over idle: 0.59 / 0.61 against 0.49 / 0.80; the interface's share
  of a beat 3.6 / 3.9 against 3.6 / 3.5 ms. No difference outside the runs' own spread. The one cost seen: selecting
  all 5,000 units at once, 42.3 / 42.5 ms without, 49.2 / 52.0 / 49.2 ms with: about 70 ns for each engine function
  called, in the one moment that calls a hundred thousand of them. (A fourth run with the detail fell into the start
  of the engine's gate on the other cores and is left out: its draw time doubled with nothing selected.)
- Seen in a live window without the variable (`wc_report` on the side build): "frames longer than 33.0 ms are logged
  with what ran long in them (a live window's default ...)", and a 52 ms frame of a game's third second with its
  names (a model made ahead 4.3 ms, CMauiText:SetText 1.9 ms, ...).

**9. The settings to and from a file.** Options > Interface, at the tab's end under our header: "Save Settings: To
Desktop..." and "Load Settings: From Desktop..." (`data/lua/settingsfile.lua`; the rows in
`data/hook/lua/options/options.lua`, buttons as "Import from FAF..."). Save writes the options AS THE DIALOG SHOWS
THEM NOW as plain text onto the Desktop (`FA_Remastered_settings_<date>_<time>.txt`: a `name = value` line an option,
150 of them today, under the tab's name as a note, CR LF so that Notepad reads it). Load lists the settings files on
the Desktop, newest first; the one clicked is read and its values go INTO THE DIALOG (its working set and the rows
shown: `RemasterWorkingSet` in the dialog's hook), so nothing is kept until the dialog's own Apply or OK, and its
Cancel leaves everything.
- A file is data, never run: each line is read by a pattern; a key that is no option of this build is left out, a
  value its option cannot take is left out (not one of its states, outside a slider's range), and the box counts
  both. Not written and not read: the screen's resolution (`primary_adapter`, `secondary_adapter`: a PC's, and a
  wrong one could leave a black screen), this program's notes of what a profile was shown, and the key bindings
  (they are not options; FAF's import stays the way to carry those).
- The host keeps the place (`moho64ui_SettingsFile` in `ui/user/report.cpp`: "write", "list", "read"): only files
  named `FA_Remastered_settings*.txt` in the Desktop folder (in tests `MOHO64UI_REPORT_FOLDER`), 256 KB at most; a
  script cannot name another path.
- Tests: `ui/tests/settingsfile.lua` with the lab's `suite/settingsfile.sh` (a Desktop of the test's and a planted
  file: 31 checks, and 7 on the file written).
- Also: `MOHO64UI_BUILD_DATE` (a test switch) says another build date to `moho64ui_Build()`, so that the stored
  pictures of the main menu, whose line names the date, hold from day to day (`suite/pictures.sh` sets it).

**8. The mods manager says whose version of a shared unit is used.** Where two mods define the same unit, Chris's
fix mod keeps the stronger or newer one (his rule of 2026-11-06); the engine put the picks into the fix mod as data
(`duplicates.lua`, his answer to ui request 63). `data/lua/modduplicates.lua` reads every such file among the mods
(in an empty environment, as data), and the hook `data/hook/lua/ui/lobby/ModsManager.lua` gives the row of each of
the two mods a few amber words on its name line ("18 units shared with Wyvern Battle Pack") and, in the row's
tooltip, the whole note under the mod's description: "FA Remastered: 18 units of this mod are also in <the other>.
With both mods on, one version of each is used, the stronger or newer one: - 8 from this mod: ... - 10 from <the
other>: ...", a renamed unit and a unit that is always left out said as such. The row's own description stays the
mod's (the first version, landed the same evening as 85357a7a, put the note into it and the row, made for three
lines, ran over the row below: seen in the picture of the real manager, corrected within the hour). The
row is made. Without a fix mod that carries the file nothing is said. Nothing of the mods or the fix is in the
repository. Test `ui/tests/modduplicates.lua` with the lab's `suite/modduplicates.sh` (a PLANTED fix mod with made-up
picks, a broken file, a file without a list: 15 checks); seen on the real manager with the lab's own fix mod (18
picks, two rows).

**5, its first part: THE INSTALLED COPY** (Chris, 2026-11-27: "Go ahead with the installer, small installer plus art
packs"). A program started with NO `--init` that finds `install.cfg` beside itself is a player's start
(`ui/app/main.cpp`, `installed`):
- the init file is the PLAYER'S OWN `<faf>/bin/init_faf.lua` (`faf` from install.cfg, else C:/ProgramData/FAForever),
  as it is: it mounts FAF's game data, the game's own archives (FAF's `fa_path.lua` names the game's folder) and the
  player's maps and mods from where they lie. Nothing of them is copied into our folder or shipped. (The lab's own
  init file is that same file with five lab changes: read and compared 2026-11-27.)
- FAF's init file empties the ORIGINAL GAME'S shader cache under LOCAL_APPDATA at every start (its rule for its own
  program). For the init file alone LOCAL_APPDATA is answered with a folder of ours
  (`<LOCAL_APPDATA>/FA Remastered/faf-init`), so a start of ours deletes nothing of the original's: checked from
  outside, the cache's file list is the same after a start as before.
- a window as `--window` (not with `--frames`: a test's run), no console echo; our art from beside the program where
  the art packs will put it (`maps/`, `units/`, `units-faf/`, `units-mods/`, each only when there); the settings,
  logs and replays where a live window keeps them anyway (`<LOCAL_APPDATA>/FA Remastered/`).
- FAF missing: a message box says what to do (install FAF, start it once), exit code 3 (`MOHO64UI_NO_BOX=1`: the log
  only, for tests).
- FAF IS NEEDED: the scripts our hooks sit on are FAF's. Plain Forged Alliance without FAF is not supported.
- Tests: `ui/tests/installed.lua` with the lab's `suite/installed.sh` (a staged folder outside the worktree, the PC's
  own FAF: 7 checks inside, 7 from outside: the log, the folder of ours, the cache untouched, a wrong FAF folder, no
  install.cfg). Seen in a live window: the main menu with the flight over stock Seton's (no art pack in the folder).
- NOT BUILT YET: the installer program itself, the packaging step, the art packs' format, a program without a
  console window (the link's subsystem), shortcuts, the uninstall.

## Chris, 2026-11-20: the debugger's next steps ("I'll let you decide what is the best as in most convenient and gets us the best info")

Two things, both built on the report of 15 to 18 November (`ui/user/report.cpp`: the zip with the logs, the game's
record, the preferences, a crash's dump masked).

**1. "Report a Problem", a report by hand** (for what is no crash and no freeze: something looked or played wrong).
- Three ways in: the key Ctrl-F1 (key action `remaster_report_ask`, free in FAF's three presets; it can be bound
  elsewhere), the row "Report a Problem" in the game's menu (before the rows that leave the game, in all four kinds of
  the menu: a game one plays, a replay, a network game, FAF's), and a line bottom left on the main menu that names the
  key.
- It asks one line, "what happened?" (300 characters, may stay empty; Escape, Cancel or a click beside it writes
  nothing), then writes the report's zip ONTO THE DESKTOP (the reports folder where the system names no Desktop) and a
  box says where. Nothing is sent anywhere.
- The note in the zip's README is the line typed and, in a game, `[asked at game time m:ss]`: the moment the question
  came up, not the moment of Enter, so that whoever replays the game's record knows where to look.
- Made of FAF's own controls (its input dialog and QuickDialog); `ui/data/lua/report.lua` (Ask, Write, KeyText),
  hooks `lua/ui/game/tabs.lua` (new) and `lua/ui/menus/main.lua`, `moho64ui_Report(note, onDesktop)`.
- Two things read on the way: FAF's popup takes its escape handler off the stack twice when Escape closes it (once is
  taken here), and Escape typed into a line goes to the line, not to the escape handlers (it cancels here).
- Tests: `ui/tests/report_ask.lua` (a game: the row in the menu as built, the click, the line typed, the zip, the time
  of the asking, the key, Escape, the game's own Escape after it, an empty line; the front end: the line, a click, a
  report with no game) and the lab's `suite/report_ask.sh`, which reads the zips (33 + 13 + 17 checks).

**2. A dump of the program when it FREEZES.** The freeze watch (18 November) said in the log THAT the main loop stood
and in which part; now it also says WHERE.
- When the main loop has stood for ten seconds (twice the watch's time), the log keeper's thread starts this same
  program once more in a small mode, `moho64ui --dump-of <process> <main thread>`, which writes from OUTSIDE a small
  memory dump of the standing run (the engine's crash dump's kind, 0x1000: every thread's stack and registers, no heap)
  beside the log (`<log>.freeze.dmp`), and every thread's frames as places in the image. The keeper writes those
  frames into the log: `moho64ui: freeze: thread 1234 (the main loop) frame 3 +0x72df4e` (what
  `llvm-symbolizer --obj=moho64ui.exe --relative-address` takes, as a crash's frames).
- From outside, because a program that stands may stand with a lock held that a dump written by itself would wait for.
  No second program runs while the game runs: it is started at the freeze and ends when the dump is written (0.5 to
  0.6 s measured, 60 to 65 KB for a main menu). Once a time without frames, at most three a run. The small mode dumps
  only a run of this same program file.
- The next start's automatic report takes the dump in as `dump_freeze_before.dmp`, a report made later in the same
  run (the freeze passed) as `dump_freeze_now.dmp`, both masked as a crash's dump.
- `MOHO64UI_FREEZE_DUMP=0` is the way before (the watch's lines only). Windows only; elsewhere the lines stay.
- `ui/user/freeze_dump.h/.cpp`, the keeper's part in `ui/user/events.cpp`, the mode's entry at the top of `main`.
  Nothing of the engine's `core/crash.cpp` is changed or copied.
- Tests: the lab's `suite/freeze_dump.sh` (a menu that sleeps for good and is ended by force: the dump, its text, the
  frames in the log, and the main loop's own frame looked up with the build's .pdb is `moho::ui::NoteFrame`, the
  test's sleep; the start after it: the zip holds the dump, the same size, the user's folder nowhere; a sleep of 13 s
  that passes and a report by hand; the switch off): 27 + 6 + 1 checks.

**2b. The beats' part of the watch (asked by the engine the same day: "a beat that does not come back is the freeze I
most want a dump of", an endless loop in a task or a script).** In a window the beats run on a thread of their own,
so the frames go on while a beat hangs and the frames' watch sees nothing.
- Whoever runs a beat says so for the length of the call (`ui::BeatScope` round every `Tick` in `game_session.cpp`
  and `menu_flight.cpp`: three atomic stores a beat). When one beat has run for ten seconds the keeper writes
  `warning: moho64ui: freeze: the simulation's beat 1234 has not finished for 10 s (frames go on)` and has the same
  dump written, the beat's thread named and first in the frames (`thread N (the simulation's beat) frame 0 ...`, 40 of
  its frames); when the beat comes back after all: `the simulation's beat 1234 finished after all, 12.3 s after it
  began`. Where both watches see the same standing (the beats on the main loop's thread, or the main loop waiting for
  the beat) ONE dump is written. A report's README shows these lines at a glance.
- The line names the stage of the beat that began last (the engine's `moho::g_beatStage`, `core/trace.h`, his batch
  187): `... has not finished for 10 s (frames go on; the stage that began last: weapons)`; while a game loads, his
  "load: ..." names.
- Tests (`suite/freeze_dump.sh`, cases "beat" and "ahead", `MOHO64UI_BEAT_FREEZE_TEST=<beat>:<seconds>`): a game
  whose beat 30 sleeps 14 s, and the same with the first beats on the loading thread (the beat's thread is another
  one, named and first; the main loop's after it); the beat's own frame looked up is `ui::BeatScope`, the test's
  sleep; 46 checks with the freeze's. NOT PROVEN: the wording "frames go on", which needs a window (without one the
  main loop waits for the loading thread, so both cases read "no frames either").
- First real finding of the dump, in the suite's own runs: the device-lost jobs stand over 20 s on the main loop with
  the frames in `dxcompiler.dll` (the shaders compiled again after the device is lost, on the main thread).

**2c. A first start at work is not a freeze (ui/REQUESTS.md 58; the renderer's [firststart], render 250bd4fd).** The
dump's first finding was the first start with no compiled shaders stored: a minute and more without a frame while
DXC compiles inside the first frames (the renderer measured 192 s to a moving picture against 23 s with a filled
cache, and 18.5 s with the compiled shaders shipped).
- `--shipped-shaders <folder>`, else the folder `shaders_shipped` beside the program when there is one, is handed to
  `WorldPicture::SetShippedShaderCache` once at the start (read where the player's own cache has none, never
  written); the log says which, or "none". The folder's content is the renderer's (his "shader tour"); an installer
  lays it down.
- The freeze watch asks `WorldPicture::ShaderWork` (through `ui::SetShaderWorkProbe`, so that the program without the
  world's picture needs nothing of it): while shaders are being compiled its lines end "; shaders are being compiled:
  14 since the frame began, 1 at work" and NO dump is written; a dump comes at a later look that finds nothing compiled
  since the look before. A run ended by the player inside such a time is reported at the next start as "The game was
  closed while it was compiling shaders the last time it ran (a first start after an install or a new build can stand
  for minutes, once)", not as a freeze; the report is written all the same.
- The main menu shows "Preparing graphics (once after an install or a new build): N shaders so far" above "Report a
  Problem" while the count moves (`moho64ui_ShaderWork()`), and takes it away four seconds after the last one.
  NOT BUILT: the same line on a game's loading screen (the picture stands inside the long frames, so a line there
  would only show between them; the renderer's next step moves that work behind the loading screen).
- Tests: `suite/freeze_dump.sh`, case "shaders" (`MOHO64UI_SHADER_WORK_TEST=1`: the watch's lines, no dump, the next
  start's sentence, the menu's line): 48 file checks + 8. With real shaders it is the renderer's proof and Chris's
  next start after a new build.

**Found on the way, fixed 38b07a69:** the report's masking read a dump's stacks only; a copy of the environment block
made with the wide registers leaves the block's last pieces in a thread's SAVED REGISTERS, which a dump holds too
(the report's own test caught "WINDIR=C:" there at a landing). The masking reads the registers now.

## Chris, 2026-11-20: "Yes add the option for contrails" (the renderer's [contrailvapour], render 74a8c0c7)

The row "Vapour Contrails" is in Options > Remastered > Effects & Battle, after Shell Tracers: `remaster_contrail_vapour`,
On by default (the look since that render: a contrail as pale vapour lit by the sun or the moon), Off the earlier
bright trail; it sets `World::ribbons.contrailVapour` in `WorldLooks`, in a running game too. In no preset. The
detail and the tests: docs/ui-options-layout.md, "Vapour Contrails". Nothing is asked of the renderer.

## renderer, request 79 (render/REQUESTS.md): the renderer's lines into the game's log; the interface's part (1) (2026-11-14)

- (1) BUILT: `main.cpp` installs `WorldPicture::SetLogSink` right after the log is opened, before the shader compiler's
  check and before any picture: each line goes to `Logf` as `render: <line>` at the level given (0 debug, 1 info, 2
  warning, 3 error); `Logf` takes the log's lock, so the sink is safe from your threads. `render::LogFlush()` at the
  program's end. `log_print.h` is included with `RENDER_LOG_PRINT_NO_MACROS` (no header of yours that the interface
  includes pulls in the macros: checked). Before a crash report: the engine's `CrashSetBeforeReport` (his batch
  168) gets `render::LogFlush` when it is in main.
- Check: the lab's `suite/render_log.sh` (suite job `render_log`): a short game; the log has "info: render: card:",
  at least three renderer lines, the program's stdout and stderr hold no raw renderer print. On the build without
  the sink it is red (no card line, 34 raw prints on stdout); with it green. A game on stock Seton's (60 + 240
  frames) wrote 34 renderer lines, all at info. The full suite's strict reading names any warning left.
- (2) and (3) change what a player gets by default (the long-frame lines on by default; SuggestedPreset as the first
  start's starting point): PARKED for the Fable lead's check after the reset unless Chris says yes in his own words.
  (4) the suite job with `SetCardImitation`: not built yet.
- Seen in the card's report: the adapter line reads "render: card: card: NVIDIA ..." (your report's own "card:" after
  the print's "card:"): cosmetic, yours if you want it.

## renderer, request 78 (render/REQUESTS.md): Head Lamp Colour as a player option; and his answer to ui 54 used (2026-11-14)

- The row "Head Lamp Colour" is in Options > Remastered > Units & Readability, after Unit Glow Colour:
  `remaster_head_lamp_colour`, White / Faction colour / Team colour = `World::headLampColour` 0 / 1 / 2, Team by
  default (Chris: "follow the color of your team color is best"); console `remaster_head_lamp_colour
  white|faction|team`. In no preset. docs/ui-options-layout.md 7.
- The row "Allies' Pause Marks" (`remaster_allies_pause_marks`, on by default = the original's way) sets your
  `WorldPicture::SetAlliesPauseMarks`, at a picture's start and on every change.

## Chris's test of 2026-11-13 (the engine's split, `_scratch\engine\TEST_RESULTS_2026-11-13.md`): the interface's part (2026-11-14)

His build was cb9caa01; his words are in the verdicts file, the causes below were read from his logs
(`_scratch\bigtest\game_prev.log`, `game.log`) and from the code.

| His finding | Cause | What was done |
|---|---|---|
| FAIL "The menu has a background at once": "its frozen ... only runs our new make briefly before switching to old background" | The switch: the flight's cost check (`FlightCost`) had a limit of 12 ms of the card a frame, a guess; his card takes 17.6 ms at 4K (16.2 in a window), and since the fix of 2026-11-11 the check always comes. The "frozen": the kept picture shown until the flight is live (33.7 s at the first start after a new build, 6.6 s at the second) | The limit is 33.3 ms (under 30 frames a second): `ui/app/flight_cost.h`, `docs/ui-menuflight.md` section 12. The first start's wait and a 4.3 s frame as the flight comes in: reported to the renderer with the numbers (ui/REQUESTS.md 55) |
| FAIL the photo key: "Game freezes for a second" | The renderer shows the world as it was while a photo is made; `remaster_photo` asked for twice the view's size and left the supersampling to the renderer: ten frames of 75 to 146 ms, 0.93 s (his log, frames 546548-546557). The change of 2026-11-13 had only moved the second from one frame to ten | The key's photo is the view's own size, drawn once: 9 frames in 0.15 to 0.45 s at 4K against 0.42 to 1.33 s, a third in each series (measured, docs/ui-benchmarks.md "The photo key"). Asking only for no supersampling changed nothing (at 7680x4320 the renderer draws once anyway): found by the measure. `remaster_photo fine` gives the photo of twice the size as before; each photo's cost is in the log. Since the renderer's `settleFrames` (his answer to ui 56) the key's photo takes 3 frames, 0.12 to 0.17 s in the same measure |
| "it says cancelled brush stroke" (a camera drag with a second button) | FAF's own text: its map painting (`lua/ui/game/painting/PaintingBrush.lua` OnCancel, called when a dragger is cancelled); his right-button drag was a brush stroke | nothing |
| "now there is a perma attack marker" (after the rally point row) | His log: a right press with Shift and Alt on a selected factory (`RULEUCC_Move +Shift +Alt`): an attack-move point in the factory's rally route, which stays as rally points do. The order's feedback mark went (the log shows it) | nothing |
| "yellow icon that shows where the units are docking doesn't appear" (air staging) | Ours, probed 2026-11-14: the Dock order (the order panel's button, `IssueDockCommand`) draws FAF's yellow line (ddffff00) and `repair_btn_up` mark to the platform while Shift is held; a right click on the platform is `TransportLoadUnits` (the original's 0x820e01): line dd654bc2, mark `load_btn_up`. His click was a right click, on an ally's platform | He answered (2026-11-14): the icon that flashes briefly at every platform the aircraft are sent to when the Dock button is pressed, without Shift. That is the script's order feedback (FAF's commandmode.OnCommandIssued: its default blips for a Dock, which has no mesh of its own): `IssueDockCommand` did not tell the script of its orders. It does now (`ui/user/user_units.cpp`; `ui/tests/dock.lua` checks the flash at the platform) |
| picture "I don't think I should be able to see what allies pause" | The original's: its icon pass marks a paused unit when the focus army IsAlly of the unit's army (0x85bd99, re-read). It draws the mark centred on the unit's icon place (RenderUnitIcon 0x85d9a0: one centre for the icon's quad and the pause picture's); ours floated above the unit | Chris: "make it an option and have it stick closer to the unit": ui/REQUESTS.md 54 to the renderer (the place; a switch for allies' units); the option's row is the interface's |
| his notes were cut at about 200 characters | the note line's limit (`retest.lua`) | 2000; `ui/tests/retest.lua` types a note of 599 characters |
| spawned units of his defeated army took no orders ("that should be allowed") | the original's simulation refuses every order for an army out of the game (Sim::OkayToMessWith 0x747320) | the next entry |

Also found in his logs: the re-test list's Where cells put some three hundred warning lines at the head of every log
(each word that is no screen's name); now one line (`ui/user/retest.cpp`).

## engine, by message 2026-11-13 20:3x and 2026-11-14 05:48: the game option RemasterOrdersAfterDefeat (his batch 164) (2026-11-14)

The engine: `Options.RemasterOrdersAfterDefeat = "on"` in the launch's scenario info (as RemasterSimOrder travels)
lets the simulation take orders for the units of an army that is out of the game, while cheats are on; anything else,
or missing, is the original's refusal. `MOHO64_ORDERS_AFTER_DEFEAT=1` forces it for a test (0 forces it off).

The interface's half: `StampOrdersAfterDefeat` (`ui/app/game_session.cpp`) writes the option into the options of
every launch (the lobby's, and a single player's launch info) that says `CheatsEnabled = "true"` and has not set it
already. No row in the lobby: cheats on is the player's choice of a sandbox. The option is in the record, so a replay
plays as the game went. No notice "this army is defeated" was added: without cheats a player cannot take a defeated
army again, with cheats its units obey (agreed with the engine).

Test: `ui/tests/orders_defeated.lua` (the suite's job `orders_defeated`): the skirmish lobby with cheats on and two
AIs, each for itself; in the game the option is in the scenario's options; the player's commander is destroyed, the
army is out of the game; three tanks made for it by the cheat callback; the army taken again by the console's
SetFocusArmy; a right click sends the tanks off and they go. `ui/tests/simorder.lua`'s lobby game checks that the
option is there exactly where cheats are on.

## engine, by message 2026-11-11 17:1x: the suite with MOHO64_FREE_DEAD=3 and MOHO64_DEAD_TRAP=1 (batch 149's levels 2 and 3): NO FAULT

The whole suite on main 219749db (the engine's 82ca72c5 and the renderer's a059f6de in it), run 18:40 to 19:56 on
2026-11-11 with `MOHO64_FREE_DEAD=3` and `MOHO64_DEAD_TRAP=1` in the environment, three programs at a time, a side
build of that commit (`%TEMP%\ui-b1110\build3`), output `%TEMP%\ui-land-out\free3` (the log `free3.log` beside it):

- **131 jobs, 189 test runs, 0 not green.** No run ended without its result line (a read of a deleted object would
  have been an access violation: a run with no result). The stricter second reading (`strict.sh`): 176 logs, no
  FAIL line, no failed result, no script error beyond the allowed ones; its one red was a floor missing for a job
  added the same day (bindings_count), no fault of the run.
- **The switches reached the runs:** 173 of the 176 logs carry the program's line "switches set in the environment:
  ... MOHO64_DEAD_TRAP=1 ... MOHO64_FREE_DEAD=3" (the three without are options_wrong's refusals, which end before
  anything is made); the 120 logs of runs with a simulation carry yours, "dead shells and ended tasks, props, motors
  and every other entity that is no unit are deleted during the game (level 3 ...); MOHO64_DEAD_TRAP: a deleted
  object's pages are taken away".
- **What it covers on the interface's side:** every game test of the suite (the game test at 1080p and 4K, orders
  of every kind incl. reclaim of a wreck and a tree, transports, the three device-loss game cases, replays played
  and jumped in, a defeat, a draw, a victory, the menu's flight and its hand-over to a game, the campaign's first
  operation), with the interface reading props, units, shields and blips every frame from its copies.
- **Not in it:** the network runs (out of a plain full run since the same day: SUITE_NET=1), live windows.

## renderer, request 75 (render/REQUESTS.md): Cloud Layout's third value, Varied (2026-11-11)

Built. Options > Remastered > Sky & Light > Cloud Layout: Even (0), Mixed (1, the default, untouched), **Varied (2)**:
`World::clouds.mix = 2`. The program's switch is `LookSettings::cloudLayout` (0 / 1 / 2; was the on/off `cloudMix`),
set in `ApplyLooks` (`ui/app/game_session.cpp`); the console takes `remaster_cloud_layout 0|1|2` or
`even|mixed|varied` (and `on` as before: Mixed). No preset level sets Varied: with it chosen the Remastered Preset
reads Custom. `moho64ui_Looks().cloudLayout` for the tests (`cloudMix` stays: any but Even);
`ui/tests/lobby.lua` checks the three choices, the default and that each reaches the program.

## renderer, request 71 B (render/REQUESTS.md): a lost graphics device is recovered by the program (2026-11-11)

Built: `GameSession::ServeDevice` (`ui/app/game_session.h` has the whole account, the code is after `PresentToWindow`
in `game_session.cpp`), `Backdrop::LetGoOfLostDevice` / `RecoverDevice` for the menu background's own picture.

1. **Asked once a frame, between two frames, on the thread that draws.** In `PresentToWindow` after the frame is
   shown (all three `DrawToWindow`), and in the host's loop for the pictures read back (no window, `--gdi`, a window
   whose picture would not open). While nothing is lost: one `DeviceLost()` call and one flag read. The reason
   (`DeviceLostReason`) is logged once.
2. **Every picture lets go first, then each is made anew.** The program's pictures: the window's (the frames' thread:
   menus, the flight, every game, the second window and the extra views are all this one picture), a game's own (the
   frames' thread; only where the window's picture is not), the menu background's own (its own thread; the read-back
   way only). As the program is today at most one of them lives at a time, but all three are handled together:
   `LetGoOfLostDevice` on each on its own thread (the background's is asked from the frames' thread and waited for),
   then `RecoverDevice` on each.
3. **Afterwards, as after `SwapMap`:** on a game's world the sky and the map's edge (`SkyOnWorld`) and the player's
   looks with the Photographic Look's grade (given otherwise only when it changes); on a menu's world the evening
   (`Backdrop::Dress`) and under the flight the edge and its thinner air; the interface's layer and the second
   window's layer whole with the next frame; the card's picture over the window (`SetBackdrop`) given again; a photo
   that was being made is told to the photo mode as one that could not be made (your `PhotoProgress` goes back to 0
   with nothing handed over, on which it would have waited for ever). NOT again: `GameStarted`, `Beat`, the picture's
   own settings, selection, ranges, order lines. A map opening behind: left to you (point 5); begun here only if
   `LastRecoverNumbers().loadBegunAgain` says you did not.
4. **Meanwhile and on failure.** The window's title reads "FA Remastered: the graphics device was lost, restoring the
   picture" for the time of the calls (a full screen has no title bar: the taskbar's text only). `DeviceLost()` still
   true: five rounds, two seconds apart (our numbers, INFERRED), then the program closes in order with one sentence
   (the log; a message box in a window; exit code 1); the same at once when the device is there but the map could not
   be opened again. The log has each picture's `RecoverNumbers`.
5. **Checks.** `moho64ui_RecoverDevice("check" | "lose" | "fail")` runs exactly this at the next frame boundary (the
   device not lost; really lost by your `LoseDeviceForTest`, only in a run with the new `--shader-cache <folder>`,
   which is `SetShaderCache` on every picture; a recovery that finds no device, played through to the close);
   `moho64ui_DeviceState()` says what happened and what the world's switches are; `ui/tests/device_lost.lua` (its
   window branches, for a live window, are written and not run).

Tested without a window only: a game's own picture and the menu background's own picture on its thread, each with a
check, a second right after, and a real loss by `RemoveDevice` (noticed at Present / "allocating a frame upload
page"; each picture back after 4 to 7 s at 1080p on stock Seton's and SETONS_R on a quiet PC, up to 19 s beside a
build); the photo dropped and the next one made; the close.
IN A LIVE WINDOW (2026-11-11 06:53-07:06, 1920x1080, Chris's screen, the run's own shader folder): the window's
picture came back each time with the interface over it and the game going on. A game: four recoveries of a device
not lost (9.4, 5.9, 5.1 and 6.9 s from the frame that asked: the device 0.35 s, the map 4.5 to 5.9 s, 5470 props'
states carried over), then a REAL loss (`LoseDeviceForTest`: 0x887a0005, noticed at Present) and its recovery:
`device_lost.lua -- /devicecase lose`, 49 checks, 0 failed; tick 81 before the first recovery, 122 two seconds after
it, so `Beat` on the beats' thread while `RecoverDevice` ran on the frames' thread held. The menu with the flight:
two recoveries (11.9 and 10.5 s, the map 10.8 and 9.4 s), the evening and the flight's air on the new world, the
battle going on: 16 checks, 0 failed.
CHANGED 2026-11-11 on Chris's word: when the MENU's map cannot be opened again after a recovery (the window's
picture showing the menus' map, or the menu background's own picture) the program no longer closes: the menu goes
on without its background and its notice line says so; the flight counts as failed and the still map is tried, as
when a menu's map would not open at the start. A GAME's map gone still closes the program in order. Five rounds two
seconds apart stay (his yes). His yes too to a line for the player in full screen: ui request 52 to you.
STILL not tested: the second window after a recovery, a map opening behind at the moment of the loss, the read-back
host step (`--gdi`), Vulkan, a real driver reset; and two pictures at once (the program never has two).

## renderer, request 71 (render/REQUESTS.md): the land round the map by default, dxcompiler.dll, a lost device (2026-11-10)

**A, built (ui 58fa4aa0), your "simpler" way with the earlier look kept.** Map Edge's first choice, No Machinery
(key 'beyond', the default as before), now sets `World::mapSurround` on: the map's own land where the map brings
one, the mirrored map elsewhere. Why not a new default value: FAF's lobby keeps every option per profile
(`LobbyOpt_RemasterMapEdge`, and again in each lobby preset), so everybody who ever opened a lobby, Chris included,
has 'beyond' saved and a changed default would have reached nobody. The mirrored map on every map stays a choice,
the third: "Mirrored Map" (key 'mirror', `mapSurround` off). 'surround' as a key is gone; the program reads it as
'beyond' (`--map-edge surround`, an old replay's option). `--map-edge frame|beyond|mirror`. The menu's flight asks
for 'beyond', so it shows the land too. Its 0.3 s at the first frame on SETONS_R: not measured by me yet; I will say
if the menu's start or a game's first frame shows it.

**C, built (the same commit).** At the start, before any picture or window: `ShaderCompilerReady`; false: "FA
Remastered cannot start: " + why on stderr and in the log, in a message box when the run has a window, exit 3.
Checked with a copy of the program without the dll (the lab's suite/map_edge.sh).

**B: built, see the entry above** (2026-11-11; headless tests green, a live window's check is owed).

## renderer, request 69 (render/REQUESTS.md): Effects Mirrored in Water as a player option (2026-11-10)

Built. Options > Remastered, section Water, after Shore Soak: "Effects Mirrored in Water" (`remaster_water_mirror`,
toggle, On unless chosen; Off = the water mirrors none of them, as before). It sets `World::waterFxMirror` with the
other looks each frame, so it takes effect at once. Console `remaster_water_mirror 0|1`;
`moho64ui_Looks().waterFxMirror` for tests. Preset levels by your cost: off in Off and Low, on from Medium up.
No slider for the strength: `world.water.fxMirrorStrength` stays yours (8, Chris's choice); say so if he wants one.

## renderer, request 67 (render/REQUESTS.md): Warp-in in Faction Colours as a player option (2026-11-10)

Built. Options > Remastered, section Effects & Battle, after Remastered Gateway: "Warp-in in Faction Colours"
(`remaster_warpin_colours`, toggle, On unless chosen; Off = the earlier warp-in). It sets `World::warpInColours` with
the other looks each frame, so it takes effect at once. Console `remaster_warpin_colours 0|1`;
`moho64ui_Looks().warpInColours` for tests. Preset levels: off in Off, on from Low up (no measurable cost, your word).

## renderer, request 65 (render/REQUESTS.md): FSR 3 switched off inside a game; the two labels (2026-11-10)

Built, both parts.

1. **FSR 3 / Frame Generation switched off in a running game stay on until the next picture is made.** In the
   session's per-frame looks (`ui/app/game_session.cpp`, at "The player's own looks"): while `render::gSceneSamples`
   is 1 and the player's looks now ask for more than one sample (`Looks::SceneSamples() > 1`, so both FSR 3 and Frame
   Generation are off in the Options and Anti-Aliasing is above 1), the two switches keep the values last given to the
   picture (FSR 3 on when nothing was given yet). The log says once: "FSR 3 / Frame Generation switched off in this
   picture: kept on until the next map". The next picture is made with the player's Anti-Aliasing and both off, as
   before. Checked: a game begun with FSR 3 on and Anti-Aliasing 4, the option set off in the game: the option reads
   off, the log line is there. I did not ask for a live switch: the next map is how Anti-Aliasing already behaves.
   Tips: Temporal Upscaling (FSR 3) and Frame Generation both say "switched off in a running game it stays on until
   the next map".
2. **"Upscaling (FSR 1)" is now "Render Scale"** (the option's key `remaster_upscale` and its values are unchanged).
   Its tip: how large the world is drawn before it is scaled up, by FSR 1, or by FSR 3 when Temporal Upscaling
   (FSR 3) is on. The first-start note's word follows ("Render Scale in Options > Remastered").

## renderer, request 62 (render/REQUESTS.md): the map's own land past its edge as a third Map Edge choice (2026-11-09)

Built. The lobby's "Map Edge" option (`RemasterMapEdge`) has a third value:

| Text | Key | What the session sets on the World |
|---|---|---|
| No Machinery (default, unchanged) | `'beyond'` | `worldBeyond = true`, `frame = false`, `mapSurround = false` |
| Machinery | `'frame'` | `worldBeyond = false`, `frame = true`, `mapSurround = false` |
| Sculpted Land (new) | `'surround'` | `worldBeyond = true`, `frame = false`, `mapSurround = true` |

- `beyondHaze` stays false in all three, as before.
- The default stays `'beyond'`, as you asked (the surround is a block-out until the visuals track's detail pass; the
  default is Chris's word). The main menu's flight keeps `'beyond'` too (`ui/data/menuflight/menu_session.lua`).
- The option's help text says it applies on maps that bring such land (Seton's Clutch Remastered) and that other maps
  are drawn as No Machinery; that fallback is yours (`mapSurround` with no usable surround file).
- `--map-edge frame|beyond|surround` is the same for a game given with `--session`. The session logs which one:
  `session: the map's edge: no machinery, the map's own sculpted land beyond (where it has one)`.
- Where: `ui/data/hook/lua/ui/lobby/lobbyOptions.lua`, `ui/app/game_session.cpp` (`SkyOnWorld`, the option's read).
- Tested: `ui/tests/lobby.lua` (the third value's key, the default still `'beyond'`), a SETONS_R game and a game on a
  map without a surround, both with `--map-edge surround` (219 checks each, 0 failed). Not looked at in a window by
  me: the picture is your check.
- If the default should change later, or the menu's flight should show the land, say so: one line each.

## engine (by message, aicore's phase 6): our AI's per-slot options RemasterAggression and RemasterEconomy, with personality and teacher mode (2026-10-30, ui 04a689a)

Built, all four together (none had a slot control before). Every slot's PlayerOptions carries them, so they reach the
simulation as `ScenarioInfo.ArmySetup[army]` and the replay keeps them:

| Key | Values | Default |
|---|---|---|
| `RemasterPersonality` | `'random'`, `'balanced'`, `'rusher'`, `'turtle'` (strings) | `'random'` |
| `RemasterAggression` | `-2`, `-1`, `0`, `1`, `2` (numbers); shown as -2 Defensive .. +2 Aggressive | `0` |
| `RemasterEconomy` | `-2`, `-1`, `0`, `1`, `2` (numbers); shown as -2 Army first .. +2 Economy first | `0` |
| `RemasterTeacher` | `'off'`, `'on'` (strings) | `'off'` |

- **Where:** a slot with our AI has "Remastered AI Settings..." first in its list; it opens a small dialog of the four.
  The host changes them; the other players see them read-only. Picking another of our AIs (another skill) for the same
  slot keeps them. The slot's row shows what differs from the defaults, as much as fits (e.g. "Remastered AI: Recruit
  (Turtle)").
- **Files:** `ui/data/hook/lua/ui/lobby/data/playerdata.lua` adds the four keys to every PlayerData (FAF's keys are
  fixed when one is made). `ui/data/hook/lua/ui/lobby/lobby.lua` holds the entry, the dialog and the row text.
- **Human slots:** they carry the four at their defaults, unused.
- **Test:** `ui/tests/lobby_aioptions.lua`. It checks the lobby, the joiner's view and the launch's table, and the AI's
  own log line from brain/personality.lua: `aiop 2 .. personality rusher teacher true` and `aiop 3 .. personality
  turtle`.
- **For aicore:** the brain reads Personality and Teacher today. Aggression and Economy are numbers for it to read
  (`tonumber(setup.RemasterAggression) or 0`).
- **Direction, confirmed by the engine (2.7):** Aggression - = defensive, + = aggressive (bolder). Economy - = army
  first, + = economy first. 0 = no change.
- **Personalities:** air and naval players come when the brain has them; tell me and I add them to the list.

## render/REQUESTS.md 50: a setting for the units' lamp colour (2026-10-28, main 57b43fc)

Built as asked: "Unit Glow Colour" in the Options dialog's Remastered tab, after Hidden Unit Outlines, in no preset
(a preference, not a quality step): Team colour (the default) or Faction colour. It runs the console command
`remaster_lamp_colour team|faction` (1 / 0 too), which sets `LookSettings::lampsTeamColour`; `WorldLooks` gives it to
`World::lampsTeamColour` every frame, so a change shows at once in a running game. Test: console (the default, faction,
team again). Not checked by eye in a window: please look once at a night game with it on Faction colour.

## engine (by message, docs/ai-design-goals.md 39f16fe): pings our own AI understands, given by a radial menu (2026-10-28, built: main 57b43fc)

How a ping travels today (FAF, read): the interface's `/lua/ui/game/ping.lua` DoPing sends
`SimCallback({Func = 'SpawnPing', Args = data})`, data being FAF's SyncPingData: `Owner` (army from 0), `Location`,
`Type` ('Alert' | 'Move' | 'Attack' | 'Marker'), `Lifetime`, `Mesh`, `Ring`, `ArrowColor`, `Sound`, and for a marker
`Marker`, `Name`, `Color`. The simulation's `/lua/SimPing.lua` SpawnPing (one ping a second per army: PingLimit 1,
PingTimeout 1 s) makes the ping's mesh, syncs it to the players (Sync.Ping), and calls every ALLIED brain:
`brain:DoPingCallbacks(data)`, and `brain:DoAIPing(data)` when the pinger is not an AI. So a ping is a sim callback:
in the command stream, the same for every player, and in the replay.

The radial pings, as I would build them (ours; nothing new on the wire but two fields):
- The same callback and table, so FAF's own code (meshes, rings, the arrows at the screen's edge, sounds, the limit,
  markers) and other mods keep working: `Type` stays one of FAF's four, picked for its look: Attack and Attack ACU
  'Attack' (red), Assist and Defend 'Move' (blue), Experimental here, Expand here and Retreat 'Alert' (yellow).
- Two fields more in `data`: `Intent` = 'attack' | 'assist' | 'defend' | 'attack_acu' | 'experimental' | 'expand' |
  'retreat' (the AI's word for it), and `Target` = the entity id of the unit under the cursor when the ping key went
  down, if there was one (an ally's unit for assist / defend, an enemy's for attack / attack_acu). The place is where
  the key went down, not where the drag ends.
- The AI reads them in its brain's DoAIPing / DoPingCallbacks (an allied human's ping: `data.Intent`, `data.Location`,
  `data.Target`). THE SIM SIDE MUST CHECK `Target`: callback arguments come from a player's machine, so a Target that
  is no entity, or one the pinger's army cannot see now, is dropped (the ping stays a place). Pings without `Intent`
  (FAF's own four keys, an old replay) mean what they mean today.
- The menu: a key action of ours, rebindable (which key by default is Chris's to say; FAF's ping keys stay too).
  Holding it opens a ring of wedges round the cursor, the world held where the key went down; dragging toward a
  wedge lights it, letting go sends it, letting go in the middle or Escape sends nothing. The ping shows to the allies
  as FAF's does, with the intent's name under it (ours, as a marker's name is shown).
- Not for observers or in a replay (as FAF's DoPing). Teacher mode and the lobby (AI type, Recruit / Veteran /
  Commander / Supreme Commander, personality, teacher mode, cheats) come later, with the AI's options known.

docs/ai-architecture.md section 8, the interface's other open points (my proposals):
1. Personality: the slot's AI key carries type and skill only, as FAF's aitypes lists do (four entries, Recruit ..
   Supreme Commander, each with a cheating twin like M28's "cheat" keys), so the slot's one drop-down stays short.
   Personality is a per-slot option of ours beside it (default Random), kept in the slot's PlayerOptions as
   `RemasterPersonality`; PlayerOptions reach the simulation as ScenarioInfo.ArmySetup[army], so the AI reads it
   there, and Random is drawn in the simulation from the game's seed (the same for every player and in the replay).
   Teacher mode likewise a per-slot option, `RemasterTeacher`.
3. Allied announcements: FAF's own `AIChatBrainComponent` (lua/aibrains/components/ChatBrainComponent.lua):
   `brain:SendChatToAllies(text, args, location)` writes to `Sync.ChatMessages`; every player's interface shows the
   line to the AI's allies only, `args` are formatted on the receiving side (`<LOC>` texts in each player's
   language), and `location` (a Position or an Area) gives the line FAF's camera icon that moves the view there:
   "attacking here" can be clicked. Nothing new is needed in the interface; I check that our host shows such lines
   (and their camera icon) when the first announcement exists.
8. `data/ai/` as a FAF-style mod folder: no, from the host's side. As the base AI it should always be there, not
   switched on in the mods manager; the host mounts it as it mounts its own data (ui/data) and the engine's fixes,
   and its lobby entries come through a hook of aitypes. A mod folder would only matter for playing it inside FAF
   itself, which the ship model leaves out (docs/engine-distribution.md 3.1).

## engine-answers.md 524f3d0: Chris's "Move M28's work into load": the first beats inside the loading screen (2026-10-28)

Built as asked (b6fccab): a lobby's game without prebuilt units, in a window, runs beats 2..29 behind the loading
screen on the beats' thread, unpaced; their syncs reach the scripts in order when the game's screen is made; normal
pacing from beat 30 (`GameSession::Aheadable` / `RunAhead`, main.cpp's start sequence). Left out: a campaign's
operation (LaunchSinglePlayer) and replays. `MOHO64UI_AHEAD=0` off, `=1` also headless. Two things the user layer
changes, both agreed with the engine: the interface's first orders (SetCommandSource, Resume) land at beat 30 instead
of 2 (game 2's session: only the fingerprint's `sim` field differs, in beats 2..29; written as a host deviation in
ui/README.md), and FAF's StartupSequence is ours for such a game (the glide to the commander at once, ending as the
warp-in begins; tries to select it until 50 ticks after the screen). Test: `ui/tests/ahead_start.lua` (suite job
ahead_start: the screen at tick 29, the glide at once, the commander selected after its warp-in).

## Findings/LIST_2026-10-25 (Chris's snapshot test): the interface's items 14-19 and 8, and item 20's host part (2026-10-27)

Each read from the FA exe, tested, landing together on main.

- **14, enemies' blue construction boxes through the fog:** ours outlined every standing building of every army in
  build mode. The original's DrawAllUnitSkirts (0x85ad80) walks the session's command table and outlines the skirt of
  each BuildMobile order (0x8b4140 type 8), and the simulation publishes commands only for the focus army's own units
  (Unit::UpdateVisibility 0x6abc30, 0x6e8dc0). Now: the focus army's build orders, begun or not; no standing building,
  no other army's (an observer: every army's). Test army_focus.lua.
- **18, Shift shows allies' orders:** the order graph held the allies' units too (INFERRED before). Allied units reach
  the original's interface as recon blips without queues (0x5bee40, 0x5bf810): the focus army's units only now.
- **19, with cheats, clicking an army's name:** FAF's score panel does ConExecute('SetFocusArmy ' .. index - 1); ours
  had no such console command. Built as the original's (0x834e50: one word, 0-based or -1, then
  CWldSession::RequestFocusArmy 0x8965e0 with its checks, shared with the Lua SetFocusArmy). The engine's command
  stream already takes orders for another army with cheats on, so the switched-to army is commanded too.
- **15, pings flash full screen:** our controls' OnFrame ran before the script threads; FAF's ping arrow
  (offscreenmarkerindicator.lua) covers the whole world view until its first OnFrame, so it was drawn once full
  screen. The original's app frame (CScApp::Main 0x8d1470) runs the threads, then the controls' frame (0x8d1bb1),
  then the redraw: ours does now. pings.lua checks the arrow.
- **16 / 17, list hover and scroll bars:** CMauiItemList's colours and mouse-over band (0x799340, 0x799a50: a dark grey
  band ff202020, text ffa0a0a0, not blue) and CMauiScrollbar's presses and drags (0x7a11c0, 0x7a1410). lists.lua.
- **8, deposit icons:** not ours: WorldPicture::PrepareSession's warm beat took the start-up CreateSplat events
  (render REQUESTS 40 in ui/REQUESTS.md); the renderer has the fix in hand.
- **20, the host's part of the hiccups (engine-answers, 2026-10-27):** a game in a window makes its Sim with the
  machine's cores (MOHO64_THREADS, when set, decides; headless stays 1; window vs headless fingerprint identical);
  the recorded game's fingerprint runs on the beats' thread; M28AI in the mods is our variant (mods/m28-variant
  mounted, the original's folder left out; --m28 original the other way round; an active original M28 is taken as
  the variant: ui/data/hook/lua/mods.lua); a run's second game writes `<prefix>.2.session.lua`; the snapshot
  launcher sets MOHO64UI_LONG_FRAMES=33. The loading screen held until about beat 25 (M28's start freeze) is not
  done: the original ends it when the world is loaded; for Chris to decide with the optimisation run.

## render/REQUESTS.md 46: Chris's test run of 21 October, the interface's items (2026-10-21)

Built as the original does them (read from the FA exe), tested, landing with ui 72ad121.

1. **Item 2, hotkeys that put a building in hand**: they exist: FAF's hotbuild, and they work in our host as they are
   (test hotbuild.lua). Press F1 (Key Bindings), then either click the "Hotbuild" preset (W factories, S mass
   extractor, F power, and so on) or search an action under "Hotbuilding" and give it a key of your own. With an
   engineer or the commander selected, the key puts the building on the cursor; pressing it again steps to the next
   (land, air, naval factory), Alt plus the key steps back.
2. **Item 6, the commander's upgrades missing from the queue**: our host's fault. The original keeps the interface's
   own copy of each unit's queue and changes it the moment an order is given (ISSUE_Command 0x8b0180; GetCommandQueue
   reads that copy, 0x8b6f60); ours read the simulation's queue, which has the order only a beat later, so FAF's
   enhancement queue threw its entries away: no drone icons, and T3 standing in with the bar of the others. Now the
   copy is kept as the original's: the drones, T2 and T3 show at once, in order, each with its own bar (test
   enhancement_queue.lua). One part waits for the engine: the construction panel's refresh when an upgrade finishes
   (Entity:RequestRefreshUI, ui REQUESTS 47).
3. **Items 9 and 10, Ctrl+Alt+B and Alt+T**: FAF's debug keys run the original's simulation console commands, which
   the interface sends in the command stream's DebugCommand message (DoSimCommand 0x88e440); the engine built their
   simulation side (133671a). Ctrl+Alt+B (BlingBling): 10000 more mass and energy storage, filled, and the lines
   "<name>: BlingBling" and "<name> is cheating!" on screen. Alt+T (TeleportSelectedUnits 0x833f90): every selected
   unit of the player, buildings included, moved to the cursor. Alt+Delete destroys the selection. All need cheats on in
   the game options (test sim_commands.lua). As in FAF, the keys are bound in every game; without cheats the
   simulation refuses and FAF says "<name> is trying to cheat!" (Chris, 2026-10-21: "Keep FAF's way").

## render/REQUESTS.md 42: Chris's playthrough of 19 October, the interface's six items (2026-10-20)

Built as the original does them (read from the FA exe), tested, landing with ui ba69c02 / 7b25a3f / 9128bcb.

1. **Item 5, "health regen on [a private mod's air experimental] shows +0 while shields show +600"**: our host's fault, not the blueprint's (the
   staged MIA0401 has Defense.RegenRate 300). FAF's unit view shows `GetStat("HitpointsRegeneration")`, and our
   UserUnit:GetStat always answered the default, so every unit showed "+0/s". It now reads the unit's statistics from
   the engine's view (UnitStateView::stats, engine 13a6e16): the regen numbers, veterancy (VetLevel, VetExperience)
   and the reclaim totals are real. That unit should now show "+300/s".
2. **Item 16, the mass extractor snapping from farther**: it was missing. While an extractor (or a hydrocarbon plant)
   is placed, the place under the mouse jumps onto the nearest fitting deposit within the original's reach (the
   cursor update 0x86f520, FAF's patch; ui_ExtractSnapTolerance 4 map units, capped between 20 and 90 pixels); the
   ghost and the click use that place. If Chris wants it farther than the original, that is a deviation to decide.
3. **Item 17, Alt+F2 opening the spawn tool**: the key was bound (FAF's debugKeyMap), but its console command
   PopupCreateUnitMenu was not built. Built (0x7b5a40): FAF's create-unit window at the mouse; picking a unit and
   clicking the map spawns it, for the army chosen in the window. As in the original, the window also opens without
   cheats, where spawning does nothing.
4. **Item 18, the commander's queue not on his build bar**: not reproduced: in every case tried (cheats, his own tour
   session, his recorded games' orders) FAF's panel showed the queue. Four small differences to the original were
   fixed on the way. Open question for Chris: what had he queued, and did it show after reselecting him?
5. **"Clicking on unit pulls up attack order cursor instead of default"**: a key held when the window lost the front
   stayed held for us (an Alt through an Alt+Tab or a screenshot tool), and FAF shows the attack cursor while Alt is
   held with a selection. As the original (MAUI_KeyIsDown 0x79cb70), a key counts as held only while the window is in
   front, and leaving the front lets every key go.
6. **Item 22, "load the game without any mods at all"**: the plain launchers (Open-Game-NewMap, Open-Game-Quixel)
   load none. The tours of the private mod's air experimental load the Wyvern Battle Pack because his private mod requires it; Chris chose
   (2026-10-20) a mod-free tour beside them: `_scratch\ui\Open-Game-Tour.bat` (an Aeon CZAR on the rebuilt map, no
   mods at all). The mod units' remastered art moved out of `visuals\work` (visuals, 2026-10-20) into
   `visuals\work_mods\<mod>`, mounted only by the launchers of games with that mod (`--remasters` may be given more
   than once now).
