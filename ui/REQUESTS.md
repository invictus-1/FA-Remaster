# Requests from the interface track

What the interface needs from the other tracks: what, why, the smallest form of it. The owning
track answers under the request.

The closed requests (DONE, ANSWERED, DROPPED) are in `docs/archive/ui-requests-until-2026-12-12.md`, unchanged; a number
named in the code or the notes that is not below is there. The next free number is 94.

## To the engine track

## To the renderer track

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

### 93. Transports that carry the land units selected with them: the order AssistMove (2026-12-11; not blocking, low)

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

