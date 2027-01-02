# Deliberate departures from the original

The engine's rule is to do what the original does, mistakes included, because a mistake is often what
other things were tuned around. This file lists the few places where it does something else on purpose,
and the things that look broken and were left alone, with the reason.

Every departure sits behind `Sim::fixes`. It is **on in a new game** and **off while a replay is played
back**, so a recording made by the original still plays as the original did (the replay check uses
exactly that). `MOHO64_FIXES=0` or `=1` in the environment overrides it for a test.

Some fixes change what the game does (2 and 3 below), so a game played with them must be played back with
them too. A replay this engine records of such a game carries a mark: `Options.RemasterFixes = "on"` in the
scenario info of its header (the interface host writes it, `GameSession::StartReplayFile`; the original
ignores option keys it does not know). `Sim::Start` turns the fixes on for a replay with that mark, in
every host (`ScenarioMarksFixes`, `src/sim/replay.h`). The original's replays have no mark and keep them
off (tested: the Economy replay with the mark added plays with the fixes, the same file without it or with
`MOHO64_FIXES=0` without). A game the interface host records with `--replay-out` (its orders, played back
headless with `--session ... --stream ...`) is a played session, not a replay, so it has the fixes as a new
game does.

The fixes made in the game's Lua are hook files in `data/fixes/hook`, laid out like the game's own paths
(`data/fixes/hook/lua/simInit.lua` hooks `/lua/simInit.lua`). With `fixes` the sim state takes them as one
more hook folder, after the init file's (FAF's `/schook`) and before the mods' hooks, the way the game
joins a hook folder to its script; without `fixes` they are not read at all. Every host gets them the same
way, from `Sim::Start`: the folder is found beside the program (`data/fixes`) or one folder up (the
repository's, from `build-zig\`, `build-ui\` or `build-render\`); `MOHO64_FIXES_DIR` names another. The
log says `the engine's script fixes are on: N hook files from ...`, and warns when the folder is missing.
They are written for the FAF build the lab plays (3839); check them again when FAF changes.
Without FAF (the plain game's files: no `/lua/version.lua`) none of them is joined: they repair faults that FAF's
scripts have and the plain game's have not, and the plain game never names the emitter of 12 below. The plain game has
its own few in `data/fixes/plain/hook` ("Without FAF", below).
A fix in the blueprints (4 below) needs the rules state, which the hosts load (`Sim::LoadRules`) before the
session says whether the fixes are on: with the fixes, and only in a game with the mod such a fix is for,
`Sim::Start` loads the rules once more with the same hook files joined (`Sim::RulesFixesWanted`; the log
says `the rules are loaded again with the engine's script fixes`, about one second).

## Departures (on with `Sim::fixes`)

### 1. The unit state "Sacrificing" (2026-10-12; withdrawn 2026-10-21)

- **Withdrawn: the original is not broken here.** FAF's `lua/sim/Unit.lua` calls
  `self:SetUnitState("Sacrificing", ...)` as the first line of `OnStartSacrifice` and of `OnStopSacrifice`, and
  the original engine has no unit state of that name (the 45 names: `EUnitStateTypeInfo::AddEnums` 0x55bbd0).
  This entry assumed both callbacks stop there with `Invalid enum value`. They do not. `SetUnitState`
  (0x6c6d30) calls the type's parse itself (0x6c6e02) instead of `SCR_GetEnum`, and for a name the parse
  cannot read it returns with nothing done and no error (0x6c6e06 -> 0x6c6e64). So in the original both
  callbacks run to their end: the effects, `SetDeathWeaponEnabled(false)`, the scripted `Destroy`, and the
  brain's events. Only `IsUnitState` goes through `SCR_GetEnum` (0x6c5a53) and would raise for the name. FAF
  never calls it with that name.
- **Ours now:** one enum parser as the exe's (`src/sim/enum_arg.h`, 2026-10-21). `SetUnitState` does nothing for
  a name it cannot read, with or without `fixes`, so the callbacks run as in the original. The `fixes` branches
  that kept "Sacrificing" as a state are removed. No replay of the 16 has a sacrifice. One with an Aeon
  engineer's sacrifice would now run the callbacks' scripts, as the original does.
- **Tested** (2026-10-21): `_scratch\engine\session\sac_start.lua` as `MOHO64_START_LUA`, with `MOHO64_FIXES=0` and
  `=1`, gives the same run: OnStartSacrifice at tick 136, OnStopSacrifice at 145, the engineer destroyed at 146,
  and no error.
- Found by reading the exe (helper mp3, 2026-10-21). The number stays, so the entries below keep theirs.

### 2. `ScenarioInfo.HumanPlayers` for a campaign operation (2026-10-16)

- **What is broken:** FAF's `lua/cinematics.lua` (`SetInvincible`, lines 49 and 53, which `ExitNISMode`
  calls at the end of every in-game cinematic) goes through `ScenarioInfo.HumanPlayers`, a list of army
  indices. Only FAF's co-op launch makes it; a campaign operation started on its own (the stock X1CA
  operations, FAF's `SinglePlayerLaunch`) has none, so `SetInvincible` stops with `attempt to call a nil
  value` and takes the cinematic's thread with it. In X1CA_001 that is `IntroNISPart2`
  (`x1ca_001_script.lua:549`): the operation never starts its first mission. The stock game's
  `cinematics.lua` named army 1 there instead.
- **What we do:** `data/fixes/hook/lua/simInit.lua` wraps `BeginSession`: when nobody made
  `ScenarioInfo.HumanPlayers`, it becomes the armies whose `ArmySetup` entry says `Human`, in army order
  (the armies `SimObjectives.lua:1018-1024` picks for `'HumanPlayers'`), as the session begins and before
  the map's script runs. A list made by someone else (FAF's co-op) is kept.
- **Why it is safe, what it changes:** in FAF 3839 and the stock maps only `cinematics.lua` reads the
  table; a skirmish never does. In a single-player operation the list is `{1}`, which is what the stock
  game's `cinematics.lua` used. It changes the game: the cinematics end and the operations go on (the
  original stalls), hence the replay mark above.
- **Tested:** X1CA_001 headless (`/map X1CA_001 /diff 2 /faction 1 --seed 1234`, with the interface's
  movie, faction and camera answers stood in by a test file). Without the fix (or `MOHO64_FIXES=0`):
  `cinematics.lua:53: attempt to call a nil value` at tick 315 from `x1ca_001_script.lua:549`, and
  `ScenarioInfo.MissionNumber` stays nil. With it: `HumanPlayers = {1}`, `ExitNISMode` at tick 315 runs
  `UnflagUnkillable(1)`, mission 1 starts (`MissionNumber` 1, objectives `M1P1`, `M1S1`, `M1S2`), no script
  error in 6000 ticks.

### 3. Area triggers (2026-10-16)

- **What is broken:** FAF's `lua/scenariotriggers.lua` (`AreaTriggerThread`, behind every
  `CreateAreaTrigger` / `CreateMultipleAreaTrigger`) asks `ScenarioUtilities.lua` for `GetUnitsInArea`
  (line 100) and `FindUnitInArea` (line 105), which FAF 3839 does not have: the thread stops with `access to
  nonexistent global variable` at its first look, and no area trigger ever fires. The same file has the two
  helpers under other names, `GetUnitsInMultiRect(category, rects, aiBrain, requireBuilt)` (the units and
  their count) and `FindUnitInMultiRect(rects, category, aiBrain, requireBuilt)` (the first unit, or
  nothing). And a trigger with a unit count compares the wrong way round (line 101, `unitCount >= amount`):
  `CreateAreaTrigger`'s own notes and TauntManager's `AddAreaTaunt` (">= number") say it fires when there
  are at least that many units (with `lessThan`: fewer), as the stock game's did; as written it would fire
  at once on an empty area. Users: X1CA_001 (the player's first base kill, `M1FirstBaseDestroyed`),
  X1CA_003 (the carriers' 10-aircraft triggers), the tutorial, `AddAreaTaunt` (X1CA_002, X1CA_004).
- **What we do:** `data/fixes/hook/lua/sim/ScenarioUtilities.lua` gives the two helpers the names the
  caller uses, with the arguments in the caller's order (a build that has its own keeps it);
  `data/fixes/hook/lua/scenariotriggers.lua` defines `AreaTriggerThread` again with the comparison as the
  notes say (`count >= unitCount`), the rest as it was (the areas, the unit or units handed to the
  callback, the TriggerManager and the name first for a named trigger, once only or every tick).
- **Why it is safe, what it changes:** what counts as a unit in the area is FAF's own helpers' rule, left
  as it is (a brain must be given; `GetUnitsInRect` has the original's grid-cell answer; a dying unit counts
  until it is gone). It changes the game: area triggers fire (the original's never do), hence the replay
  mark above.
- **Tested:** the same X1CA_001 run, with orders. Destroying the 16 Order Aeon construction units in
  `M1_North_Base_Area` at tick 1010 fires `M1FirstBaseDestroyed` in the next beat (`M1BaseDialoguePlayer`
  false at 1011, true at 1012); before, no trigger fires. Seven test triggers around the player's
  commander (55 of his units in the rect): "at least 55" and "fewer than 1055" fire, "at least 1055" and
  "fewer than 55" do not, "any unit" fires, "no unit" does not, a named one gets the TriggerManager and its
  name. With only the names given and FAF's comparison left, "at least 1055" fires and "fewer than 1055"
  does not. Without the fixes, `FindUnitInArea` errors as above.

### 4. The stock campaign mod's weapons (2026-10-16)

- **What is broken:** a campaign operation started the way FAF's `SinglePlayerLaunch.lua` starts it
  (`/map X1CA_00n`: `StartCommandLineSession` 365-393, `SetupCampaignSession` line 124, `mods.lua`
  `GetCampaignMods` 718-726) runs with the stock game's mod "Supreme Commander Campaign Branch" (uid
  `6AAFE20A-E851-11DB-B8BE-ECC755D89593`, `mods.scd` `/mods/CampaignBranch/all_units.bp`, which FAF's init
  file mounts): GPG's balance for the campaigns, one `Merge = true` blueprint per unit with the stock game's
  2007 Weapon lists. FAF's `Blueprints.lua` (`StoreBlueprint` 449-452, `BlueprintMerged`) merges them by
  position, and FAF's lists have weapons the stock ones had not (each commander's `AutoOverCharge`, third;
  dummy weapons first; the transports' `GuidanceSystem`; ...): from there on each FAF weapon takes the label
  and the values of another. 37 unit blueprints: the four commanders, the Seraphim support commander and
  its six presets, the T1 mobile and T2 mobile anti-air of the four factions, the T1 transports, the T3
  bombers, two T3 air-superiority fighters, the Aeon T3 anti-air gunship, the Cybran cruiser and carrier,
  Atlantis, the Loyalist, the Monkeylord, the Othuum and the Seraphim sniper bot (e.g. the UEF commander:
  `TacMissile` on the auto-overcharge weapon, two `DeathWeapon`s, the one in fifth place switched on by the
  nuke enhancement; the Cybran commander's gun on the dummy weapon). The scripts then stop where they ask
  for a weapon by a label that is gone: `acuunit.lua:153` (`ResetRightArm`, each time a commander puts its
  build arm away), `ual0001_script.lua:276` (the Aeon commander's range upgrade), `xsl0301_script.lua:53`
  (each Seraphim support commander made). The original does the same: it is the game's Lua, the FAF exe has
  no hand in it (`SetAutoOvercharge` and `NeedsUpgrade` are not in the exe at all; `ChangeMaxRadius` is its
  binding 0x6d9c80 and works: the nil is the missing weapon). A lobby game, FAF's co-op included, takes only
  the mods chosen there, and this one is not selectable, so FAF players do not meet it.
- **What we do:** `data/fixes/hook/lua/system/Blueprints.lua` merges that mod's weapons by label instead, as
  FAF's own `MergeWeaponByLabel` does: each of the mod's weapons into FAF's weapon of the same label; one
  FAF's unit no longer has is left out (8: `url0303` EMP, `urs0202` and `urs0303` Zapper, `url0402`
  DeathWeapon, `uea0303` RightBeam, `ura0303` Missiles2, and two labels GPG's file has twice, `ues0401`
  MissileRack03 and `xaa0305` AAGun01); FAF's weapons the mod does not name keep FAF's values. The Colossus's two
  claws keep FAF's `TargetRestrictDisallow` (2026-12-07): the stock script (`aeonweapons.lua`, `ADFTractorClaw`)
  refused structures, commanders, experimentals, ships and support commanders itself, FAF's leaves that to the
  blueprint, and the mod's value is the stock `UNTARGETABLE`. Seen in X1CA_001: the claws lifted the town's houses
  and dropped them beside others (`StructureUnit.lua` 824 / 825); a commander could have been lifted too. The rest of the
  mod (economy, defence, intel, physics, and each weapon's values) merges as before. The fix is in the rules
  state, so `Sim::Start` loads the rules again for a game with that mod (above). The log says `moho64 fix:
  the stock campaign mod's weapons merged by label in 31 units (8 of its weapons left out)` (31 blueprints
  of the mod, 37 with the support commander's presets made from one of them).
  The turret's bones (`TurretBone*`) stay FAF's too (2026-12-07): they name the model, not the balance. Eight units differ;
  the Cybran battleship's two anti-missile zappers had a muzzle bone its model lacks, so FAF's `weapon.lua` set up no
  turret for them.
- **Why it is safe, what it changes:** every unit keeps FAF's weapon list, labels and order (each of the
  675 unit blueprints of a game without the mod has the same weapon labels; the mod adds 5 spawn dummies of
  its own), with GPG's campaign values on the weapons the two have in common, as GPG meant the mod. Only a
  game with that mod changes, hence the replay mark. The interface host's own copy of the blueprints (its
  interface state) is not the simulation's and still has the merge by position.
