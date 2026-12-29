# Requests from the interface track

What the interface needs from the other tracks: what, why, the smallest form of it. The owning
track answers under the request.

The closed requests (DONE, ANSWERED, DROPPED) are in `docs/archive/ui-requests-until-2026-12-12.md`, unchanged; a number
named in the code or the notes that is not below is there. The next free number is 106.

## To the engine track

### 98. The building a finished upgrade has become, in the old unit's view (2026-12-14; not blocking; felt in play)

**ANSWERED** (main 617603c8 = batch 247, 2026-12-15; docs/engine-answers.md: `UpgradeHandOvers` in sim/sim_view.h, filled while `Sim::collectUpgrades` is set; gate 247 37/37, 6v6_4 at 2920 hands over 0xa00001 -> 0xa0001e). In use by ours: selmode.
- **What:** a small list for each sync, "old id -> new id": one pair for each unit that goes in that sync with its upgradedTo
  set (a unit that is gone has no view). In the order they go; empty in nearly every sync. For the view only.
  Accepted by the engine 12-14, for its next batch.
  Built by the engine 12-15 (batch 247: `UpgradeHandOvers` in sim/sim_view.h, filled while `Sim::collectUpgrades` is set;
  in main after its gate). Ours written on selmode 12-15 (`ReadyUnitViews::handOvers`, RefreshUserUnits /
  CheckForNecessaryUIRefresh, test command_mode_selection); built and run once batch 247 is in main.
- **Why:** a building selected while its upgrade finishes: the original selects the new building and puts it into the old one's
  control groups. Ours drops the selection (by reading the code; not yet shown in a run).
- **Read:** `Unit::SetUpgradedTo` 0x5f5560 sets unit+0x2c8; `CUnitUpgradeTask` sets it when the new building is made (0x5f8a7c);
  its destructor (0x5f84c0) takes it back to none only when the upgrade did not finish (0x5f8606; finished, state 3, goes
  past it: 0x5f857c). It is SSTIUnitVariableData+0x40, UserUnit+0x1d8. `UserUnit`'s destructor (0x8bf9b0): if it is
  set and the old unit is in the selection, the new unit is added (`SetSelection`, 0x8bfad1) and goes into its sets
  (`AddToSelectionSet` 0x8bff30).
- **Then ours:** the hand-over in `RefreshUserUnits`, with a test.

### 96. The replay timeline's scan: waiting between its beats, and the moments of the game itself (2026-12-13; speed, U11; blocking for the second half of U11)

**ANSWERED** (main d086bbe9, docs/engine-answers.md 2026-12-13: all three; in use by U11: ui/user/replay_moments.cpp, `PlayedMoments`
and `HoldScans` in ui/app/game_session.cpp, test moments_kept). As asked: `ScanReplayMoments` (src/sim/moments.cpp) plays a whole second game beside the one that is watched: 432 s of one core on
replay 42, at normal priority, and its memory; after a game of the player's own the same again for the score screen. What the ui
does itself: the result kept in a small file beside the replay (as the bookmarks are), and the scan's thread at the lowest
priority. Wanted in `sim/moments.h`, all of it only reading the simulation, as today:
1. **A call before each beat:** `std::function<bool()> beforeBeat` in `ScanArgs`, called on the scan's thread before each Tick or
   PausedBeat, with none of the scan's locks held. It may wait as long as it likes (the ui holds the scan there while the watched
   game is behind its time); false stops the scan as `cancel` does. Empty: as today.
2. **The same look for a game the host plays:** the `Observer` as a class a host can use: made from a `Sim` after its Start, then
   called once after each Tick / PausedBeat on the thread that played it, filling a `Moments` as the scan does (its mutex, the
   buckets, lastTick). It must not TAKE the beat's hits and impacts: the picture takes them afterwards (`WorldPicture::Beat`), or
   the host drops them. So either it looks at the lists the Sim holds, or they are handed to it; your choice. `collectHits` and
   `collectImpacts` are on in a window already; the ui sets them where they are not.
   Used for (a) the player's own games: the moments are there when the game ends, without a second game; (b) a replay whose file
   beside it is used: the watched game's own moments and buckets are compared with the file's as it goes, and a file that does not
   agree is thrown away and the replay scanned anew. That makes a file from an older version harmless.
   A game loaded from a save begins in the middle: what the observer sees from there on is right if it takes what stands at its
   making as already seen (as it does today). The ui scans such a game's replay as before.
