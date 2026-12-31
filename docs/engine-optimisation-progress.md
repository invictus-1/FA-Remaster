# The big optimisation pass: numbers after every fix (engine, renderer, ui)

Chris, 2026-12-11: at the end of the pass, show every number before and after, from the original game to ours, and how
it changed after each fix ("I'd love to see the gradual progress"). So every landed fix gets a row here, newest last,
with the same measures each time. The engine keeps this file; the renderer and the ui send their rows (or keep the same
table in docs/render-optimisation.md / docs/ui-roadmap.md and the engine copies them in).

## The plan and where we are (kept current by every chat)

Chris, 2026-12-11: "is there I guess a roadmap of what is needed for each chat and how far along we are?" This is it:
every item of the pass, by chat, with its state. **done** = landed with the three proofs (a row below), **dropped** =
measured, no gain (noted below), **working** = being built or checked now, **next** / **later** = in order. The engine
writes this file; the renderer and the ui send changes to their parts by message (as with their rows).

Where we are (2026-12-27): **engine** E1, E3, E4, E5, E6, E8, E9, E10, E11 and E7 done or closed, E2 dropped. **Renderer**: R1, R2, R4, R7 done; R3, R5, R6 done but for the
rests named there; R8 closed by measurement. **Ui**: U2, U3, U4, U11 done; U1, U5, U6, U7, U8, U9 closed; U10 done but for the release's own profile. Rule since the audit of 12-21 (Chris: "Yes, all six"): gains under 10 % are no longer
hunted one by one, only where they risk nothing; the time goes to the large pieces.

**Before you begin anything here: read "Already tried" below. What stands there was built or measured, and is not done a second time without a new reason.**

### Already tried (not a second time without a new reason)