- **Tested:** X1CA_002..006 headless (`/map X1CA_00n /diff 2 /faction 1 --seed 1234`, the stand-in test
  file, 2000 ticks), which since 2026-10-16 takes the campaign's mods as `SetupCampaignSession` does: with
  the other fixes and not this one `acuunit.lua:153` (003: 6 times, 004: once), `ual0001_script.lua:276`
  (003) and `xsl0301_script.lua:53` (006), as the interface host logged them; with it none, and no other
  script error, in 2000 ticks and in 9000 (002 and 006 end before, at 3464 and 7094, when the commander
  nobody plays is killed). The 13 replays play as before (the fix is off in a replay of the original).

### 5. A neighbour without an EntityId (2026-10-19)

- **What is broken:** the engine tells a structure about every unit of its army that touches its footprint
  (`OnAdjacentTo` when one is finished, `OnNotAdjacentTo` when one goes), with no category test; the original's
  `CollectAllOverlapping` 0x62d460 does the same. FAF's anchor dummy `ZXA0003` (made by `defaultcomponents.lua`
  898 and `TConstructionPodUnit.lua` 16: the Fatboy's, an engineering station's) is such a unit, but its
  `OnCreate` replaces `DummyUnit.OnCreate` without calling it, so it never gets an `EntityId`. FAF's
  `StructureUnit.lua` then indexes its `AdjacentUnits` table with nil and stops with `table index is nil`
  (line 824 in `OnNotAdjacentTo`, line 785 in `OnAdjacentTo`). Seen in the interface chat's showcase battle
  (Seton's Clutch Remastered, UEF against UEF): a dying Fatboy's death blast kills the anti-air gun beside it.
  The original prints the same error; it does no harm beyond the log line, since nothing after the failing line
  would have done anything for a dummy.
- **What we do:** `data/fixes/hook/lua/sim/units/StructureUnit.lua` wraps the two handlers: when the other unit
  has no `EntityId` they return at the point where FAF's would stop, after doing exactly what FAF's do before it
  (for `OnAdjacentTo`, both `AdjacentUnits` tables are made). Every other call goes to FAF's handlers unchanged.
- **Why it is safe, what it changes:** the engine's adjacency stays the original's; no buff, effect or table
  entry that the original would have made is made or left out. Only the error line goes, so a game plays the
  same with or without the fix (no replay mark needed for it).
- **Tested:** the showcase battle's replay to tick 2600 (`--init _scratch\ui\showcase\init_showcase.lua`):
  `MOHO64_FIXES=0` logs the error and its traceback once; `MOHO64_FIXES=1` logs the hook (`Hooked
  /lua/sim/units/structureunit.lua`) and no error, and every other log line is the same.

### 6. The profile clock (2026-10-21)

- **What is broken:** `GetSystemTimeSecondsOnlyForProfileUse` answers the PC's clock, in the sim too. FAF's sim
  scripts only log and profile with it, but one of those logs changes the sim's Lua state:
  - FAF's `lua/SimCallbacks.lua` `DoCallback` times every sim callback (the orders a player's interface sends).
  - When one took more than 5 ms of real time, it writes a "Time to process ..." line with the time in it, a string
    whose text differs run to run.
  - It also calls `GetCurrentCommandSourceArmy` -> SimUtils `GetArmyOfCommandSource`, whose first call makes the
    table `CommandSourceToArmyMap`.

  So how fast the PC was at that moment changed the sim's Lua heap, the collector's moments, and the serial of every
  Lua object made after it. Our Lua hashes object keys by that serial, so `pairs()` over object-keyed tables could
  change order.
  - Seen: Subs in the gate's both-modes check (batch 3), the object serial one apart from beat 439.
  - Seen: two plain runs of Transports, the heap 1 KB apart on 25 of 430 beats.
  - Proven with a debug clock: every callback "slow" moves the table's beat from 540 to 100; none slow means never.
- **What we do:** with `Sim::fixes` the sim's `GetSystemTimeSecondsOnlyForProfileUse` answers the game time
  (`GetGameTimeSeconds`), so a callback always takes 0 s. `MOHO64_REAL_PROFILE_CLOCK=1` gives the PC's clock back,
  for profiling scripts. The interface's clock is untouched.
- **Why it is safe, what it changes:**
  - Every sim-side use in FAF's scripts and in the lab's mods only logs or profiles. Read in full: SimCallbacks,
    NavGenerator, MarkerUtilities, ScenarioUtilities, the AI Grid helpers, Profiler; M28Map, M28Profiler;
    AI-Uveso.
  - What changes is logs only: no "Time to process" lines, and generation times of 0 s. M28's profiler, when someone
    switches it on, measures game time.
  - The object serials differ from a run without the fix, which can change the order of object-keyed walks, so a
    game played with it is played back with it (the replay mark).
- **Tested:**
  - Subs and Transports, four runs at once each with `MOHO64_FIXES=1`: state and Lua part (heap, threshold, object
    serial) identical on every beat (1,721 / 2,212).
  - With `MOHO64_REAL_PROFILE_CLOCK=1` the Lua part differs again in two of three Transports runs (163 and 191 beats).
  - The gate's replays play with the fixes off, so they are unchanged. With 6-10 built in, the 15 gate replays at n = 1
    and n = 32 have fingerprints identical to main's build on every beat (the MP1 cut, 3,000 beats, too).
- **In the gate** (the original's replays, fixes off): `MOHO64_PROFILE_CLOCK=game` gives the game time with the fixes
  off too. The gate sets it in every mode, so the replays' Lua objects no longer depend on how busy the PC is.
  - It changes no replay's sim state, so the marks hold. The 15 gate replays with the real clock and with the game
    clock, at once, under gate load (8 runs together): the state is identical on every beat in all 15. With the real
    clock, the object serial differed in 10 of them.
  - The gate's n = 1 / n = cores pairs with the game clock, under the same load: heap and object serial identical on
    every beat in all 15 (the real clock in the same test: Transports' heap 187 beats apart).
  - A player who plays back a replay keeps the original's clock.

### 7. The energy manager's walks (2026-10-21)

- **What is broken:** FAF's `lua/aibrains/components/EnergyManagerBrainComponent.lua` (every army's brain) keeps its
  energy-dependent units and shields, and its mass fabricators, in weak-valued tables keyed by EntityId. It walks them
  in the tables' own order:
  - `OnEnergyTrigger`: the depleted and viable walks, lines 296 and 311;
  - `ToggleEnergyExcessUnitsThread`: lines 174 and 210, each taking the FIRST eligible fabricator.

  A weak table's order depends on when the Lua collector last ran. The collector clears the entries of units that
  died; Lua 5.0 reuses a cleared node only for a key whose main position it is, and a rehash lays out only the live
  entries. The collector's moments depend on everything else in the heap (see 6), and on two players' PCs they
  differ. So shields switched off and on, and fabricators toggled, in an order that could differ between two copies
  of one game.
  - Seen in MP2 with collections forced at other moments (`MOHO64_GC_DUE`): army 2's six shields drop at beat 10505
    in another order. They come back in that order, and at 10645 two shield meshes take each other's entity ids:
    the game state parts there.
  - The original has the same Lua and scripts, so the same exposure.
- **What we do:** `data/fixes/hook/lua/aibrains/components/EnergyManagerBrainComponent.lua`. FAF's two functions,
  copied unchanged (FAF's MIT notice kept), except that the four walks visit the keys in EntityId order.
  - EntityIds are digit strings: shorter is smaller, then by text, which is by value.
  - Not by `tonumber`: the sim's Lua numbers are single floats, and entity ids above 2^24 (a shield's `0x40100000`
    and `0x40100001`) fall on one float. A first version that compared them as numbers still let the table's order
    through.
- **Why it is safe, what it changes:** the same units get the same calls, in an order that no longer depends on the
  collector. A game played with it is played back with it.
- **Tested:**
  - MP2 with `MOHO64_FIXES=1`, normal against `MOHO64_GC_DUE=5` and `=13` (hundreds of extra collections): identical
    on all 11,804 beats. Without the fixes they part at 10645 (and with the number-compare version, at 8529).
  - Skirmish (M28, mods): identical on all 3,120.
  - The other 13 gate replays (bench, LAND, AIR, Naval, Experimental, Economy, Transports, Missiles, Subs, Engineers,
    Upgrades, Experimental2, MP3), the same three ways: identical on every beat. With 7-10 and 6 on, the collector's
    moments no longer reach the game state in any of them, nor the object serials; only the heap's size and the
    threshold differ, as they must when the collector runs at other times.
  - The hook loads ("Hooked /lua/aibrains/components/energymanagerbraincomponent.lua") with no error in a played B2
    session.

### 8. The jammer manager's walk (2026-10-21)

- **What is broken:** FAF's `JammerManagerBrainComponent.JammingToggleThread` (every brain) walks its jammers, a
  weak table keyed by EntityId, in the table's own order. It forks a thread for each one due, and those threads switch
  the jammers' intel off and on in that order. A destroyed jammer also stays in the table until the collector clears
  it, so whether it still got a (useless) thread depended on the collector too. A different thread count changes the
  object serials (see 6).
- **What we do:** `data/fixes/hook/lua/aibrains/components/JammerManagerBrainComponent.lua`. The thread, copied (FAF's
  MIT notice kept), walks in EntityId order and passes over a destroyed jammer, as FAF's does once the collector has
  cleared it.
- **Why it is safe, what it changes:** live jammers get exactly FAF's treatment; only the order, and the useless
  thread for a dead one, change.
- **Tested:** in the same runs as 7 (it is on in every one); the hook loads with no error in the B2 session.

### 9. A trash bag's order (2026-10-21)

- **What is broken:** FAF's `TrashBag` (`lua/system/trashbag.lua`: every unit, projectile and effect keeps its
  objects in one) is a weak-valued table.
  - `Add` puts an object at `table.getn(bag) + 1`. Lua 5.0's `getn` counts from 1 to the first nil, and an entry the
    collector cleared (an object nothing else held) is such a nil.
  - `Destroy` destroys what is left in the table's own order.

  So where a new object went, and in what order a dying unit's entities, threads and effects were destroyed, depended
  on when the collector last ran. Entity destroy order is the order of `OnDestroy` and of the destroy queue.
