<h1 align="center"><img src="docs/images/banner.png" alt="FA Remastered: Supreme Commander: Forged Alliance. Open source, 64-bit engine, bring your own game" width="100%"></h1>

<p align="center"><b>A new 64-bit engine and remaster for Supreme Commander: Forged Alliance.</b><br>
It runs the game's own data, scripts, mods and AIs, with a new renderer, remastered units and maps, and a
simulation that uses more than one core. For solo play, with your own copy of the game (no game files included).</p>

<p align="center"><img src="docs/images/showcase/intro.webp" alt="The original game slides over into FA Remastered in three scenes: a battle, a walker at the beach, a march at night" width="100%"></p>

> [!NOTE]
> **Still young: you may find some bugs.** It is very playable, and much of what players reported since the first release is fixed.
> It works well on the PCs I could test, but an older or weaker PC may still show visual glitches or low frame rates.
>
> **If you spot something, please report it:** *Report a Problem* in the main menu (or Ctrl+F1) puts one zip on your desktop,
> ready for an [issue](https://github.com/invictus-1/FA-Remaster/issues). A screenshot helps a lot with visual issues. Every report makes the
> next version better.

| | |
|---|---|
| ![Where the stream runs into the sea, gunships on patrol](docs/images/showcase/34_stream_beach.jpg) | ![UEF against Cybran on the land bridge: a Monkeylord under fire, a shield behind it](docs/images/showcase/33_battle_land_bridge.jpg) |
| ![An Aeon Galactic Colossus burns a Monkeylord, Harbingers beside it](docs/images/showcase/49_aeon_battle.jpg) | ![A Seraphim Ythotha and its tanks attack a shielded Fatboy](docs/images/showcase/51_seraphim_battle.jpg) |
| ![A UEF battleship passes the cliffs](docs/images/showcase/48_fleets_cliffs.jpg) | ![Night on the land bridge, lit by the guns](docs/images/showcase/35_battle_night.jpg) |
| ![A Percival fires across the river in a storm, the shot mirrored in the puddles](docs/images/showcase/36_battle_rain.jpg) | ![A Monkeylord fires across the snow at dusk](docs/images/showcase/37_battle_snow_dusk.jpg) |
| ![A Percival up close](docs/images/showcase/44_percival_armour.jpg) | ![Gunships over the coast at sunset](docs/images/showcase/45_gunships_sunset.jpg) |

<details>
<summary><b>Original and remastered, side by side</b> (a minute, 14 MB)</summary>

<p align="center"><img src="docs/images/showcase/before_after.webp" alt="Nine short scenes, the original on the left and FA Remastered on the right: the coast, a battle, a walker at the beach, Percivals and Bricks marching past, ships, buildings being built, aircraft, a night march, a nuke" width="100%"></p>

The same units, orders and camera in both. FA Remastered runs with its Ultra preset; the original has no night.
</details>

*Early look: everything is still being worked on and may change.* [More pictures](docs/pictures.md)

> [!WARNING]
> ## This GitHub page is the only official source
> **I work solo, and the installer is only here, under [Releases](https://github.com/invictus-1/FA-Remaster/releases).** There is
> no website. If you find FA Remastered anywhere else, it isn't from me, so be careful what you install.

## Download

You need **Supreme Commander: Forged Alliance** on your PC, started once: from Steam, and GOG is reported to work too. FAF is optional.

1. Get `FARemasteredSetup.exe` from the [newest release](https://github.com/invictus-1/FA-Remaster/releases/latest) and start it.
   It isn't signed yet, so Windows may say it doesn't know the program: *More info*, then *Run anyway*.
2. Pick what you want: factions, maps, texture sizes. The setup downloads only that.
3. Start it from the desktop icon. **The first start and the first match are slow, once:** the game prepares its
   pictures on your PC.

| | |
|---|---|
| **Space** | about 21 GB with everything in standard textures, about 55 GB with FAF's units, the full textures and the Ultra ground; the download is about 11 GB or 32 GB |
| **Graphics** | Direct3D 12 or Vulkan. The game measures your card and picks the settings. 8 GB of graphics memory or more is best; with 4 GB, big battles can get slow |
| **Your own game** | is only read, never changed. Your saves and settings live in their own folder |
| **Updates** | the launcher looks for them and asks before it downloads anything |

**No internet on that PC?** Every release since 1.2 has a list, `FILES_WITHOUT_INTERNET.txt`. Download those files elsewhere, put them in one
folder and start the setup there. It names any file that is missing.

The download holds none of the original game's files; what the game needs of them it takes from your own copy.
Something wrong? **Report a Problem** in the main menu (or Ctrl+F1) puts one zip on your desktop, ready for an
[issue](https://github.com/invictus-1/FA-Remaster/issues).

## Where it stands

| | |
|---|---|
| **Playable now** | Skirmish against AI, the campaign, replays, mods, saving and loading |
| **Same game as the original** | 16 test replays play out identically to their last beat, 22 high-level FAF games over their first 18 minutes |
| **Remastered units** | **All four factions:** every unit and building you can build in the original game, and their wrecks |
| **Remastered maps** | All of the original game's own skirmish maps: new ground, plants and water, their shape unchanged. And my own Seton's Clutch, with new mountains and cliffs, in three sizes, and the first version of it beside them |
| **Computer players** | The game's own, FAF's, and my faster version of maudlin27's [M28AI](https://github.com/maudlin27/M28AI): each team thinks on a core of its own. M28AI works with and without FAF |
| **Next** | Fixes |
| **Platform** | Windows, and **a test version for Linux**; a Mac version may follow later. [Where they stand](docs/details.md#platforms) |

The campaign has been finished by test scripts on every difficulty with every faction, but not yet played through by
hand. So far the game has only been played on one fast PC, on an older one (Ryzen 5 3600, GTX 1080) and, for a short while,
on an old Linux laptop. Expect rough edges.

## What's new

- **The world:** day and night, rain, snow, fog and storms, a real ocean with waves that ships ride, clear shallows
  and streams, land beyond the map's edge.
- **Light:** lamps on units, shots that light the battle at night, ray tracing, FSR 3 upscaling.
- **Units:** remastered models for all four factions that stay close to the originals, with working treads and turrets,
  lamps and fine detail up close. Aeon and Seraphim buildings take shape in a glow of their own.
- **Playing:** a replay timeline with bookmarks, a second screen, a follow camera, saved games, a unit cap of up to
  10,000, the original's best-known cheats, bug reports with one key.
- **Maps:** the original game's own skirmish maps in new looks; *Legacy Map Look* brings the old ones back.
- **Takumi:** my own [map and unit texture tool](render/maptool/README.md), in a first version.

**It's your choice.** Nearly every new look has its own switch, there are presets, and one option called Look brings
the original's lighting and water back, another called Unit Models its units. Most of it switches in the middle of a match, the land beyond the map's edge
included. None of it changes how the game plays.

<details>
<summary><b>Where to find the options</b></summary>

- **Options > Remastered:** a preset at the top, then display and performance, sky and light, ground and weather,
  water, effects and battle, units, picture and camera.
- **In the lobby:** time of day, length of a day, weather, what lies beyond the map's edge, the simulation's order, the
  unit cap, and whether walls and storage count toward it.
- **My own Seton's maps** stand beside the original in the map list. The original game's maps keep their place there; *Legacy Map Look* shows them as
  they were.

Every option with its choices: [docs/details.md](docs/details.md#what-is-new-and-how-to-switch-it).
</details>

## Speed

The same replay in all three: a 35-minute game against seven M28AIs on Seton's Clutch, with FAF's files. How fast each can run it on a
16-core PC, where 1x is the game's normal speed:

| Minute of the game | The original | FA Remastered, original look | FA Remastered, Ultra |
|---|---|---|---|
| 4 to 8 | 7.8x | **11.0x** (1.4 times as fast) | **8.8x** (1.1 times) |
| 8 to 16 | 5.5x | **7.5x** (1.4 times) | **5.8x** (1.1 times) |
| 16 to 24 | 3.0x | **4.9x** (1.6 times) | **3.5x** (1.2 times) |
| 24 to 32 | 1.8x | **3.4x** (1.9 times) | **2.6x** (1.4 times) |
| 32 to 35 | 1.3x | **2.9x** (2.2 times) | **2.2x** (1.7 times) |

*Original look* is my preset *Off* with the game's own models, so it's my engine alone against the original one. *Ultra* is
everything there is, with ray tracing and the remastered units. Ultra drew about 113 pictures a second meanwhile, the original
look about 126 (1080p, RTX 4090). And it's 64-bit, so a long, big game no longer runs into the original's 4 GB memory limit.

(Measured on 30 December 2026, one run after the other within the same half hour. On a quieter day the original reached 8.5x in
minute 4 to 8, and mine on Ultra 10.1x.)

### Without any AI

Isn't it just the AI's thinking that got faster? No. A real 4v4 between eight players on Seton's Clutch, 31 minutes, no AI in it:

| Minute of the game | The original | FA Remastered, original look | FA Remastered, Ultra |
|---|---|---|---|
| 16 to 20 | 7.7x | **15.7x** (2.1 times as fast) | **11.8x** (1.5 times) |
| 20 to 24 | 5.6x | **11.8x** (2.1 times) | **9.4x** (1.7 times) |
| 24 to 28 | 4.5x | **9.9x** (2.2 times) | **6.8x** (1.5 times) |
| 28 to 31 | 3.3x | **7.5x** (2.3 times) | **5.0x** (1.5 times) |

Before minute 16 the original runs into its own top speed of about 10x, so that part would say nothing about the engine.

And a battle and nothing else: 2,000 units, two armies, no AI, no base building:

| Minute of the battle | The original | FA Remastered, original look | FA Remastered, Ultra |
|---|---|---|---|
| 2 | 3.8x | **10.2x** (2.7 times as fast) | **9.7x** (2.5 times) |
| 3 | 4.0x | **11.8x** (2.9 times) | **11.5x** (2.9 times) |
| 4 | 3.4x | **10.7x** (3.1 times) | **9.7x** (2.8 times) |
| 5 | 5.3x | **14.3x** (2.7 times) | **12.5x** (2.4 times) |

Both played the same game: in the battle, every one of the 698,009 random numbers the simulation drew was the same in both
programs, to the last step.

(Measured on 31 December 2026 with version 1.0 on the same PC, two runs each, the second round in the opposite order; the
numbers are the average.)

### Against my own engine

The bigger the battle, the bigger the gap. Against my own engine in early December 2026 (measured on 11 and 12
December; the release is faster still):

| | Before | Now |
|---|---|---|
| A two-hour game with eight M28 AIs, one step of the simulation | 64.9 ms | 50.5 ms |
| A battle of 16,000 units at 1440p, about 12,000 of them in the picture | 51 fps | 74 fps |
| The longest hitch when a new kind of unit first appears | 22 ms | 2 ms |

Every step: [docs/engine-optimisation-progress.md](docs/engine-optimisation-progress.md).

## About this project

This is a for-fun, personal project, made for three reasons. I love Supreme Commander, I play locally, and I wanted
a "remastered" SupCom, so I built one myself. I wanted to see what I could do with AI (it's built with Claude). And I
wanted to mess around with the models in Blender and see my own idea of how these units would look; that part is
just fun.

I share it so anyone can take anything from it and do whatever they like with it. Many choices are personal and won't
suit everyone, and that's fine. **For multiplayer, use [FAF](https://www.faforever.com/):** it has the community and
the servers, and none of that is planned here.

**Found something odd?** Open an [issue](https://github.com/invictus-1/FA-Remaster/issues). A log, a picture or a
short video helps a lot.

## Build

You need your own copy of Forged Alliance, on Steam for example. FAF is your choice (since 22 December 2026): with
it you also get FAF's units, AIs and mods; without it, the original game, its own AIs and M28AI.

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

Each command stands on its own: to play, the last one is enough. Checked on 1 January 2027 from a fresh copy
of the repository: all three together take a few minutes on a 16-core processor.

**Before the first start,** put `dxcompiler.dll`, Microsoft's DirectX Shader Compiler, beside `moho64ui.exe`: the game does
not start without it. If FA Remastered is installed, copy the one from its folder.

**If it does not build:**

- **Many errors such as `C3861: '__builtin_ctzll': identifier not found`:** that is Visual Studio's compiler,
  which cannot build this code. CMake on Windows may pick it by itself. Use the commands above instead.
- **Another version of Zig:** `py -m ziglang version` must say `0.16.0`; newer ones are not tested.
  `py -m pip install ziglang==0.16.0` puts the right one in place.
- **Warnings are normal.** Only a line that says `failed` or `error` matters.
- **Still stuck?** Open an issue with the command you typed and the first error it printed.

More on that compiler and the Vulkan backend: [docs/render-vulkan.md](docs/render-vulkan.md).
`py tools/build_zig.py --tracy` is the profiler build ([docs/profiling.md](docs/profiling.md)).

**Linux and macOS:** [docs/details.md](docs/details.md#linux-and-macos).

## Run

    build-ui/moho64ui.exe --files plain --window      without FAF: the Steam game alone
    build-ui/moho64ui.exe --files faf --window        with FAF, after any game or replay was opened in it once

That opens the main menu; the game's folder is found by itself. Replays and saved games open only the way they were
played. My remastered art goes in with `--remasters <folder>` and `--maps <folder>`. All programs and their
options: [docs/details.md](docs/details.md#run).

## More

| | |
|---|---|
| [How it works, in detail](docs/details.md) | Simulation, renderer, interface, platforms, the folders |
| [How I check that it's the same game](docs/details.md#how-it-is-checked) | Replays compared beat by beat with the original |
| [Where it differs from the original](docs/deviations.md) | Every fix, and why |
| [Several cores](docs/multicore.md) and [my own AI](docs/ai-design-goals.md) | Design and progress |

## Contributing

Bug reports and ideas are very welcome! I write the code alongside my AI assistant for this project, so pull
requests usually won't be merged, but I do read them, and a good idea may make it in with credit to you.

## Licences

FA Remastered is MIT licensed (see `LICENSE`): use it, change it, build on it. It is an independent reimplementation
with no code or data from the original game; the game's files are loaded from your own installation.

**My own work on the remastered models, textures and maps is free for everyone, for any use.** The units' designs and names
and the game itself belong to their owners. The ground, plants and some effects are made with free (CC0) material, and some
plants with TreeGen Studio (MIT); each map's `LICENCES.json` lists its sources.

<details>
<summary><b>Third-party code and its licences</b></summary>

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

Not in the repository: `dxcompiler.dll`, Microsoft's DirectX Shader Compiler, which
compiles the shaders for Direct3D 12 and Vulkan (University of Illinois/NCSA, the
LLVM licence; its licence files ship beside it).
</details>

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
plays as M28AI does, only faster, but for a few marked changes to its decisions. No M28 code is in the engine or any other part of this
repository.

Supreme Commander and Forged Alliance are trademarks of their owners.

## Credits

- Gas Powered Games, for Supreme Commander and Forged Alliance.
- The FAF community, for keeping the game alive and its scripts maintained for over a decade.
- maudlin27, for M28AI, the opponent most of the tests are played against.
- axisrow, for the Mac fixes and the detailed bug reports.
- SimonSchick, for the rest of the no-rush rule and for finding faults in games without FAF.
- Poly Haven, ambientCG, Kenney, Unity Labs and the BlenderKit artists Richard Robert and Felipe Severo, for free textures
  and effects; SamG-Coder and contributors, for TreeGen Studio.
- The authors of Lua, zlib, mimalloc, FidelityFX Super Resolution, the Vulkan headers, the
  DirectX Shader Compiler, pl_mpeg, SDL, stb and the Tracy Profiler.
