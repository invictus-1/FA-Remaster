# Saved games: the design (started 2026-12-06)

Status, 2026-12-06 23:55: the headless program saves and loads (MOHO64_SIMHEAP=1 with MOHO64_SAVE_AT=<tick>:<file>, then
MOHO64_LOAD=<file>; the program's base must be fixed, see part 3). A trial behind switches: no player can reach it yet.

| Game | Saved at | Played on to | Threads | Result against the same game not interrupted by a load |
|---|---|---|---|---|
| 4v4 pro replay (4v4_3) | tick 6000 (49 MB, 0.3 s) | 10,800 | 1 and 4 | identical on all 4,801 ticks |
| replay 42, nine M28 armies | tick 19,000 (307 MB, 3.3 s, 2.2 s of it the collection) | 20,400 | 16 | identical on all 1,401 ticks |

The first form of the file was 291 MB and 4.9 GB.

Corrected 2026-12-24: these runs collected the scripts' garbage before the save, and that is not always without effect.
Of the 54 skirmish maps played with FAF and M28 (31 done so far), SCMP_008, saved at 2673, went another way at beat 3646,
in the saving run too: weak tables lose their dead entries at the collection, beats earlier than in the game not saved.
Without the collection it is identical (4,001 beats; loaded in a new process 1,328). Since then a save keeps the garbage
(MOHO64_SAVE_GC=1 collects, for comparing); that file is 39 MB instead of 30. The size on replay 42: not measured yet.

The calls for a host are in src/sim/saved_game.h (2026-12-07), with a key per install. Tested as a host plays a game
(MOHO64_SIMHEAP=2: played, saved, ended and loaded in one process, every list taken, the sync point's copies on):

| Game | Saved at | Played on to | Threads | Result |
|---|---|---|---|---|
| 4v4_3 | tick 6000 (load 0.27 s) | 10,800 | 4 | identical on all ticks |
| 4v4_3 | tick 10,000 | 10,800 | 4 | identical on all ticks |
| 4v4_3, loaded in a new process at 6000 | saved and loaded again at 8000 | 10,800 | 4 | identical on all ticks |
| replay 42, nine M28 armies | tick 19,000 (310 MB; saved in 2.2 s, loaded in 1.8 s) | 20,400 | 16 | identical on all ticks |

In the three 4v4 runs (the check is younger than the run of replay 42), a host that takes only the loaded game's first lists comes to know what one that took every list since the start
knows (app/host_model.h): effects and decals, running sounds, props gone, made and changed, wreck poses, seen sets.

The campaign (2026-12-07): each of the six missions, recorded while it was walked to its end in the interface's program, saved
at tick 150, halfway and 200 ticks before the end, loaded in the same and in a new process: 36 runs, identical on every tick.
In the interface's program itself (quick save, the program closed, loaded from the menu, played to the victory): identical,
except after a save during a portrait's video, which then plays again from its start (Sim::PostLoadSync, kLoadedWaits).

The builds fix the program's base (tools/fixed_base.py, 2026-12-07). Linux (2026-12-20): `tools/build_zig.py` and
`ui/build_ui.py` link at a fixed address there by themselves, `build.sh` and CMake with `-no-pie`; a game saved at tick
4,000 and loaded in two new processes played on as the one not interrupted (ticks 4,000 to 9,000, random addresses on;
only the headless program so far). Not done for macOS.

Still to do: the interface's side, a loaded game's own replay, the
audit in the interface's program and in a campaign mission, the allocator's speed on a quiet machine, the two-hour game.

## For the interface

1. Make the game's Sim with NewGameSim in place of make_unique<Sim>. One game lies in the block at a time: end the old Sim
   before the new one is made (a restart, a jump back), or the new game cannot be saved (CanSaveGame says so; the log too).
   The menu's flight stays an ordinary Sim. Whatever a host sets in that Sim by itself (a string, a list, as
   sim->sessionMods) it sets inside `simheap::InGame inGame(sim)`: otherwise its memory lies outside the block, and the
   loaded game crashes on it (found by the ui, 2026-12-07).
2. Save between two beats, with the beat worker idle. text: the map, the mods' uids, the time played, what the load dialog
   shows. data: the game's record so far (header and commands), the commands given but not yet played, the interface's own
   state (control groups, camera).
3. Load: ReadSavedGame gives the text and refuses another install's file; CheckSavedGame proves the whole file. Both leave a
   running game alone, so ask them before it is ended: a damaged save then costs nothing. Then mount the saved mods, end the old Sim, LoadGame on the worker thread, sim->MakeRules() for the interface's copy
   of the rules. No LoadRules and no Start. Hand `sync` to the interface before the first beat's.
4. The picture opens the map's file as ever; the first lists hold what has changed since. An EffectEvent's `tick` gives an
   effect's age (an old emitter should not begin its burst again).
5. The record: write the saved record again, then go on appending. The loaded game goes on beat for beat as the unsaved one,
   so the whole record plays back.
6. ui/build_ui.py calls tools/fixed_base.py's fix_base on the linked program, before it is packed or signed.
7. The key file belongs to the install, beside the preferences. Neither it nor a save goes into a problem report.

## The audit's first pass (2026-12-06, 4v4_3 at tick 6000)

MOHO64_SAVE_AUDIT=<file> (core/sim_heap_audit.cpp) lists the words of the block that point outside and the outside words
that point into it. Beside it every writable variable of the compiled objects was read through once. Found and fixed:

| Found | What it would have done |
|---|---|
| the commands' creation number was counted outside the block | after a load the count began at 1 again: a patrol leg queued then could get another place than in the unsaved game |
| the map's height stamp likewise | a worker's kept terrain heights taken for the changed map's |
| the scripts' io table holds the saving process's stdin, stdout, stderr | a crash when the game ends, once the PC was started again |
| scratch lists and caches a thread keeps (simheap::Kept), tables made at their first use (simheap::Outside), the log's and the file system's lists | a load from a running game would have written into memory of the old one |
| the file's build stamp was the linker's time stamp, size and entry point | another build's save could be taken for our own; now the hash of the program's file |

Left on the list, read and harmless: old bytes behind short texts and in the padding of values. The audit has seen one
game at one tick: it runs again on replay 42, a campaign mission and in the interface's program before saving is offered.

### Second pass (2026-12-24: MP3 at 5000, MP2 at 9000, Seton's 3839 at 3000)

Nothing to mend. The scripts hold the three standard files only (renewed by lua_gpg_refiles). What the lists mark OURS was
read one by one: ends of short texts behind their own last byte (blueprint ids; icon paths; in the Sim itself at +1320 the
rest of an older text behind sessionMods, which is two bytes long without mods), and pairs of small numbers that look like an
address when the process's heap happens to lie near 0x320_00000000. A text of unprintable bytes or an empty one is not
known to the list as a text: read its first byte (twice the length) before chasing such a word.

### Third pass (2026-12-31: a 16-minute match played in the interface, saved after questions of every kind)

One real gap, found by ui before this pass: a grid the Sim keeps (RebuildPropGrid) was first built by the interface's question,
outside the block; the loaded game crashed when it was left. Mended with the same for the entity grid, the navigation, a new path
grid, its late changes and the effects' lists (simheap::InGame). The 82 words still marked OURS, read by kind: records of 32 bytes
with a word at +24 are HPathTables::StaleMade, whose last member is a bool and seven bytes of padding (the word's low byte is 00:
false); one word in each of a few large arrays has the form of a hash table's first bucket, which points at the table itself (a table in a
simheap::Kept lies in its thread's own memory and is renewed after a load; concluded from the bytes, not traced); the rest are ends of short texts.

## What it has to do

- Play N beats, save, load in a new process, play on: the same game as one never saved, by the fingerprint
  (sim/fingerprint.h), beat for beat.
- The test that counts: a long, large game with M28 (the original's 32-bit program fails there, GitHub issue 11).
  Chris's 40-minute test game (replay 42, ten armies, nine of them M28) has 437 MB of live Lua data at tick 19800 just
  after a collection, and up to 4.1 GB with the garbage not yet collected.

## The ways considered

| Way | For | Against |
|---|---|---|
| A. Every class writes and reads its fields | could survive an engine update, with version code | about 70,000 lines of simulation, shared tasks, std::function, the whole Lua heap with its coroutines; every later field can be forgotten; weeks |
| B. Session + command stream, played again on load | exists today (a replay), exact | 9.5 ms a beat: about 4 minutes for a 40-minute game, far longer for two hours |
| **C. The simulation's memory as one block, written and put back at the same address** | nothing can be forgotten; the Lua heap and its coroutines come along; loads in seconds (to be measured) | a save fits only the build that made it |

Chosen: C. The save also holds B's data (session and commands so far), which the replay of a loaded game needs anyway.

## Why C can work here

- A beat leaves nothing on the C stack: script threads are Lua 5.0 coroutines, whose stacks are heap blocks.
- The state lives in the Sim (multicore step 1 moved the process-wide variables into it). The mutable statics left in
  src/ look like scratch lists, switches and log bookkeeping (a first grep, not proven: the audit below decides).
- Nothing is computed from where an object lies (docs/two-copies.md, MOHO64_LAYOUT_SHIFT).

## Parts

1. **The block** (src/core/sim_heap): address space reserved at one fixed address, committed as it grows. A size-class
   allocator whose own bookkeeping lies inside the block. One heap for Lua (one thread at a time), one per worker for
   C++ objects, with frees from other threads handed back to the owner. Only the game's Sim uses it; any other Sim (the
   menu's flight, the viewer) stays on today's allocators.
2. **What goes in:** while a thread works for the Sim (its constructor, Start, Tick, PausedBeat, the command calls, the
   worker tasks), operator new takes from the block. delete and Lua's free look at the address. Scratch lists that
   outlive a Sim (thread_local, static) must stay out.
3. **Links to the outside**, to be set again after a load: vtables and function pointers (the program at a fixed
   address, or every save refused when the base differs), Vfs, WorkerPool, files, the events list, the host's flags,
   mutexes and thread ids.
4. **The audit, the safety net:** a check mode that walks the block for values that point into memory outside it, and
   walks the program's statics and thread-locals for values that point into it. Each hit is fixed or listed with its
   reason. Saving is not offered to players before the list is empty.
5. **The file:** header (build stamp, map, mods, tick, time, the interface's own data), the block's used pages
   compressed, the command stream so far, a checksum. Written beside the old one and then renamed, so that a failed
   save never destroys a good one. Another build's file is refused with a plain message.
6. **The hosts:** what the interface and the renderer keep for themselves (standing effects, decals, props gone, wrecks
   seen, selection groups, camera) is either handed out again after a load or saved by them in the header's part.

## Proof, in order

1. The allocator alone: the full gate identical, and no slower than mimalloc (replay 42, B1, B3-16k, quiet machine).
2. Save and load in one process, then in a new process: fingerprints equal to the unsaved game's to the end.
3. The same at several ticks of the pro replays, replay 42 and a two-hour game of eight M28 on Seton's Clutch.
4. The audit's list empty.

## Signing (needed before any player gets saving)

A save is raw memory with function pointers in it: a file from a stranger could run code. So each install makes a
random key of its own, the whole file is authenticated with it, and that is checked BEFORE a byte goes into the block.
A save made on another PC is refused with a plain message.

## Open questions

- (answered 2026-12-24, above: a full Lua collection before the save does change a game, so the garbage is saved too)
- The speed of our allocator against mimalloc's on the Lua heap: locality after a sweep is the risk (a free list per
  page, as mimalloc has, not one per size).
- A save file holds the game's loaded scripts and player names: it must never go into a problem report unasked.