- **What we do:** `data/fixes/hook/lua/system/trashbag.lua` (our own code).
  - A bag numbers its objects itself, 1, 2, 3, ... from its last `Destroy`, with the count kept in a weak-keyed table
    beside the bag, not in it.
  - `Destroy` goes through them in that order, including any an object's `Destroy` adds meanwhile.
  - Anything a script put in without `Add` goes last, in the table's order, as before.
- **Why it is safe, what it changes:**
  - A bag with no cleared entry puts every object where FAF's would and destroys them in the same order.
  - A cleared entry (the object is garbage, gone or destroyed already) no longer moves later objects.
  - `Add` gets cheaper (no counting).
- **Tested:** in the same runs as 7; the hook loads ("Hooked /lua/system/trashbag.lua") with no error in the B2
  session.

### 10. The FAF AI's reclaim sums (2026-10-21)

- **What is broken:** the reclaim grid of FAF's own AIs (`lua/AI/GridReclaim.lua`, set up by its turtle AI; not M28)
  sums each cell's mass and energy over a weak table keyed by EntityId, in the table's own order
  (`GridReclaim.UpdateCell`). A float sum in another order can come out one bit apart, and the AI compares these
  totals. A destroyed prop the cell did not drop also counts until the collector clears it.
- **What we do:** `data/fixes/hook/lua/AI/GridReclaim.lua` runs FAF's `UpdateCell` (its count and debug view), then
  sums the two totals again in EntityId order without destroyed props.
  The EntityId order (2026-10-23): each id's digits left-padded with zeros to 12 places (worked out once per id) are
  in that order under Lua's own string order; a cell keeps its sorted ids from its last update, drops the ones gone
  and merges in the new ones, sorted in C. The first version's comparator (`tostring` and `string.len` per
  comparison, every id sorted at every update) was 187 million calls and 16% of the Lua of a one-hour M28 game (B1).
  Anything that is not a plain digit string, or two ids with the same text, take that comparator still.
  The cells' cache (2026-11-07, `Remastered.ReclaimCellTotals`, script/fastlib_reclaim.cpp): an update re-read every
  entry of its cell (B1, 12,000 beats: 15,461 updates of 527 entries on average, 3.7 s), though 99.3% of them were as at
  the cell's last update. Each cell now keeps its entries (key text, prop, the prop's write stamp, its handle's box,
  the three values); an entry whose key, prop and stamp are the same and whose three fields are the prop's own is taken
  from it, the rest read as before in `lua_next`'s order, liveness read again for every entry, and the totals summed as
  before. The write stamp is the Lua VM's (`Table::wstamp`, lobject.h: every store into a table bumps it, in the
  struct's padding, so no table grows), read through `lua_gpg_tablestamp`; the entries come from
  `lua_gpg_tablepairs` (no call per entry). Same results by construction: `MOHO64_VERIFY_RECLAIM=1` runs the full
  re-sum beside it at every update and stops at any bit of difference: none in B1 (12,000 beats, parallel order, 16
  threads, 15,461 updates) and MP1 played with the fixes (20,000 beats, 10,159 updates); B1's fingerprints and Lua heap
  identical to main's. B1: 3.7 s to 0.8 s.
- **Why it is safe, what it changes:** the totals are FAF's, summed in a fixed order, and without the entries the
  collector would have cleared anyway. They only matter in a game with that AI.
- **Tested:**
  - A played session with FAF's turtle AI against its adaptive AI (Winter Duel, B2's set-up with those two
    personalities, 3,000 beats), normal against `MOHO64_GC_DUE=5` and `=13`: identical on all 3,001 beats.
  - The hook loads ("Hooked /lua/ai/gridreclaim.lua") with no new error. The session logs FAF's own
    `gridpresence.lua(168)` error twice, with and without the fixes alike.

### 11. The replay client's dropped orders (2026-11-04)

- **What is broken:** in FAF 3839 the replay's one client (`CClientBase::UpdateState` 0x53c550) passes a beat's
  messages on only while a flag is set, and only the beat's start sets it; a `SetCommandSource` that gives the
  client a source again does not. So a replay loses whatever comes before its first Advance, and after a player's
  `CommandSourceTerminated` everything the other players ordered in that beat (FAF 3840 repaired it: "replay
  desyncs after a player died"). A live game never lost those orders: each player's client is merged on its own.
- **What we do:** the replay of a game the original played (no fixes) is played with the drop, by its version's
  rules (`CommandStream::ReplayClientPasses`, engine-ref/specs/faf3840.md 2.1). The replay of a game this engine
  played (its mark turns the fixes on) is played as 3840 plays it, whatever its version: its live orders never went
  through such a merge, so dropping them would make its replay differ from the game.
- **Why it is safe, what it changes:** only replays of this engine's own 3839 games, and only in a beat where a player
  was terminated (or before the first Advance). Nothing else of the stream is touched.

### 12. Remaster aliases of emitter files (2026-11-04)

- **What it is for:** the remastered renderer gives each use of a shared stock emitter file a look of its own.
  Chris, 2026-11-04: each use of `/effects/emitters/small_test_fire.bp` (the stock small fireball) gets a fireball
  of its own. A use is one table of `EffectTemplates.lua` that holds the file: ten distinct tables, found by walking
  every table reachable from a session's `_G`. Four are literal: `ExplosionSmall`, `ExplosionSmallAir`,
  `FireCloudMed01`, `FireCloudSml01`. Six are `table.concatenate` copies of those: `ExplosionEffectsSml01`,
  `ExplosionEffectsMed01` (= `ExplosionEffectsDefault01`), `DefaultHitExplosion01`, `DefaultHitExplosion02`,
  `DefaultMissileHit01` (= `CMissileHit01`) and `CMissileHit02`.
- **What we do:** the table of aliases is compiled in, `src/sim/effect_aliases.cpp` (`moho::EffectAliases()`:
  alias path, stock path). One table serves the engine and the renderer, so they cannot drift. With the fixes:
  - `data/fixes/hook/lua/effecttemplates.lua` changes the one entry of each of the ten tables in place, at the same
    index, to its alias, under `/effects/emitters/remaster/`.
  - `Sim::Start` registers each alias as its stock emitter's blueprint, which is all the sim reads of one: kind and
    Lifetime (`SimBlueprints::AddEffectAlias`).
  - After `BeginSession`, `Sim::Start` checks that every remaster path in `EffectTemplates.lua`'s tables is
    registered, and warns otherwise. The log says `10 remaster aliases of emitter files registered` and
    `EffectTemplates.lua names 10 remaster aliases, all registered`.
  - The renderer draws an alias as its stock file unless a remastered look overrides it.
  - `MOHO64_DEBUG_FXBP` also names each alias the first time an effect is made from it.
- **Why it is safe, what it changes:** nothing the sim computes. The effect is the one the stock path made: the same
  calls, the same blueprint values, no draw. No game file goes into the repository: the alias is the stock
  blueprint's values under another id, made in the engine, so no Lua blueprint fix (and no second rules load) is
  needed. The original's replays play without the fixes, so with the stock paths.

### 13. A UEF builder's lost beam end (2026-11-04)

- **What is broken:** a UEF builder keeps one beam-end projectile for all its builds (`builder.UEFBuildProjectile`,
  and `UEFBuildProjectile2` for the commanders' slice beams; FAF's `lua/EffectUtilitiesUEF.lua`), only warped and
  given a new velocity at each build. When a build ends, the thread that steers it is killed and it keeps its last
  velocity, drifting through the ground (it collides with nothing) while the builder is idle. FAF 3840 makes a
  shell below height 0 impact (engine-ref/specs/faf3840.md S3: the exe tests only the height, not the map's
  edge), and its `DummyProjectile.OnImpact` destroys it; the builder's cached handle then names a destroyed object,
  every later build raises "Game object has been destroyed" (`ProjectileSetVelocity`, lines 60 / 115 / 302) and
  shows no beams. Under 3839's rules it drifts on unseen. (Chris's second test, a 3840 game: about 1,700 such errors
  from 5:56 on, UEF commander, SACU and engineers without beams.)
- **What we do:** `data/fixes/hook/lua/EffectUtilitiesUEF.lua` wraps `CreateDefaultBuildBeams`,
  `CreateUEFBuildSliceBeams` and `CreateUEFCommanderBuildSliceBeams`: a cached beam end that is destroyed, or has
  drifted below height 1 (it would cross 0 in the tick the function waits first), is let go and forgotten, so the
  function makes a new one, as for a builder's first build.
- **Why it is safe, what it changes:** only a builder whose beam end is gone or under the ground; the engine's 3840
  rule stays as the exe has it.
- **Tested:** Chris's second-test game 3 played again headless from its session, seed and stream to beat 4,800:
  without the hook 9 "Game object has been destroyed" errors (effectutilitiesuef.lua 60) from 5:56 on, with it none
  and no other script error ("Hooked /lua/effectutilitiesuef.lua"). FAF 3840's off-map shell still impacts below 0
  (tests/faf3840_rules.txt scene D, beat 138).

