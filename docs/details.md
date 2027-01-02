# FA Remastered in detail

The long version of the [README](../README.md): how each part works, how it is checked, and how to run it.

## Goals

1. **Faithful in behaviour.** The real game files, Lua, mods and AI run unchanged, and units move,
   fight and path like the original. The measure is the original itself: the same replay is played
   in both engines and compared beat by beat.
2. **Modern internals.** 64-bit (no 4 GB address-space crashes), a renderer for today's graphics
   cards, and a simulation that can use more than one core.
3. **The same game, sharper, and your choice.** The original's artwork, icons, interface and sounds.
   Every new look is an option: you can switch between old and new, and pick and choose what you want.

FA Remastered is for solo play: skirmishes against AI, the campaign, replays and mods. For online
games, use FAF (see Multiplayer below).

## What is new, and how to switch it

Every new look is a choice, and the original's way is always one of the choices. New looks that
change the whole game are **game options in the lobby**, chosen with the game's other options; looks
that are a matter of taste or of the graphics card are **each player's options** in the game's
Options menu. None of them changes the simulation: they are only seen.

*The tables below were written in early November. Since then the remaster's own options have moved into a
**Remastered** tab of the Options menu, in groups, with a preset at the top, and more have been added (listed
after the tables); a name in the game may differ a little from the table's.*

**In the lobby (game options):**

