# Saved games: the interface's side (ui, 2026-12-06)

The answer to the engine's question 4 (what moho64ui keeps only from past Syncs and events), for `docs/save-load.md`.
Read in FAF's scripts (3840) and in `ui/`.

## Built (2026-12-07), on for players

Chris, 2026-12-07: "Yes, switch on". `MOHO64UI_SAVES=0` switches it off for a test.

- **A game that cannot be saved** (the engine's block of memory was not free as it started): it plays as an ordinary one;
  the Esc menu's Save row is greyed and its tooltip says why (`moho64ui_SaveBlocked`, hook `tabs.lua`).
- **A save that fails** says why in plain words after "Save failed!": the disk too full (with what is free), the folder not
  writable, or the engine's reason. The old file stays.
- **The Save and Load windows show each file's size** (hook `filepicker.lua`): a game of 100 minutes with eight AIs is 1 GB.

- **Saving** (`InternalSaveGame`, `GameSession::AskSave`): FAF's own Save window and quick save. The game is written after
  the next beat, so the orders given before are in it; a paused game's beats count too. The write runs on the beats'
  thread: the window goes on drawing and the game stands still.
- **In the file beside the simulation:** the replay header, the mods, the focus army and the speed (the text, read first);
  every order so far, the sync fields below, the camera, the control groups and an objective's countdown (the data);
  since 2026-12-17 (GitHub issue 20) also the split screen with its right view's camera and the second window's, the camera
  spots as they were at the save (the profile keeps its own) and FAF's other list of camera positions, why no recall may be asked for, and the music: the battle's
  or the quiet one, its piece and the place in it (`ui/data/hook/lua/UserMusic.lua`). Since 2026-12-18 (the idea of GitHub
  PR 25; ours) also the screen as the player left it (below, "What lives only in the interface"). An entry a save does not
  have is left as a new game has it.
- **Loading** (`LoadSavedGame`, `AskLoad`, `LaunchSaved`): from the main menu, or over a running game, which ends first.
  The whole file is checked first (the engine's CheckSavedGame), so a damaged one does not cost the running game.
- **The graphics card lost for good** (`GameSession::RecoverPictures`, `ui::RescueGame`, 2026-12-26): before the program
  closes, the running game is saved as "Rescued Game" (one file, written over the next time), and the closing message says so.
  Not a replay, a game of several players or one that is over. Tests: `device_lost.lua`'s case "fail", then `rescued.lua`.
- **Records:** a loaded game's replay holds the whole game from its first beat. It has no replay proof file.
- **The scripts' part:** `ui/data/lua/savedgame.lua`, `ui/data/hook/lua/UserSync.lua`.
- **For anyone who sets a string or a list in a `Sim` from outside:** do it inside `simheap::InGame`, or it lies outside the
  block and a loaded game crashes on it (`sessionMods` did).

Test: `ui/tests/saved_game.lua` (the lab's suite job `saved_game`): a loaded game's fingerprint against the same game never
interrupted; and the screen as it was saved (the selection, the panels, the chat: below). Not kept: what the score
window has drawn. Not tested: a late game, a game with many mods, a game saved by one start of the PC and loaded after
the next, a save with the interface hidden, an open list of idle units (the test's army has none).

What a loaded mission's scripts still wait for comes in `Sync.RemasterLoaded` (lua/savedgame.lua, `News`): the video that was
playing at the save plays again from its start, any other video or camera move is reported finished. The objectives come back
without their announcements. Suite: `campaign_walk.sh video`.

## The main point: the game has a path for this, `OnPostLoad()`

The original's simulation script has a global `OnPostLoad` (simInit.lua:567, "called after loading a saved game"). It
hands the interface what earlier syncs told it:

| Part | What comes again |
|---|---|
| simobjectives.lua | every objective, its updates and deletions in order (`SavedList`) |
| sim/simuistate.lua | the transmission log, CampaignMode, the enhancement restrictions, the units' enhancements |
| simping.lua, simpinggroup.lua | ping markers; the ping groups after 5 s |
| simdialogue.lua | open dialogue boxes, their disabled buttons |
| simsync.lua | `UnitData` of the focus army; `IsSavedGame = true` |
| simInit.lua itself | SetAlliedVictory; `SetupPathfinding()` |

So: after a load the engine calls `OnPostLoad()` once, and the interface takes the next sync as any other.

**The catch:** it changes the simulation's script state (new objective tables, a thread, `SetupPathfinding` again,
ScenarioInfo.DialogueFinished all true). A loaded game is then not the unsaved game beat for beat, as in the original.
Proposal: the fingerprint proof runs without the call; a player's load makes it; a loaded game's replay must make it at
the same tick. The engine decides (a form that only collects the data would keep the game identical).

## What `OnPostLoad` leaves out (sent once at the start, or only when it changes)

| Sync field | Sent by | Needed for |
|---|---|---|
| Restrictions | simInit.lua:327, ScenarioFramework | the build menu's locked units: matters most in the campaign |
| NewPlayableArea | simInit.lua:333, SetPlayableArea | reclaim labels, the camera's limits |
| StartPositions | simInit.lua:330 | start marks |
| GameHasAIs | simInit.lua:366 | the interface's AI notes |
| MaxPingMarkers | SimPing.lua:125 | the marker limit (perhaps in OnArmyChange: not checked) |
| ObjectiveTimer | ScenarioFramework | an objective's running countdown |
| Score | every few seconds | comes again by itself |

The interface can keep the last value of these itself (one table, written into the save's interface part, given back as
one sync before the first beat). No work for the engine, if the save has room for a text of ours.

## What lives only in the interface

To be saved by us, as one serialized table in the save's header part (some KB): the camera (place, zoom, heading, pitch,
the camera spots), the repair spots of Retreat to Repair and the units it has told, selection groups and their names, the game's speed setting, the chat and event log shown, the
standing waypoint / building templates in use, the map's chosen sky / weather (`skyNow_`), the session's own table and mods
(`last_`, `sessionMods_`, `lastUids_`, the seed), the record's check numbers so far (`proof_`).

Made anew from the Sim: UserUnits and their views, economy, idle lists, the construction panel, reclaim labels, the
heights, allies, fog.

**The screen as the player left it** (2026-12-18, the idea of GitHub PR 25; ours: `ui/data/lua/savedgame.lua`, "The game's
screen"). Read as the game is saved, each item by itself (one that cannot be read is not kept), and put back when the
loaded game's screen is first shown (the opening's `HideGameUI('off')`; a campaign's first frame, its screen never hidden):
the selected units; the command mode (an order's button or a building in hand, as a key starts it: not a build template's,
a cheat's or one with a mod's function); the construction panel's tab, the tab in it and its scroll; which panels are
collapsed (menu, economy, score, multifunction, avatars, control groups, objectives: their collapse arrows); the minimap
shown or hidden; an open idle-units list (engineers or factories, once its tab comes); the reclaim labels' toggle (not
while Ctrl is held at the save: Ctrl shows them only while held); the game speed setting (the save's file kept only the
speed the game started with); the chat's recipient, pin and its last 200 lines (the feed beside the window is not shown
them again as new). A hidden interface (HideGameUI) is kept too: the collapse arrows keep their state while it is hidden,
so the panels are read all the same (the minimap's state is then the profile's, which its toggle keeps); at the load
they go back while the screen shows, as the game's opening shows it, and once they have settled the interface is hidden
again. Some 1.5 s after the screen shows every kept item is read again; one that differs is logged as
`FA Remastered: the screen after the load: <item> saved <x>, now <y>`.

**A game only watched** (2026-12-27, GitHub issue 35). A save keeps the army looked through, not that the player has none
of his own, so a loaded game took that army for his. Now his own army is the launch's (`GameSession::OwnArmy`), and
`moho64ui_Watching()` says whether he only watches. FAF's score list adds its Observer row only while no army is looked
through, as its lines are made: after a load the view goes to every army until the row is there, then back to the saved
one (`WatchersRow` in savedgame.lua). A watcher's right click ends an order's mode (ours: the original does nothing there,
so the order's pointer stayed). Test: `ui/tests/watch_saved.lua`.

Lost and not needed: the Esc menu and dialogs open at the save, the pointer's state, running voice lines and one-shot
sounds. The objective and transmission logs come again from the game's own `OnPostLoad`. Looping sounds
(`foreignLoops_`, `heardLoops_`) start from events: the engine tells them again after a load (call 4 below).

A cinematic: the game's own dialogs refuse to save during one (`IsNISMode`), and so shall we.

## The calls I need from the engine

1. `Save(file, interfacePart, &why)` between two beats, with its progress or on a thread: 2 s and 4.9 GB for a large M28
   game is a standstill to be shown.
2. `ReadHeader(file)` without loading: build stamp, map, mods, tick, date, the interface part. For the load dialog and a
   refusal before the running game is ended.
3. `Load(file, &why)` in place of a session's start, from the menu and from a running game (its Sim let go first).
4. What loops now (sounds), after a load. There: the first beat after a load tells every running sound again (checked
   2026-12-17, a game saved at 9 minutes: 54 running, the same 54 sounds on the same units). Each begins at its start.

The reasons the game's dialog can show: `WrongVersion` (another build's save), `CantOpen`, `InvalidFormat`,
`InternalError` with a text; saving: `eof`, `noread`, `nowrite` (disk full) or a text.

## Points to settle

- **A save from someone else.** Memory with pointers in it can be made to run code. A save should load only on the PC
  that made it (a random key per install, the file signed with it); another one is refused as `InvalidFormat`.
- **Space.** 4.9 GB a save: the dialog should show the size, and Quick Save (F3) keeps one file, not a row of them.
- **A new build refuses old saves.** A player in the middle of the campaign loses the running operation with each update;
  the operations won stay (they are in the profile). To be said on the release page.
- Saves never go into a problem report (names, scripts, size).
