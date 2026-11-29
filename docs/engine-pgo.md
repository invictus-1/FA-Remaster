# A profile-guided build of the engine (2026-11-28)

`tools/build_zig.py --lto --pgo-use <file.profdata>` builds moho64 with link-time optimisation steered by a
profile of real games: which branches are taken, which functions are hot. The results are the plain build's bit
for bit; a beat is 11 to 16 % shorter. It is an option, for the build that is packaged; the daily build stays plain.

## What it gains

Same-moment sets (the builds run at once on separate cores, their places rotated each round), one thread each,
the whole beat against the plain build:

| game | `--lto` | `--lto --pgo-use` | rounds faster than plain |
|---|---|---|---|
| the M28 duel, ticks 4,500-7,500 | -4.5 % | -10.9 % | 6 of 6 |
| four M28 AIs, ticks 12,000-15,000 | -4.3 % | -12.3 % | 6 of 6 |
| four M28 AIs, ticks 30,000-36,000 (one round) | -2.2 % | -15.0 % | 1 of 1 |
| pro replay 6v6_2 (trained on) | -4.4 % | -14.3 % | 4 of 4 |
| pro replay 4v4_3 (the profile never saw it) | -3.7 % | -16.4 % | 6 of 6 |

The AI threads' Lua is 11 to 14 % shorter. With 8 threads in the parallel order: the duel -4.9 %, the four AIs
-9.5 %. The profile alone (no `--lto`) gains about what `--lto` alone does, so the two go together. The machine was
not quiet for these runs (a round of three plain builds at once spread by up to 8 to 11 %), so the 4 % of `--lto`
alone is at the noise's level here; the 11 to 16 % is clear of it. The lead's own check on the unseen replay, wall
time of the whole run, four rounds: `--lto` -3.2 %, `--lto --pgo-use` -12.1 % (-9.3 to -15.9 %).

## What it does not change

Profile data steers inlining, the order of blocks and branches, and which code is kept apart as cold. No
floating-point flag changes. Proof, each against the plain build of the same sources:

- fingerprints identical at 16 threads in the parallel order (four AIs 6,000 beats, the duel to its end), and on
  LAND, Skirmish, MP2 and Naval;
- the pro replays 6v6_2 and setons_2 agree with the original's recordings over 10,800 ticks;
- all 22 pro replays agree with the original over 10,800 ticks on a build from a later tree with the older profile.

A profile that is older than the sources never changes results either: a function edited since loses its counts
(one warning line in `<out>/warnings.txt`, "function control flow change detected (hash mismatch)") and is compiled
as without a profile; everything else keeps its own. What a file's edit can cost at most is its share of the
counts: hpath.cpp 37 %, the Lua VM (lvm.c 14 %, ltable.c 8 %), sim.cpp 4 %, lapi.c 3 %, navigation.cpp 3 %,
collision.cpp 2.5 %. So the profile is made again at a release, or after changes to the path search or the Lua VM.

## The options

- `--pgo-use FILE [--lto]`: the use build. Objects in `<out>/obj-pgo` or `<out>/obj-lto-pgo` (each kind of build
  has its own folder, so none rebuilds another's); a newer profile recompiles everything; the build stamp says
  ", PGO <file>" or ", LTO, PGO <file>". Needs nothing but the profile file: zig's own clang reads it.
- `--pgo-generate DIR --pgo-runtime LIB`: the training build (every file instrumented, three to five times slower;
  never a build to play or to time). Each run writes `DIR/default_<n>.profraw` at its normal end
  (`LLVM_PROFILE_FILE` overrides the name; `%p` in it is the process id).

Both compile from the repository's root with source paths relative to it. The profile names every file-local
function (static, anonymous namespace, lambdas: 2,888 of 6,668 functions, a sixth of the counts) by the source
path as the compiler was given it, so with absolute paths a profile made in one checkout would miss all of them in
another.

## Making a profile

Two things zig 0.16 does not ship are needed for the TRAINING side only; neither is in this repository or in
any program that ships:

- **The profile runtime** for `x86_64-windows-gnu`: built from LLVM's own compiler-rt 21.1.0 sources
  (`compiler-rt-21.1.0.src.tar.xz` of the LLVM project's release 21.1.0: `lib/profile`'s C files with
  `WindowsMMap.c` and `InstrProfilingRuntime.cpp`), compiled by `zig cc -target x86_64-windows-gnu -O2
  -DCOMPILER_RT_HAS_ATOMICS=1` and archived by `zig ar`. The release's ready `clang_rt.profile-x86_64.lib` is an
  MSVC library and does not link here.
- **`llvm-profdata.exe`** of the same LLVM version as zig's clang (21.1.0 for zig 0.16.0), from the release's
  Windows package; it runs by itself.

The instrumented compiles carry `-fprofile-update=atomic` (the worker pool runs the same functions on many threads
at once; plain counter adds would lose counts) and `-mllvm -enable-name-compression=false` (zig's clang compresses
the profile's names with zlib, which that llvm-profdata cannot read).

Then, about 25 minutes:

    py tools/build_zig.py --out build-pgogen --pgo-generate <dir> --pgo-runtime <libclang_rt_profile_mingw.a>
    (the training games with build-pgogen/moho64.exe, each at 1 thread and at all cores: an AI game of four armies
     to 15,000 ticks and an AI duel to its end, in the parallel order; two large replays of the original to 10,800
     ticks; the LAND and Skirmish test replays)
    llvm-profdata merge -o moho64.profdata <dir>/*.profraw
    py tools/build_zig.py --lto --pgo-use moho64.profdata

The first profile (ten runs) is 1.9 MB.

## Build times

| build | full | after one changed file |
|---|---|---|
| plain | 42 s | 2 s |
| `--lto` | 73 s | 50 s |
| `--pgo-use` | 37 s | 4 s |
| `--lto --pgo-use` | 81 s | 56 s |