### 14. A guard whose target is gone flies to the map's corner (2026-11-27)

- **What is broken:** a unit on a Guard order whose target has gone (a recon blip that has faded after its unit
  died, an entity destroyed) asks for the target's place and gets the engine's invalid vector (NaN,
  `CAiTarget::GetTargetPosGun` 0x5e2a90). `CUnitCommand::GetPosition` 0x6e8a30 turns it into a map cell through
  `fistp` (0x6e8aa5 / 0x6e8acc: the integer indefinite), whose low 16 bits are 0: the cell (0, 0). The guard's
  follow goal becomes the map's top-left corner, and the unit leaves for it and stays there (seen in the original:
  oracle probe PG1, FAF 3840 pro replay eonnacia, beat 9980, army 6's aircraft 0x60006a guarding a blip that is
  gone flies from (232, 529) to the corner (5, 5)). The player sees a guard walk or fly off across the map.
- **What we do:** with `Sim::fixes` the guard keeps the last valid place it had for that order (the cell centre it
  last made from the target or the order's point), or its own cell when it never had one (`src/sim/build.cpp`
  `ReferencePos`, `GuardData::lastRef`). Without `fixes` the cell (0, 0) as the original (batch 205).
- **Why it is safe, what it changes:** only a guard whose target place is invalid, which in the original is always
  the trip to the corner; the order itself, its end and every other guard are untouched. It changes where such a
  unit goes, so a game played with it must be played back with it (the replay mark above).
- **Tested** (2026-11-27): the eonnacia replay to beat 10,150 with `MOHO64_DEBUG_AIR=6291562`: with
  `MOHO64_FIXES=0` the aircraft's target becomes (5, 5) at 9982 and it is at (61, 139) by 10140, as the original's;
  with `MOHO64_FIXES=1` its target stays (227, 521) and it circles there (10140: (221, 491)).

### 15. The campaign's scripts: an upgrade's old spelling and two triggers (2026-12-06)

Found by the interface track's walks through every Forged Alliance operation (request 64); the fixes are its own.

- **What is broken:**
  - X1CA_006 (script line 599, Normal and Hard) asks Fletcher's commander for the upgrade `DamageStablization`, the
    stock game's spelling. FAF's uel0001 has `DamageStabilization`: CreateEnhancement raises an error and mission 2
    never begins.
  - `CreateUnitNearTypeTriggerThread` (FAF's `lua/scenariotriggers.lua` line 423) names `catUnit`, which does not exist:
    the thread stops, and the dialogue at X1CA_004's jammer and X1CA_005's Fletcher never comes.
  - `CreateUnitDeathTrigger` on a unit already gone raises an error in `Unit.AddUnitCallback` and stops the mission's
    own thread (X1CA_001's StartMission2: its later attacks and dialogue never come).
- **The fixes:** `data/fixes/hook/units/uel0001/UEL0001_script.lua` (the old spelling is taken for the new one) and
  `data/fixes/hook/lua/scenariotriggers.lua` (the thread again with the right name; a death trigger for a unit that is
  gone is left out). Off with Sim::fixes, as all of them.

### 16. The movement event, the same with less work (2026-12-13)

- **What is slow, not broken:** a unit that starts, stops or changes its pace tells its script
  (`OnMotionHorzEventChange` in FAF's `lua/sim/Unit.lua`): some 300 a beat among 5,600 units in battle, 1.5 ms. More
  than half of it is `CreateTerrainTypeEffects`, which looks up the unit's dust or wash for the ground it stands on
  anew each time; about a quarter asks every weapon, which acts only when the unit starts or stops.
- **What we do:** `data/fixes/hook/lua/sim/Unit.lua` (our own code).
  - The list of effects is kept for each blueprint's effect groups and type of ground, and made from there.
  - While a unit stays in motion (neither the old nor the new state is `Stopped`) its weapons are not asked, if each
    of them has the empty function of `lua/sim/weapon.lua` or the projectile weapons' one, which looks for `Stopped`.
    Asked once for each unit and kept on it (`WeaponsQuietInMotion`).
- **Why it is safe:** each part stands in only for the very function it was written for: `Remastered.CodeOf`
  (script/fastlib.cpp) gives a sum of a function's code, and another version of the game's script, or a mod's own,
  gives another sum and runs as it is. A mod that hooks the same functions comes after ours and wraps it.
  FAF 3841's `OnMotionHorzEventChange` is known by its own sum: it also notes the new state (`HorzMotionState`), and so
  does ours then.
  The unit's position is still asked for by `GetPosition`: a unit has one position table, and scripts that keep it
  count on each such call bringing it up to date (FAF's commander on its way home, a bomber's later bombs).
- **What it takes for granted:** the effect groups handed over (a blueprint's, or a list of the unit's own script) and
  the ground types' tables do not change after their first use; a single weapon gets no `OnMotionHorzEventChange` of
  its own, by a state or from outside, after its unit's first change of pace; a copy of the projectile weapons' file is
  not bound to another `Weapon`. None of the game's scripts or of the mods in the lab does any of this.
- **Tested:** every call made by both functions and compared in a game of eight M28, 24,001 beats: 710,000 calls for
  effects, 1.46 million events, 0 differ, the same game; random calls of both outside the game (12,000 for effects,
  4,000 units with 8 events each), 0 differ; a game of FAF's own AIs, 18,001 beats, the same with it and without. (A
  first version that read the position by `GetPositionXYZ` changed that game from beat 4,198, and not M28's.)

### 17. A big group gets its paths sooner (2026-12-20; a rule of the game, `Options.RemasterPathWork = "fast"`)

The original gives every army 2,500 units of path work a beat (`path_ArmyBudget`, PathQueue::Work 0x765ed0), first in
first out. A group of a thousand units ordered at once so sets off one after another: the first after 0.6 s, half of
them after 4.0 s, the last after 12.4 s (2,000 units: 8.4 s and 32.5 s; Open Palms, a mixed land army, one Move).

With the rule an army has 50,000 / (armies with a search waiting) units, never under the original's 2,500 nor over
25,000 (`HPathTables::ArmyWork`). It is worked out from the queues alone, so every run and every thread count gets the
same. Measured for the same orders: half of 1,000 after 1.0 s, the last after 3.6 s. The beats after such an order take
about 10 to 20 ms more for under a second; two armies of 1,000 ordered in the same beat: the worst beat 46 ms instead of
30. In a game of eight M28 AIs (12,000 beats) the beat's time is unchanged (22.2 ms
with, 22.3 without).

It is no repair but a rule, so it does not follow `Sim::fixes`: it holds only for a game whose scenario options carry the
field, written by the host at the launch. Since 2026-12-20 new games carry it unless the player chooses the original's way
(Big Groups in the skirmish lobby; Options > Gameplay for campaign operations). The original's recordings, and our games made without it, play as before;
a replay and a saved game of a game made with it carry the field. `MOHO64_FAST_PATHS=0 / 1` overrides it for a test.
A formation move is not changed by it: there the units wait for their places in the formation, not for paths.

### 18. A place that 256 circles of one army cover is seen (2026-12-24)

The original keeps an army's sight, radar, sonar, omni and counter-intel as grids of counts, one byte a cell
(CIntelGrid::Raster 0x507540: `add byte ptr`, 0x50761d); a unit adds 1 to the cells in its circle and a cell above or
below 0 is covered. With exactly 256 circles over it (512, 768, ...) the byte is 0 again: the army sees nothing there,
in the middle of its own crowd, and enemies in that ring go out of its sight. That takes a crowd of 256 units with
about the same radius, which a late game has.

- **What we do:** the counts are 16 bits wide in every game; with the fixes a cell is covered when any bit is set, without
  them when the low byte is, which is the original's answer to the bit (`Grid::seen`, `src/sim/intel.cpp`).
- **Tested:** N generators of an army on one spot, an enemy's 6 units beside them: seen now with N = 1, 255, 257, 300,
  513 and not with 256 and 512 before; seen with all of them after, on 1 and 4 threads the same game.

### 19. Income that is not a number (2026-12-24)

A script that divides 0 by 0 in a unit's production gives its army an income that is not a number. The original adds it to
the stores, which stay so for the rest of the game, and the overflow passes it to the allies.

- **What we do:** with the fixes that resource's income of that beat is lost instead (ProcessArmyEconomy,
  `src/sim/economy.cpp`). Without them (replays, FAF games) as the original.

### 20. A shape larger than the map (2026-12-24)

A collision shape of some hundred thousand units, which only a faulty script gives, is entered in every cell of the
collision grid over and over, billions of times: the game stands still. With the fixes it is entered over two maps' width
at most (`EntityGrid::SetCapped`), which still covers the whole map.

### 21. A unit stunned for more than 3 seconds forgets where it was going (2026-12-24)

- **What is broken:** the original's walk is given up after 30 beats without a step (the path navigator's count +0x74,
  0x5aeb1a, 0x5aeb3a, 0x5aebb9), so that a boxed-in unit does not push for ever. A unit in the state Immobile is left out
  of the count (0x5aeb0b), a stunned one is not, though the steering has all that is needed to go on after a stun
  (0x5d2ddc..0x5d2e44). So a unit stunned for more than 3 s loses its Move and stays where it is: under the Aeon
  commander's Chrono Dampener (3.5 s), the Cybran support commander's EMP (up to 6 s) or the Cybran nuke (15 s) a whole
  army forgets its order.
- The same walk also ends when the way round a neighbour that stands is tried a few times in vain, which is what a jammed
  column stunned as a whole does.
- **What we do:** with `Sim::fixes` the navigator of a stunned unit rests (`RestsInStun`, `src/sim/landnav.cpp`): nothing is
  counted and no way round is sought until the stun is over; a guard on its way goes on at once as the others do
  (`src/sim/steering.cpp`). Without them (replays, FAF games) as the original.
- **Tested**, with and without FAF: tanks, hover tanks, engineers and guards on their way, a formation, a jammed column in a
  passage, stunned for 1 to 15 s, once or again and again, orders given during the stun: before, a stun of 4 s and more
  ended the walk for good; now each arrives. A unit boxed in without a stun still gives up.

### 22. What costs nothing is not refused at the unit limit (2026-12-24)

An army can stand a little over its unit limit: a wall counts 0.1, and the sum of a full army with walls comes out a hair above the
limit by rounding (ten walls and 249 units at 250); units given by a script or captured without FAF are not held against the limit; a script may
lower it. The original's test (0x7489e0: cost of all + own cost > limit) then refuses units with `General.CapCost = 0` too. The
Cybran builders' robots are such units: `SpawnBuildBots` ended with a script error, so the builder worked without robots and
without its beams until the army was at its limit or below it again. The same with FAF's files. With `Sim::fixes` (a new game, never a
replay of the original) a unit that costs nothing is made all the same (`RefusedByUnitCap`, entities.cpp). That also holds for the UEF's
pods, the Novax satellite, the storm a dying Ythotha leaves and FAF's factories inside a Fatboy or a carrier. A unit that
changes its owner is tested as before. Tested: a second Cybran builder over the limit has its robot, with and without FAF; a building is still refused.