| Option | What it does | Choices (the original's way in bold) |
|---|---|---|
| Time of Day | A real sky with sun and moon instead of the map's fixed light: the light follows the hour, nights have stars and a moon | **Map's Own Light**, Dawn, Morning (default), Noon, Afternoon, Dusk, Night, Random |
| Length of Day | How long a whole day and night take in game time | Time Stands Still, 5 to 120 minutes |
| Weather | Clouds and their shadows, rain, storms with lightning, fog, snow. It follows from the game's seed, so every player and every replay sees the same weather | Changing (temperate, cold or dry), or one kind for the whole game: None, Clear, Cloudy, Overcast, Rain, Storm, Fog, Snow. With **Map's Own Light** there is no weather. During a game the console's `weather rain` (or `clear`, `fair`, `cloudy`, `overcast`, `storm`, `fog`, `snow`, `showers`; a number after it is the strength in percent) sets what you alone see until `weather auto` or the next game |
| Map Edge | What lies round the map, where no unit can go | Land round the map (default: the land and the sea go on past the edge, faintly dimmed), the map mirrored outward, **Machinery** (the original's frame) |

Rain wets the ground (darker and shinier, with puddles that mirror the sky, and rings where drops
fall); snow settles in patches, then covers the land, steep slopes last, and melts back into wet
ground. Rain and snow are one choice, so they cannot be had together.

**Options menu, Video tab (each player's own):**

| Option | What it does | Choices (the original's way in bold) |
|---|---|---|
| Look | The new renderer's lighting, sky, water, ground shading, unit shading, glow and building look, or the original's | Remastered (default), **Original** |
| Remastered Effects | Remade effects where the remastered art has them, and extras such as light from flashes and explosions | On (default), **Original** |
| Effects Quality | How many particles every effect throws | Full (default), Three Quarters, Half |
| Shell Tracers | Shells whose trail is a plain white line are drawn as hot tracers: white at the shell, through yellow and orange to dull red | On (default), **Original** |
| Rich Ground on Remastered Maps | Extra ground detail (creases, roughness, layers that blend by height) on maps made for it | On (default), Off |
| Tracks in Snow | Units leave tracks in the snow, and with Ground Detail on deep tracks in every soft ground | On (default), Off |
| Scorch Glow (Remastered tab) | Where a unit dies, its hot scorch: a deep-red bed with bright cracks, or the brighter orange sheet | Soft (default), **Bright** |
| Upscaling (FSR 1) | AMD FidelityFX Super Resolution 1, for slower graphics cards | Off (default; on a 4K screen Balanced with FSR 3), Ultra Quality, Quality, Balanced, Performance |
| Frame Rate | Held to the screen, or capped, or free | Vertical Sync (default), Uncapped, 60, 120, 144 |
| Graphics API | Vulkan needs `dxcompiler.dll` beside the program (see Licences); takes effect from the next map | On Windows: Direct3D 12 (default), Vulkan. On Linux and Mac: Vulkan only |

The game's own graphics settings (Fidelity, Shadow Fidelity, Texture Detail, Anti-Aliasing, Level Of
Detail, and the presets) drive the new renderer and mean what they say.

**Added since the tables (to 14 November):**

- **Render Scale** and **FSR 3** upscaling (AMD FidelityFX Super Resolution 3), beside FSR 1.
- **A real ocean** on maps made for it, with waves that ships ride, and **Effects Mirrored in Water**: the
  battle's flashes and fires seen in the sea.
- **Cloud Layout**, with a "Varied" sky of mixed cloud.
- **Ground relief by material**: the ground's fine relief follows what it is made of (on by default).
- **Head Lamp Colour**: the units' lamps in white, in the faction's colour or in the team's; **Head Lamp Brightness**: from no beams
  to brighter than made.
- **Allies' Pause Marks**: the pause mark on your allies' paused units, as the original shows it, or only on
  your own.
- **Wrecks Appear Once Seen**: off by default (the original shows every wreck at once); when on, a wreck
  appears on your screen only once your army has seen it.
- In the lobby, **Simulation Order**: Remastered (many cores) or Original (see "Several cores" below).

**Added in December, each with its own switch, on by default:**

- **Clear Water** and **Clear Streams**: shallows and streams you can see the bed through.
- **Ship Motion** and **Ship Waves**: ships swing after the waves and lean in their turns, and leave waves and foam.
- **Fine Metal Detail** and **Close-up Detail** on units, **Energy Shields**, **Stealth Veil**, **Wreck Poses** (a wreck keeps
  the pose its unit died in).
- Off by default: **Season**, autumn on maps that have one.

**Added for the first release:**

- **Unit Models**, in the Remastered tab: every unit and building *Remastered* (default) or as **in the original game**. In a match
  the change shows after a moment, on all of them at once, and only for you.
- **Changed in the middle of a match:** Look, Unit Models, Map Edge and nearly every other option change without a new game. FSR 3 and the graphics API still wait for the next one.
- **Map Edge** is in the Options menu too, in the Remastered tab: *As in the Lobby* (default) keeps what the match was set
  up with, the others change it for you alone, also in missions and replays.
- In the lobby, a **unit cap** of 2,000 to 10,000 beside the game's own values. High values need a strong PC.
- In the lobby, **Walls and Storage in the Unit Cap**: they count, **as in the original** (default), or they are free and
  can be built at a full cap.
- **Cheats**, in a game with cheats switched on, typed into the console as in the original: among them `SallyShears` (the
  whole map in sight), `ai_InstaBuild` (built at once), `NoDamage`, `KillAll` and `DestroyAll`.

**At night** the battle lights itself: shots in flight and weapons' beams light the ground and the
units around them (they do by day too, where it shows less), and hot tracers stand out against the
dark. Remastered units carry lamps (headlights, floodlights, beacons, windows) that come on from dusk
to dawn, throw light on the ground, and show as faint beams in rain, snow and fog; with Shadow
Fidelity on High their beams cast shadows. Units that are not remastered have no lamps.

**Remastered units** are loaded with `--remasters <folder>`; without it every unit is the game's own
model. **Seton's Clutch Remastered** is a separate map: given with `--maps <folder>`, it appears in the
lobby's map list beside the original Seton's Clutch, so the original map is always there to pick.

The main menu shows a slow flight over Seton's Clutch in the evening light where the original plays
its film.

## Remastered models: what to expect

The remastered units try to stay faithful to the original designs. They are also practice at
modelling for me and Claude, the AI this project is built with, so please don't expect anything
revolutionary.

**All four factions are done** (December 2026): every unit and building you can build in the original game, 362 in
all, has a remastered model with wheels, tracks and turrets that move and lamps for the night, and all but one have a wreck
of their own. The UEF
and Cybran also have remade shots and hits, the Aeon and Seraphim remade effects and a build-up look of their own.
Fine points are still being worked on.

The models, the remade effects and the remade maps are not in this repository. They come with the
[release](https://github.com/invictus-1/FA-Remaster/releases): the setup downloads the parts you pick. Pictures:
[pictures.md](pictures.md).

## Simulation (`src/`)

What is built, each part rebuilt from how the original behaves:

- **Start-up:** the game's archives and mods mounted in the original's order; the game's Lua
  dialect ([docs/lua-dialect.md](lua-dialect.md)); blueprint loading that matches the
  original's log line for line; the simulation's start-up order, armies, AI brains, map props.
- **Movement:** the original's spline steering for land and naval units, the hierarchical
  path search (8- and 32-cell clusters, a work budget per army and beat), the land navigator,
  formations, and units getting out of each other's way (prediction, right of way, side-steps,
  pushes).
- **Aircraft:** the rigid-body flight model with the original's force and torque controllers, the
  air navigator, attack runs and circling, landing, fuel, air staging, carriers, falling wrecks.
- **Transports and ferries:** seats from the model's bones, loading and unloading, ferry routes
  with their beacons, factories that ferry.
- **Economy and building:** the share-out of mass and energy, storage, adjacency, engineers,
  factories and their rally orders, upgrades, repair, assist, reclaim, capture, silos, placement
  rules.
- **Combat:** target choice by the scripts' priorities, aim controllers and turret speeds, the fire
  clock, projectiles (ballistic, homing, bombs that lead a moving target), beams, area damage,
  shields, death.
- **Intel:** vision, radar, sonar, omni and their counters; recon blips, jamming.
- **The stock AI:** the AI brain's and platoons' engine functions the classic AIs call, their build
  functions and plans (first version, not yet checked against the original).
- **Orders and scripts:** command queues, the order of work inside a beat, script threads and their
  timing, the replay's command stream played back, a new game started from the lobby's
  configuration.
- **For the other tracks** (`src/sim/sim_view.h`): the world of every beat as plain data (units,
  bone poses, projectiles, effects, sounds), what an army sees, a unit's state for the panels,
  orders written the way a replay stores them.

The arithmetic is the simulation's own (sin, cos, atan2, and the original's single-precision
rounding where it matters), so results do not depend on the platform's maths library.

### How it is checked

Each replay is recorded twice, once played by the original game and once by this engine: every
unit's position, orientation, health, state and orders on every beat, every army's economy and every
random draw. A tool names the first beat where the two records differ, and what differs. All sixteen
replays are compared after every change to the simulation, on one core and on all of them, and the
two runs must agree with each other beat by beat; a change that makes any of them differ is not
accepted as it is. When a difference cannot be explained from our side, the original game itself is
watched while it plays the replay, to see what it does at that beat.

| Replay | Beats | Result |
|---|---|---|
| Experimental units, first set | 947 | **identical to the end** |
| Transports and ferries | 2,181 | **identical to the end** |
| Air battle | 1,176 | **identical to the end** |
| Upgrades | 9,014 | **identical to the end** |
| Missiles | 6,649 | **identical to the end** |
| Experimental units, second set | 2,246 | **identical to the end** |
| Submarines | 1,719 | **identical to the end** |
| Engineers | 3,439 | **identical to the end** |
| Eight-army AI game | 700 | **identical to the end** |
| Land battle | 2,019 | **identical to the end** |
| Economy | 6,263 | **identical to the end** |
| Naval battle | 972 | **identical to the end** |
| Skirmish against seven M28 AIs | 3,121 | **identical to the end** |
| Multiplayer 2v2, Funeral Plains (18 minutes) | 10,737 | **identical to the end** |
| Multiplayer 1v1, Abhor (20 minutes) | 11,804 | **identical to the end** |
| Multiplayer 4v4, Seton's Clutch (31 minutes) | 18,601 | **identical to the end** |

"Identical" means every unit on every beat, every army's economy, and all random draws in the same
order. Beyond these sixteen, twenty-two more high-level FAF games (1v1 to 6v6) all agree with the
original over their first 18 minutes (24 November 2026), each fix read from the original and proven
against all of them; the matching now goes on past the 18 minutes.

Where the original's own behaviour is broken and fixing it does no harm, the engine may fix it in
new games, never while a replay plays. Every such case is listed in
[docs/deviations.md](deviations.md).

### Several cores

The original runs its simulation on one core. Here the parts of a beat that can be worked out ahead
(path searches, steering, aiming, intel and more) run on several cores while the beat runs, and their
results are used only where they are exactly what the one-core order would produce; a check mode
recomputes every one of them and compares. In big battles this is on by default; small games, where it
would cost more than it saves, keep it off. Every replay must play identically on one core and on all
of them. Details: [docs/multicore.md](multicore.md).

New games go further: they use a **parallel order** by default, a deterministic order of our own made
for many cores (the same result on any number of cores and on every machine), while replays of the
original always keep the original's exact order. The lobby's **Simulation Order** option chooses it:
Remastered (default, many cores) or Original (the original's order, one core at a time). Design:
[docs/parallel-mode.md](parallel-mode.md).

What it gains so far, measured on 13 November on a 16-core processor (the parallel order on 16 threads
against the original's order on one): a battle of 16,000 units runs 2.05 times faster, one of 50,000 units
1.90 times (which keeps 50,000 units in real time), and a game of four M28 AIs only 1.06 times, because
the AI's scripts are most of that work and run on one core. That is short of the aim of 3 to 6 times:
what was moved onto the worker threads runs 9 to 16 times faster, but about three quarters of a beat still
runs on one core. A first round on that (five changes, each worth 2 to 9% of a beat) landed on 14 November;
the larger pieces (unit orders, firing, formations) are still to come. The same game results on any number
of threads are checked after every change. Numbers: [docs/benchmarks.md](benchmarks.md).

### Our own AI

A new AI written for this engine (in Lua, with a few native helpers). It isn't ready yet, so the lobby doesn't offer
it in 1.0; use M28AI for now. It has four levels and settings for personality, aggression, economy and a teacher mode. It reads the map into zones and chokepoints, rates every unit from its blueprint (mods
included), estimates battles, scouts, expands, reclaims, and plays with fair vision; cheating is only
a named option. In test games on Seton's Clutch (16 a set, each compared with the same game before a change) it now wins
24 of 32 against FAF's two AIs. M28 still wins all 16 against it: its navy is too small and its commander
too easily lost, which is what the current work is about. M28's ideas helped shape it; none of M28's code is in it. Design and progress:
[docs/ai-design-goals.md](ai-design-goals.md), [docs/ai-architecture.md](ai-architecture.md).

## Renderer (`render/`)

A renderer behind a small device interface, with a Direct3D 12 and a Vulkan backend, fed by the
simulation through plain data. Details, measurements and known gaps: [render/README.md](../render/README.md).

- **The world:** ground from the map file with its layers, normal map and decals, flattened where
  buildings flatten it; water that is seen through and mirrors the sky and what stands near it, with
  foam on the shores and wakes behind ships; the map's trees and rocks, swaying in the wind; units and
  projectiles as their models with team colours, posed by the simulation's bones (turrets aim, legs
  walk); levels of detail chosen by size on screen.
- **Effects:** the game's own emitters, beams and trails played from their blueprints, as the
  scripts create them; scorch marks and markers laid on the ground; shields; light from explosions,
  shots and beams; glow round what is brighter than the screen can show.
- **Day, night and weather:** a computed sky, sun and moon, stars, drifting clouds and their shadows,
  rain, snow, fog, storms with lightning; lamps on remastered units after dusk.
- **For play:** strategic icons, the minimap, only what the player's army sees (units, radar
  blips, the unseen ground darkened), what is under the mouse, life bars, range rings.
- **Two looks:** the original's light formulas for each faction are kept beside the modern ones
  (the Look option above).
- **A lighting upgrade of the modern look**, in first versions: light you can see in the air (fog, the
  sun's shafts, lamps' beams), AMD's FSR 3 upscaler, a real ocean, and ray tracing on Direct3D 12 and
  Vulkan. Each piece is a player option with the earlier look as the fallback. What is in, what is
  not and in which order: [docs/render-lighting.md](render-lighting.md).
- **Not optimised yet.** Measured on 14 November, a late game at 2560 x 1440 holds 7.7 to 7.9 GB of the
  graphics card's memory with full textures, 5.3 GB with Medium and 3.3 GB with Low. Making it lighter
  for ordinary cards is planned work; the game now reports the card and what it falls back to at start.

## Interface (`ui/`)

The original's interface is written in Lua and drives a small set of engine-side controls. This
track builds that engine side, so the game's own interface scripts, and interface mods, run
unchanged. Details: [ui/README.md](../ui/README.md); what is left and in which order:
[docs/ui-roadmap.md](ui-roadmap.md).

- **The control toolkit:** frames, bitmaps, text, edit fields, lists, scrollbars, sliders, combo
  boxes; layout, depth, hit testing, focus, draggers, key maps, as the original does them. Text is
  measured and drawn the original's way. Four screens were compared with lossless screenshots of
  the original at 3840 x 2160: every part sits on the same pixel.
- **Front end:** main menu, options, the skirmish lobby (map, slots, AI opponents, game options),
  Launch, the replay dialog.
- **In game:** the game's own in-game interface on a running simulation: economy bar, score and
  clock, orders and construction panels, factory queues, build templates, the unit panel; selection
  by click, box and category keys; move, attack, patrol, build, assist, reclaim, repair by the
  original's right-click rule; building ghosts that show where a building can stand; the camera by
  the original's rules, camera shake; the minimap; pause and game speed; victory, defeat and the
  score screen; leaving and restarting a game.
- **Replays:** every game is recorded in the original's replay format and can be played back from
  the game's own Replay dialog.
- **Sound:** the game's own sound banks read and mixed: interface sounds, music, voices, and the
  world's sounds at their place, heard only where the player's army sees.

- **Movies:** the game's own films (.sfd) play in their screens, with their sound from the game's
  sound banks as the scripts start it.
- **Added lately:** a timeline with bookmarks for replays, a report after a game, a second view of the
  world (the original's split screen) and a follow camera, a window that keeps its place and size, and
  the remaster's options in a tab of their own.

- **Since December:** saving and loading a game, and the campaign's screens (operation select, briefing,
  objectives). Design of the saves: [docs/save-load.md](save-load.md).

## Platforms

**Windows (x64)** is the platform in daily use.

**Processor:** any 64-bit processor from about 2009 on (Intel Nehalem, AMD Bulldozer or newer). The
program is built for the `x86-64-v2` level (SSE4.2, POPCNT) and will not start on older ones.

It has been played on two Windows PCs: a 16-core processor with a high-end graphics card at 3840 x 2160, and a Ryzen 5 3600
with a GTX 1080 at 1920 x 1080 (a steady 60 frames a second with FSR 3 at Balanced in a match, just under 50 without it). Slower PCs
are untested: the game measures your card and picks the settings.

**Linux: a test version** (since December 2026). On a real Linux PC (Zorin OS 18, GTX 1050 Ti and Intel graphics) the
code builds, a test game between AIs plays out exactly as on Windows, and matches, saving and loading, full screen, sound and
the campaign's first missions work, with FAF and without it. It needs glibc 2.38 (Ubuntu 24.04, Fedora 39, Debian 13 or newer).
Not tried yet: an AMD graphics card and other systems than Zorin.

**macOS: support exists in parts.** Nobody working on the project has a Mac yet, so we have not tested it on
one. Read this as "may work, expect problems". A proper Mac version may follow later, once there is a Mac to test it on.

- **A Mac player's report** (December 2026, [pull request #17](https://github.com/invictus-1/FA-Remaster/pull/17),
  by axisrow, who also found and fixed what kept the game from building there): on a 14-inch MacBook Pro with an M5 chip and 24 GB the game
  builds, opens its window and plays, with sound. That was a session of less than a minute; a longer game has not
  been reported. Saving a game did not work on a Mac; it does since 19 December 2026 (the next point).
- **Saving and loading a game on a Mac** work by three additions, each behind `__APPLE__`, `if(APPLE)` or
  `sys.platform == "darwin"`, and the Windows and Linux builds are as they were: the simulation's memory is mapped
  without `MAP_FIXED_NOREPLACE`, which macOS lacks (`src/core/sim_heap.cpp`); new and delete are the program's own
  there, with the C runtime's heap outside the game's block (`src/app/new_delete_macos.cpp`; `src/app/new_delete.cpp`
  is compiled to nothing on Apple); and a program that finds itself loaded at a random offset, as macOS loads every
  executable, starts itself once more without it, for a saved game holds addresses of the program's code
  (`src/app/start_macos.cpp`). The four build lists get the two files on a Mac. On an M5 Pro `ui/tests/saved_game.lua`
  passes there: `save` (31.9 MB in 0.24 s), `load`, `ingame`, `dialog` and `blocked`.
- The headless simulation (`moho64`) builds for Linux (x86-64) and for macOS on Apple Silicon
  (`py tools/build_zig.py --target x86_64-linux-gnu` or `--target aarch64-macos`; on Linux
  itself see [Build](#linux-and-macos)). On 14 November 2026 the Linux build, run in Ubuntu 24.04 under Windows
  (WSL 2), played all sixteen test replays, games with our own AI and with M28, on one thread and on
  sixteen, and the parallel order, each beat for beat as on Windows. Whether a Mac plays a replay
  beat for beat as Windows does is not known.
- The renderer's Vulkan backend has code for Linux (X11 and Wayland) and macOS (through MoltenVK).
  It compiles for both. Its first run off Windows was on 14 November, in the game's window on Linux under
  WSL 2 with a software driver. Since 20 December it runs on NVIDIA's own Linux driver; never by us on a Mac.
- The game itself (`moho64ui`) has its Linux and macOS parts written: the window, keys, mouse, sound
  and clipboard through SDL 3, the game's fonts through stb_truetype, and the world drawn by the
  renderer's Vulkan backend on the window. Cross-built from Windows it compiles for both; built on
  Linux or a Mac it links to the system's SDL 3 (`py ui/build_ui.py`). On 14 November it ran in the same
  Ubuntu under WSL 2: its front-end and game tests with the results it has on Windows (46 of 47), and a
  window with the main menu over the map, drawn by the Vulkan backend on a software driver (slowly).
  Some of these parts were tried on Windows through the same code (the SDL input, the stb fonts).
  Details: [docs/ui-platforms.md](ui-platforms.md).

## Multiplayer

FA Remastered is a solo project: there is no multiplayer, and none is planned. For online games, use
FAF (Forged Alliance Forever), which has the community, the servers and its own engine work. FA
Remastered cannot connect to FAF's servers or lobbies.

An early LAN game between copies of FA Remastered was built along the way, and its code is still in
the repository ([docs/ui-net-game.md](ui-net-game.md)), but it is frozen and unsupported. The
simulation stays exactly repeatable all the same, because replays, the tests and the AI work need it.

The engine is MIT licensed, and anyone who wants to build on it is welcome to.

## Build

### Linux and macOS

Expect problems: the Linux port is young, and nobody on the project has a Mac yet (see [Platforms](#platforms)).
The simulation without a picture is built with one of these:

    python3 -m pip install ziglang==0.16.0 && python3 tools/build_zig.py     makes build-zig/moho64
    cmake -B build -G Ninja && cmake --build build                           makes build/moho64 (GCC or Clang)
    ./build.sh                                                               makes build-sh/moho64, without CMake

`build.sh` was tried on Linux itself on 20 December 2026, with GCC 13.3 on Zorin OS 18 and Ubuntu 24.04: it builds, and
a test game of 9,000 ticks plays out exactly as on Windows. Clang and the two other ways have not been tried there.

The game with its interface needs SDL 3 and is built with `python3 ui/build_ui.py`; details are in
[docs/ui-platforms.md](ui-platforms.md). What the Mac player installed for it (SDL 3, the Vulkan loader, MoltenVK and
a shader compiler) is listed in [pull request #17](https://github.com/invictus-1/FA-Remaster/pull/17); we have
not tried those steps ourselves.

## Run

    moho64ui  --files faf|plain --window [--remasters <folder>] [--maps <folder>]
    moho64ui  --init <the game's init .lua> --window [--remasters <folder>] [--maps <folder>]
    moho64view --fa "<the game's folder>" --init <init .lua> --sim <replay.SCFAReplay>
    moho64    --init <init .lua> [--mods uids.txt] --sim <replay.SCFAReplay> --ticks 600 --log sim.log
    moho64    --init <init .lua> --session <game configuration> [--seed N] --ticks 6000 --log sim.log
    moho64    --init <init .lua> [--mods uids.txt] --rules --check-lua --log out.log

- The init file is the game's own, the Lua file that says which archives and folders to mount
  (with FAF installed, for example FAF's `init_faf.lua` in its `bin` folder). `moho64ui` finds it by itself with
  `--files faf`, and the plain Steam game with `--files plain` (no FAF needed).
- `moho64ui` opens the game's main menu; Skirmish leads through the lobby into a game. Its options
  are in [ui/README.md](../ui/README.md).
- `moho64view` plays a replay (or a new game, `--session`) in the renderer with a free camera;
  its options are in [render/README.md](../render/README.md).
- `moho64` runs the simulation without a picture: a replay, or a new game from the configuration
  a lobby hands over. `--rules` runs the blueprint loader, `--check-lua` compiles every script the
  game can see. `--twice` plays the same game a second time in the same process (a check that
  nothing of the first game is left behind).
- `moho64 --init <init .lua> /map X1CA_001 /diff 2 /faction 1 --ticks 6000` starts a campaign
  operation headless, the way the game's own launcher does (with the campaign's mods).
- On Linux, map the game's Windows paths with `--map "C:/Program Files (x86)/Steam/...=/host/dir"`.
- The engine's fixes to the game's broken scripts ([docs/deviations.md](deviations.md)) are
  the files in `data/fixes/hook/`. They are found in `data/fixes` beside the program or one folder
  up (as when run from `build-zig/`), or where `MOHO64_FIXES_DIR` says; a release ships that folder
  beside the program. Without it the game's scripts run unfixed, and the log says so. They are on
  in new games and off while one of the original's replays plays; `MOHO64_FIXES=0` turns them off.

## Layout

- `src/core`: log, host files, archives, the virtual file system.
- `src/script`: Lua states, the functions every state has, script threads.
- `src/sim`: the simulation. [docs/architecture.md](architecture.md) says where each part is.
- `src/app`: the command-line host `moho64`.
- `data/fixes/hook/`: the engine's fixes to the game's broken scripts, as hooks laid out like the
  game's own paths, joined only when the fixes are on.
- `render/`: the renderer and its viewer.
- `ui/`: the interface toolkit, sound, and the host `moho64ui`. `ui/data/hook/`: the lobby's and
  the Options menu's new choices, as hooks read after the game's own files (which stay untouched).
- `docs/`: the Lua dialect, the architecture, deliberate departures from the original, notes on
  performance, and the answers the tracks gave each other (`engine-answers.md`,
  `render-answers.md`), many of them accounts of how the original does something.
- `tools/`: build script, the recording comparison (`recdiff.py`, `regress.py`), generators.
- `tests/`: dialect tests. `ui/tests/`: interface tests that run in the game's Lua state.
