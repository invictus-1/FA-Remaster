# The interface program's switches (MOHO64UI_*)

Every environment variable `MOHO64UI_*` that moho64ui reads (`std::getenv` in `ui/**`). None is a player's
setting: a player's choices are options and preferences. They are for tests, for looking inside, and for
bringing an older way back to measure against. The program names every one that is set in its log's first
lines ("switches set in the environment"), and the lab's launcher check refuses a launcher that sets one that
is not allowed there.

This table is kept whole by a check (the lab's `switch_lint.sh`, run before every push): a switch read in the
code and missing here, or listed here and read nowhere, stops the push.

Kinds: **test** stands in for something a test cannot have (a screen, a window, a measured value) or saves
what a test compares; **look** writes something to read (a log, a profile); **old way** brings back the way
before a change, to measure the change again (no suite job runs it unless the last column names one);
**place** names a folder.

| Switch (after `MOHO64UI_`) | Kind | What it does | Set by |
|---|---|---|---|
| `AHEAD` | test | `0`: no beats behind the loading screen; `1`: those beats also in a run without a window (unset: in a window only) | suite (ahead jobs), wc_game_ab.sh |
| `AHEAD_IN_LOAD` | old way | `0`: a game's first beats after the load, not on the loading thread while the map opens | suite (ahead_after) |
| `BACKDROP_AT` | test | where along its path the front end's background camera starts (a number) | - |
| `BACKDROP_HOLD` | test | that camera stands still (pictures that can be compared) | - |
| `BEATS_HERE` | old way | a window's game runs its beats on the window's thread, not on a thread of their own | - (the measurements of October) |
| `BEAT_FREEZE_TEST` | test | `<beat>:<seconds>`: that beat of the simulation sleeps that long before it runs, for the beats' part of the freeze watch (`user/events.h`: "freeze: the simulation's beat N has not finished for 10 s", the dump) | freeze_dump (its case "beat") |
| `BEAT_LOG` | look | each beat's times, our maxSP, and each wait of the interface on a running beat with the function that waited | measuring scripts |
| `BEAT_CATCH` | old way | `0`: a beat that ends between two frames of a game that is behind waits for the next frame, up to 5 ms lost a beat at a high speed (unset: it is finished and the next begun at once; `GameSession::CatchBeat`, 2026-12-28; with vertical sync and Low Latency off, or with no frame limit, there is no time between two frames and nothing is caught) | the E7 rounds |
| `BINDING_PROFILE` | look | every engine function the scripts call is timed (calls and time) | - |
| `CARD_KIND` | test | `1` a card of its own, `2` graphics built into the processor, `3` the processor itself: what `moho64ui_CardKind()` says in place of the picture's device (a first start on 2 or 3 begins at Low: ui/data/lua/firstadvice.lua; without the menu's film a still stands behind the menu) | builtin_low.lua (suite job builtin_low), menu_film.lua |
| `CARD_CONCERN` | test | `<kind>\|<taken>\|<passed>`: what `moho64ui_CardConcern()` says in place of the picture's device (1 the processor itself, 2 the graphics in the processor although there is the card `passed`, 3 an NVIDIA card on the open driver), for the main menu's message: ui/data/lua/cardnotice.lua |
| `CARDS` | test | `key\|name\|kind\|usable\|automatic;...`: the graphics cards `moho64ui_GraphicsCards()` lists in place of this PC's (`ui/tests/graphics_card.lua`) | suite (graphics_card) |
| `CARD_IMITATION` | test | `<MB>`: every picture of the session imitates a smaller card (the renderer's `SetCardImitation(true, MB)`: no ray tracing, that much card memory; 8192 a GTX 1080's kind) | memory_strip.sh (suite job memory_strip) |
| `CAPTURE_FRAME` | test | the frame (300 unless given) at which `--window-capture`'s and the second window's pictures are taken | tests/dualhead.lua's runs |
| `BUILD_DATE` | test | `<date>`: the build's date as `moho64ui_Build()` says it (the main menu's line "build of ..."), in place of the commit's: the stored pictures of the menu stay the same from day to day | pictures |
| `GLIDE` | old way | `0`: while its beats come late the world stands at the newest beat and jumps when the next is in, instead of moving on at the pace the beats come (`ui/app/glide.h`, 2026-12-27) | - |
| `INTERFACE_SCALE` | test | The interface this many percent large from the start (100 .. 300, `0` by the window's height), also with FAF's files, whose own option scales by its scripts: the tests of the mouse and the world view run with it on a larger screen (maui/ui_scale.h). Without FAF the player's option Interface Size sets it anew | none (run by hand) |
| `NO_D3D12` | test | `1`: as on a system without Direct3D 12 (Linux, a Mac), on Windows: the Graphics API option offers Vulkan alone, a kept Direct3D 12 counts as Vulkan, and the pictures are drawn with Vulkan | suite (graphics_api) |
| `NO_BOX` | test | `1`: a start that cannot go on (FAF or the game not found, the shader compiler missing, the graphics device lost for good) says so without its message box: in the log, and off Windows on stderr too | installed |
| `PARTS_FAULT` | test | `<kind>\|<parts>\|<files>` (kind 0: none): the box about missing or damaged files says this in place of what the look at the installed copy found (`user/parts_check.h`) | suite (partsnotice; every other job: 0) |
| `REPORT_FOLDER` | test | `<folder>`: the automatic crash report is written there, not onto the Desktop (the tests': never the lab's own Desktop); the same folder stands for the Desktop of the report by hand, the settings files and Open a Report's list (`moho64ui_ReportFile`) | report, report_ask.sh, report_open.sh |
| `REPORT_PICTURE_MAX` | test | `<bytes>`: the most the screenshot of a report by hand may weigh before it is halved (6,000,000 without it; `user/report.cpp`) | window_checks (wc_report) |
| `CRASH_TEST` | test | (`=log`: the fault is taken while the log's lock is held, and the hook's line and the dump must still come) a fault on purpose right after the start's crash set-up, half a line printed the renderer's way before it: the log must hold the crash's lines and that half line after them (`CrashSetBeforeReport(render::LogFlush)`); on Windows the environment block is held from the stack at the fault (the worst case for what a dump catches: the engine's dump since its gate 170 holds none of it); `=record:<file>`: the fault while a game's record (`src/core/record_file.h`) still has 1,000 lines to write to that file, 300 ms a write: they must all be in it after the crash | crash_test.sh (suite job crash_test) |
| `DEFAULT_LOG` | test | a run without a window writes the default log file, as a window does | suite (the log job) |
| `DIRTY_CHECK` | test | every frame's repaint of the changed parts is compared with a full redraw | window_checks.sh, wc_game_ab.sh |
| `DRAW_PROFILE` | look | where drawing the interface's picture goes, by kind of control | - |
| `FLIGHT_HAZE` | test | the menu flight's share of the haze (0..2; 0.4 unless given), for pictures side by side | - |
| `FLIGHT_REOPEN` | old way | the menu's map is always opened again after a game, never kept | - (the measure's other half) |
| `FLIGHT_WARM` | old way | `0`: the menu's map a game takes over is not made ready for the game's looks while it loads | - (the measure's other half) |
| `FORCE_MAXSP` | test | a local game's maxSP as if it had been measured | suite (spmaxsp) |
| `FREEZE_DUMP` | old way | `0`: no dump of the program when its main loop has stood for ten seconds, only the freeze watch's lines as before 2026-11-20 (on Linux: no list of every thread's frames; `user/freeze_dump.h`; the dump's own run, `moho64ui --dump-of <process> <thread>`, is given its file in `MOHO64UI_DUMP_FILE`, which the program sets itself and no one else should) | freeze_dump (its case "off") |
| `FREEZE_SECONDS` | test | `<s>`: the freeze watch's time without a frame before the log says so (unset: 5; `user/events.h`) | none (kept for a test) |
| `FREEZE_TEST` | test | `<frame>:<seconds>`: the main loop sleeps that long at that frame, for the freeze watch's test (the log's "no frame for 5 s" lines, a freeze's report) | report |
| `FULL_REDRAW` | old way | the whole interface is drawn every frame, not only where it changed | - |
| `GC` | old way | `classic`: Lua 5.0's own collector, not the incremental one stepped each frame | - |
| `HEAD1_SIZE` | test | with `HEADS=2`: the second head's size (`WxH`) | suite (dualhead) |
| `HEADS` | test | `2`: a second head in a run without a window | suite (dualhead) |
| `HELD_LOG` | look | a line for each held frame, with where the beats stood | - |
| `LOCAL_MOD_FIXES` | place | one more folder in which our fixes of mods are looked for | - |
| `LONG_FRAMES` | look | `<ms>`: each frame of a live window longer than that is logged with its parts, the card's time and the functions that ran long (16 when it is not a number); `0` or `off`: none. Unset: a live window logs those over 33 ms, with the functions' names since 2026-11-27 (until then over 100 ms and without them), at most 30 lines a minute, the others counted in one line (with the variable set there is no such limit); a run without a window logs those over 100 ms of the interface's work, or over `<ms>` | Chris's launchers (allowed: launch_switch_allow.txt) |
| `LUA_SAMPLE` | look | where the interface's scripts spend their time, by Lua function (file and first line, with the outermost function under it): a call and return hook in the interface's state and its ForkThread threads; the 30 heaviest places at the run's end ("Lua place"), a long frame's heaviest in its line ("(Lua: ...)"; `<n>` above 0: that many, otherwise three; a line keeps its 12 longest notes, each 0.5 ms or more, and the notes are nested times, not parts that add up). Not counted: C++'s own time between calls into Lua; a coroutine.create thread's time counts under the function that resumed it. The hook slows the scripts (measured 2026-12-11: selecting the ACU 9-11 ms without, up to 105 ms with; a key in the Spawn menu's filter 3-11 ms without, 25-79 ms with): its shares say where the time goes, not how long a thing takes | - |
| `MAPHEAD_CHECK` | test | a map's picture: the map is read whole as well and the start of it, read alone, compared with that; a line MAPHEAD per map in the log | suite (mappreview) |
| `MOVIE_WHOLE` | test | every movie is read whole when it is opened (as until 2026-12-20), not piece by piece from the disk as it plays: to compare | - |
| `FILM_SOFTWARE` | old way | `1`: the main menu's film decoded on the processor, not the video card | - |
| `MEMORY_GB` | test | `<n>`: the PC is taken to have so much memory (a new game with M28 Adaptive on less than 16 GB, or 24 on a map of more than 40 km: its players think in the match) | suite (launch_fields) |
| `MENU_FILM_DIR` | place | the main menu's film's folder (`menu_<height>.mp4` + `.jpg`; unset: `films` beside the program) | window_checks (wc_film) |
| `MENUFLIGHT_CAPTURES` | test | battle ticks (`600,1500,...`) at which the menu flight's picture is saved | - |
| `MENUFLIGHT_FAST` | test | `1`: the menu flight's battle runs as fast as it goes | suite (the flight jobs) |
| `MENUFLIGHT_FAST_TO` | test | fast only up to that tick | - |
| `MENUFLIGHT_FP` | test | a file (per loop) for the flight's fingerprints | suite (the flight jobs) |
| `MENUFLIGHT_GPU_MS` | test | the card's time a frame (33.3 ms unless given: 30 frames a second) over which the flight goes to Dusk | - |
| `MENUFLIGHT_PATH` | test | another camera path for the flight, without a rebuild | - |
| `MENUFLIGHT_SEED` | test | another seed for the flight's battle (1108 unless given) | - |
| `MENUFLIGHT_THREADS` | test | the threads of the flight's simulation | suite (the flight jobs) |
| `NET_BEAT_LOG` | look | a network game's beats: who was waited for and how long | suite/netlat_tools |
| `NET_EJECT_RULE` | test | `original`: the original's rule for a client that stops mid-beat, to show the desync ours avoids | net_game_run.sh |
| `NO_RESTART_MAP` | test | a jump back in a replay never starts the map shown over (as where the renderer cannot): it is opened again behind and given to the interface once it is ready | suite/rewind_window.sh |
| `NOTICE_CAPTURE` | test | the recovery notice's frame, read back from the screen and saved (`<file.png>`) | - |
| `OVERLAY_LOG` | look | the statistics overlay's lines in the log too (runs without a screen) | tests/dualhead.lua's runs |
| `POINTS_LOG` | look | each model that is put together with the game's own points as it is read: its time, its size, and whether the first thread waited for it (`app/game_points.cpp`) | measuring scripts |
| `PAINT_THREADS` | old way | at most n threads paint a big repaint (`1`: the frame's thread alone) | - |
| `REAL_TIME` | test | a run without a window is paced by the PC's clock, as a window is | suite/netlat_tools, the network runs |
| `RECORD_FINGERPRINT` | test | a window's game records its fingerprints too (a run without a window always does) | - |
| `NO_REPLAY_PROOF` | test | `1`: the replay proof off for every game of the run, as the option Replay Proof off (`app/game_session.h` ReplayProof): no `<replay>.gfp` written, none compared | replay_proof (its case "switch") |
| `REPLAY_PROOF_WRITE` | test | `1`: a replay played WRITES its fingerprint beside itself (`<replay>.gfp`, written over) instead of comparing with it: a proof made for a replay that has none, and the cost of writing measured on a big recorded game. With `calls` in the value (`1+calls`: writing, `calls` alone: comparing as usual) every call of the proof that hashed is timed and listed in `<file>.gfp.calls.txt` at the end (`<tick> <ms>` a line; the engine's class keeps only the longest) | the replay proof's cost measure (not a suite job) |
| `SOUND_TRACE` | test | `<file>`: the calls the game makes to the sound system (not the remastered sounds' settings) are written to this file (a game of half an hour: ~150 MB); `moho64ui_SoundTrace(file)` in a test script plays it again through a sound system of its own and gives the samples' hash and the time each kind of call took (ui/user/sound_trace.h) |
| `STREAM_TO_REPLAY` | test | `<stream>;<out.SCFAReplay>`: a game recorded with only its .stream / .seed / .session.lua (before the record wrote an .SCFAReplay; Chris's game of 2026-12-03, "replay 42"), launched from its table and seed, is written as an .SCFAReplay: this game's header (as the game's own replay file begins) and the stream as its body; then the program ends. The run also writes its own LastGame.SCFAReplay in its user folder (use a scratch --prefs), and the header carries the run's script-fixes mark (run it with the recorded game's) Unset: nothing | - |
| `REWIND_RELOAD` | old way | a replay's jump back loads the replay again, not the held session | - (the measure's other half) |
| `REWIND_REOPEN` | old way | a jump back opens the map again, not kept | - (the measure's other half) |
| `SAVES` | test | `0`: no game can be saved or loaded, and none lies in the engine's block of memory (`docs/ui-saveload.md`). `taken`: that block is not free, so the game starts as an ordinary one that cannot be saved | saved_game.sh (suite job saved_game) |
| `SCREENS` | test | a made-up list of screens (`2560x1440@240,1920x1080@60`) | suite (the screens jobs) |
| `SECOND_CAPTURE` | test | head 1's picture as the second window shows it, saved (`<file.png>`) | tests/dualhead.lua's runs |
| `SECOND_HEAD` | test | `1`: the second head counts as shown | suite (the screens jobs) |
| `SECOND_WINDOW` | test | `WxH`: a framed second window on the first screen (as `--second-window`) | - |
| `SHADER_WORK_TEST` | test | `1`: the freeze watch is told a shader compile is at work always (the shaders' part of the watch, `user/events.h`: its lines say so and no dump is written) | freeze_dump (its case "shaders") |
| `SHOW_ONLY_DURING_BEATS` | old way | frames during a beat only show the picture: no interface, input or camera | - |
| `SOUND` | old way | `waveout` / `waveout-small`: the old wave output (the small buffers crackle: to compare) | - |
| `SOUND_CAPTURE` | test | what the sound device plays, written to a file | - |
| `SOUND_LOG` | look | every sound played, with its loudness, category and wave | - |
| `SOUND_RULES` | look | words in one text, each a way sounds are chosen or heard (`ui/sound/sound_system.cpp`, at PlayCue, kHumTrim and Heard): `nolimits` (old way): every copy of a sound plays, without each cue's own limit and the once a beat; `listener`: the world is heard from straight above the place looked at, as high as the zoom, as in the original (unset: from the camera's eye); `hums`: the buildings' hums as loud and as far as the game's files have them (unset: 16 dB softer, only from near) | - (to hear them, and `nolimits` for sound_trace.lua) |
| `SOUND_TOUCH` | test | `thread` / `here`: where a wave's bytes are brought in from the disk | - |
| `START_ONE_FRAME` | old way | a window's game shows its screen and runs its first beat in one frame | - |
| `STATE_HERE` | old way | the game's interface state is made on the window's thread at the load's end, not on the loading thread | - |
| `MOMENTS_SCAN` | old way | `1`: every replay opened and every game over is scanned for its moments by playing it a second time; nothing seen as the game goes (the engine's MomentsObserver), nothing kept in the user folder's `replay_moments` (2026-12-13) | - |
| `VIEWS_HERE` | old way | the units' views, and the states of the units the interface asks about, for a beat's sync taken on the window's thread when the sync is given (RefreshUserUnits), not on the beats' thread after the beat (2026-12-05) | - |
| `VIEWS_CHECK` | test | each sync's units' views (those of the beats' thread, their recon, and the units' states read there) compared field by field with the simulation's at that moment; the counts in the log every 1,000 syncs and at the end | - |

## Gone

| Switch | Was | Why it went |
|---|---|---|
| `MOHO64UI_LEAD_BEATS` | a trial of 2026-10-28: a beat may begin up to two beats ahead of the picture | measured, it did not help (docs/ui-benchmarks.md); removed 2026-11-12 |
| `MOHO64UI_PIN_FRAME` | a trial of 2026-11-04: the window's frame thread on the big-cache processors | measured, it lost (11.20 -> 16.40 ms a frame; docs/ui-benchmarks.md); removed 2026-11-12 |
| `MOHO64UI_SYNC_AFTER` | the old order (a beat's sync given to the scripts after the next beat began) | measured once, 3.7 -> 66.9 ms a beat at 4,000 units; nothing to measure again; removed 2026-11-12 |

## The old ways that stay, and when they can go

Each "old way" keeps code alive that no suite job runs. They stay until the measuring at the project's end
("optimise at the end") has used them or passed them by; then each goes with its code, one at a time, behind
a full suite.
