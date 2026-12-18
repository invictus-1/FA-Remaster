# A profile-guided build of the interface's program (2026-12-17)

`py ui/build_ui.py --lto --pgo-use <file.profdata>` builds moho64ui with link-time optimisation steered by a profile of
real play, as `tools/build_zig.py` does for the engine (docs/engine-pgo.md: how a profile is made, which llvm-profdata
reads it, and why a profile changes no results). It is an option: the daily build stays plain.

## How a profile is made

1. A training build: `py ui/build_ui.py --pgo-generate <dir> --pgo-runtime <LLVM's profile runtime for
   x86_64-windows-gnu> --out <folder>`. Several times slower; never a build to play or to time. Windows only: on Linux the
   runtime's writer is likely not pulled in without the driver's `-u` (not tried).
2. Runs of it that end in order (the program writes `<dir>/default_<n>.profraw` at its normal end; a run that is killed
   leaves nothing, and a run cut short leaves an EMPTY profile: look at each file's size and counts).
3. `llvm-profdata merge -o moho64ui.profdata <dir>/*.profraw`, then `py ui/build_ui.py --lto --pgo-use moho64ui.profdata`.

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

## What it does not change

Games: the profile-guided program against a copy of the plain one, the same start, every column of the game's
fingerprint equal, Lua's too: Seton's 6,001 beats, M28 with mods 4,001 beats (2026-12-16). A profile older than the
sources loses only the counts of the functions edited since (docs/engine-pgo.md).