3. **A number for the rules,** `inline constexpr int kMomentsVersion = 1`, raised when the scan would list something else for the
   same game (a new kind, another rule for a nuke, another bucket length). It goes into the file; another number: scanned anew.

Proof that would do: `--scan-moments` gives the same lists with and without a `beforeBeat` that sleeps now and then; the observer
on the watched game (2) gives the same lists as the scan of the same replay; the fingerprints the same with and without it. And
what (2) costs a beat on replay 42's late part (it goes through all units), measured when the PC is quiet: with the number the
ui decides whether it runs in every game.

## To the renderer track

### 105. DONE by the renderer 12-29 (render 291dff87, `SetForcedWeather`, `ForcedWeather`, `ClearForcedWeather`): A weather the player asks for, in the picture only (2026-12-29; Chris's wish in the big test)

**DONE.**
- **What:** `void SetForcedWeather(int weather, float strength = 1)` in `WorldPicture` (a number of `WeatherKinds`; -1: the
  game's own again) and `int ForcedWeather() const` (-1: none). The day goes on by the game's clock; only the clouds, rain,
  snow, fog, the wet and the lying snow are the kind's. Eased in and out over some seconds. The photo mode's moment lies
  over it. It stays through a lost device and a world made anew; the interface sets -1 when a match begins.
- **Why:** "We should have weather commands so I can force weather." The console's `weather rain|storm|...|auto`.
- **Why not `SetPhotoMoment`:** it holds the hour too.

### 104. The real ocean with a value of its own beside the weather effects (2026-12-25; wanted for the Remastered tab's new order)

**DONE by the renderer 12-25 (docs/render-answers.md; a field of its own in the memory count follows).**
- **What:** a setter of its own, `SetRealOcean(bool)`, with a `Bundles` value that begins at -1. At -1 the ocean goes with
  `weatherEffects`, as today; 0 or 1 decides `oceanWaves`, `oceanLift` and `ocean.foamPatches` (world_picture.cpp:227-229)
  alone. The same in the memory count (`weatherEffects` "with the real ocean and the surf", world_picture.h:664), if the
  ocean's own textures are counted there.
- **Why:** the ocean hangs on "Weather Effects", in another section, and its tip does not name it. Off at Low and Medium:
  whoever lowers the details loses it and cannot find out why. It becomes a row of its own under Water.
- **Ours:** the console command `remaster_real_ocean`; for a profile that has no value yet the row begins with what its
  Weather Effects say, so that no player's picture changes. The preset levels keep it as today: off at Off, Low and Medium.
- **To be answered:** which of these need the ocean, and which the weather effects themselves, now that they can stand
  apart: Ship Motion, Open Sea, Light in the Shallows, Clear Water's crossing waves, `wakesRemade`, `surf`? The rows' tips
  will name what each one needs.

### 103. DONE by the renderer 12-24 (main 9eaef959, two log lines, nothing to call): The game's own model where ours cannot be read (2026-12-24; not blocking; useful before the freeze)
- **What:** when level 0 of a unit's model under `/preview` is there but cannot be read (`Vfs::ReadFile` gives nothing), draw the
  blueprint's own mesh and textures for that unit, with one line in the log; the wrecks the same if it costs nothing more.
- **Why:** since main f96b8c65 our models ship without the game's points; the program puts them in from the player's files while a
  model is read, and gives nothing for a damaged file or a wrong check sum. Today that is a red box and "file not found"
  (render/models.cpp, where the levels are read). Seen on a start with two damaged files; no crash. A red box is allowed for
  the release if this is too much now.

### 102. DONE by the renderer 12-18 (`SuggestedPreset(presetNow, streamingSide)`; the player's side, GameSession::SuggestedPreset; the dialog's choice, memory_strip.lua): The first-start recommendation with texture streaming (2026-12-18; not blocking)

`SuggestedByMemory` (world_picture.cpp: 7800 / 5300 / 3350 MB) does not know streaming, which is on by default now.
The options' strip and the recommendation then disagree: at a 4 GB card the recommendation says Low textures while the
estimate says High fits with streaming on (3.2 GB needed at 1080p); at 8 GB it says Medium while High needs about
4.3 GB. Asked: the suggestion with the player's streaming (a side argument, or the thresholds measured with it on), so
that the recommendation follows what the estimate says. The ui then passes the option (memory_strip.lua's
recommendation, moho64ui_SuggestedPreset).

### 101. DONE by the renderer 12-18 (render 19474800, `CardMemoryChoice::textureStreaming`; the ui passes the option, memory_strip.lua): The card memory estimate with texture streaming (2026-12-18; not blocking)

Texture Streaming is a player option now (remaster_texture_streaming, on by default; the ui gives your SetTextureStreaming
512 or 0). The options' card memory calculator (memory_strip.lua, Chris's "very accurate") reads
`WorldPicture::EstimateCardMemory(CardMemoryChoice)`, which has no streaming field: with it on, the estimate is too high
by what streaming saves. Asked: `CardMemoryChoice::textureStreaming` (the side, 0 off) and its part in the estimate,
measured as the others are. The ui then passes the option and adds the row to the calculator's "settings that give memory
back".

