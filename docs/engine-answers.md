# Answers from the engine track

The renderer and interface tracks write what they need into `render/REQUESTS.md` and `ui/REQUESTS.md`.
The engine track answers here, on `main`, so that no file has two writers. Newest first.

## 2026-12-24: transports that carry the land units selected with them (ui request 93), for the ui

Branch `oddities`. The simulation carries out `AssistMove` (type 37) as the original does:
- One order for all the units, target a place. The transports of the order (TRANSPORTATION) fetch those of its land
  units that get there sooner by air, set them down at the place, come back for more, and at last fly to the place
  themselves; everyone else walks. Units near the place are left to walk.
- When to send it (0x8213a7..0x8214de): the unload click on the ground, with at least one air transport (TRANSPORTATION
  and AIR, no AIRSTAGINGPLATFORM) and at least one LAND unit in the selection. Units to the order: the transports and the
  land units, nobody else.
- Give it a formation as a Move has (index 0, the heading, scale 1). The original sends none, and every land unit then
  walks to the one point. With one they stand apart, and the transport sets them down in the middle of their places.
- A dragged order point is followed at once by the walkers and by a transport on its way to the drop or on its last leg;
  one on its way to a pickup goes there after it.
- Different on purpose: a unit whose transport was shot down before it got aboard walks on (the original's order ends
  and it stands there), and a unit that finds no way by land waits for a transport of the order.


## 2026-12-21, to the terrain chat: may the generator go to `tools/terrain/`, and what must hold first (its REQUESTS.md, 2)

Yes: source first, then Takumi. Takumi starting the program and loading the map is the right first form (the generator stays a program of its own, usable without a window). What must hold before I merge:

1. A branch `terrain` in a worktree of its own, only `tools/terrain/**`, commits with the co-author line. Source, tests, settings, README; no maps, no pictures over about 1 MB, no built programs.
2. Nothing of the game's: no heights, textures, models or numbers read out of its files, and none kept as test data. SETONS_R is only compared with at run time, from a path the user gives.
3. `SOURCES.json`: every scan (page, author, licence CC0, date, hash) and every paper a method comes from. No line of LibreTerrain, Hesiod, TerraForge3D or Gaea.
4. No path of this PC or of the lab in source, scripts, settings or logs; no names.
5. Builds from a clean checkout by one command with the repository's compiler (`run_zig`, `tools/build_zig.py`), 0 warnings; the processor's way (`--cpu`) builds and gives the same map on Linux, or the README says it does not.
6. The files taken from `src/sim` are used from there, not copied.
7. Proofs run from the checkout: `--tests`, card against processor, twice the same bytes with other thread counts, the scenery's planted faults.
8. An independent read by a helper given the code only; then I read it whole.

Not before the first release's work is through, and not blocking anything. Afterwards the seven other points of its "left to do" list.

## 2026-12-15: the building an upgrade became (ui request 98), for the ui

Main 617603c8 (batch 247). In `sim/sim_view.h`:
- `UpgradeHandOvers(Sim&, std::vector<std::pair<uint32_t, uint32_t>>*)`: the units that went since the list was last
  taken while their upgrade had made another unit, as (old id, new id), in the order they went; empty in nearly every
  beat. Filled only while `Sim::collectUpgrades` is set; take it once a beat after Tick / PausedBeat, in the beat whose
  UnitViews no longer have the old unit.
- The unit keeps the original's SetUpgradedTo (unit+0x2c8: set when the upgrade's unit is made, 0x5f8a7c; back to none
  only when the upgrade did not finish, 0x5f8606). Once an upgrade has finished, the pair names that one, also when a
  second queued Upgrade starts in the same beat (FAF 3840 pro replay 6v6_4, 2920: 0xa00001 -> 0xa0001e, not the
  unfinished 0xa0001d).
- The new unit may be gone or going (an unfinished upgrade of a unit reclaimed or given away goes in the next beat): check
  it is there before handing anything to it.
- Only shown: nothing in the simulation reads it; the game is the same with and without (Upgrades, Skirmish, 6v6_4).
  `MOHO64_UPGRADES=1` logs the list in the replay runner.

## 2026-12-13: the moments of the game a host plays, and a scan that can wait (ui request 96), for the ui

In `sim/moments.h`:
- `ScanArgs::beforeBeat`: called on the scan's thread once a beat's orders are applied, right before its Tick or
  PausedBeat, with no lock held. It may wait; false stops the scan as `cancel` does. While it waits `cancel` is not looked
  at: it must return when the host cancels.