### 23. A unit pushed while it stood keeps the order it gets before the push is over (2026-12-24)

- **What is broken:** a unit that is pushed aside takes no step of its own until the push has died away (about 5 beats).
  An order that comes in that time gets its path and its first batch of points, and the steering throws the batch away in
  the same beat because the push still lasts (0x5d3131 -> 0x5d2c47..0x5d2c57). When the push is over a new batch is made only for a unit
  that was moving when it was pushed (motion+0x8e, 0x5d2cd2). A unit that stood was not: unless a neighbour's collision
  record happens to be resolved or its navigator hands it another waypoint, it stands with a good path in its hand. Mostly the walk is given up after 30 still beats and the order is lost; where
  neighbours keep nudging it, the count starts anew each time and the unit stands for minutes (seen: an Aeon engineer
  between its fellows at a wreck field, over 8 minutes, orders and all).
- **What we do:** with `Sim::fixes`, a unit that loses its batch to a push while it has somewhere to go counts as one that
  was moving, so it gets its new batch when the push is over (`ProcessSplineMovement`, `src/sim/steering.cpp`). Without
  them (replays of the original and of FAF) as the original.
- **Tested:** six kinds of land unit pushed by an engineer that sets off beside them, an order 0 to 7 beats after the push,
  with and without FAF: before, 3 of the 39 pushed with FAF never arrived; now every one does. The match the engineer was
  seen in: it drives on.

### 24. What sinks beyond the map's edge comes to its end (2026-12-25)

- **The fault:** with FAF, an aircraft (or another unit without a sinking animation of its own) that dies off the map over water
  can stay there for the rest of the match: it does unless the ground height at the map's edge stops it first. It hangs on the
  helper `/projectiles/Sinker`, which ends on the impacts 'Terrain' and 'Underwater'. FAF's program (3840) lets every
  projectile below height 0 impact at once and without moving on, as 'Air' the first time and 'Unknown' after it (`MotionTick`,
  `Impact` in `src/sim/projectile.cpp`). The helper passes both over, and since its step ends there its lifetime never runs out either.
- **What we do:** `data/fixes/hook/projectiles/Sinker/Sinker_script.lua`: below height 0 any impact is 'Underwater' to
  that helper. On the map the ground stops it before that. The original's program without FAF has no such rule
  and needs nothing.
- **Seen:** six aircraft killed off the east edge of a 20 km map: before, three still there after 120 s at height -0.01 to
  -0.1; with the hook all six gone at 36 s.

### 25. FAF's own computer players build at the place the engine found (2026-12-25)

- **The fault:** FAF's own computer players (rush, adaptive, tech and the rest) open with a scripted order of buildings,
  `CommanderInitialBOAI` in `platoon.lua`. It asks `GetBuildLocation` (`aiutilities.lua`) for each place, which breaks off in two cases;
  the opening ends with it, and the commander stands `Initializing` for about five minutes:
  - Line 3526 takes the third number of a place for its z. A place is {x, z}, and an entry of the default base templates has no third
    number: the backup for a power stall (platoon.lua 4878) meets that whenever it finds a place. (With an entry of three the z is
    lost instead.) The original (FAF 3840) shows the same error in the same recording.
  - Line 3464 asks for the blueprint of nothing where the lobby's restrictions leave no building of the kind asked for ("no air").
- **What we do:** `data/fixes/hook/lua/AI/aiutilities.lua` answers "no place" where there is nothing to build, which every caller
  looks for, and the one case (relative, not beside a building) itself, with x and z. Every other goes to FAF's function.
- **Seen:** six rush players on Seton's, seeds 7, 11 and 23: the commander of start 3 idle for 315, 285 and 315 of the first 363
  seconds, with the hook 10, 90 and 110; its army at 7 minutes 56, 64 and 61 units, with the hook 89, 95 and 79 (the other five
  82 to 120 either way). With "no air", seed 7: four of the six commanders idle for 305 to 320 of the first 420 seconds, rush,
  adaptive and tech alike (45 to 49 units with rush at 7 minutes); with the hook none, and no script error (95 to 105).

### 26. A patrol lets go (2026-12-25)

