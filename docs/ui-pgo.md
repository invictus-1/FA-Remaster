# A profile-guided build of the interface's program (2026-12-17)

`py ui/build_ui.py --lto --pgo-use <file.profdata>` builds moho64ui with link-time optimisation steered by a profile of
real play, as `tools/build_zig.py` does for the engine (docs/engine-pgo.md: how a profile is made, which llvm-profdata
reads it, and why a profile changes no results). The everyday build stays plain; the RELEASE is
profile-guided (Chris, 2026-12-17: "yes use the profile build for release make sure this method doesn't cause issues
later if its benefits are legit then yeah lets do it").

## The release's rules (what "no issues later" means)

1. **The same game.** Before a release the profile-guided program gives the plain one's results: the gate's games and
   the 22 pro replays fingerprint for fingerprint (at one thread and at the default), the M28 game of eight AIs, and
   saved games: the save / load test green on the profile-guided program, its games before and after loading the
   plain one's beat for beat. A save does NOT load across the two: a save is a copy of the simulation's memory and
   names the program file it was made by (src/core/sim_heap.cpp, Built), so it is refused as "another build" (the
   game's WrongVersion), as after any update. The release ships one program, so a player meets this only when a
   release changes it, as every update does. (Done: Seton's 6,001 beats, 2026-12-16; the 22 replays 44 of 44 runs, 2026-12-17; the save
   test 2026-12-17: 14 of 14, its save and load 901 and 599 beats the same as the plain program's; the M28 game of eight AIs with the variant,
   SETONS_R, seed 20261207, 30,342 beats at one thread and at the default, 6,102 units each at the end, 2026-12-18.)
2. **A profile made anew for every release, from the recipe below.** `ui/tools/pgo_record.py` merges the runs and
   writes the profile's record (the full commit, its sha256, every run's size, the recipe's count); it refuses an empty
   run, fewer runs than the recipe's (`--expect`), and a training program of another commit.
   `ui/tools/package.py program --profile` REFUSES a profile that is missing, empty, not the file of its record, or made
   from other sources than the checkout's: the program's sources (src, render, third_party, the C and C++ files below
   ui/ and ui/build_ui.py; not ui/'s tests, Lua or notes) changed since the record's commit, or changed or new and not
   yet committed. With `--exe` the program's stamp must name that profile (its file and key), a `--lto` build at this
   commit; a training build is refused. Nothing builds silently slower. The setup program (ui/installer) is a build of its
   own and does not count. One exception, named by hand: `--pgo-changed render/x.cpp,render/y.cpp` for a small mend after the
   training, exactly the files that changed (four at most, all committed); the compiler drops the counts of the functions
   that no longer fit and keeps the others. The names stand in the manifest (`profile`, `changed_since`), and rule 1 is
   shown again for that program, its speed measured beside the one of the training's commit.
3. **One switch back.** `package.py program --plain` stages the plain program (`--build` makes it `--lto`); the manifest says which
   (`profile`: its sha256, commit and runs, or "plain").
4. **Another processor too.** The numbers are measured again on the release test PC (Ryzen 3600, GTX 1080) before the
   first release; if the profile-guided program is not faster there, the release goes out plain.

## How a profile is made

1. A training build: `py ui/build_ui.py --pgo-generate <dir> --pgo-runtime <LLVM's profile runtime for
   x86_64-windows-gnu> --out <folder>`. Several times slower; never a build to play or to time. Windows only: on Linux the
   runtime's writer is likely not pulled in without the driver's `-u` (not tried).
2. Runs of it that end in order, each into a file of its own: `LLVM_PROFILE_FILE=<dir>/<run's name>_%p.profraw` (without
   it every run of one training program is merged into one `default_*.profraw`, and a killed run cannot be seen). A run
   that is killed leaves nothing, a run cut short an EMPTY file. A fresh folder for each recording: pgo_record.py refuses
   a file older than the training program.
3. `py ui/tools/pgo_record.py --runs <dir> --llvm-profdata <exe> --training-exe <the training moho64ui.exe> --out
   moho64ui.profdata --expect <the recipe's runs> --logs <the runs' logs>` (the merge and its record; a run whose log
   lacks the start line "M28AI is our variant" is refused: no idle M28 again), then for the release
   `py ui/tools/package.py program --out <stage> --build --profile moho64ui.profdata` (it builds `--lto --gui --pgo-use`).

The recipe (recipe "ui-pgo 2", since 2026-12-28; the training program at the release's commit, each run to its orderly end; every run
with `--our-mods <checkout>/mods`: a program outside the source tree finds no mods of ours, and without the M28 variant
the M28 AIs stand idle: the M28 runs of the profile of 2026-12-17 had 3 units at tick 4,000 where the plain program's
game had 251; check a run's log for "m28-variant" and its unit count before merging it):
- without the world's picture: M28 with mods, 24,000 frames on 8 threads; SETONS_R with the AIs, 18,000 frames on one
  thread and 36,000 on 8; the game without FAF with its own AIs, 24,000 frames on 4 (new in "ui-pgo 2": many will play it
  so); the lab's quick suite and its replay, timeline, options, scale and long_evening jobs (the last: eight games one
  after another in one run, with FAF and without);
- with the picture (1920x1080): SETONS_R with the AIs 5,400 frames, a forest view without fog 1,800, a fight 3,600, and
  Campaign Mission 1 from the main menu 6,000.
One script of the lab does all of it, in stages (build, games, picture, record, use), and calls a run RED that did not end
in order, left no profile, or played no game (fewer than 100 beats, "the game did not load"): a training program that
starts and finds its script folder missing ends quickly and leaves a profile that is not empty. The record's runs show
what was run. A test that limits a time in milliseconds may be red in the training program, which is several times slower.

The profile of 2026-12-17 (31 runs without the world's picture, then with it: a fight, a forest view on SETONS_R,
Mission 1) is kept in the lab, outside the repository.

## What it gains

Replay 42 in a 1920x1080 window, the middle frame-to-frame time, `--lto --pgo-use` against a plain build of the same
commit (c865ee30), each pair on a quiet PC (nothing else of the lab's running):

| part of the game | plain | profile-guided | |
|---|---|---|---|
| late (game seconds 1780-1870), 2026-12-17 night | 11.49 / 11.69 ms | 10.56 / 10.30 ms | -8 to -12 % |
| mid-game, the pointer over the world (seconds 908-965), four pairs ABBA, 2026-12-17 evening | 9.54 / 9.51 / 9.54 / 9.58 ms | 9.33 / 9.39 / 9.30 / 9.42 ms | -1.9 %, every run faster |

The gain is `--lto` and the profile together (they were not measured apart here; for the engine the profile gains about
what `--lto` alone does). A first mid-game measure, the night before, disagreed (plain 9.47 / 9.61, profile 10.51 /
10.00, two runs each, the cause not found); the four pairs in ABBA order of the evening after are the verdict. One map
and one replay: other maps and the menus were not timed.

2026-12-28, the profile of recipe "ui-pgo 2" (360fc64f, 48 runs): a match of eight M28 AIs played as fast as it goes, to
game minute 8, 1920x1080 window with the picture, on a quiet PC, order ABBABAAB after one uncounted run of each:

| | plain | profile-guided | |
|---|---|---|---|
| beats a second, the whole | 107.0 / 111.6 / 109.2 / 111.9 | 122.0 / 122.2 / 123.3 / 122.6 | +11.5 %, every fast run over every plain one |
| by game minute | | | +8.8 % (minute 8) to +14.4 % (minute 2) |

The frame times were the same in both (about 7.97 ms, at a limit), so this says nothing about frames.

## What it does not change

Games: the profile-guided program against a copy of the plain one, the same start, every column of the game's
fingerprint equal, Lua's too: Seton's 6,001 beats (2026-12-16; the M28 game of that day had its AIs idle, see the
recipe); the 22 pro replays at one thread and at the default, 44 of 44 (2026-12-17). A profile older than the
sources loses only the counts of the functions edited since (docs/engine-pgo.md).
