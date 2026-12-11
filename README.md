# FA Remastered

> [!WARNING]
> ## This GitHub page is the only official source
> **I work solo. There is no official installer or website yet.** If you find FA Remastered anywhere
> else, it isn't from me, so be careful what you install.

*An open-source 64-bit engine for Supreme Commander: Forged Alliance. Bring your own game files.*

FA Remastered is a new engine for **Supreme Commander: Forged Alliance** that runs the game's own
data, scripts and mods. You need your own copy of the game; no game files are included here. The
engine follows the game as Forged Alliance Forever (FAF) runs it today, with FAF's game scripts, and
the tested set-up is a Steam copy of the game with FAF installed. A Steam-only installation has not
been tried. (The programs are still called `moho64...`, the project's working name.)

## About this project

FA Remastered is a for-fun, personal project, made for three reasons. First, I love Supreme
Commander. I play locally, not multiplayer, and I wanted to experience a "remastered" SupCom, so I
built one myself. Second, it is a learning experience: I wanted to see what I could do with AI.
Third, I wanted to mess around with the models in Blender and see my own idea of how these units
would look in a remaster; that part is just fun.

I decided to share it, so anyone can take anything from it and do whatever they like with it. Many
of the choices here are personal, and some won't suit everyone; that's fine. For multiplayer and the
community's own direction, the established community projects are the place to go. This one is
mainly for me, shared in case it's useful or fun for someone else.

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

## Where it stands (December 2026)

**There is no ready-made download yet.** A Windows installer is planned for the first release; until then
the programs are built from source, see [Build](#build).

**New in December:** games can be **saved and loaded** (the game's own Save and Load windows and quick save;
a save works only with the build that made it), and the **campaign** of Forged Alliance runs: each of its six
operations has been run to its end by test scripts on every difficulty and with every faction. Nobody has
played it through by hand yet, so expect rough edges. There is also a first version of a map and unit texture
tool, Takumi ([render/maptool/README.md](render/maptool/README.md)).

All sixteen test replays play out **identically to the original, to their last beat**: every unit
on every beat, every army's economy, and every random draw in the same order. Thirteen of them are
games made for the tests; the other three are high-level multiplayer games from FAF's replay vault, an
18-minute 2v2 on Funeral Plains, a 20-minute 1v1 on Abhor and a 31-minute 4v4 on Seton's Clutch with
eight players, the last of them identical to its final beat since 1 November 2026. Twenty-two more
high-level games from FAF's vault (1v1 to 6v6, FAF version 3840) were taken up in early November and are
compared over their first 18 minutes (10,800 beats). Since 24 November 2026 **all twenty-two agree with
the original over those 18 minutes** (the three shorter games over their whole recordings), in every
unit, every army's economy and every random draw. The rest of those games, past the 18 minutes, waits until the
work on several cores and on our own AI is done.

Beside the replays there is a **weapons range**: 79 small scenes (stock units, mod units, AI armies) with
1,347 measured cases of who fires at what, when, and with what result, each equal to the original game's.
And on 14 November a **sweep of every stock unit** of all four factions (448 units created and killed, about
4,900 builds through their real factories and engineers on four more maps, every weapon in every layer it
can reach, transports, shields, commander upgrades, nukes, mobile factories) found one fault, since fixed.

A skirmish can be started from the game's own main menu and lobby. It runs in the new simulation, is
drawn by the new renderer inside the game's own interface, and can be played: select, order, build,
with the game's sounds, and every game is recorded as a replay that plays back. The simulation uses
several processor cores in big battles, and the lobby offers our own AI (Remastered AI) beside the
game's AIs and mod AIs such as M28. It is not a finished game yet. The game's own stock
AI opponents build and fight in a first version that is not yet checked against the original.

Late November brought two things a player does not see but benefits from. **Speed:** the simulation's
part of a game is measured against the engine of mid-November at the same moment on the same machine; a
build with link-time optimisation steered by a profile of real games (the form the installer will ship)
runs a game's beat about 12 % faster than before, with results identical to the bit. **A debugger for
the simulation**, for finding out what went wrong in a game and why: every game now keeps a small
fingerprint of itself beside its replay, and a replay or a problem report says by itself whether it plays
back to the same game or where it parts and which units to look at; the simulation can also describe
any unit (its orders, what its task waits for, why it stands still) and list a game's events (units made
and lost with what killed them, armies defeated, long beats, script warnings). A one-file installer is in
work.

The work runs in three tracks that share this repository, plus one outside it:

| Track | Folder | Program | State |
|---|---|---|---|
| Simulation | `src/` | `moho64` | Plays whole AI games headless; 16 of 16 replays identical to the original to the last beat; big battles on several cores |
| Renderer | `render/` | `moho64view` | Direct3D 12 and Vulkan; ground, water and a real ocean, units, effects, shadows; day and night, weather, lamps on units |
| Interface | `ui/` | `moho64ui` | The game's own interface scripts run: menu, lobby, in-game panels, orders, sound, replays |
| Remastered art | not in this repository | – | Remade models of every UEF unit and building (the land units and structures since rebuilt from the originals' own shapes), the Cybran commander and the Cybran roster (its nine factories rebuilt in late November), remade effects, and a remade Seton's Clutch, made separately |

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
| Time of Day | A real sky with sun and moon instead of the map's fixed light: the light follows the hour, nights have stars and a moon | **Map's Own Light** (default), Dawn, Morning, Noon, Afternoon, Dusk, Night, Random |
| Length of Day | How long a whole day and night take in game time | Time Stands Still, 5 to 120 minutes |
| Weather | Clouds and their shadows, rain, storms with lightning, fog, snow. It follows from the game's seed, so every player and every replay sees the same weather | Changing (temperate, cold or dry), or one kind for the whole game: None, Clear, Cloudy, Overcast, Rain, Storm, Fog, Snow. With **Map's Own Light** there is no weather |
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
| Tracks in Snow | Units tread prints into lying snow along the game's own track and footprint marks | On (default), Off |
| Scorch Glow (Remastered tab) | Where a unit dies, its hot scorch: a deep-red bed with bright cracks, or the brighter orange sheet | Soft (default), **Bright** |
| Upscaling (FSR 1) | AMD FidelityFX Super Resolution 1, for slower graphics cards | Off (default), Ultra Quality, Quality, Balanced, Performance |
| Frame Rate | Held to the screen, or capped, or free | Vertical Sync (default), Uncapped, 60, 120, 144 |
| Graphics API | Vulkan needs `dxcompiler.dll` beside the program (see Licences); takes effect from the next map | Direct3D 12 (default), Vulkan |

The game's own graphics settings (Fidelity, Shadow Fidelity, Texture Detail, Anti-Aliasing, Level Of
Detail, and the presets) drive the new renderer and mean what they say.

**Added since the tables (to 14 November):**

- **Render Scale** and **FSR 3** upscaling (AMD FidelityFX Super Resolution 3), beside FSR 1.
- **A real ocean** on maps made for it, with waves that ships ride, and **Effects Mirrored in Water**: the
  battle's flashes and fires seen in the sea.
- **Cloud Layout**, with a "Varied" sky of mixed cloud.
- **Ground relief by material**: the ground's fine relief follows what it is made of (on by default).
- **Head Lamp Colour**: the units' lamps in white, in the faction's colour or in the team's.
- **Allies' Pause Marks**: the pause mark on your allies' paused units, as the original shows it, or only on
  your own.
- **Wrecks Appear Once Seen**: off by default (the original shows every wreck at once); when on, a wreck
  appears on your screen only once your army has seen it.
- In the lobby, **Simulation Order**: Remastered (many cores) or Original (see "Several cores" below).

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
revolutionary. So far every UEF unit and building has had its final polish (land, air, navy,
experimentals, and all factories and structures from tier 1 to tier 3, the factories with working
build machinery). In November the UEF land units and most UEF structures were rebuilt a second time, this
time starting from the originals' exact shapes, with their fine detail as real parts, wheels and tracks
that turn, and lamps for the night (weapon turrets included). The Cybran commander and the Cybran tier 1
and 2 land units are done the same way, and there are first, rough versions of some other commanders. The models, the remade effects and the remade Seton's Clutch are not in this
repository and are not released yet. An early look at them is below.

## A first look

> **EARLY LOOK.** The remastered UEF units in these pictures are an early prototype: they are still being tested and changed, and everything you see may change before it is finished. The original (legacy) units, textures and look still work and can be used as they are - they just don't get the new looks and effects.

![UEF against UEF on the land bridge: shields up, the real ocean all round](docs/images/showcase/17_battle_bridge_ocean.jpg)
*UEF against UEF on the land bridge: shields up, the real ocean all round*

![The beach in the afternoon](docs/images/showcase/18_battle_beach_day.jpg)
*The beach in the afternoon*

![Ships at sunset, their wakes on the open water](docs/images/showcase/19_ships_sunset.jpg)
*Ships at sunset, their wakes on the open water*

![Night: shields over the bridge, gunships overhead](docs/images/showcase/20_shields_night.jpg)
*Night: shields over the bridge, gunships overhead*

![Titans and Percivals in the thick of it](docs/images/showcase/21_titans_beams.jpg)
*Titans and Percivals in the thick of it*

![A storm over the battle](docs/images/showcase/22_storm_battle.jpg)
*A storm over the battle*

![Winter: the snow-covered bridge, ships off the beach](docs/images/showcase/23_snow_battle.jpg)
*Winter: the snow-covered bridge, ships off the beach*

![Dusk: a Fatboy goes down](docs/images/showcase/24_fatboy_death_dusk.jpg)
*Dusk: a Fatboy goes down*

![A T2 land factory at work, its machinery building a Pillar](docs/images/showcase/25_factory_building.jpg)
*A T2 land factory at work, its machinery building a Pillar*

![A Fatboy firing at dusk](docs/images/showcase/26_fatboy_firing_dusk.jpg)
*A Fatboy firing at dusk*

![A strategic nuke over Seton's Clutch](docs/images/showcase/27_nuke.jpg)
*A strategic nuke over Seton's Clutch*

![Seton's Clutch Remastered, late afternoon](docs/images/showcase/28_scenery_dusk_bay.jpg)
*Seton's Clutch Remastered, late afternoon*

![The land bridge's coast and the open sea](docs/images/showcase/29_scenery_coast.jpg)
*The land bridge's coast and the open sea*

![The rock hill](docs/images/showcase/30_scenery_rock_hill.jpg)
*The rock hill*

![Rain over the meadows](docs/images/showcase/31_scenery_rain.jpg)
*Rain over the meadows*

![Snow on the rock hill](docs/images/showcase/32_scenery_snow.jpg)
*Snow on the rock hill*

## Simulation (`src/`)

What is built, each part rebuilt from how the original behaves:

- **Start-up:** the game's archives and mods mounted in the original's order; the game's Lua
  dialect ([docs/lua-dialect.md](docs/lua-dialect.md)); blueprint loading that matches the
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
against all of them; the matching now goes on past the 18 minutes. See "Where it stands" above.

Where the original's own behaviour is broken and fixing it does no harm, the engine may fix it in
new games, never while a replay plays. Every such case is listed in
[docs/deviations.md](docs/deviations.md).

### Several cores

The original runs its simulation on one core. Here the parts of a beat that can be worked out ahead
(path searches, steering, aiming, intel and more) run on all cores while the beat runs, and their
results are used only where they are exactly what the one-core order would produce; a check mode
recomputes every one of them and compares. In big battles this is on by default; small games, where it
would cost more than it saves, keep it off. Every replay must play identically on one core and on all
of them. Details: [docs/multicore.md](docs/multicore.md).

New games go further: they use a **parallel order** by default, a deterministic order of our own made
for many cores (the same result on any number of cores and on every machine), while replays of the
original always keep the original's exact order. The lobby's **Simulation Order** option chooses it:
Remastered (default, many cores) or Original (the original's order, one core at a time). Design:
[docs/parallel-mode.md](docs/parallel-mode.md).

What it gains so far, measured on 13 November on a 16-core processor (the parallel order on 16 threads
against the original's order on one): a battle of 16,000 units runs 2.05 times faster, one of 50,000 units
1.90 times (which keeps 50,000 units in real time), and a game of four M28 AIs only 1.06 times, because
the AI's scripts are most of that work and run on one core. That is short of the aim of 3 to 6 times:
what was moved onto the worker threads runs 9 to 16 times faster, but about three quarters of a beat still
runs on one core. A first round on that (five changes, each worth 2 to 9% of a beat) landed on 14 November;
the larger pieces (unit orders, firing, formations) are still to come. The same game results on any number
of threads are checked after every change. Numbers: [docs/benchmarks.md](docs/benchmarks.md).

### Our own AI

A new AI written for this engine (in Lua, with a few native helpers), offered in the lobby as
**Remastered AI** at four levels, with a small settings dialog (personality, aggression, economy,
teacher mode). It reads the map into zones and chokepoints, rates every unit from its blueprint (mods
included), estimates battles, scouts, expands, reclaims, and plays with fair vision; cheating is only
a named option. In test games on Seton's Clutch (16 a set, each compared with the same game before a change) it now wins
24 of 32 against FAF's two AIs. M28 still wins all 16 against it: its navy is too small and its commander
too easily lost, which is what the current work is about. M28's ideas helped shape it; none of M28's code is in it. Design and progress:
[docs/ai-design-goals.md](docs/ai-design-goals.md), [docs/ai-architecture.md](docs/ai-architecture.md).

## Renderer (`render/`)

A renderer behind a small device interface, with a Direct3D 12 and a Vulkan backend, fed by the
simulation through plain data. Details, measurements and known gaps: [render/README.md](render/README.md).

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
  not and in which order: [docs/render-lighting.md](docs/render-lighting.md).
- **Not optimised yet.** Measured on 14 November, a late game at 2560 x 1440 holds 7.7 to 7.9 GB of the
  graphics card's memory with full textures, 5.3 GB with Medium and 3.3 GB with Low. Making it lighter
  for ordinary cards is planned work; the game now reports the card and what it falls back to at start.

## Interface (`ui/`)

The original's interface is written in Lua and drives a small set of engine-side controls. This
track builds that engine side, so the game's own interface scripts, and interface mods, run
unchanged. Details: [ui/README.md](ui/README.md); what is left and in which order:
[docs/ui-roadmap.md](docs/ui-roadmap.md).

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
  objectives). Design of the saves: [docs/save-load.md](docs/save-load.md).

## Platforms

**Windows (x64)** is the platform in daily use, and the only one tested.

**Processor:** any 64-bit processor from about 2009 on (Intel Nehalem, AMD Bulldozer or newer). The
program is built for the `x86-64-v2` level (SSE4.2, POPCNT) and will not start on older ones.

We have only ever played it on one PC (a 16-core processor and a high-end graphics card at 3840 x 2160).
How it runs on an ordinary machine is not known yet; a test on a mid-range PC is planned before anything
is called ready for others.

**Linux and macOS: support exists in parts.** Nobody working on the project has a Linux machine or a Mac, so
we have tested neither on real hardware. Read this as "may work, expect problems". A proper Mac version is
planned after the first Windows release.

- **A Mac player's report** (December 2026, [pull request #17](https://github.com/invictus-1/FA-Remaster/pull/17),
  by axisrow, who also found and fixed what kept the game from building there): on an M5 Pro with 24 GB the game
  builds, opens its window and plays, with sound. That was a session of less than a minute; a longer game has not
  been reported. Saving a game does not work on a Mac yet.
- To start it as a program, from Spotlight or from Steam's list of outside games: `python3 tools/macos_launcher.py
  "<the game's folder>"` writes a launcher into that folder and a shortcut into `~/Applications`, which Spotlight
  finds by "FA Remastered" and by "Supreme Commander" alike (`tools/macos_launcher_test.py` checks what it writes).
  The program opens the Vulkan loader and the shader compiler by their names, and a Mac does not look into
  Homebrew's folders by itself: the launcher sets `DYLD_LIBRARY_PATH` to `/opt/homebrew/lib` and to the build's
  folder, where `libdxcompiler.dylib` must lie (LunarG's Vulkan SDK for macOS has one).
- The headless simulation (`moho64`) builds for Linux (x86-64) and for macOS on Apple Silicon
  (`py tools/build_zig.py --target x86_64-linux-gnu` or `--target aarch64-macos`; on Linux
  itself see [Build](#linux-and-macos)). On 14 November 2026 the Linux build, run in Ubuntu 24.04 under Windows
  (WSL 2), played all sixteen test replays, games with our own AI and with M28, on one thread and on
  sixteen, and the parallel order, each beat for beat as on Windows. Whether a Mac plays a replay
  beat for beat as Windows does is not known.
- The renderer's Vulkan backend has code for Linux (X11 and Wayland) and macOS (through MoltenVK).
  It compiles for both. Its first run off Windows was on 14 November, in the game's window on Linux under
  WSL 2 with a software driver. We have never run it on a real Linux graphics driver or on a Mac.
- The game itself (`moho64ui`) has its Linux and macOS parts written: the window, keys, mouse, sound
  and clipboard through SDL 3, the game's fonts through stb_truetype, and the world drawn by the
  renderer's Vulkan backend on the window. Cross-built from Windows it compiles for both; built on
  Linux or a Mac it links to the system's SDL 3 (`py ui/build_ui.py`). On 14 November it ran in the same
  Ubuntu under WSL 2: its front-end and game tests with the results it has on Windows (46 of 47), and a
  window with the main menu over the map, drawn by the Vulkan backend on a software driver (slowly).
  Some of these parts were tried on Windows through the same code (the SDL input, the stb fonts).
  Details: [docs/ui-platforms.md](docs/ui-platforms.md).

## Multiplayer

FA Remastered is a solo project: there is no multiplayer, and none is planned. For online games, use
FAF (Forged Alliance Forever), which has the community, the servers and its own engine work. FA
Remastered cannot connect to FAF's servers or lobbies.

An early LAN game between copies of FA Remastered was built along the way, and its code is still in
the repository ([docs/ui-net-game.md](docs/ui-net-game.md)), but it is frozen and unsupported. The
simulation stays exactly repeatable all the same, because replays, the tests and the AI work need it.

The engine is MIT licensed, and anyone who wants to build on it is welcome to.

## Build

### Windows

You need [Python 3](https://www.python.org/downloads/) and [Git](https://git-scm.com/downloads). The compiler
is Zig 0.16.0, which comes as a Python package; no Visual Studio and no Windows SDK. In a terminal:

    git clone https://github.com/invictus-1/FA-Remaster.git
    cd FA-Remaster
    py -m pip install ziglang==0.16.0
    py tools/build_zig.py
    py render/build.py
    py ui/build_ui.py

| Command | Makes | What it is |
|---|---|---|
| `py tools/build_zig.py` | `build-zig/moho64.exe` | the simulation, without a picture |
| `py render/build.py` | `build-render/moho64view.exe` | the viewer: replays, recordings, new games |
| `py ui/build_ui.py` | `build-ui/moho64ui.exe` | **the game with its interface** |

Each command stands on its own: to play, the last one is enough. Checked on 11 December 2026 from a fresh copy
of the repository: all three together took about three minutes on a 16-core processor.

**If it does not build:**

- **Many errors such as `C3861: '__builtin_ctzll': identifier not found`:** that is Visual Studio's compiler,
  which cannot build this code. CMake on Windows may pick it by itself. Use the commands above instead.
- **Another version of Zig:** `py -m ziglang version` must say `0.16.0`; newer ones are not tested.
  `py -m pip install ziglang==0.16.0` puts the right one in place.
- **Warnings are normal.** Only a line that says `failed` or `error` matters.
- **Still stuck?** Open an issue with the command you typed and the first error it printed.

For the Vulkan backend, put `dxcompiler.dll` beside the program; see [docs/render-vulkan.md](docs/render-vulkan.md).
`py tools/build_zig.py --tracy` is the profiler build ([docs/profiling.md](docs/profiling.md)).

### Linux and macOS

Nobody on the project has a Linux machine or a Mac, so expect problems (see [Platforms](#platforms)). The
simulation without a picture is built with one of these:

    python3 -m pip install ziglang==0.16.0 && python3 tools/build_zig.py     makes build-zig/moho64
    cmake -B build -G Ninja && cmake --build build                           makes build/moho64 (GCC or Clang)
    ./build.sh                                                               makes build-sh/moho64, without CMake

`build.sh` was rewritten on 11 December 2026. So far it has only been checked from Windows, where it makes the
Linux program with Zig; it has not been tried with GCC or Clang on Linux itself.

The game with its interface needs SDL 3 and is built with `python3 ui/build_ui.py`; details are in
[docs/ui-platforms.md](docs/ui-platforms.md). What the Mac player installed for it (SDL 3, the Vulkan loader, MoltenVK and
a shader compiler) is listed in [pull request #17](https://github.com/invictus-1/FA-Remaster/pull/17); we have
not tried those steps ourselves.

## Run

    moho64ui  --init <the game's init .lua> --window [--remasters <folder>] [--maps <folder>]
    moho64view --fa "<the game's folder>" --init <init .lua> --sim <replay.SCFAReplay>
    moho64    --init <init .lua> [--mods uids.txt] --sim <replay.SCFAReplay> --ticks 600 --log sim.log
    moho64    --init <init .lua> --session <game configuration> [--seed N] --ticks 6000 --log sim.log
    moho64    --init <init .lua> [--mods uids.txt] --rules --check-lua --log out.log

- The init file is the game's own, the Lua file that says which archives and folders to mount
  (with FAF installed, for example FAF's `init_faf.lua` in its `bin` folder).
- `moho64ui` opens the game's main menu; Skirmish leads through the lobby into a game. Its options
  are in [ui/README.md](ui/README.md).
- `moho64view` plays a replay (or a new game, `--session`) in the renderer with a free camera;
  its options are in [render/README.md](render/README.md).
- `moho64` runs the simulation without a picture: a replay, or a new game from the configuration
  a lobby hands over. `--rules` runs the blueprint loader, `--check-lua` compiles every script the
  game can see. `--twice` plays the same game a second time in the same process (a check that
  nothing of the first game is left behind).
- `moho64 --init <init .lua> /map X1CA_001 /diff 2 /faction 1 --ticks 6000` starts a campaign
  operation headless, the way the game's own launcher does (with the campaign's mods).
- On Linux, map the game's Windows paths with `--map "C:/Program Files (x86)/Steam/...=/host/dir"`.
- The engine's fixes to the game's broken scripts ([docs/deviations.md](docs/deviations.md)) are
  the files in `data/fixes/hook/`. They are found in `data/fixes` beside the program or one folder
  up (as when run from `build-zig/`), or where `MOHO64_FIXES_DIR` says; a release ships that folder
  beside the program. Without it the game's scripts run unfixed, and the log says so. They are on
  in new games and off while one of the original's replays plays; `MOHO64_FIXES=0` turns them off.

## Layout

- `src/core`: log, host files, archives, the virtual file system.
- `src/script`: Lua states, the functions every state has, script threads.
- `src/sim`: the simulation. [docs/architecture.md](docs/architecture.md) says where each part is.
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

## Licences

FA Remastered is MIT licensed (see `LICENSE`): use it, change it, build on it.

This is an independent reimplementation. It contains no code or data from the original game, and the
game's files are loaded from the player's own installation at run time.

Third-party code in this repository, each with its licence beside it:
- `third_party/lua/`: Lua 5.0 (MIT licence, Copyright (C) 1994-2003 Tecgraf, PUC-Rio), changed to the
  game's dialect.
- `third_party/zlib/`: zlib 1.3.1's inflate and deflate, unchanged (zlib licence, (C) 1995-2024 Jean-loup Gailly and Mark Adler).
- `third_party/mimalloc/`: mimalloc (MIT, Microsoft Corporation).
- `third_party/tracy/`: the client of the Tracy Profiler 0.14.1 (the release's `public/` folder, unchanged;
  3-clause BSD licence, Copyright (c) 2017-2026 Bartosz Taudul, github.com/wolfpld/tracy). It is built only
  into the profiler build (`build_zig.py --tracy`, [docs/profiling.md](docs/profiling.md)), never into a
  release; Tracy's viewer is not in the repository.
- `render/third_party/fsr1/`: AMD FidelityFX Super Resolution 1 (MIT, Copyright (c) 2021 Advanced
  Micro Devices, Inc.), the upscaler offered as a player's option; `render/fsr1_source.cpp` is made
  from it.
- `render/third_party/fsr3/`: AMD FidelityFX Super Resolution 3.1.5's upscaler shaders (MIT, Copyright
  (C) 2026 Advanced Micro Devices, Inc.), ported onto the renderer's compute shaders.
- `render/third_party/vulkan/`: Khronos Vulkan-Headers 1.3.296, C headers only (Apache-2.0 OR MIT).
- `render/third_party/dxc/`: DirectX Shader Compiler headers `dxcapi.h`, `dxcerrors.h` (University of
  Illinois/NCSA).
- `ui/third_party/pl_mpeg/`: pl_mpeg by Dominic Szablewski (MIT), which decodes the game's movies.
- `ui/third_party/SDL3/`: SDL 3's public headers (zlib licence), for the Linux and Mac builds.
- `ui/third_party/stb/`: stb_truetype by Sean Barrett (public domain or MIT), which draws the game's
  fonts on Linux and Mac.

Not in the repository: `dxcompiler.dll`, Microsoft's DirectX Shader Compiler, used by the Vulkan
backend and to compile Direct3D 12 shaders faster at first start (University of Illinois/NCSA, the
LLVM licence; its licence files ship beside it).

**Forged Alliance Forever (FAF).** FA Remastered is not made by, affiliated with or endorsed by FAF.
FAF's community keeps Forged Alliance alive and maintains the game scripts most players use today;
FA Remastered runs those scripts from the player's own FAF installation and includes none of them
(FAF's game scripts, github.com/FAForever/fa, carry no licence). Where FAF's patches to the original
program (github.com/FAForever/FA-Binary-Patches, MIT) change how the game behaves, this engine behaves
the same way, in its own code, so that FAF's scripts and replays run as they do there.

**M28AI.** The engine is tested with the M28 AI by maudlin27 (github.com/maudlin27/M28AI), run as a
mod from the player's own mods folder. M28AI is licensed CC BY-NC-SA 4.0 (attribution, non-commercial,
share-alike). The engine is MIT; `mods/m28-variant/` is a modified version of M28AI by maudlin27
(https://github.com/maudlin27/M28AI), under CC BY-NC-SA 4.0, non-commercial. It is a separate component
with its own licence (M28's LICENSE, unchanged, is in that folder, and its README lists every change); it
makes the same decisions as M28AI, only faster. No M28 code is in the engine or any other part of this
repository.

Supreme Commander and Forged Alliance are trademarks of their owners.

## Credits

- Gas Powered Games, for Supreme Commander and Forged Alliance.
- The FAF community, for keeping the game alive and its scripts maintained for over a decade.
- maudlin27, for M28AI, the opponent most of the tests are played against.
- The authors of Lua, zlib, mimalloc, FidelityFX Super Resolution, the Vulkan headers, the
  DirectX Shader Compiler, pl_mpeg, SDL, stb and the Tracy Profiler.