A unit on patrol that sees an enemy goes after it, and the original has a leash for that: farther than the blueprint's
`AI.GuardReturnRadius` (50 unless it says otherwise) from where the fight began, it gives up. But only a unit that has its
target in reach asks for it (`LeashOrInvisible` 0x5d8ad0); while it still runs after the target nothing limits the way,
and a tank on patrol followed a scout across the map (a player's report, issue 15; in the test 262 units from its route).

With the engine's fixes the chase ends when the unit is farther from its patrol's present leg than that radius, or than twice
the radius in which it looks for enemies, whichever is larger; it then goes back to its patrol and takes no new enemy until it is
within that distance. One that took its enemy up farther out, on its way to the route, may go 10 farther than there. Only a patrol (`Patrol`,
`FormPatrol`): an attack-move, an attack order and a guard are as before, and a unit that has its target in reach and shoots keeps
the original's leash until its gun loses the target. An enemy it cannot get near enough to
shoot at (on a cliff, or beyond a wall and out of its gun's reach) held a patrol for the rest of the game; it is let go of after
10 seconds without a step, the next such one on that leg after 3. The time a unit stands and shoots, is stunned or packs up does
not count. An enemy let go of is not taken again on the same leg while it stays
within 10 of where it was, so that a patrol does not run round a cliff and back for good. `src/sim/commands.cpp`, `PatrolStrayed`.

### 27. A unit wedged beside a building gets free (2026-12-26)

- **What is broken:** a path is tested from cell to cell, but a unit goes in a straight line from where it stands. One that stands at
  the very edge of its cell clips the cell of the building beside it with that line, or with its first step the way it looks; the step is
  taken back and the unit pushed straight back (0x6c29a7), and as that push is less than its brake it ends in a tiny step forward
  again. So it trembles on the spot. Its walk is given up after 30 still beats and counts as done; an order to build then
  fails, for the place is out of reach. Mostly a commander who has just put a generator beside himself: in four of twelve matches of computer
  players one stood like that for one to three minutes, with the same order given some 200 times. A player's unit does the same.
- **What we do:** with `Sim::fixes`, after six steps taken back within a distance of 1 (no more than 5 seconds between two) the unit is moved with each further one a
  little (about two fifths of its longest step at most) toward the middle of its own cell. That cell is free, for it stands in it. After 40 such
  steps on one spot it is left alone, and its walk ends as in the original. In six
  matches of 15 minutes it happened 130 times before that a unit had 20 steps taken back on one spot, once after. `src/sim/motion.cpp`, the
  blocked step. Without the fixes (replays of the original and of FAF) as before.

### 28. Hits on the dead (2026-12-26)

- **What is broken:** an aircraft that comes down does damage round the place where it strikes the ground, and the dead aircraft that lie or fall
  there are hit by it like living ones, each with the whole script of a hit. The work grows with the square of their number: 300 fighters
  shot down on one spot cost 160 to 350 ms in one beat with FAF's files and M28, 27 to 40 ms with the plain ones; in a match of eight M28 up to
  517 ms were seen in one beat.
- **What we do:** a unit that is dead and has no health left takes no further hit (`data/fixes/hook/lua/sim/Unit.lua`, the same in
  `data/fixes/plain/hook`). Nothing comes of such a hit: the health stays 0, nothing is killed twice, and FAF shares out the experience
  once, as the unit dies. Still let through: 'Reclaimed', which takes the unit away, and hits on a unit for which a script has
  asked to be called (a mission's call at a share of the health). Our M28 variant leaves out its own bookkeeping where the
  dead hit the dead. The scene takes about half the time then, and its fingerprints are the same in every beat, with FAF's files and without.

### 29. Dead engineers do not fill a reclaim cell (2026-12-26)

- **What is broken:** FAF's computer players send an engineer to a cell of the map only while fewer than so many are out to reclaim
  there (`lua/AI/GridBrain.lua`, `CountReclaimingEngineers`). The platoon behaviour in use (`platoon-adaptive-reclaim.lua`) never takes
  anybody off that list; it is a weak table, so a dead one counts until the collector clears his entry. Reported and traced by axisrow (issue 34): after 33 minutes all 101 counted were dead. Cells stay full
  of them, and whether the next engineer goes hangs on the moment of a collection.
- **What we do:** only the living are counted (`data/fixes/hook/lua/AI/GridBrain.lua`). (One who has gone on: 30.)
- **Proof:** Seton's Clutch, three adaptive players, seed 7, 24,000 beats: with a whole collection forced at beat 18,000 the match went
  another way from beat 20,302 on; with the count of the living it is the same in every beat.

### 30. FAF's computer players: transports, and engineers who have moved on (2026-12-27)

FAF's scripts only; `data/fixes/hook`, always on in new games.

- A loaded transport called home was given the order to unload as itself, not as a list of one, so nobody got it: the passengers stayed
  aboard for as long as nobody else called for it. In 12 matches of eight computer players over 50 minutes 21 of 48 players had
  passengers in their free transports, 41,355 passenger-seconds in all; with the repair 0 of 48. They are put down first, where the
  transport is, or at the base when that cannot be done within 20 seconds; the transport is in a group of its own meanwhile. Over
  water it goes on to the nearest base on land first if any of them would drown (the unload order has no test for water, 0x626390: a tank put down there is lost).
- A transport that gives up waiting for its passengers names its group in the log. In the pool of spare units there is no name: an
  error, and the transport stood there for minutes. A transport shot down meanwhile broke the way home off for the others.
- When a transport had no room for some of a group, the script named the computer player twice in handing them over: an error, and the
  group's plan ended where it stood.
- An engineer who reclaims counts in a cell only while he, and his group, are still at it there. Nothing took him out of the cell he had
  left, and a few of these closed it to everybody else: 3,745 of 5,455 counted ones were gone. Over 20 matches 4.6 % more mass was
  reclaimed (more in 13 of them); nothing else moved clearly.

### 31. FAF's Cybran missile redirector survives a lost missile (2026-12-27)

When another gun took the missile first, the redirector of the Loyalist, the cruiser and the carrier had no target as its shot came: an
error in the middle of firing. The Loyalist's gun stayed in that state for good and its unit counted as busy (the ships' guns come out of
it when they lose a target). With 16 Loyalists whose third shot is
made to find no target all 16 were dead after 48 shots; with the repair they fired 349 in 450 seconds. For everybody, not only computer
players.

### 32. FAF's map of who holds what, on the small maps (2026-12-28)

Computer players of FAF keep a map, cell by cell and ground by ground (a label = land that hangs together), of who holds each part
(`lua/AI/GridPresence.lua`). A cell asks for its grounds by its own number in the navigation's 16 by 16 squares; on a map of 256 by 256
there are only 8 by 8 cells, so all of them took their grounds from the map's first quarter. A mass point on ground its cell did not
list then ended the thread in its first round, for the whole match (seen on SCMP_013 and SCMP_018, both 256 by 256). Each cell now takes
the grounds of its own four squares; and, on any map, the ground of a mass point that lies just over its border
(`data/fixes/hook/lua/AI/GridPresence.lua`).

### 33. Three more ways in which a group of FAF's computer players stopped for good (2026-12-28)

- `DirectionsFrom` (`lua/sim/NavUtils.lua`) answered an empty list where no place far enough off can be reached; the attack and raid
  groups test only for no list, asked for the first of none, and their plan ended with an error: the tanks went where they had been sent and stood there from then on
  (eight times in fifteen minutes on SCMP_019). It answers "no results" now, as the functions beside it do, and the groups take the way
  they already have for that. (Not all of it: what such a group does after the attack, or when it retreats, can still end on ground
  this small.)
- `UseTransports` (`lua/AI/Transportutilities.lua`) asked for the group's name when some of it had not got on board; groups made by
  the adaptive AI's own plans have none. The plan ended with an error and those on board were never flown off (once, on SCMP_005). It gets a name.
- `EngineerBuildAI` (`lua/platoon.lua`): an engineer about to found an expansion base (land or sea) calls off his escort with `PlatoonDisband`,
  which the newer kind of groups does not have. The plan ended with an error, there was no base, and the engineer stood idle (or was
  given other work; on seven
  of the first 40 maps). The escort is told `ExitGuard`, as the same plan does it for mass points.

### 34. A rock on a building site is cleared (2026-12-28)

An engineer clears its site of the props marked OBSTRUCTSBUILDING (0x5f6ea0). A few maps have a small rock that blocks the ground
but is marked RECLAIMABLE only (SCMP_002's Hydrocarbon 07, X1MP_003's Mass 04): the order ended there without a word and the
engineer stood idle until a player had the rock reclaimed. With the fixes, when the site is not free and the same building is
not already begun there, a reclaimable prop on it that blocks the ground is cleared in the same way, each one tried once: where it
cannot be reached or taken, the order ends as before.

### 35. The path search on 20 km maps goes further (2026-12-28)

The original ends a search after a number of steps by the map's size: 500, 1000 (10 km), 2000 (20 km), 10000 (40 km), 20000
(0x6ff6f7). On SCMP_006 the way round a ridge is about 840 long and is not found within 2000: tanks sent to three of the mass
deposits stopped 62 short of them. With the fixes the 20 km maps have 6000, which finds the same ways there as
10000. A search that finds nothing costs up to three times as much; the work of a beat keeps its limit. MOHO64_PATHCAP sets another
number for these maps, for measuring.

### 36. Computer players that think apart (2026-12-28)

In the original every script of the simulation runs in one Lua state, one after another, on one core. A game with the option
`Options.RemasterThinkApart = "teams"` gives the computer players of a mod that asks for it (a `think.lua` in its folder; our
variant of M28AI has one) a script state of their own, one for each team (at most four: more teams share them in turn). Once a beat, after the match's own script threads,
all of these states think at the same time while the match stands still: they read it and change nothing. What they want done
(orders, gifts, a unit's settings) is kept with its arguments and carried out in the match afterwards, team after team in a
fixed order, so a game is the same on one core and on eight. Each has its own random stream, made from the match's seed.

What this changes for the AI: an order takes hold at the end of the beat's thinking, not in the middle of it; two teams that
think in the same beat see the same match. The option is written into a new game and kept in its replay and its saves. Without
it (every replay of the original and of FAF, every game made before) nothing is different. Should a mod's `think.lua` have a
fault, its players think in the match as always; in a mission they always do, and so does one team.

Two words, as a replay must play by the rule its game was made with. `"teams"` (games made with 1.0 to 1.2): from three teams on;
two think in the match, as what each works out for itself costs about what is saved. `"teams2"` (new games since 1.3): from two
teams on. There the beat's path searches and the work of their queues run at the same time as the thinking, which reads nothing
of them; the paths are handed to their units once both are done, which is later in the beat than in the original (after the
scripts' threads and the players' orders, not before; the thinking players' own orders still come last), so a unit ordered off
in that beat may have its first path one beat sooner, and an order hears that no path was found one beat later.
That is what makes two teams worth it. Code: `src/sim/think.h`, `think.cpp`, `think_scripts.h`; `LandNavStageEnd` in
`landnav.cpp`, `WorkerPool::RunBeside`.

### 37. A group that gives up (2026-12-29; more of it since 1.3, for new games)

The groups of FAF's adaptive computer player (raid, attack, guard) are small state machines, and several of their states had an end from
which nothing went on: the group stood where it was for the rest of the match, or until the enemy had destroyed it.

- Every way by land to the target passes the enemy's guns (a threat above 200). The group asks for a transport; where there are some but
  the place to land is under fire as well it is refused at once, looks for a target again and has the same answer, every 1.2 seconds. Refused
  for half a minute on end it now takes the way as it is; for twice as long before the next time, up to eight minutes, until it has
  reached a target. Its own rules for the way stand: it turns back from what is too strong for it. Where no way by land exists it
  still waits for a transport, for as long as it takes.
- No way back from a threat (`RetreatDirectionFrom`): the ground is smaller than the 40 units asked for, or the middle of the group, from
  which it is asked, lies on a rock. The attack group went into its state `Error`, which only waits; the others ended their thread.
  Now a shorter way is looked for, and from where one of its units stands if its middle lies on other ground. Where there is next to none it
  stands and fights for three seconds and looks again.
- A raid found no spot beside its target to move to and went into `Error`. It starts anew, and the third time in a row looks for another target.
- A group that guards engineers ended its thread when no engineer asked for a guard in the moment it looked, and when the one it guarded had
  died. It looks again every five seconds. When it reached an engineer more than 60 away it looked for an enemy to attack there, found none, and
  left him; it guards him now. And its search noted every engineer that asked as guarded, though it took only one of them.

**Since 1.3** (`Remastered.OrderVersion` >= 3; a game of 1.0 to 1.2 goes on as it was played, with what stands above):

- The time between two walks past the enemy's guns is at most two minutes, and starts from half a minute again once the group was where it
  wanted to go.
- Its goal has no way by land and no transport comes: after a minute and a half the group goes to a place it has a way to, and asks again
  there. Where there is no such place it stays.
- A retreat whose place the group's middle never reaches, as some of its units stand on other ground than the rest: when it has not moved for
  fifteen seconds it looks for a target again. It stood in that state for good.
- On its way a raid or an attack takes any economy of the enemy nearby that no gun guards, without asking whether it can get there. On another
  plateau or island it was ordered to go, could not, and stood until the enemy had lost what was there. It takes a square of the threat map only
  where it has a way to every building of his economy there (a raid ends when none is left: below one on a plateau it would go round and round),
  and walks on to its goal past the rest. On that walk its own rules hold: it turns back from what is too strong for it, and still takes an
  economy that it can get to. One it gave up it leaves alone for two minutes.
- The middle of a group that looks for a target lies on a rock or a cliff: it looked again every two seconds, for good. It gathers at one of
  its units first. Where none of its units stands on ground with a way (a pocket in a cliff) nothing changes.
- A raid whose only goal by land is the place where it stands, with nothing of the enemy there, raided it again and again. The third time in a
  row it takes a goal further than 60 away: one it has a way to, else any other, by transport. When that was in vain twice it becomes an
  attack, as a raid of FAF's does that finds no place at all.
- An attack that knows of no enemy it has a way to looked again every five seconds where it stood. After half a minute it goes to a place that
  is not its own side's and that it has a way to, if there is one, and looks again there.
- The goal lies in the same section of the ground as the group (up to 45 away on a map of 10 km, 180 on one of 40 km): the search for a way
  around the guns ended before it had looked at anything, and answered "too much threat" without a threat. The way is the goal itself
  (`sim/NavUtils.lua`). The same where the goal lies in a corner of ground too small for the search, and a way at any threat was asked for.
- The base a group belongs to is gone when it sets out: it takes the main base for the question whether it is at home. (A base that goes while
  the group walks still ends the group's thread, as in FAF.)

How the old games stay as they were: the files that join FAF's keep what they held, and end with one `if` that imports the new way from
`/lua/fixes/` in a new game. No function and no table may stand in such an `if`: the parser makes an object for every function it reads, also
in a branch that never runs, every later object's serial moves, and the serials decide the order of walks with tables or units as keys. An old
recording would drift, late and seldom. The fingerprint shows it in the third number of `lua=`, which is not in the beat's sum. A script under
`/lua/fixes/` is one of ours with a name of its own, found in `data/fixes/hook` (`ScriptState::OwnFile`).

Code: `data/fixes/hook/lua/aibrains/platoons/platoon-base.lua`, `platoon-adaptive-guard.lua` beside it, `data/fixes/hook/lua/sim/NavUtils.lua`;
since 1.3 `data/fixes/hook/lua/fixes/aibrains/platoons/platoon-base.lua` and `data/fixes/hook/lua/fixes/sim/NavUtils.lua`.
Not touched: groups on their way back to the base ask for a transport for ever, as their way has no eye for the enemy; an engineer whose guard
is destroyed or gives him up stays noted as guarded.

## Looked broken, left alone

### 38. Walls and storages outside the unit cap (2026-12-30; a rule of the game, `Options.RemasterFreeCap = "walls_storage"`)

A choice in the skirmish lobby: walls, mass storages and energy storages cost nothing of the army's unit cap. They are built
at a full cap too, as what costs nothing always is (22), and with this choice given away at one as well. It holds only for a game whose scenario options carry
the field with that word; without it, or with any other, everything counts as before, so the original's recordings and our
older games play the same. What a unit costs is settled when it is made. `MOHO64_FREE_CAP=0 / 1` overrides it for a test.

Code: `FreeOfCap`, `CapCostOf`, `ArmyUnitCost` (entities.cpp), `TransferUnit` (transport.cpp).

### 39. The console's `ai_InstaBuild` finishes a unit in its builder's first step (2026-12-30; a cheat)

The original makes the unit whole at once (the flag of its CreateUnit, 0x5f7c6f, 0x5f89e9, 0x5fa903). The unit's script then
hears that it is finished before its builder's script hears of the start. With FAF's scripts an upgraded structure stayed
without a collision shape and took no damage for the rest of the game, and a factory held its first unit on its pad for good.
Ours makes the unit unfinished, as always, and the first step of the work completes it; a factory waits five beats before
that step, as FAF's script needs them to put the unit on its pad. Whether the original has the same faults with FAF was
not tried. The cheats are refused in a game without cheats, as the original's are.

Code: `UpdateWorkProgress`, `TickFactoryBuild` (build.cpp).

### The other weak tables of the sim's scripts (2026-10-21, with 7-10)

Every weak table in FAF 3839's sim-side scripts was read (lua.nx2, not the interface's), with every walk over it. The
ones whose order or content could reach the game are fixed in 7-10. These cannot:
- **`defaultcomponents.lua` 618 `VetInstigators`** (every unit): `VeterancyDispersal` gives each instigator its own
  share (its damage over the total) and passes over destroyed ones. Each unit's experience is its own, whatever the
  order.
- **`StorageManagerBrainComponent` `UnitMassStorage` / `UnitEnergyStorage`:** the storage state's walk calls each
  storage unit's own `On...StorageStateChange`, which only changes its blinking lights (an effect), and passes over
  destroyed ones.
- **`EffectUtilitiesOpti.lua` 75 `BuildBots`** (a Cybran builder's drones): fixed keys 1..n, a dead drone replaced
  before use; walked in key order.
- **`AI/GridBrain.lua` `AssignedScouts`, `AssignedAirScouts`** (`EngineersReclaiming` stood here too, wrongly: its count decides, see 29): only counted
  (`table.getsize`).
- **`aibrains/tasks/task.lua` `AcceptedBy`, `AcceptByEntities`:** made, never read.
- **`aibrains/managers/` structure, factory and engineer managers:** not used in this FAF build (named only in type
  annotations). Their walks only count, except the structure manager's `ComputeThreat` (a float sum), which would want
  10's treatment if FAF starts using them.
- **`lazyvar.lua`:** the interface's, not the sim's.
- **`lua/tests/class_test.lua`:** a test.

### M28: `IsM28AIPersonality` on the civilian armies (m28conditions.lua:4291)

In a game launched from the lobby the two civilian armies have no `AIPersonality` in `ArmySetup` (the
original's launch gives them four fields only), and M28 does `string.sub` on it, which is an error. The
original does the same, and M28 plays well with the error in place; giving the civilians an empty
personality would send M28 down a path it has never run. M28 is to be replaced later, so this stays.

### M28: `EntityCategoryFilterDown` on a zone's missing allied-unit list (m28factory.lua:1345)

On B9 (16 armies) `GetBlueprintToBuildForLandFactory` passes `tLZTeamData[subreftoLZOrWZAlliedUnits]` to
`EntityCategoryFilterDown` for a factory's zone whose team data has no such list yet (M28Team.lua 4203 makes it when
the team's zone data is recorded), so the argument is nil and the call raises "Pass in invalid table of units to
EntityCategoryFilterDown!!.", 22 times in B9's 405 beats, never on B1 or b8. The original raises the same:
EntityCategoryFilterDown 0x759c50 tests the list with LuaObject::IsTable (0x759cfe) and calls LuaState::Error with
that text (0xe34be0, 0x759d0d); our binding follows it. It is the same in M28 itself and in our variant, on 063f6e8
and on main, and with `Remastered` hidden: M28's, not ours. The error ends that `DecideAndBuildUnitForFactory` thread
(forked per factory event), so that factory skips one build decision, and M28 asks again at its next event.
Chris, 2026-10-29: leave it. We are building our own AI, so M28's own bugs are not fixed; the variant keeps M28's
decisions exactly.

### A mod shield without `Display.AnimationActivate` (xsb11022)

Data of a mod, the same in the original. Not ours to change.

### FAF base AI: `BaseManagersDistressAI` after its army's defeat (platoon.lua:1555)

When a FAF base AI ("AI: Normal" and its kin) is defeated, the defeat runs `DefeatForArmy` → `OnDefeat` →
`DisableAI` (SimUtils.lua 1430-1495), which sets every base's `EngineerManager` to nil. The distress loop
was forked on the ArmyPool platoon (base-ai.lua:396), and that platoon is never disbanded (the original's
`CArmyImpl::DisbandPlatoon` 0x700540 refuses "ArmyPool"). So within 7 s the loop logs
``platoon.lua:1555: attempt to call method `GetLocationCoords' (a nil value)``, once, and its thread ends.
The original does the same, word for word: indexing nil gives nil in GPG's Lua, and the call fails. A defeated
army's thread dying has no effect on the game, so this stays. If it is ever wanted, the fix is a hook that
ends the loop when `aiBrain:IsDefeated()`, behind `Sim::fixes`.

### Cargo that outlives its transport comes free

A unit that may not be killed (SetCanBeKilled(false)) but may be damaged stays attached when its transport is shot down
(FAF's KillCargo lets go only what it kills or what cannot be damaged). When the transport's own object goes, the
original only calls the cargo's script (OnParentDestroyed, 0x679820; no script of the game, of FAF or of the 30 mods we
have defines it) and never detaches it: the unit keeps the state Attached for good (seen in the original, 2026-12-24:
a commander, 60 beats and more). Ours takes the state off, and the unit falls and goes on (AttachedUnitsTick).
Neither OnParentDestroyed nor OnAttachedDestroyed is called by us.

### Transports ordered together with land units (AssistMove)

The order the interface gives when transports and land units selected together are told to unload at a place (one command
for all, type 37; no recorded game we have holds one). The transports fetch the units that get there sooner by air and
come back for more; the others walk. What differs from the original (transport.cpp, TickAssistWalk):
- A unit whose pickup comes to nothing (its transport shot down on the way) walks on, and can be fetched again, alone and
  where it stands, three times at most. In the original its order ends and it stands where it was.
- A unit whose way ends more than 20 from its place (an island, a plateau) waits while a transport of the order can take
  it. In the original its order ends there, and only units fetched while they still walked get across.
- A unit linked to a transport that gets another order before the pickup begins walks on. In the original it stands, its
  orders held up, until that transport loads again.
- Where the order holds no transport or no land unit any more when a unit comes to it (queued with Shift, the transports
  shot down meanwhile), the unit goes to the place as with a Move. The original drops the order.
- A transport whose ordinary load was called off while it held (HoldingPattern stays on) takes units aboard under this
  order; in the original none of them gets in until the load gives up.
- After a drag a transport that was fetching goes to the new place at the end, not to the first one.

## Without FAF: faults of the game's own scripts, mended

`data/fixes/plain/hook`, joined only where the player's files are the plain ones (`Sim::fixes`; `MOHO64_FIXES=0` plays
without). Found on 2026-12-24 by taking all 568 units of the plain game through their lives, the odd ways included (killed
in the beat they were made, half built, captured, given away, reclaimed, an upgrade broken off, shot down as cargo).
One pattern: a unit's OnKilled ends with an error before the script's part of its death. The radars and the pods then
stay as dead bodies for the rest of the match; the sonar ships and the satellite go, without their death's script.

- The three sonar ships (UAS0305, UES0305, URS0305), killed while the upgrade that makes them is under way.
- The Cybran radars and sonar (URB3101, URB3104, URB3201), killed in the beat they are finished.
- The UEF pods (UEA0001, UEA0003), given away by a script (a mission's), or made by themselves, then killed.
- The Novax satellite (XEA0002), given away by a script or left behind by a captured station, then killed.

A second round the same day read the original's unit, weapon, shield and computer players' scripts for faults of its own.
Each of these was shown in a scene without the mend and with it:

- A factory that is lost took the last unit it had finished with it, minutes later and wherever it was (`FactoryUnit`).
- A Colossus, Megalith or Ythotha that was hardly begun went up with the blast of a finished one (7,500 / 7,500 / 10,000; the Ythotha
  left its lightning storm too). Only a finished one does, as with the other experimentals.
- The three fighter-bombers without fuel flew on at full speed once their bomb found or lost a target; now at a quarter, as all aircraft.
  An aircraft without fuel stays slow when it is given to another army.
- An extractor whose upgrade was taken back lost what the storages beside it add, for good (with four: 3 mass a second, then 2).
- Stuns with a radius held the allies' units too (`GetEnemyUnitsInSphere`).
- The UEF commander's two drones: one's death took the other with it.
- A broken shield given to another army while it charged up stayed off for good. One switched off by its player stays off.
- Upgrades that did not take back what they gave when they were removed: the Seraphim commander's blast (its radius grew
  again instead), the UEF support commander's high explosive ordnance (it gave 2.5 and took 4), the Cybran support commander's focus
  convertor (the damage stayed). The Cybran commanders' cloak left the stealth under it on, and free. Switched off when it was
  taken off, the cloak or the stealth stayed off when it was bought again, until its button was pressed.
- An unfinished Loyalist stunned the units round it when it was shot.
- The list of places a computer player watches round its buildings took every one of them again at each look (11 seconds) and
  let none go: 227 entries for 9 places after eight minutes, and one enemy raised 74 alarms at once. Each place is in it once, places left
  for good raise no alarm, and a running alarm grows with the enemies that follow.
- The Seraphim had no voice for the unit limit (a script error in the original, silence here): the game's neutral voice says it.
- A defeated army's unit cap was meant to go to all who are left, in equal parts (`UpdateUnitCap`), but the sum counted only
  the living: nobody ever got more. Four players at 500: now 666 each after the first, 1000 after the second. The option
  `DoNotShareUnitCap` (the campaign sets it) holds; civilians neither give nor get any. With FAF its own lobby option decides.
- Computer players: a land platoon asked for transports by the ground at the map's edge instead of at its goal (on a map with
  water along that edge it never asked), and an engineer in no platoon with no way to its place ended with an error.

- The repair upgrades of the UEF commander and of the Aeon and Cybran support commanders were gone with the next veteran level
  (200, 300 and 400 a second in the blueprints; measured 180, 270 and 360, and 12, 20 and 27 after the level), and buying or removing them took the levels' own repair away. Same amounts as before, kept.
- The Seraphim commander's healing field took the place of a unit's own repair: a support commander with 252 a second (measured) had 71 in it.
- A UEF or Aeon support commander with the larger shield that was given away or captured had no button for it.
  The better of the two holds.
- Shields in a transport: one that was shot down stood again at once when dropped (without any strength), or came back aboard; one the
  player had switched off was on after the ride. The first goes on charging, the second stays off.
- A transport with a shield (the Continental) that was shot down fell with the shield still up, and an aircraft's radar with it still saw.
- A stun with a radius did nothing when the unit that had fired was gone before the hit (a Shimmer over its target).
- The Loyalist's field that turns missiles back went out for good when the missile it had just caught was gone in the same beat.
- A cloaked Cybran support commander given to another army lost its stealth.
- Seen only: the orb of the Aeon shield generators (and the UEF one's rings after an upgrade taken back) hardly turned any more once
  the shield had been off; large beams went on burning marks into the last piece of ground after they had left it; the Deceiver's
  glow stayed when it was switched off and on within half a second.
- One player's ping swallowed everybody else's for a second, an enemy's too, and a beaten ally's map markers stayed for good.

Looked broken, and is not: a mobile gun that must unpack drives past an enemy without stopping; the UEF support commander shoots
behind itself after building; two anti-nuke sites and two warheads: one missile each; a battlecruiser's killer is told; a Novax
centre dies with its satellite. A radar switched off by hand needs its restart time (up to 10 seconds), as after a power cut: the game's rule.

Computer players that play as their scripts say (always on; what each does was counted in four matches of 15 minutes):

- Whom they attack. Of two enemies and more the last in the list was taken, for the best one so far was never written down, and
  at a match's start, where nothing is known of anybody, everyone took the first player and kept to it: with six players five
  went for player 1. Now the strongest for its distance, and the nearest while nobody is known; never the civilians. Allies follow
  the first of them who has an enemy (his strength was compared with a place, so that nobody followed).
- Fleets join up (they looked for partners under a plan name nobody has, some 500 times in a match at sea), and a group of 25
  to 50 land units attacks (its plan's name had a letter wrong).
- A new base gets the ground and missile defences its list means (six names in four lists were of buildings that do not exist).
- Of several builders helpers go to the one with the fewest (all went to the last in the list), and stay as long as their task
  says (always a minute; it matters for the commander at a power plant, 20 seconds).
- Short of many transports, they build some (the test read a field nobody writes).
- A free start place in one line with the player's own (the same x or the same z) counts as a place for a new base; both had to differ.
- An Aeon player's Tempest builds its escort (an error ended its thread at the first look at a base), eight ships at a time.
- A group on its way home goes home; it gave up at the second look because it came nearer.
- Passengers wait less for their transport. One that was called on its way home flew home first and came back after that; it turns
  round at once now, if it is empty (a match of 30 minutes at sea: 19 passengers waited longer than a minute, now none;
  178 were carried in its first 25 minutes, now 176, after 14 seconds instead of 21). And a
  transport that a group had just called could be counted as a passenger of the next one, which cost it its orders.
- The list of a group's units no longer holds one that is gone (it is made anew only when somebody joins or is moved, 0x72ca30): the
  first question a script put to it broke off the group's plan. A landing party that lost one man while it boarded sat in its
  transports for the rest of a mission. Fleets and attacking groups keep the old list: they start anew whenever its length changes.
- A mission's engineer is put on its base's factories for good only while a factory stands. Without one its plan broke off, it stood
  idle until the end, and its place counted as taken.
- Computer players look for the next job of an engineer or a factory with the cheap questions first (its rank, can this builder do it at
  all), and only then work out the job's conditions; the original worked out all conditions of every job on the list. The rule of the
  choice is the same: 470,000 choices in seven matches of up to six computer players, none differs. An answer is kept for the beat it was
  worked out in, so with fewer questions it is now and then worked out a moment later in that beat, and a match does not run exactly as
  before; with the keeping switched off, both ways play the same match in all of 9,501 beats. All
  scripts of a match of five computer players took 437 seconds up to minute 52, and 171 with this.
- An engineer without a job asks for one every five seconds; the game started this asking anew each time a group of its ended, often
  twice, so one engineer had up to 230 of them side by side after half an hour, and finished buildings asked too, also when destroyed
  (27,000 in all after 54 minutes). Six for each engineer are enough, and the dead do not ask. Not one: an asking that finds something
  also takes an engineer from a lesser job. With six and with no limit side by side in 40 matches the two did equally well.
- An engineer that a base at sea hands over to the main base gets a job there. It got none and stood for the rest of the match. The next
  one is handed over when the first has arrived, is dead or two minutes have gone by (whether the main base is short of engineers is
  asked by who stands near it, so without that wait the base at sea sent off one after the other: 24 in two matches of an hour, now 5).
- An engineer whose order came to nothing goes on with his list. Whoever he was to capture or reclaim was gone before he came, or the building
  he was to help with was done: he stood for the rest of the match with the list in hand, since only a building order was looked after, and that
  no longer once he was on his way. Idle for five to ten seconds he tries again now, and after the second time in vain the next thing. Counted
  in matches of 25 minutes without FAF (engineer minutes in stands of a minute and more, waits for a transport among them): 415 -> 22 and 170 -> 11.
- A balanced computer player's new base at an "Expansion Area" gets the small balanced plan. No plan answered for that place to him, and one was
  drawn from all there are, harbours and main bases too: shipyards 138 away from a place whose circle is 100, and ships that never left.
- A computer player's commander gets his upgrades (Chris, 2026-12-25). The game has the lists ready, two for each of three factions, but their
  priority was 0, and switched on as they were they would have done harm: "once" was noted in a list these players do not use, so that he
  would have gone through them again and again; one Cybran list asked for the UEF; the Aeon's beam wants the arm that the engineering suite
  has. They are jobs like his others now, under the game's own conditions (factories, extractors, 60 % of both storages); what does not fit is
  left out, what a fight broke off comes later, and the Seraphim, who had no list, get the same two steps. While he is at it no older request
  takes him to another job.
- The Aeon's Paragon: its job stood ready with its conditions, and no computer player's list held it. The main bases that build experimentals do
  now. In 24 matches of an hour with the upgrades and the Paragon on one side only (each of 12 matches played twice, sides swapped) that side
  destroyed 5 % more, lost 4 % less and had 52 commanders left against 45; it did better in half of the matches: livelier, not stronger by much.
  A match saved in the middle of an upgrade and loaded goes on the same (4,001 beats).
- The replay of a campaign mission is the mission that was played. The original starts every replay with no army in focus (VCR_SetupReplaySession
  0x8765e0 writes -1 at 0x876b9a), and the missions' scripts ask the simulation for that army and mean the player's: all six missions went another
  way within 11 to 506 beats. In a mission's replay they get the army that was played now, whatever the viewer looks at; older recordings come
  right too, since the fault lay in the playing back.

Looked broken, and is not: the commander of a computer player stands idle for a third of a match and more. In 97 of 100 looks its
manager is asking for work for him every five seconds and has none: so few jobs are written for him.

Missions (their own scripts under `/maps`, hooked the same way). What is heard and shown:

- X1CA_002: a second ping while the Czar flies made it stop and unload where it was; it goes on to the new place now. The
  reminder of the attack ping and the two of the first mission's second objective are heard (the latter asked for the first
  objective, which is always done by then).
- X1CA_001: Fletcher calls a Cybran or an Aeon player for help when the fort is hit (5 % of its health), not when it is nearly
  gone (95 %); headquarters' line about the fallen experimentals no longer counts the enemy's commander as one of them.
- X1CA_005: Amalia's two reminders of the science facility come before the time for it is over, not after.
- X1CA_006: headquarters say that the control centre was lost, or has changed hands. Thel-Uuthow's lines about his victims wait
  for his victims, not for those of Fletcher, who is dead by then; two lines of Vendetta's in his mouth are two of his own
  that were never heard; and one of Fletcher's that stood there twice is his other one the second time.

Any mission: an objective whose targets, named beforehand, were all destroyed while its dialogue was still spoken was done in the
moment it was given, and the mission never heard of it and stood still (shown in X1CA_002: its second part never began). It is told
now. The camera flight to a dead commander of whom nothing is left is left out (it ended with an error, and what follows it was
never done).

What makes a mission a little harder, or fairer, than it came out (each a slip in its script, mended as the script says it was
meant, the Czar as the one of X1CA_002 does it; always on, for the campaign is not a hard one):

- Any mission: the enemy's answer to an experimental, a nuke launcher or a heavy gun of the player's is a hunt for just that unit; it was
  an ordinary patrol (measured: X1CA_002 at Medium, a Monkeylord: 2 to 6 aircraft at a time, 5,500 damage in 18 minutes).
- Any mission: a building of the enemy's whose engineer died before it was finished is finished by another one (it stayed half built for good:
  the list goes by names and was asked for its length).
- X1CA_005: QAI's groups against the Megalith and the commander go on patrol when their target has changed between land and water; they
  stood at their base with an error.
- X1CA_003 (Aeon): the saboteurs' stun holds the Seraphim's units, as its text says; it held the player's too.
- Any mission: engineers the enemy sent to a new base are replaced when they die, as at its old ones.
- X1CA_003: the bombers meant for the Princess are counted once each. One whose builder was killed counted twice: with one
  builder killed the attack came after four bombers instead of five, with three or more killed it never came. One shot down
  after it was finished counted twice as well. On Hard a small Seraphim base sends its siege bots (their name had a letter wrong).
- X1CA_005: the second wave of siege bots comes to a player with more than 40, 15 or 8 T2 and T3 factories (easy, normal, hard),
  not every time the first one comes (20, 10 or 5). QAI's Czar and the aircraft it lets out attack after its first hit; the Czar stayed where it was.
- X1CA_006: the Order's cruisers come to a player with ships and more than 60, 40 or 20 aircraft, its destroyers for more than 8, 5
  or 3 ships (T2 and T3), not for more than 2, 5 or 10 of either: fewer cruisers than before, more destroyers on Hard; and its answer to battleships goes at the battleships, not at the experimentals again.

From a player's report of 25 December (issue 15), always on:

- The Scathis fires on sloping ground too: of 48 placed over a map 24 never fired (the barrel's end lay a few degrees short of the
  arc). Its barrels no longer end up flat or in the ground after shots broken off (of 16, up to 6 after 12 minutes).
- The heavy mobile artillery of the Aeon, UEF and Cybran fires where the ground falls 15 degrees or more toward its target: the barrel
  stopped at 75 degrees over its own deck, and the gun held its target for good without a shot.
- A computer player's base takes its own units only: an engineer of its that helped with an ally's building took that and all it
  built later into the base, a human ally's too. A building of another computer player's goes to that one's own base.

Found on 26 December while measuring where the time goes, always on:

- A computer player's base has each of its factories in its list once. An engineer who helps at a factory or mends it reports it as
  finished each time he stops, and it was entered each time anew: after 32 minutes one factory stood 292 times in a list of 901 with 16
  different ones. The base then counted that factory, and what it builds, 292 times, which filled its limit of factories (FactoryCapCheck) too, and the questions to the list took a quarter of all script time
  late in a match of eight.

- The old build drones' beams: a mod's Cybran builder that still uses FAF's old drones (BlackOps' commander) had drones that
  built without a beam, for the script no longer named the bone it starts from.

Left as they are, for they change nothing: a naval factory's StopArmsMoving after an upgrade (its last call), a capture
for a defeated army (it ends there anyway).

Found on 29 December in the log of a trial install without FAF:

- A map's own trees and rocks: the stock loader reads the game's folders and the mods', not the map's (FAF's does). They were
  only a picture: no reclaim, no falling tree, nothing in a unit's way (Seton's Clutch Remastered: 11,746 of its 11,748). For
  a map that has blueprints of its own the rules are loaded again with `lua/system/Blueprints.lua`'s hook, which reads them.

## Where the FAF exe itself departs from the stock game (we follow the FAF exe)

### A transport's load factor is always 1 (0x6a8b30)

In the stock game `Unit::CalcTransportLoadFactor` returns (own + cargo) / own, each a product of four
blueprint numbers of the unit (read as its size; the fields were not looked up), and
`CUnitMotion::ComputeAirControl` (0x6be6b0) divides the turn, roll and lift gains by it: a loaded transport
steers and climbs more slowly. The FAF exe has the function's first three bytes replaced by `fld1; ret`, so
the factor is 1 whatever the cargo. Our recordings come from the FAF exe, so ours is 1 too. If the stock
behaviour is ever wanted it is one function (the cached value sits at unit+0x564).