### 100. DONE by the renderer 12-18 (render a36edae5, `WorldPicture::LetGoOfWorld()`; its merge to main asked of the engine; the ui calls it once it is on main): Let go of the world shown, keeping the picture (2026-12-18; for the main menu's film; not blocking)

The main menu's film (Chris's "Yes, video + still", 2026-12-18; docs/ui-menuflight.md 13) draws no world: the window's picture
shows the film over everything (SetBackdrop) and SetWorldShown(false). When the player switches to it live from the flight, or comes
back to the menu from a game, the world the picture already holds stays loaded (the flight's SETONS_R: ~6 GB at 4K; a game's map until
the next game opens), because the picture has no call to let it go while it lives. Asked: `WorldPicture::LetGoOfWorld()` (or a
name of yours): the world shown let go of (its memory given back over the next frames, as a CancelMap's is), the picture and its
device kept, drawing then only the backdrop and the interface layer; a later BeginMap / SwapMap as from a picture just opened.
Called by the ui when the film shows and a world is held (a menu's or a game's that is over). Until then the film is light only when
it is chosen at the start and no game has been played (the doc and the option's tip say so).

### 99. DONE 12-16 for 1-3 (render f4a877ef, b4dde33a, 7c42f450; ui adf1ce73; main c16b7006); 4 [wholesave] PROVEN 12-16 07:3x (Chris said yes to the test helper): `patches_1216/4_b2_wholesave_on_main.diff`, on main d7d9a316; see the README there. Takumi: four patches to read and commit in render/maptool (2026-12-16; Chris's "merge them once they pass your checks"; not blocking)
The integration night's Takumi items: the ideas are Astra's, and the code is ours, under our own names. Each is proven in a private map
tool (never Chris's window), has had two independent reads, and applies to main 00a345b3. Files and order:
`_scratch/ui/builds/patches_1216/README.md`. Proofs: `_scratch/ui/integration_1216.md`, sections 2 and 4.
1. [savemark] "Unsaved" follows undo and redo back to the saved state.
2. A chat's quit, map_open and map_new are refused while something is unsaved (`discard` to let it go). Given on top of 1, and alone.
3. [surroundcam] The camera over the map's surround stays above the ground. Map tool only: a runtime switch set in maptool_main. It adds
   `MapCommands::HeightOver`, which ui/takumi/panels.cpp then uses; the ui commits that part after yours.
4. HELD, do not commit yet: [wholesave], a save writes all of its files or none. Its window test with files held open has not run.
Also: build.py's link of moho64map exceeds Windows' 32,767-character command line in long worktree paths. A response file in `link()` would
fix that (ours: `_scratch/ui/tools/link_map.py`).

### 97. The first start's advice by the card's speed too (2026-12-13; Chris's yes of 10:00 through the engine; not blocking)

**THE UI'S SIDE BUILT 2026-12-15 (branch u97, on main 38297597 with the renderer's e4d4dad4); OPEN on the renderer's side: its
tables of measured presets (speed_test.cpp kPresets) are still empty, so `cardMs` is -1 and the advice stays by memory until they are
filled.** Run on the RTX 4090: the test 0.33 s, its line kept and given back at the next start without a new test.
`SuggestedPreset` looks at memory and ray tracing only: a slow card with 8 GB is told "High". Wanted: a short speed test of
the card on the first start, in the same rule. Everyone still starts on Ultra, nothing changes by itself. The ui's side: the box
(ui/data/lua/firstadvice.lua) and the measured check in the first match (ui/data/hook/lua/ui/game/gamemain.lua).
1. **`PresetSuggestion` gets:** `bool pending` (the test is not through: the ui asks again in two seconds and shows no box),
   `float cardMs` (what the card is expected to take for the world's picture with the SUGGESTED settings; below 0: not known) and
   `float cardMsNow` (the same with the settings as they are). `reason` as today, for the log.
2. **When it runs:** the ui starts it, by a call (`StartSpeedTest()`), once per profile, when the main menu is up and no box is open;
   never in a game, never when the profile has its answer. Under about two seconds, the menu goes on drawing, and shaders compiled
   at that moment must not count as the card's time (a first start compiles many).
3. **One measure for both:** the same target as the first match's check, 16.7 ms of the card's own time for the world's picture
   (`MeasureFrameCost`), at the window's size and the Render Scale as set. An estimate near the line is "fast enough": the match decides.
4. **So that they neither ask twice nor contradict each other, the ui does this:** "Keep my settings" in the menu's box: the match does not
   ask. "Use recommended": the match measures without a word and asks only if the card is really too slow still, and says "still".
   Nothing to recommend: the match's check as today. A card that turns out faster than expected: nothing is said, nothing is raised.
**AGREED with the renderer 2026-12-13 10:05:** the test is a fixed piece of work of its own (no look, no map), timed by the card's clock; it needs
a device, so a menu without its live background stays as today. cardMsNow only for the five presets (Custom: below 0). One test per card
and driver: the renderer gives a short text (card, driver, time, test version), the ui keeps it with SetPreference (all profiles) and
hands it back at the next start. The ui starts the test when a picture is open, no box is up and ShaderWork shows compiling = 0 with
`compiled` unchanged for one look. A profile that has answered is not asked again after a new card. A fresh profile draws at the screen's
own size (remaster_upscale = 1, FSR 3 off). Even Low too slow: Low, said in `reason`. The renderer's order: request 94, the presets'
costs in a quiet slot, then this; it messages the ui.

### 64. The campaign's maps in a window: yellow water, blocky burn marks, the nukes' light (2026-12-07; not blocking)

**OPEN.** Seen by the ui in pictures of operations 1 to 6 (a26f8de0, 1920x1080, upscale 0.59, `_scratch/ui/campaign_2026-12-07_window/`).
None was compared with the original.
1. **X1CA_003, the sun on the water and the foam along the shore are lemon yellow** (`look3.jpg`, the lower two; `op3/shots/0055.jpg`,
   `0082.jpg`). As I read the map's file, its sun colour is 0.94, 0.94, 0.27, and its water block has a sun colour of its own,
   0.00, 0.97, 1.28 (the fields' order is my reading of the format). It looks as if glare and foam take the land's sun.
2. **A commander's burn mark fades in square blocks** on the snow of X1CA_003 (`look3.jpg`, upper right; `op3/shots/0082.jpg`),
   a few pixels to a block at an ordinary zoom; on dark ground it hardly shows.
3. **X1CA_002, about game second 400 to 425: several nukes at once wash the whole map pink** from far up (`look4.jpg`, pictures 3 s
   apart). Perhaps meant as the blasts' light; is it to reach the whole map, and that strongly?

### 94. SETONS_R from far up: a rectangle of calm water behind each island; explosions showing in dark places (2026-12-12; not blocking)

**OPEN: points 2 and 3.** Point 1 is DONE by the renderer (0740c95c, 0a2e7e1b; render ef1efd2a, pushed 2026-12-13; not yet looked
at in our window). Points 2 and 3 need the card and wait. The renderer on the seam: the surround's fine grain is part of it at a low sun,
but a step in colour stays without it and at noon.
Chris's find, with his picture (`_scratch/ui/bugs_1212/chris_water_rectangle_explosions.webp`, his red rings), taken by
him between 11:17 and 11:31 from one of the ui's timing runs. Which one is not known: the build is f129fc04 (2026-12-11 13:23)
or 7257175e with the ui's U2 (2026-12-12); neither is old. Replay 42 (Seton's Clutch Remastered), 3840x2160, upscale 0.59.
1. **"The water behind the island making a perfect rectangle":** from each of the two islands at the map's left and right, away
   from the map's middle, a strip as wide as the island has no waves and no sparkle, with dead straight edges along the map's
   axes (in the picture about 110 to 490 by 170 to 260, and 1610 to 1960 by 520 to 630). The two lie point-symmetric, so it
   looks like something in the map's own water data (a wave, calm or lee mask), not like a drawing fault of one moment. Guess.
2. **"Explosions showing through the fog":** small dark spots and a black smudge on the land at the right (about 1385, 320 and
   1400, 375), where nothing else is to be seen. Whether they are effects, burn marks or wrecks, and whether the original
   shows them under its fog of war, is not checked.
3. **"Subtle blurring too at the map edges like that big square that is on the map to show you where you can play":** his
   second picture (`_scratch/ui/bugs_1212/chris_blur_at_map_edge.webp`, about 11:32, the same runs). His rings follow the playable
   edge across the sea at about x 200 to 250, above and below the left island. I see a seam on the island's upper shore at
   about x 205 (to its left the shore and the ground look drawn differently); on the open sea I could not measure it in his
   saved picture. What was agreed for this edge is Chris's "faint dimming" of 2026-11-10 (surroundEdgeBand, 12 units), no
   line and no blur: is this the dimming, or does the surround's sea lack detail the map's own sea has?
To see it again: `costs/late42v.sh` with any build, the camera as the replay leaves it, game minute 25 to 31.

### 95. The unit under the mouse: the same question worked out four or five times a frame (2026-12-12; speed, U5; not blocking)

**ANSWERED** (render 8a2f232f, main 97e1a91d: found once a frame, by a cheap test first). Left for the ui: measure it again in the window
with the pointer over the world and tell the renderer the number.
Measured on replay 42's late part (2,800 units, CPUs 0-15): with the pointer over the game view the interface's scripts
cost 0.77 ms a frame, without it 0.35. Nearly all of the difference is `World::UnitsAt`: about 0.1 ms a call, asked by
GetRightMouseButtonOrder, GetRolloverInfo (twice), the range rings and the order lines, each frame, at the same point. It projects
every pickable's centre and, for a boxed one, its eight corners. In play the pointer is nearly always over the view.
Wanted, in `render/world.cpp`:
1. **The last answer kept:** `UnitsAt` with the same x, y and tolerance gives the list it gave before, as long as the frame's
   pickables, `screenView_` and the screen's size are the same (a counter raised where they are set: as I read it at 598, 1897,
   2577, 2612 and 5097). The same for every other view of the split screen, or not kept there.
2. **A cheap look first:** a pickable whose box cannot reach the point is passed over before its corners are turned and projected
   (a sphere round `at` with the farthest corner's length, on the screen, rounded up so that no hit is lost).
Proof that would do: a check build that works out both ways at each call over replay 42's late part, 0 different.
The interface's own part (GetRolloverInfo asking once) is ours and comes with U5.

### 65. X1CA_005's end: very thick white beams; the campaign's long frames (2026-12-07; not blocking)

**OPEN.** The same run as 64. Not compared with the original.
1. **The computer's shutdown at the end of X1CA_005 is a star of thick, burnt-out white beams** with red ends, which cover
   the middle of the film (`look5.jpg`, the upper left two; `op5/shots/0286.jpg`, `0289.jpg`). By the script's place in the
   mission and the look I take it for FAF's `CQaiShutdown` (`cybran_qai_shutdown_ambient_01` to `_04_emit.bp`); not proven. The
   lines inside the pattern can be seen where it fades, so perhaps too many copies add up, or the glow is too strong.
2. **The longest frames, each when a part of a mission begins and its units are first drawn:** X1CA_001 738 ms, X1CA_002
   1711, X1CA_004 817, X1CA_006 1814 (models made in that frame). X1CA_005 1507 ms is a pipeline, "decals on the water,
   riding the waves" (the driver 785). For your list of the big optimisation; the logs are `op1` to `op6/game.log`, "long frame".

### 86. Takumi, Generate by cells: lines for an outer cell take away those of a cell inside it (2026-12-11; not blocking, but work is lost)

**DONE** (970e9445, main 56541f4d, in Takumi 2026-12-11). Run again in the window (h6.txt): the inner cell's line is there after a click outside it, a change of
its Gap and a second click there; sweep g1 to g4, 218 tried, 0 red. The question: not meant; a cell's lines go to the other side only where the same cell is.

- **Seen** (UEB0101, its dark floor from above, `_scratch/ui/costs/h6.txt`): a section with its border only, then Cells: a click inside that border (set 4, two
  lines), then a click outside it on the same floor (set 7). The second click takes set 4's lines and set 4 itself away. One undo brings them back.
- **Read:** map_generate.cpp, "a part named again: the lines that another set made in it go": `within` asks whether a place lies in the outline of
  `parts[mine]`. The inner cell lies in the outer one's outline too. Where the lines are made, the smaller parts inside count as holes (`m.plate.holes`); here not.
- **Asked:** what lies in a smaller closed part inside the clicked one stays.
- **A question, same place:** with mirror on, that section goes across the unit's middle, so its border is on one side only. The inner click's two lines are then
  mirrored to the other side all the same, where there is no such cell: they lie on the bare floor outside the border
  (`_scratch/ui/takumi/shots/cells_outer_1211.png`, left picture). Is that meant (lines there count on both halves)? If not: a cell's lines mirrored only where
  the other side has the same cell drawn.

### 87. A unit's own name: the simulation drops it (2026-12-11; not blocking)

**DONE** (engine batch 237 and 238 `NamedUnits`; in use since 2026-12-11: `TakeCustomNames` in user_units.cpp, tests panel_target and keycommands).
- **Seen:** the rename key (Ctrl-N) is built now. It sends the info pair `CustomName`, the replay file holds it, and `command_stream.cpp` (479) hands it to
  `Unit:SetCustomName`. That call is a stub (`src/sim/entities.cpp`, `{"Unit", "SetCustomName", nullptr, 0, 0}`), so the name ends there. The same goes for names
  the simulation's scripts give: every commander's, after its player (`ScenarioUtilities.lua` 648, the AI brains), and a mission's (`ScenarioFramework.lua` 895).
- **What the player misses:** with "Always Show Custom Names" on, the other players' and the AI's commanders have no name, and in a replay no unit has. The player's own names
  show, as the interface keeps them itself.
- **Read:** the script call 0x6cdb80 (it goes on to the unit's method at vtable +0x68); the interface's side 0x8c3600 (the info pair).
- **Asked:** the simulation keeps the name, and `UnitStateView` (src/sim/sim_view.h) gives it (`std::string customName`, empty = none). The interface then shows that
  one for every army's units.
- **Please look:** whether the name counts in the simulation's checksum or goes into a saved game in the original; not read by me.

### 92. What a unit's weapon aims at, in the unit's view (2026-12-11; not blocking)

**DONE** (engine batch 238; in use since 2026-12-11: GetRolloverInfo, test panel_target).
- **What:** `uint32_t weaponTarget = 0xffffffff;` in `UnitStateView`: the entity id of the unit its weapon aims at, as
  `focus` and `guarded` give theirs.
- **Why:** in the original the unit panel over a unit that shoots shows its target's icon and health in per cent; ours
  shows only its order ("Attacking").
- **Read:** `GetRolloverInfo` 0x8429eb takes UserUnit+0x218 first, before the focus; `UnitWeapon::SetTarget` 0x6d5f30 sets
  it through `Unit::SetTargetBlipEntity` 0x6a7680 (unit+0x4d8). By the engine's reading: the first weapon that can attack
  the target, else weapon 0; a target the shooter's army has no blip of, a prop or a projectile: none.

### 93. DONE 12-24 (the engine's AssistMove, main d7213592; the ui's click on the ground, main f96b8c65, airlift.lua): Transports that carry the land units selected with them: the order AssistMove (2026-12-11; not blocking, low)

**OPEN.**
- **What:** in the original, air transports and land units selected together and told to unload at a place (the Transport
  button, a left click on the ground) get ONE order for all of them, type 37 `AssistMove`: the transports pick the land units
  up, carry them there and set them down. Ours sends `TransportUnloadUnits` instead, and nothing happens.
- **Read:** the interface's side, `SCommandModeData::HandleEvent` 0x8213a7..0x8214de (the split 0x81e700: TRANSPORTATION
  and AIR without AIRSTAGINGPLATFORM / LAND; both must have units). The simulation's: `DispatchTask` 0x608ef0, type 37 at
  0x609000: the order's units split into TRANSPORTATION and MOBILE LAND; both there: a transport gets
  `CUnitAssistMoveTask` (0x5f19d0), a land unit a plain move task (0x6190a0 with 1, 0, 0).
- **Ours:** `commands.cpp` has type 37 among the moves (`MoveLike`); there is no such task in `src/sim`.
- **How much it matters:** none of the lab's 259 readable replays of the original holds one, so the oracle cannot show it,
  and a save or a replay never needed it. It is a convenience few players know. When the simulation has it, the interface
  sends it (one line, `IssueOrder`).

## To the visuals track