| Who | What | Result |
|---|---|---|
| renderer | D3D12 pipelines loaded under one lock per name (12-28) | no difference: viewer within the noise, a map opened again 0.1 s, a fresh program in a window 20 to 21 s both ways (5 pairs). Dropped for good |
| engine | Computer players that think apart (12-28, quiet, 8 threads, the lobby's option against without) | landed for three teams or more: beats 500 to 6,000 / 6,000 to 14,000: three teams 1.12x / 1.19x, four teams 1.20x / 1.30x, everyone alone 1.46x / not measured; two teams 0.96x, so not used there. Loading takes about 3 s longer, more memory (not under 11.5 GB) |
| terrain | Remembering path searches that failed (12-28, by the numbers, not built) | after the release: path work is 20 % of the simulation's time (SCMP_005, X1MP_009, 1 thread), the repeats at most 6 / 11 % of it all; it can change which cell a unit walks to |
| renderer | Visibility buffer (12-24, by the numbers, not built) | dropped before the release: at 4K all models take 1.7 of 17 ms in the test battle; in SETONS_R's densest wood, with the lighter trees (6.9 -> 2.6 million triangles), 4.4 to 7 of 15 to 18 ms (busy PC), at most about 10 % to win for a rewrite of every material's shader |
| renderer | One shadow ray a lamp instead of four (12-24) | no gain |
| renderer | Intel's built-in graphics (Vulkan): long passes cut, a new pass between the pieces (12-23) | kept: 200 tanks cost the same with and without the cut, and the lost device is gone |
| renderer | Depth laid first from 4 pixels instead of 32 | on every card since 12-24 (24b250c5; first only on a UHD 630: 900 tanks 1246 to about 750 ms). RTX 4090, 1440p, 32 / 4: 16,000 units 14.24 / 11.16 ms of the card, a wood 6.47 / 6.25, a small battle the same |
| renderer | Units' wear, dirt and wheels on several cores (12-24, c05a9a3b) | landed: 16,000 units, 12,042 drawn, 1440p, four pairs: processor a frame 18.34 -> 15.24 ms, of it listing the units 8.47 -> 6.14; 12.8 million results both ways, none different |
| renderer | Large instanced draws split into small ones for such chips (12-23) | dropped: the chip lets nothing in between draws, only between passes |
| renderer | Overlapping shields: only the nearest shell drawn, in our look (12-26) | no gain: six domes over each other cost 0.46 ms at 1440p and 0.92 at 4K on an RTX 4090; nearest only under 0.1 ms less at 1440p, slightly dearer at 4K: a question of looks alone |
| renderer | Shields and smoke drawn at half size (12-26, compared close up) | dropped by Chris: six shields filling the screen 2.25 -> 0.83 ms, but only 0.1 ms in a battle, and it looks blocky |
| renderer | A cheaper form of the stealth veil for Low and Medium (12-26, measured, not built) | not needed: the veil costs 0.25 ms at most (80 buildings, 100 units), the calm one the same |
| visuals | Rebuilt far levels of 25 wrecks (12-22) | heavier than the wreck's own level 1, which is used instead |
| visuals | Colour corrections of 207 far levels (12-22) | 19 of 178 filmed came nearer, not visible in the game |
| visuals | Lighter mid levels of 94 units (12-22, live) | nothing measurable in a battle (10.5 to 11.3 ms before and after) |
| engine | M28 thinking less often about quiet zones (measured 12-22, not built): the time of each zone's turn by its state, M28x8 on SETONS_R, 21,000 beats | At minute 35 the zones take 9.7 ms of a beat of about 40: 0.4 where nothing is, 3.6 where only the enemy is, the rest our own bases and units. Every second turn left out there would save 0.5 %, or 5 % with the enemy's zones, for slower eyes on the enemy. Not worth it: M28 keeps its pace |
| engine | The Lua VM remembering where a name was last found (two ways, 12-11 and 12-17) | right, 0 to 1 % slower: the time is the memory of many tables |
| engine | A leaner main loop of the Lua VM (12-20) | no clear gain over four pairs |
| engine | A unit's threat rated once a beat in M28 (12-18) | at most 1 % |
| engine | M28's zone loop without repeated look-ups (12-12) | no gain in one pair |
| engine | LuaJIT, Lua 5.4, Luau instead of the game's Lua | would play other games (its numbers are floats, its order of tables); not without need |
| engine | Path searches shared out differently (12-17) | 0.5 % at most: one long search cannot be split |
| engine | Falling trees on the worker pool (12-19) | 0.1 to 0.2 % |
| engine | GetFormation without a copy (12-15) | 0.01 % |
| engine | Fetching ahead for poses, economy, commands, recon, threat map, commits, entity grid, unit lists, the collector (12-15) | under what can be measured |
| engine | Large memory pages (12-05) | dropped by Chris: needs a system right |
| engine + ui | More than 8 threads for the simulation | the same speed for a third more processor time |
| engine + ui | The window's thread on the big-cache cores (12-21, five games) | frames shorter only without a frame cap, the beat 10 to 28 % slower: stays off |
| ui | Giving the window's thread its placement back after a jump | 6.0 -> 8.5 ms a frame: worse |
| ui | MOHO64UI_LEAD_BEATS=2 | held frames -8 %, inside the spread |
| ui | Ghosts of ordered buildings looked for among units with orders | right, no gain measured |
| ui | LazyVar in C | no clear gain |
| ui | mimalloc: mi_collect at the load's end, purge delay 0 during the load, collect 8 / 16 s later | 7-19 GB, by chance as before |
| ui | A row for the ground's anisotropy | 0.13 ms at best on this card; only if the laptop shows a real gain |
| ui | The M28LeaveShips stamp of the interface | an operation never loads M28 |
| ui | Leaving a game | 143-175 ms in eight parts of 8 to 40 ms: no cheap gain, left |
| renderer | Effects listed on several threads (3db1b7a9; in the code, off) | 8.02 -> 9.05 ms; only with bigger pieces or workers kept awake |
| renderer | Coarser shading of the ground (VRS) | dropped for good by Chris: blurs, or saves 0.1-0.2 ms |
| renderer | The ground kept in pages (cache) | about 0.3 ms at usual views: not built |
| renderer | Fewer texture samples far away (00d132b3; a switch, off) | 0.03-0.13 ms on this card |
| renderer | The snow's heights gathered (heightgather) | 0.2-0.3 ms, pixels off by 1; the snow bake took its place, and 4 texels a unit are no faster than 2 |
| renderer | Water leaves dry land early (waterland); the mirror of effects skipped (waterseen) | nothing in most views; 0.11 ms at most |
| renderer | Fewer lights in the lights' groups (lightthrift) | noise |
| renderer | Pipelines loaded another way at the start (pipeload) | no gain |
| renderer | Far shadows kept between frames (--shadow-keep 2, off) | 0.1-0.2 ms, the sun's sweep a frame late |
| renderer | Models reading the sun's shadow mask | gained nothing |
| renderer | Building previews remembered or read ahead | the warm frames make them already |
| renderer | One kept shadow map of the whole surround | cannot work: a tree is 1-2 texels |
| renderer | wearkinds (be78af41) | six runs a side overlap: no gain |
| renderer | "The props' models take 2.16 s of the load" | one slow run; usual 0.3-0.4 s |
| renderer | Vulkan's first start: the water's shaders with other compiler options (12-24) | dropped: nothing outside the 5 to 11 s by which two equal runs differ |
| renderer | Vulkan's first start: never two pipelines of one pixel shader at once (12-24) | dropped, slower: 41 and 52 s against 29 and 43; a second map 51 and 48 against 22 and 25. What helped (main ea8344ef): only the water the map shows is waited for, 60 / 51 s -> 32 to 46 s |

**Engine** (the sim: one beat of the two-hour M28x8 game; items chosen by the profile, biggest share first; after
batch 240 a beat is M28's scripts 48 %, the entity pass 15 %, navigators and paths 8 %, commands 6 %, destroy + sync 5 %;
83 % of a beat still runs on one core)

| # | item | state |
|---|---|---|
| E1 | The guards' spot search | DONE 12-11 (batch 240; 64.9 -> 50.5 ms a beat) |
| E2 | Lua: remembered field reads | DROPPED 12-11 (correct, not faster) |
| E3 | M28's scripts (about half of a beat), with the same decisions | DONE as far as it goes: table entries of 32, then 20 bytes, values of 8 bytes (70169ff6, 12-20: -1.5 % a beat, about 30 % less Lua memory), the lean copy of M28's variant (tools/lean_mod.py: -5 % a beat). DROPPED: name caches (twice), the threat-rating cache, a leaner VM loop. OPEN: engine helpers M28 calls, only if one shows more than 10 %. Thinking less often: measured 12-22, at most 5 % of a beat, not done |
| E4 | The entity pass, native part and Lua callbacks | DONE 12-13 (batch 243; timed with 242 to 246 on 12-15: about -10 % a beat together) |
| E5 | More of the beat on several cores | CLOSED 12-19: the entity grid's placing on the pool landed (eb137c52); 8 threads on the largest L3 are the player's default since 12-17 (d805a23a, d574d340); the rest is bound to the original's order or too small. DROPPED: path searches shared differently, falling trees on the pool |
| E6 | Navigators and paths, commands, destroy + sync | CLOSED for speed (what is left is a few % of a beat at most). Big groups set off together: DONE 12-20 (765831c9), on for new games |
| E7 | The original against ours on the same late replay | DONE 27-12: 1.05 x the original's top speed after minute 16, rising to 1.6-1.7 x at minute 33; 0.9 x before minute 16 (about 6 ms a beat lost between beats). MENDED 28-12 (the gap between beats): minutes 1-4 / 5-8 / 9-12 now 136.0 / 94.4 / 73.9 beats a second (before 87.9 / 75.6 / 58.9; the original on 27-12 57.2 / 85.2 / 66.0) |
| E8 | The units' memory laid out by what each stage reads | CLOSED 12-23 after a count of every walk (28 kinds a beat) and the compiler's own layout (a unit is 3112 bytes, 49 lines): one walk over all 5,576 units of a late M28x8 costs 0.01-0.02 ms of a beat of 25-27, so all of the sim thread's own walks together are about 2 % of a beat if they vanished, and every stage on the pool that walks units is 9.6 %, its real work included. The guess of 11-09 (10-20 %) came from replays at one thread beside other programs. What a new order of the members could give is 2-3 % at best, under the 10 % line |
| E9 | One order to a very large selection | DONE 12-15 (batches 245, 248: 5,000 units 235 -> 120 ms) |
| E10 | Single long beats | CLOSED for the engine 12-18: 5 beats over 100 ms in 30,100, all of them scripts (M28's start behind the loading screen; 150 aircraft crashing in one beat). A save late in a long game, measured 12-26 (M28x8 with all mods, minute 35, headless on 8 threads, other work beside it): checked and saved in 0.89 s, 336 MB, loaded in 1.30 s; the 300 beats after a load in a new process are the same to the bit. CLOSED for the first pass. Many aircraft coming down on one spot (300: up to 250 ms, half a second in a long match) go to the second pass: a dead unit takes no more damage, tried in a scene, 250 -> 70-111 ms |
| E11 | The small exact speed-ups of the 11-09 review | CLOSED: the first one measured gave 0.01 %; under 10 % is no longer hunted (Chris, 12-21) |

**Renderer** (frames: R2-R4 at 1440p and 4K, processor and card ms; the processor is the limit today)

| # | item | state |
|---|---|---|
| R1 | Recording the drawing on several cores | DONE 08fc9f9, a8fc4aef + 75ce6ca8 (beams, wakes, trails), 759b80eb (particles). The rest is not worth it: the largest piece left is 0.68 of 9.4 ms |
| R2 | Listing the game's frame on several cores | DONE: far effects left out (far view -12 %), units' heavy parts, ships' bob and lights beside the list (far view 14.6 -> 11.4 ms, near 9.2 -> 7.9), each unit kind looked up once, lights' tables on the pool. DROPPED: effects on several threads (8.02 -> 9.05 ms; in the code, off). The rest of the units' loop (about 1 ms) hangs on its order: not worth the risk |
| R3 | The ground at 4K | DONE: snow's hollows baked (131eb4d8), absent layers not read (0.1-0.2 ms, 0.6 at a low camera). DROPPED for good by Chris: coarser shading. OPEN, for the second optimisation run: machine-made detail levels (visuals; the visibility buffer is dropped, see "Already tried"). NOW: lean ground and water shaders at Low for weak chips (Intel UHD 630: ground 153 -> 2.1 ms at 320x180) |
| R4 | Trees and rocks kept on the card | DONE, on where it pays since 10-27 |
| R5 | The card's small stages at 4K | DONE: occlusion at half size (1.18 -> 0.66 ms). The fresh table of the stages at 4K with the game's looks was made in the night to 12-26 (13 parts, five kinds of scene, 1440p and 4K, with and without FSR 3): it is the renderer's part of the list for Chris on 12-27. CLOSED for the first pass |
| R6 | First-model spikes | DONE: side files, files of new kinds and building previews off or beside the frame (136 -> 9 ms over 6,000 frames; the worst frame of a battle 151 -> 78). CLOSED for the first pass 12-26: over 58 first uses in Chris's own match and late matches a projectile's model takes at most 9.1 ms in its frame, once a kind (the 37 ms were from before streamed textures and before only the small levels are read); no commander's or ueb0103's model fell into a frame shown (not seen any more, not a proof for every start). To the second pass, small: projectiles' models made ahead (needs what a unit may fire from the simulation) |
| R7 | Effects' cutoff by the original's measure + texture streaming | DONE, both: 7318140a; cff44cd9, 2e30ea45, 766d22d3 (card's peak 14.6 -> 6.7 GB, on in games) |
| R8 | Units picked and drawn by the card (Chris, 12-13) | CLOSED 12-24, nothing built: by samples of a running battle at most 4 to 8 % of the frame. The far levels of the unit files give more for less |

Landed since 12-13 beside the rows (renderer; ms a frame):

| what | number |
|---|---|
| Particles kept on the card (58c15c33, on) | far view: processor -2.1, card 8.1 -> 5.3; near: -0.4, 5.0 -> 4.3 |
| The sun's shadow mask really runs in games (aadec6ec, on) | 4K close, card 13.0 -> 11.8 |
| The unit under the pointer (8a2f232f, on) | about a tenth of its time a question (busy PC) |
| First frame of a game while shaders are missing (bf8c9700, on) | 35.5 -> 1.3 s |
| Looks switched in a game (1b4c432e, 4b863d0f, on) | longest frame 1126 -> 12 on Direct3D 12, 33-53 on Vulkan |
| A shader shared by several pipelines compiled once (a21be6b5, on) | laptop 53 -> 33 s summed over 8 threads; Windows nothing |
| Upload pages kept by size (a72efe8b, on) | a whole game's memory 13.3 -> 5.3 GB |
| A closed map's card memory given back (71af7053, a36edae5, on) | 1948 -> 212 MB on Direct3D 12; Vulkan keeps its blocks |
| Remastered units' original textures no longer made (c190efa1, on) | all units 14.0 -> 13.2 GB |

Answered 2026-12-26 (renderer): the 16,000-unit scene took 13.4 ms on 12-12 and 16.7-18.2 on 12-18 with old and new programs alike; that was
the PC of that day. Side by side, 1440p, three swapped pairs, the same looks: the program of 12-12 14.83 ms (14.43-15.22), today's 11.50
(11.42-12.58), 22 % less; the processor's part is the frame, the card 10.5 -> 9.2. The same load (11,925 / 11,909 models, 3.97 M triangles).

**Interface** (the late part of replay 42, now an .SCFAReplay proven the same game; and 4K)

| # | item | state |
|---|---|---|
| U1 | Frozen clicks of 12-03 | CLOSED, never reproduced. Clicks 0.2 to 20 ms (12-11), 9 to 40 ms at minutes 5 and 30 of replay 42 (12-17, answered in the first frame). In the code: MOHO64UI_LUA_SAMPLE (3ff8e615), the freeze watch. A cause of real standing pictures was found later: the replay file written on the drawing thread, see N1 |
| U2 | The beat's frames on the frame thread | DONE. 31245c61 / main 60ba763c. Sounds a beat 1.34 -> 0.16 ms, units to the interface 1.20 -> 0.59, about 0.65 ms a frame less, the worst beat's sounds 4.7-5.5 -> 0.9-1.3. RefreshUnitCopies is in the code |
| U3 | The mouse asked ~3 times a frame | DONE. 5fc4f07b. 0.1 to 0.16 ms a frame |
| U4 | Measures | DONE. 5fd143e0 (converter), late part, 4K, memory. The "three more pairs" were overtaken by the blocks of 12-13 and 12-17: strike them |
| U5 | The interface's drawing | CLOSED, rest no longer worth it. Unit under the mouse once: 0.05 ms a frame (0.82 -> 0.77), the whole frame not faster. The renderer's request 95 (8a2f232f, once a frame with a cheap test first) is in; the pointer over the world was NOT measured again after it. What is left of the scripts is 0.3 to 0.8 of a 9 to 12 ms frame: under 10 % even if all of it went |
| U6 | Idle cost at 5,000 units | CLOSED 12-24: measured 0.61 ms a frame at 5,000 units. Before: 2.2 ms a frame idle at 5,000 units (11-12, the slow half of the CPU, before U2 moved the units' states to the beats' thread). Never attributed. Left exactly: ui/tests/scale.lua again on CPUs 0-15; only if it is still over 1 ms, a profile |
| U7 | The load / Host Game | CLOSED 12-24: the lobby's first frame 136-163 ms, was 219. A map's preview reads 0.3 MB instead of the whole file (main 2ec0c07e): 10.8 -> 2.85 ms a map; it was 108 of 219 ms of the lobby's first frame. Cover over a game's start read ahead (d3402a81): a game's first picture 133 / 164 -> 69 / 82 / 61 ms. Launch click 68 / 71 -> 58 / 56 ms (e180d65d). The rest of it is FAF's own scripts (2,600 bitmaps) |
| U8 | Memory over a long game | CLOSED 12-24: replay 42 to its end (second 2,344): working set 4.2 GB at the start, 5.1 at the end, private 5.9 to 8.4. Before: replay 42 to second 1,870: working set 13.4 GB (12-13) -> 5.0 GB (12-17), private 10.5. The chance 8 to 12 GB of private memory were threads that end (mimalloc): MIMALLOC_ABANDONED_RECLAIM_ON_FREE=0 (in src/app/new_delete.cpp) gives 6.0-6.3 GB in 5 of 5 starts, no measurable cost in game time (20.30 against 20.26 ms a beat). The run past game minute 31 is done with it |
| U9 | The GetPreference cache | NO LONGER WORTH IT alone. No cache in ui/user/prefs.cpp (looked today), never measured on its own. Its ceiling is inside U5's 0.3 to 0.8 ms of scripts a frame |
| U10 | The players' build made with the profile-guided recipe | DONE but for the release's own profile. pgoland is on main (build_ui.py --pgo-generate / --pgo-use, package.py refuses a wrong profile; docs/ui-pgo.md). -1.9 % a frame mid-game (four pairs of runs, all the same way), -8 to -12 % late. Same game: 22 replays x 2 thread counts and M28x8 30,342 ticks. Chris: "use the profile build for release". Left: a fresh profile on the release commit |
| U11 | A watched replay is played a second time in the background to find the timeline's moments | DONE. main 60ba763c. No second game for a replay opened before (432 s of one core on replay 42); the observer about 0.1 ms a beat (one pair, near the noise) |

Landed since 12-13 beside the rows (ui):

| # | what | number |
|---|---|---|
| N1 | A game's record written on a thread of its own (c7722b3a, then the engine's RecordFile, be95c41c) | frames over 33 ms with a busy drive 46 / 44 -> 3 / 2 (11.7 / 17.6 s together -> 0.5 / 1.5) |
| N2 | A player's game: 8 threads on the largest L3, chosen before the first Sim (be95c41c with pool8) | row E5 |
| N3 | The first game after an update made ready behind the loading screen (84560e35 with the renderer's bf8c9700) | longest frame in the game 35.5 -> 1.3 s, the load 3.5 -> 11.5 s |
| N4 | Films read as they play (e180d65d) | closing one 20-91 -> 1 ms, its longest still picture 202-440 -> 31-33 ms (a stress case) |
| N5 | The mods' pictures read ahead (e180d65d) | the Mods window's first opening 37-44 -> 26 ms (one run of four 34.7) |
| N6 | The re-test list off the interface's thread (dcc0e10b) | up to 9.6 s in one frame -> none |
| N7 | The frame cap gives what it says (18a905a9) | 60: 17.74 -> 16.67 ms; 120: 9.47 -> 8.33; 144: 7.96 -> 6.94 |
| N8 | A build after a header's change (aba3b2e2, 151cee15); the suite's drawing half | 51 of 332 objects; 39 -> 21 min |

**Shared**

| # | item | state |
|---|---|---|
| S1 | One quiet window from Chris: renderer R2-R4 before/after, the ui's frames, the original against ours | to ask Chris |
| S3 | Takumi, the map and texture tool: snappy and light too (Chris, 12-07); measures in docs/ui-takumi-costs.md | **ui: DONE** (first click on Unit 410 -> 5-7 ms, others 4 to 29; memory flat over ten rounds). **Renderer:** many strokes on one plate DONE (6ac5ddb0, 50 -> 8-10 ms); OPEN: 3.6 GB of memory with a map open (measure again first), the map's 6.3 s start, the Textures page's first picture (0.12 s), the 1.2 s until a cliff on Rocks is finished |
| S2 | The end: a page with all the numbers and charts, original -> start -> each fix -> end | at the end |

## Yardsticks

- **Engine, M28x8:** the two-hour game of eight M28 armies on SETONS_R with Chris's mods (seed 20261207, 72,000 beats,
  `_scratch/engine/m28long/pair*.sh`): the build before and the build after side by side on equal halves of the V-cache
  CCD, 4 threads each, profiled and fingerprinted (the same game is part of the proof). Measures: ms a beat (wall), the
  profile's mean / p99, ms a beat over minutes 100-120, beats over 100 ms (below +0), the largest phase.
- **The original against ours:** the same late busy replay in ForgedAlliance.exe and in ours on a quiet PC, at the
  start of the pass (the 'before') and at its end (item E7, both done). Was then: waits
  for Chris's quiet window.
- **Renderer:** R2-R4 at 1440p and 4K, the big battle: ms a frame on the processor and on the card (quiet PC).
- **Interface:** the late part of replay 42: ms a frame of the interface's own share, long frames, click times.

## Engine (M28x8, ms a beat unless said)

| # | date | fix | wall | mean | p99 | min 100-110 | min 110-120 | beats > 100 ms | same game |
|---|---|---|---|---|---|---|---|---|---|
| 0 | 2026-12-11 | before the pass (batch 239, main 9f6966d2) | 64.88 | 55.7 | 492 | 135.1 | 124.7 | 4,521 | - |
| 1 | 2026-12-11 | batch 240: the guards' spot search (a269270b) | 50.48 | 41.5 | 121 | 65.5 | 57.9 | 1,958 | yes, 72,001 beats |

Batch 242 (2026-12-13, 67b0bdf4), not in the table above because it was raced over the first 50 minutes only: the Lua tables' entries
take 32 bytes instead of 40. Two swapped pairs of 30,001 beats on a quiet PC: -1 % a beat, the same game; Lua's memory 986 -> 911 MB at
beat 30,000.

Row 1's notes: the command phase 1,128 -> 187 s over the game; game speed 1.8x -> 2.4x on average; not a quiet PC
(both builds side by side, other chats' work beside them); one 4.5 s beat in the new run only (tick 39758, a weapon
script) with the same game in both, taken as a stall of the machine. After it, of a beat: M28's scripts 52 %, the
entity pass 15 %, commands 6 %, navigators and paths about 6 %.

Batches 243 and 244 (2026-12-13), raced over the first 50 minutes on a busy PC, the same game in every race:

- 243, the entity pass (23c21e31): the pass itself -6 to -7 % late in the game (8.3-8.7 -> 7.8-8.0 ms a beat), the whole beat within
  the noise.
- 244, memory asked for early and path data remembered: an 8-cell cluster's path data is kept by the 81 bits it is made of (93 of 100
  were known; paths' preparation 0.69 -> 0.43 ms at beat 27,000), the enemies each army sees in one flat table, the next free block,
  the next effects, the next weapons and the next four script threads fetched before their turn. The first part: four races with
  the sides swapped, -2.3 to -4.7 % a beat. The thread look-ahead: -1.3 % a beat more (-2 % late), its wider form -0.7 % more.
- 245, formation orders to many units (the group's leader kept, reserved places in a grid, the nearest unit of a slot over plain
  arrays: row E9) and a third round of hints: the units and blips of the recon tick fetched ahead (its part about -13 %), the
  navigators', steering's and weapons' next units (-1 to -2 % of their parts): together under 1 % of a beat.
- 246, the late game's command stage (from beat 54,000 of the two-hour game it grows from under 2 to 8-10 ms, single beats up to
  187 ms: the guards of a large group look for free spots every sixth beat): a path grid is found by its numbers, not by a name
  put together for every cell (about -15 % of those beats' command stage), and the units near a search lie in a small grid once
  the search is long enough to pay for it.
- **Batch 248 (2026-12-15, E9's single order):** in a formation of thousands, each member asked LandFitsAtBp for the same
  map cells as the others (up to 2,000 ring places each, ~10 million asks for 5,000 units). The answers are now kept per
  (footprint, cell) in byte tiles of the formation while the navigation's fit stamp stays (occupancy or terrain changes
  bump it); only for formations of 256 or more, never in a parallel task. The order's beat, two runs each against the
  same build with the memory off (`MOHO64_ORDERS_FORM=0`, e9/run.sh): 1,000 units 15.1 -> under 10 ms, 2,000 59.6 -> 25.7,
  5,000 235.4 -> 120.5. Same game, gate 37/37, 22 replays the same. A hash table per cell gained nothing (its lookup cost
  as much as the test); a plain array by tiles did. What is left of the 120 ms: the spot test's other parts and the
  rebuild (sampled: night_1215/r5000b.samp).
- **Batches 242 to 246 together, timed on a quiet PC (2026-12-15 01:38-01:57, Chris asleep, nothing else running):** batch 241's
  program against 246's (main 7ba89089), the two-hour M28x8 game to beat 30,000, side by side on equal halves of the V-cache CCD, then
  with the halves swapped: 18.56 -> 17.07 and 18.65 -> 16.31 ms a beat (-8.0 % and -12.5 %, about -10 %); the same game on all
  30,001 beats (only Lua's memory count differs, from batch 242's smaller table entries). _scratch/engine/t1214/pair_1215.txt.
- How the small ones are measured since then: one run in which every hint is switched on or off at random from beat to beat, each
  part's time against its neighbours' median. 24,000 beats tell 0.3 % on a busy PC, where two runs side by side tell 3 %. Of 20
  hints tried 5 paid; the others (poses, economy, commands, recon, threat map, commits, entity grid, unit lists, the collector) were left out.

Tried and NOT landed (measured, no gain):

- 2026-12-17, E5 (b), the path searches ahead: every play's work steps of M28x8 to beat 30,000 written out and replayed on 4, 8 and 16 threads.
  The stage is 4.6 % of the tick time and no shorter with 32 threads than with 8: one long search cannot be split. Each army's first
  searches first, and plays that stop exactly where their army's units end: -12 % of the stage, ~0.5 % of a beat. Not built.
- 2026-12-20, E3, gate 254 (main 27be79e0), both the same game. Short races of 5,000 to 8,000 beats beside other jobs, so read the
  sizes as about, not to the last digit:
  - Lua's values in 8 bytes instead of 16, table entries in 20 instead of 32: Lua's memory about -30 %, a beat 13.56 -> 13.36 ms (-1.5 %).
  - tools/lean_mod.py writes M28's variant for the build with its 1,254 named constants as literals (44,292 places) and its
    switched-off debug lines left out (12,513): M28's scripts 6.09 -> 5.56 ms, the beat 9.43 -> 8.95 ms (-5 %).
  - Dropped: a leaner main loop of the Lua VM (hook checks and look-ups inlined): correct, no clear gain over four pairs.
- 2026-12-20, E6, a rule of new games (Options.RemasterPathWork = "fast", docs/deviations.md 17), not a faster beat but a faster
  answer: 1,000 units ordered at once: half of them off after 4.0 -> 1.0 s, the last after 12.4 -> 3.6 s. M28x8 over 12,000 beats:
  the beat unchanged (22.2 and 22.3 ms). Two armies of 1,000 ordered in the same beat: the worst beat 30 -> 46 ms.
- 2026-12-17, E5 (c), a name remembers the table place it was last found at: 185,000 name lookups a beat, 1.38 entries looked at each,
  21 % find nothing. On / off at random per beat, 24,001 beats: the whole beat +0.8 % (slower). With [lookcache] the second such idea
  without a gain: the time is the memory of many different tables. Closed.
- 2026-12-11, batch 241 [lookcache]: the Lua VM remembering string-key reads per (table, key, serial, write stamp).
  Measured first: ~350,000 luaH_getstr a beat, a third of the sim thread's own time; a third of them repeat with the
  table unchanged. Correct (4v4_3 with every hit checked: 38,029,638 hits, 0 wrong; 22 replays and gate 241 the same;
  the two-hour game the same over 72,001 beats; an independent read found no wrong value on any path), but not faster:
  a 3 MiB cache 49.31 -> 49.90 ms a beat (+1 %, Lua +4 %); a 192 KiB cache for big tables only, the first hour
  33.20 -> 32.59 ms (-1.8 %, Lua -0.4 %, within the noise of a side-by-side pair). The lookups' cost is the memory of
  the tables, and the cache is memory too. Code kept aside (_scratch/engine/fp1/batch241.diff, batch241s.diff).

## The engine's rows in full, as they stood on 2026-12-20

Word for word, for the numbers and the reasons; the states are the table's above.

| # | item | state then |
|---|---|---|
| E1 | The guards' spot search (batch 240): units near gathered once | done (row 1: 64.9 -> 50.5 ms a beat) |
| E2 | Lua: remembered field reads (batch 241) | dropped: correct, not faster |
| E3 | M28's scripts (48 % of a beat): find what its threads spend the time on (sampling by Lua function), then engine helpers it calls or a faster VM path, without M28 code in the engine. 12-12: cheaper helper calls would give only ~3-5 %; more than half of the time is the land zones' own loop, which looks at the same neighbours' enemies again for every zone: work that out once, in the variant, same decisions | working: the first two fixes (a unit's threat rated once instead of twice; the neighbours' loop without repeated look-ups) give the same game on 54,001 beats but no measurable gain (one pair, 12-12: 31.85 -> 32.11 ms a beat, scripts 15.03 -> 15.11), so not landed; M28's time is flat: its top 10 functions 34 %, its top 50 75 %. Engine side, 12-13 (gate 242): table nodes of 32 bytes instead of 40: -1 % a beat (two swapped pairs), Lua's memory 986 -> 911 MB at beat 30,000. Values of 8 bytes put off: a few % for a change of the whole VM 12-18: a per-line profile (new MOHO64_PROFILE_LUATOTAL_LINES) and call counts over the two-hour game: the profile is flat (no item over ~3 %), the threat-rating cache would give at most ~1 % (dropped), `next` already has its fast path; the "same decisions, faster" round is used up. Further M28 gains change decisions (AI phase) or are structural (E5, E8).. 2026-12-20: begun (gate 254): the lean copy of M28's variant and 8-byte Lua values, below |
| E4 | The entity pass (15 %): its native part (two thirds) and its Lua callbacks | landed 12-13 (batch 243): collision pushes kept as plain entries, the movement event's script, the aircraft's search for a landing spot; two swapped races on a busy PC: the pass itself -6 to -7 % (8.3-8.7 -> 7.8-8.0 ms at beat 30,000), the whole beat within the noise; timed on Monday |
| E5 | More of the beat on several cores (83 % serial): the next stages to split; the pool on physical cores only (review of 11-09: the second logical processor of a core gave 6 % for 39 % more load) | 12-15 (a) measured, quiet PC: the pool's size and placement, M28x8 to 30,000 twice each: speed the same within noise (spread 12 % run to run), processor time 873/807 s with 32 threads, 573/537 s with 8 on the V-cache CCD's physical cores (-34 %), 673/690 s one per core (-19 %). 12-16 windowed (viewer R4: M28 on SETONS_R, sim live, 1080p, load 1-11 %), 32 threads vs 8 on the largest L3, 8 runs in two orders: A-first rounds 9.69 / 8.91 vs 7.91 / 7.89 ms (frame's processor median), B-first rounds 7.40 / 7.55 vs 7.87 / 7.51: the first gain was the run order (warm-up), the frame is the SAME within noise; the sim's tick the same. So no frame gain; the default's only case is ~1/3 less processor time (power, heat, other programs). 12-17 (b) the path searches ahead: measured, not built (the longest single search is the limit; the best order and an exact stop would win ~0.5 % of a beat). (c) the Lua lookups: counted, one idea tried, slower; dropped (both below). 12-18/19 (d) the serial native time split with Tracy (M28x8, 10,000 late beats): ~24 % of the beat is serial native code, but in slivers: commands 3.2 % (~650 tiny steps a beat, each on the RNG, ground, other units, CreateUnit or Lua in the original's order: not poolable), advancecoords 1.5 %, entity pass 3.2 %. LANDED eb137c52 (gate 253): the entity grid's placing on the pool (advancecoords 3.23 -> 2.68 s per 15k beats, ~0.4 % of the beat; verify mode 0 differ; found: the grid's lists are not always canonical, docs/parallel-mode.md corrected). Intel coords pool vs serial A/B: the pool saves ~0.27 s per 10k beats, kept. Falling trees (MotorsTick) on the pool: built and exact (verify 0 differ over 6.5k beats, both orders) but only 0.1-0.2 % of the tick, below run-to-run noise: DROPPED, branch e5motors kept locally (worktree _scratch/engine/e5motors). E5 CLOSED: what is left serial is either order-bound (commands, Lua) or too small to pay for the pool's ~20 us a call. Open: 8 threads as the default, for the power alone |
| E6 | Navigators and paths (8 %), commands (6 %), destroy + sync (5 %) | later 12-18 measured (Tracy, main 1ce7fb33, M28x8 20,000 beats): navigators+paths 0.85 ms a beat (8 %); inside: the searches made ahead 0.35 ms (on the workers; the wall waits for the longest single search, up to 23 ms, mean 56 us), their preparation 0.20 ms (most of it the cluster data made ahead, itself on the workers), the queues 0.08 ms. Already tuned in batches (window, cooldown, the most a beat); what is left is a few % of a beat at most.. 2026-12-20: big groups set off together (gate 254, a rule of new games, below) |
| E7 | The original against ours, the same late busy replay: game speed AND frame rate, with the original's models and with ours (a UEF-heavy scene: 54 Cybran units still show the original model); start and end of the pass | done 27-12 (section "The original against ours") |
| E8 | The units' memory laid out by what each stage reads (review of 11-09: the cost is the first touch of every unit in about 12 walks a beat; 10-20 % of a replay's beat, weeks; Chris agreed to it as a phase of its own) | to decide after E3 / E4 |
| E9 | One order to a very large selection (5,000 units: 50.2 s on 11-12; Chris wants it at once) | measured anew 12-13: the 50 s were 5,000 tanks on ONE point. Spread out, in formation, the order costs one beat of 19 ms for 1,000, 80 for 2,000, 350 for 5,000. First part landed (batch 245): repeated orders to 5,000 cost 74 ms a beat instead of 106. Second (batch 248, 12-15): the members' fit answers remembered by map cell; the single order's beat 1,000 units 15 -> under 10 ms, 2,000 60 -> 26, 5,000 235 -> 120 |
| E10 | Single long beats: the script collector's (~45 ms), one 60 ms path search; the 1 GB save of a 100-minute game | later. Seen 12-15 (M28x8, beat 29,997, 177-250 ms): ~150 T3 fighters (uea0303, xsa0303) crash in one beat; each OnImpact ~1 ms of Lua (airunit.lua:105 -> unit.lua:6373); about half of it is M28's OnDamaged (m28events.lua:1314) for what the crashes hit: for the AI phase (our M28 variant), not the engine. Beats over 40 ms in 30,000: 67 (M28's start at 7-12 apart) 12-18 measured anew (main 5e4081ba, M28x8 to beat 30,100, MOHO64_PROFILE_HITCH=100): only 5 beats over 100 ms. Beats 7 / 8 / 12 (303 / 393 / 805 ms) are M28's SetupMap, run ahead behind the loading screen (never seen). Beat 29,997 (215 ms): 177 ms is Lua in the units' OnImpact (FAF's AirUnit crash: two DamageArea calls each, and the OnDamaged scripts of what they hit, M28's among them), ~8 ms native. Nothing for the engine: the AI phase (M28 variant) or none. |
| E11 | The small exact speed-ups of the 11-09 review never built (formation lookups 1.5 %, the path tables' cache 1.6-3.8 %, ...) | later, measured anew. C4 (GetFormation without the shared_ptr copy) measured 12-15: M28x8 to beat 30,000, on / off at random per beat, 24,001 beats: the whole beat +0.01 %, no stage past the noise of an unwired bit (+-0.5 %): dropped |

## Renderer

Steady frames (R2-R4 at 1440p and 4K, processor and card ms a frame) are measured in the shared quiet window; until
then a row gives the measure of the part it changed.

| # | date | fix | R2-R4 frame ms | the part changed | same picture |
|---|---|---|---|---|---|
| 0 | 2026-12-11 | before the pass (render/opt/before_1211, 4cc1c046) | R2 5.25 / 9.42, R3 8.97 / 9.42, R4 10.45 / 10.64 (1440p) | - | - |
| 1 | 2026-12-11 | 4cc1c046: strategic icons come in where the original's do (a correctness fix, not speed) | - | icons at zoom ~130 (was 145-165) | as the original |
| 2 | 2026-12-11 | 0d48453f [fxparts]: the effects' work timed in four parts | - | timers only | yes, 0 px |
| 3 | 2026-12-11 | 3db1b7a9 [fxthreads]: kept effects movable on the work pool, OFF by default | no consistent gain (table below): stays OFF | effects step at R4 0.85 -> 1.00 | yes: every effect's state equal over 82,000 frames three ways, 0 px |
| 4 | 2026-12-11 | eb08b618 [sidefiles]: made-ahead models' side files read off the frames' thread | not expected to move the steady frame | first appearances (hitch logs, not quiet): 6,000 frames 136 -> 9 ms in all, longest 22 -> 2 ms; 29,000 frames on R4 391 -> 67 ms, frames over 30 ms after the first 100: 3 -> 0 | yes: all 409 models byte-identical, 0 px |
| 5 | 2026-12-11 | 68a1488a [standswalk]: the lights' stands walk the frame's own list | - | lights part 1.53 / 1.41 -> 1.52 / 1.31 ms: within noise | yes: 0 px, 13 million stands identical |
| 6 | 2026-12-12 | 12582733 [tablethreads]: the lights' ground tables movable on the work pool, OFF by default | whole processor at 1440p, two quiet pairs of 12-12: R4 7.65 / 7.64 ms, R3 6.50 / 6.39 | R4 7.32 / 7.21 (about -0.37 ms), R3 6.28 / 6.48 (even); 4K not measured | yes: 16 pairs 0 px, 162,014 tables identical |
| 7 | 2026-12-12 | a9a1447c [unitkinds]: the units' list looks each kind of unit up once, not every unit every frame | R4 units' list 0.98 ms, R3 0.82 (720p, quiet) | R4 0.80, R3 0.66: -0.17 ms in all six pairs; the whole processor, middle of three: R4 6.90 -> 6.84, R3 5.69 -> 5.54 | yes: 119.2 million look-ups done both ways, 0 differ; 16 pairs 0 px |

The view from far up (2026-12-13, ef1efd2a, in main 1a9044f9; replay 42 from beat 17,800, the whole map, 1080p at 59 %, quiet PC, order
old new new old): processor, middle frame 19.65 -> 17.33 ms (-12 %; the pairs -1.92 and -2.73).

**All changes since 12-04, with the looks added since (264fa05e of 12-04 15:42 against a9a1447c, both with today's files; quiet
block of 2026-12-12, 1440p, 3 swapped pairs, R7 2 pairs; middle of the runs, ms):**

| scene | frame | processor | card |
|---|---|---|---|
| R7, 16,000 units | 19.55 -> 13.45 (51 -> 74 a second), slowest 1 % 29.0 -> 26.6 | 19.50 -> 13.39 | 9.95 -> 10.11 (even) |
| R4 | 9.30 -> 8.60 | 9.20 -> 7.65 | 9.35 -> 8.78 |
| R3 | 8.34 -> 8.04 | 7.66 -> 6.30 | 8.63 -> 8.09 |
| R2 | 8.60 -> 8.51 | 5.57 -> 4.96 | 8.48 -> 8.40 (even) |
| 4K, 2 pairs | the card is the limit: the frame rate hardly moves | R2 5.81 -> 5.23, R3 8.32 -> 6.84, R4 9.76 -> 8.08 | no claim (runs of one program differ by up to 0.95) |

R7 and R3 draw the same models and triangles in both; R4's last frame has 1.8 % fewer models today, so its gain may be a little
flattered. The PC's load was read before and after each part only (0-11 %).

Measured in the window of 2026-12-11 (processor / card, typical ms a frame, 1440p; results in _scratch/render/bench/1211_window):

| Scene | before the pass (4cc1c046) | main 5c915a41 |
|---|---|---|
| R2 | 5.25 / 9.42 | 4.96 / 9.11 |
| R3 | 8.97 / 9.42 | 7.61 / 9.08 |
| R4 | 10.45 / 10.64 | 9.78 / 10.65 |

**Measured again on 2026-12-12 (1440p, three swapped pairs, middle of three, processor ms): R2 5.08 -> 5.03, R3 7.96 -> 7.63,
R4 7.86 -> 8.01: no clear gain, so the single pair above does not count.** Both programs are from one day (12-11 11:48 and 12-12); the
large gains of 12-04 and 12-05 are in both. The R3 runs between 08:39 and 08:56 were disturbed by something outside (the whole PC 1.3
times slower, cause unknown). All changes since 12-04 are measured by the pass row of 2026-12-12 (264fa05e against today).

Read with care: ONE pair a scene on a quiet machine, and quiet R4 runs varied by about 1 ms by themselves. The direction
is right on the processor in all three, but the size is not proven yet, and the picture was not compared in this pair. More
pairs are needed before a gain is claimed. An earlier round the same evening (main "2.5 ms slower") is void: the engine's
own profiling runs and other programs were running. The 4K pairs (frame ms R2 21.0 -> 17.4, R3 15.5 -> 16.9,
R4 17.8 -> 17.4) were disturbed the same way and are to be redone.

Effects on the work pool (row 3), 1 thread -> pool, best of two, processor ms: R4 1440p 8.02 -> 9.05 (quiet), R3 1440p
8.61 -> 7.58 and R3 4K 6.91 -> 8.49 (another program running), R4 4K even.

Left after row 4 (renderer): projectile kinds are not made ahead (a torpedo's model made in a frame: 109 ms, its ao
texture read 90 ms from disk); ueb0103's finest mesh up to 16 ms in the game's first second.

## Interface

Yardstick for now: a fixed scene (Chris's mods session, 1080p window, idle, CPUs 0-15), until replay 42 exists as an
.SCFAReplay; then the late part of replay 42 and 4K too. Two pairs each.

| # | date | fix | interface scripts ms a frame | GetMouseWorldPos ms a call | GetRolloverInfo ms a call | whole frame ms (median) | frames over 20 ms | same behaviour |
|---|---|---|---|---|---|---|---|---|
| 0 | 2026-12-11 | before the pass (main f129fc04) | 0.19 / 0.23 | 0.050 | 0.047 | 2.57 / 2.60 | 1 of 36,623 | - |
| 1 | 2026-12-11 | 3ff8e615: long frames name their Lua places and window messages (diagnostics only) | no change measured | - | - | - | - | yes (suite jobs) |
| 2 | 2026-12-11 | 5fc4f07b: world views found without walking the control tree (main 82fe5e18) | 0.09 / 0.08 | 0.015 | < 0.001 | 2.58 / 2.81 | 1 of 34,146 | yes: the full suite on a check build comparing both ways on every call, 0 differences |

Notes (ui): the whole frame is paced by the screen on this scene, so it does not move; the gain shows where the processor
sets the pace. Clicks measured before any fix on the same scene: a click 0.2 ms, the Spawn menu opening 20 ms, a key in its
filter 3-11 ms (FAF's own script over 1,335 blueprints), selecting the ACU 9-11 ms: Chris's stalls of 12-03 (0.3-1.8 s)
were not reproduced; the window-message notes of row 1 name them the next time. Memory: below.

The late part of replay 42, measured 2026-12-12 by the ui (a window, beats ~17,870-18,700, CPUs 0-15, no background scan, no
vsync, the 3D picture at 59 %; two runs each; ms):

| size | build | sounds a beat | units to the interface a beat | beat work a frame | scripts a frame | whole frame, mean |
|---|---|---|---|---|---|---|
| 1080p | before U2 | 1.34 / 1.37 | 1.20 / 1.26 | 0.95 / 1.01 | 0.62* / 0.34 | 23.24 / 23.88 |
| 1080p | U2 | 0.16 / 0.15 | 0.59 / 0.57 | 0.34 / 0.32 | 0.36 / 0.34 | 22.97 / 22.09 |
| 4K | before U3 | 1.53 / 1.51 | not counted | 1.00 / 1.12 | 0.43 / 0.49 | 23.11 / 25.21 |
| 4K | U3 | 1.44 / 1.38 | 1.27 / 1.20 | 1.08 / 0.98 | 0.34 / 0.33 | 24.58 / 23.15 |
| 4K | U3 + U2 | 0.16 / 0.15 | 0.55 / 0.56 | 0.33 / 0.34 | 0.77* / 0.77* | 22.72 / 22.93 |

(* the pointer was over the game view, as it nearly always is in play: about 0.4 ms of scripts a frame, a real cost; request 95 to the renderer and U5.) U2 takes about 0.65 ms a frame off the frame
thread; the worst single beat's sounds fell from 4.7-5.5 to 0.9-1.3 ms. U3 gains 0.1-0.16 ms at 4K too. No claim on the whole
frame: it moves 1-2 ms from run to run, and about 21 ms of it are the processor's work to show the world picture, at 1080p and 4K
alike: that is where this game's frame rate is to be won. (These replace the rows of 2026-12-11, which had the replay's background
scan (U11) running on both sides and the pointer over the game view.)

**What the world picture costs near and far (ui, 2026-12-12, replay 42, beats 17,840-18,640, 1080p at 59 %, one run each, only the
camera differs; ms a picture without / with a beat beside it):** near, over one base: 9.90 / 10.40 (3.56 made ready, 6.11 drawn, card
5.0, 2,395 models); far, the whole map: 20.20 / 20.41 (8.95 made ready, 10.87 drawn, card 8.3, 1,586 models). Waiting for a free
frame 0.06-0.10, a beat beside it 0.2-0.6: so it is the renderer's processor work zoomed out, about 10 ms, with FEWER models. Paused
instead of running takes about 3 ms off the far picture. The next big item for the renderer.

The viewer at the same cameras (renderer, beats 17,820-18,050, processor ms a frame, one run each): whole map, nobody in focus 20.56;
whole map, one army in focus 19.31; close, nobody in focus 11.32. So it is the view, not the program. Whole map against close by part:
effects moved 4.40 / 1.50, the smoke's shadow 1.99 / 0.48, lights and lamp shadows 2.66 / 1.85, units listed 2.32 / 1.53, ray tracing scene
1.38 / 0.63, effects mirrored in the water 0.83 / 0.38: +7.2 of +9.2 ms; 257,000 particles live against 88,000. First idea, not
measured: effects seen from far up, where a particle is far smaller than a pixel.

The memory figures below are of 2026-12-11 and include the second game of that scan; to be measured again with U8.

Memory over that game at 4K, start -> end: working set 4.9 -> 6.2 GB, private 8.3 -> 13.0 GB, the same before and after the
fix. The interface's Lua goes between 105 and 218 MB with no trend, so the growth is not there; where it is, is not known yet.

## The original against ours

### Without any AI (2026-12-31, 07:50-08:38, version 1.0)

The program published as 1.0, the quiet PC, highest speed asked, 1920x1080 window. Two runs each, the second round in the opposite order; the
average. Beats a second (10 = normal speed).

A 4v4 of eight players on Seton's Clutch, 31 minutes, nobody an AI (`mp1_4v4_scmp009_20261016`). Minutes 4-16 are left out: the original is
at its own top speed there (about 98 beats a second).

| game minutes | the original | ours, the original look | ours, Ultra |
|---|---|---|---|
| 16-20 | 76.5 | 156.9 (2.1 x) | 117.7 (1.5 x) |
| 20-24 | 55.8 | 118.2 (2.1 x) | 94.3 (1.7 x) |
| 24-28 | 44.7 | 99.0 (2.2 x) | 67.8 (1.5 x) |
| 28-31 | 32.8 | 74.8 (2.3 x) | 50.4 (1.5 x) |

Battles made for this (two armies, no AI, no economy; `replays/noai`):

| minute | 2,000 units: the original | ours, the original look | ours, Ultra | 8,000 units: the original | ours, the original look | ours, Ultra |
|---|---|---|---|---|---|---|
| 2 | 38.2 | 102 (2.7 x) | 97 (2.5 x) | 13.5 | 30 (2.3 x) | 26 (1.9 x) |
| 3 | 40.0 | 118 (2.9 x) | 115 (2.9 x) | 15.7 | 37 (2.4 x) | 31 (2.0 x) |
| 4 | 34.4 | 107 (3.1 x) | 97 (2.8 x) | - | - | - |
| 5 | 53.2 | 143 (2.7 x) | 125 (2.4 x) | - | - | - |

The 2,000 are the same battle in both programs: a recording of the original agrees in all 698,009 random draws, to the last step. The 8,000 are
proven the same up to step 2,048 only; the two part somewhere later, so minutes 4 and 5 are left out until the cause is known.
Recorded games play in the original's order here, not in the full parallel order of new games.

### At the end of the first pass (2026-12-27, 03:41-05:16)

The same replay as below (lab_20261008_073633, Seton's, seven M28 and one idle player, 13 mods, 34.7 minutes), the quiet PC at night, processors
0-15, 1920x1080 window, the whole map in view, the highest speed asked, no vsync on our side. Three runs each with the order changed, middle value;
ours: 331d526e with the remastered look. Game beats a second (10 = normal speed):

| game minutes | the original | ours, the original's models | ours, our models | ours against the original |
|---|---|---|---|---|
| 0-4 | 57.2 | 90.2 | 86.6 | do not use: the original starts at normal speed until its keys arrive |
| 4-8 | 85.2 | 78.2 | 75.5 | 0.9 x |
| 8-12 | 66.0 | 59.9 | 58.0 | 0.9 x |
| 12-16 | 54.1 | 51.9 | 49.6 | 0.9-1.0 x |
| 16-20 | 39.9 | 42.9 | 41.7 | 1.05 x |
| 20-24 | 30.6 | 36.8 | 35.7 | 1.2 x |
| 24-28 | 22.4 | 29.9 | 28.6 | 1.3 x |
| 28-32 | 17.0 | 26.7 | 25.2 | 1.5 x |
| 32-34.7 | 14.6 | 24.8 | 23.6 | 1.6-1.7 x |

The whole replay in ours: 492-508 s with the original's models, 518-523 s with ours (our models cost about 4 % of the top speed). Frames in ours:
8.7-8.8 ms in the middle with the original's models, 8.8-9.0 with ours (about 110 a second), slowest 5 % 12.9-14.3 ms, longest 24-28 and 47-69 ms.
The original is held at 60 a second by its settings and stayed there, so the two frame rates are not a comparison.

Against 12 December: ours is 0-18 % faster by bin, but the original itself, unchanged, came out 3-22 % faster too, so the state of the PC
differs between the two days and the days must not be compared with each other. The original's three runs differ by up to 18 % (the third is
the slowest; somebody used the PC during it), ours by at most 8 %. One more run of the original stood still at beat 45 in a moment of input and is left out.

A separate battle of UEF units is no longer needed: on 12 December it was there because most units still had the original's model; now all four
factions have ours, and this replay shows them.

**Why ours is behind before minute 16:** a beat's work is 17.6-18.8 ms (14.8-15.8 the simulation's, 2.6-2.9 the picture's update, 0.15 the sounds), but 23.6-25.1 ms
pass a beat. A finished beat is taken, and the next one begun, only once a frame (`GameSession::RunDueBeats`), so about 6 ms a beat are lost at top speed.
Normal speed does not lose them. On the list of the second pass.

### At the start of the pass (2026-12-12)

Measured 2026-12-12 14:26-14:59 on the quiet PC (9950X3D, CPUs 0-15; RTX 4090): the same replay (lab_20261008_073633, Seton's, seven
M28 and one idle player, 13 mods, 34.7 minutes, not UEF-heavy), 1920x1080 window, whole map in view, the highest speed asked, one run
each. The original: ForgedAlliance.exe with FAF 3839 files; ours: main 3993a7f5 with the remastered look, once with the original's
models, once with ours. Game beats a second (10 = normal speed):

| game minutes | the original | ours, the original's models | ours, our models | ours against the original |
|---|---|---|---|---|
| 0-4 | 56.4 | 81.6 | 79.7 | do not use: the original starts at normal speed until its keys arrive |
| 4-8 | 74.6 | 78.2 | 75.7 | about even (both near their top speed) |
| 8-12 | 56.3 | 61.4 | 54.5 | about even |
| 12-16 | 45.7 | 49.5 | 46.2 | about even |
| 16-20 | 33.4 | 38.7 | 39.9 | 1.2 x |
| 20-24 | 25.0 | 31.2 | 33.2 | 1.3 x |
| 24-28 | 20.0 | 26.8 | 27.1 | 1.35 x |
| 28-32 | 16.4 | 24.8 | 24.6 | 1.5 x |
| 32-34.7 | 14.2 | 23.0 | 23.5 | 1.6 x |

Frame rate: the original is held at 60 by its own settings (Chris's: frametime 16, bloom off) and stayed there; ours ran free: 11.1-11.3 ms
in the middle (about 89 a second), slowest 5 % 18.8-19.3 ms, longest 74 and 96 ms. So the two frame rates are NOT a comparison.

What it does not show: one run each; another picture is drawn (ours does far more); ours in a full game against a person is not
this; the original carried a profiler at 10 samples a second. **Found with it:** ours needs 16.0 + 2.5 + 0.4 ms of work a beat, but 26 ms
pass a beat: about 7 ms are lost between two beats at top speed, probably waiting for the next picture. Worth an item (fast-forward and
replays; normal speed does not gain).