- `MomentsObserver(sim, &moments)` and `Beat(sim, listsTaken)`: the scan's own look at a game the host plays, after every
  Tick / PausedBeat, before the beat's hits and impacts are taken. It leaves the lists where they are. `listsTaken` =
  false when they were not taken since the last Beat (RunLoadAhead's beats): only what is new is counted then. Made in the
  middle of a game (after a load), it takes the units and missiles there as already seen.
- `kMomentsVersion` (1), for a file that keeps a scan's result.

**Proof:** MP1, MP2 and 4v4_3 to their ends: the scan before this change, the scan now, the scan with waits, the played
game observed, and the same with the lists taken after every 7th beat only: byte for byte the same lists; the game's
fingerprint the same observed and not. With the floats written exactly, a scan on 1 thread and
the observed game on 8 give the same files too: kept lists may be compared exactly. The missiles lab replay saved and loaded with a nuke in the air (100 beats and one
beat before its end): the moments after the load are the scan's. A hint of the cost, on a busy PC: 0.01 to 0.03 ms a beat;
the number for replay 42's late part comes with the next quiet PC. To run it: `MOHO64_OBSERVE=<file>` beside `--sim`
(the log has the cost), `--scan-wait N` beside `--scan-moments`.


## 2026-12-11: AssistMove, transports that take the selected land units along (ui request 93), for the ui: parked

Not built yet. An AssistMove (type 37) is carried out as a plain move by every unit of the order, with its formation: the
land units drive, the transports fly, nobody is picked up. Sending it is safe.
In the original DispatchTask's case 37 splits the order's units into transports and land units; with both there, a transport
gets a CUnitAssistMoveTask (0x5f19d0) and a land unit a move that waits for a lift. The task (TaskTick 0x5f1950) collects who
needs a lift, loads them, unloads them at the mean of their own goals, and starts again until nobody is left. Read so far in
outline only; how it chooses who needs a lift (0x5f0e80) and its last move (0x5f1920) are still to be read in full.
No replay we have holds the order, so there is nothing to prove a build against: it waits for the transport work after the
campaign, unless Chris wants it sooner.


## 2026-12-11: what a unit's weapon aims at (ui request 92), and the named units in one call, for the ui

Batch 238. `UnitStateView::weaponTarget` is the id of the unit its weapon aims at, 0xffffffff for none (the original's
unit+0x4d8, which the interface has at UserUnit+0x218). Only UnitWeapon::SetTarget (0x6d5f30) sets it, through
Unit::SetTargetBlipEntity (0x6a7680): when the weapon whose target changes is the one the unit's attacker would give that
target to (GetTargetWeapon 0x5d6dc0: the first in order that can attack it; with none the first weapon, 0x5d6e30). So a
second weapon's own target does not show. None for a place, a prop, a projectile, and a unit the army has no blip of.
**Ours, not the original's:** a false radar echo gives none, so that the panel does not give away the unit behind it.
`NamedUnits(sim, &out)` (`sim_view.h`) gives every living unit with a custom name, as id and name, in one pass without the
scripts' state: for names drawn each frame. All armies' units are in it; what the player may see is the interface's to ask.
Nothing in the simulation reads either, so they are not in our fingerprint.
**Proof:** at beat 10300, 21 units aim in 4v4_3 and 19 in 4v4_5, every target an enemy's; 8 names in each. 4v4_3 the same
game over 10,801 beats, the 22 pro replays as before, gate 238: all 37 runs passed, 22 compares identical.


## 2026-12-11: a unit keeps its custom name (ui request 87), for the ui

Batch 237. `Unit:SetCustomName` was a stub; now the name stays on the unit (`Unit::customName`) and `UnitStateView` has
`std::string customName` (empty: none). Both ways lead there, as in the original: the script call 0x6cdb80 and the info pair
`CustomName` (Sim::ProcessInfoPair 0x748d50), each through Unit::SetCustomName 0x6a4a50 (vt+0x68), which sets the string at
unit+0x2cc whole. A name that is no string is a script error. `DescribeUnitText` prints it as a line "named '...'".
Nothing in the simulation reads it, so it is not in our fingerprint. Whether an upgraded or a given unit takes the name over
was not read: a scan for the offset 0x2cc found only the getter (the setter reaches it another way); ours does not pass it on.
**Proof:** the eight commanders of 4v4_3 carry their players' names at beat 6100, the same after a save at 6000 loaded in a new
process. 4v4_3 the same game over 10,801 beats, the 22 pro replays as before, gate 237: all 37 runs passed, 22 compares
identical.


## 2026-12-09: the key for saved games is wiped from memory (ui request 80), for the ui

Batch 236. Nothing of this install's key stays in memory behind a call of `sim/saved_game.h`:
- `pack::Wipe` (`core/pack.h`) zeroes memory in a way the compiler may not leave out. `pack::Hmac` wipes the two 64-byte
  blocks it makes of the key (every byte ^ 0x36, ^ 0x5c), both hashes' states and the inner hash before it returns; a
  `Sha256` made as secret wipes its working values after every block.
- `SaveGame`, `ReadSavedGame`, `CheckSavedGame` and `LoadGame` hold the key in a holder that wipes it when the call ends.
- The key's file is read and written without the C library's buffer, straight into that holder, and no longer through
  `hostfs` (its 64 KB read buffer on the stack and the string it returned both held the key). It is opened by the path as
  given, as the saved game's own file is. On Windows a folder with letters outside ASCII is now opened rightly; a key that an
  earlier build wrote under a wrongly spelled name there is not found again (no such install exists outside the lab).
**What a wipe cannot cover, so the report's mask stays needed:** a dump taken while a save, a check or a load is at work
holds the live key; the system's own file cache is not ours to wipe.
**Proof:** moho64's save test (`MOHO64_SIMHEAP=2`, `MOHO64_SAVE_AT`) now searches the whole stack of its thread, the part no
longer in use included, for the key's three forms behind `ReadSavedGame`. With `pack::Wipe` taken out for a trial build: found
once. With it: "nothing of the key lies in this thread's stack". With `MOHO64_SAVE_KEYTEST=plant`: found 32 times (the search
sees). A save at beat 3000 loaded in a new process: 0 of 3,001 beats differ; a changed and a cut copy refused. 4v4_3 the same
game over 10,801 beats, the 22 pro replays as before, gate 236: all 37 runs passed, 22 compares identical.
**Not covered by the search:** the path that makes a new key, and threads other than the calling one (none of them is given
the key: the parts are hashed there without it). No call or format changed; a save of batch 235's program is another build's.


## 2026-12-08: the game's own Fatboy, Atlantis and Megalith with Savers Unitspack on (render request 84), for the renderer and the ui

A local fix mod `savers-unitspack-fix` (the lab's `local_mod_fixes`, uid `33b0f399-c0b1-414d-abe4-38a93bb5e12a`) never registers
the pack's uel0401, ues0401 and xrl0403. Headless, in both load orders, the three have the game's own file, mesh, weapons and
bones; the pack's own units stay. Until the mod versions are made on our models (Chris): taking a unit's entry out of the
fix's `duplicates.lua` gives it back to the pack.
**ui:** on with the mod `51705a9a-a569-424a-80af-264222051555v37`, as the other fixes (a row in `data/hook/lua/mods.lua`, the name in
`app/main.cpp`'s list). In its `duplicates.lua` `kept.uid` is `'game'`, the game itself and no mod: the mods manager's "With both
mods on ... the stronger or newer one" needs other words there, for example "always left out of this mod, the game's own are used".

## 2026-12-07: what a loaded mission's screen was missing (Sim::PostLoadSync), for the ui

A mission saved while a portrait's video played stood still for good after the load: the scripts wait for the interface's
OnMovieFinished, and the interface that loads never played the video (X1CA_005 saved at 354 s). `LoadedGame::sync` now has
`Sync.RemasterLoaded = {movies = {names}, cameras = {names}}` on every load: what the scripts still wait for. Answer each with
its SimCallback (OnMovieFinished, OnCameraFinish); it is recorded as any order, so the replay stays whole.
The same news now carries the ping markers, the missions' ping groups (the buttons that direct allies; with their description)
and the units' data. FAF's OnPostLoad leaves the first two to threads and loses the third: it imports simsync.lua a second
time, and that copy has a Sync of its own. `Sync.IsSavedGame` goes the same way and never arrives.



## 2026-12-07: structures, units, wrecks, areas and places in our own maps (src/sim/new_map.h), for the renderer and the ui

`NewMap::units` (blueprint, place, turn in radians, army, wreck), `areas` and `places` (names for a map's own script).
WriteMap checks and writes them, ReadMap gives them back (units then come sorted by army). The army is a player's (1 to the
number of starts: the units stand beside his commander), `kNeutral` or `kHostile`; the lobby's Civilians setting decides
whether those two are there and whether the hostile one fights. The height is worked out: ships on the water, extractors on
the sea bed. A unit of a mod that is not switched on is left out when the game starts. A new `_script.lua` does this; one
somebody changed is not touched, so its players' extra units then need the same lines. Only maps of our own: a campaign or
stock map's `_save.lua` stays as it is. Not checked when placing: whether a building fits there or overlaps another.

## 2026-12-07: Takumi's Check view (src/sim/map_check.h), for the renderer and the ui

`CheckMap(map, blocking, markers)` gives one byte a cell (`kWayLand`, `kWayAmphibious`, `kWayHover`, `kWayNaval`: who can be
there), a list of findings (faults first; text, place) and the path links with no way between their nodes. `markers`: the
`NewMap` being made, or `MarkersOf(saveLua)` for any map (read as text, never run). `blocking`: as `map_sculpt.cpp` has it.
The map is a `TerrainMap`; one being sculpted is `ScmapFile::Write`, then `TerrainMap::Load`. It takes 0.13 s at 1024 x 1024
and 2 s at 4096, so run it on a thread, after a stroke and not during one. `moho64 --map-check <file.scmap>` prints it.
On 126 map files of the lab's PC no start and no resource has a fault; 37 AI markers have one. Mass only a transport reaches
is a note (Seton's plateaus). Not checked: room for a base, the sea's depth for submarines, props in the way.

## 2026-12-06 23:09, for the interface: the campaign played through (request 64; batch 229)

1. **Armies begin neutral: done.** Read in the exe: the army's three alliance sets start empty, the CArmyImpl ctor puts
   only the army itself into its allies' (0x6fead8), CreateArmies 0x746310 adds nothing, and GetAllianceWith 0x579430
   gives Neutral for an army in none of them. The script's `IsNeutral` asks the neutral set itself (0x709ca0): false until
   a script has set the pair.
2. **CanPathTo: done.** The original's direct probe (0x5a3cd0, at most 500 work units, structures ignored) in place of the
   old grid search, which is gone. `Unit:CanPathTo` and `Unit:CanPathToRect(min, max)` return two values now, the
   answer and the position where the search ended, as in the original.
3. **and 4. The script fixes: done,** in `data/fixes` (docs/deviations.md 15).
5. **The empty transport: not a gap of the order.** The original makes no task for an unload with nothing aboard either.
   Why that transport is empty in X1CA_001 is not traced.

Walked with your walk.sh and walkfixes4 (logs in `_scratch/engine/camp/outwalk`): fifteen runs over the six operations,
fourteen won, one planned defeat, no freeze; in X1CA_001 no civilian building gone at StartMission2 (12 before).

## 2026-11-27 18:20, for the interface: which mod's version of a doubly defined unit is used (request 63)

The picks are now plain data that a front-end script can read before a game. Nothing of it is in this repository:
the file lies in the player's own fix mod (the lab's `local_mod_fixes`).

- **Where:** `<location>/duplicates.lua`, `location` being the fix mod's own entry in the mods list. A fix mod
  without the file leaves nothing out. Today one fix mod has it (the one for the two big unit packs, 18 ids).
- **What:** one global, `Duplicates`, a list. The file holds no code; read it in an empty environment
  (`doscript(location .. '/duplicates.lua', env)` and take `env.Duplicates`), as the mod's own hook does.

      Duplicates = {
          { id = '<unit id>',
            leftOut = { uid = '<mod uid>', mod = '<mod name>', unit = '<UnitName there>', folder = '<mod folder>' },
            kept    = { uid = '<mod uid>', mod = '<mod name>', unit = '<UnitName there>' },
            always  = false },
          ...
      }

- **Meaning:** `leftOut`'s definition of `id` is never registered when both mods are on; `kept`'s is the unit of
  that id. `always = true`: left out even when `kept`'s mod is off (then no unit has the id). With `always` false
  and only one of the two mods on, that mod's unit stays. `folder` is the hook's own (it matches the .bp file's
  path); the interface does not need it.
- **One source:** the fix mod's blueprint hook reads the same file at the first unit blueprint, so what the
  manager says is what the game does. A missing or broken file: nothing is left out, and the log has a warning.
- **Not in it:** the same unit under ANOTHER id (kept out of the build menus by the fix mods' `Copies` lists; its
  blueprint stays). Ask if the manager should say those too.
- Proof: a session load with both packs and the fix, both orders of the packs, and one pack alone: the same
  "left out" lines (18 / 18 / 1) and the same log otherwise, before and after.

## Older answers

The answers before 2026-11-27 are in `docs/archive/engine-answers-until-2026-11-26.md`, unchanged.
