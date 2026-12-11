# What Takumi costs (ui, 2026-12-10 15:23, Opus 5.5 lead)

Measured to prepare the big optimisation ("very snappy, very easy to use and light weight and isn't a resource hog").
Nothing was made faster yet.

## How

- Build: main 63894d45 plus the test script's new `clock` line (ui/takumi/test_script.cpp: time, frames, longest frame).
- SETONS_R, 1920x1080, unit UEL0201, the test library; the window BEHIND the others, on CPUs 0-15.
- Outside: a sampler once a second (working set, private memory, CPU, video memory, 3D use).
- Scripts, logs and samples: `_scratch/ui/costs/` (m1, m2: the same tour twice; s1 to s4: single questions).
- Not a quiet PC: another Takumi was open during s1 to s4; for m1 and m2 it was not checked.

## The numbers

| What | Measured |
|---|---|
| Start to the first picture | 0.9 s (one run) |
| Start to the map ready | 7.4 s (one run); the map itself 6.3 to 6.5 s (three runs), longest frame in it 0.29 to 0.32 s |
| Memory, map open | 1.5 GB working, 3.6 GB private, 2.7 GB of video memory |
| Memory, a unit on Textures | 1.6 to 1.7 GB working, 4.0 GB private, 2.85 GB of video memory |
| Highest in the tour | 1.8 GB working, 4.45 GB private (during a brush stroke), 2.95 GB of video memory |
| Idle behind another window (10 pictures a second) | 5 to 7 % of one core, 7 to 17 % of the card's 3D use |
| Opening the Textures page | one frame of 0.28 to 0.44 s |
| Colour brush, line, guide, Parts page | no frame longer than the idle step |
| **Import the lines (970 lines)** | **one frame of 2.0 to 2.4 s** |
| **Any change on that unit afterwards** (a line drawn, undo, redo) | **one frame of 0.67 to 0.70 s**; without the 970 lines none |
| **A dot dragged, 22 frames** | **7.8 s with the 970 lines, 2.4 s without** |

**Since then (2026-12-10 17:40, render-repaint = main f57cc084, s4.txt on the version before and after, one run each):** Import the lines is one
frame of 0.41 s (2.59 before); a dot dragged over 22 frames with the 970 lines takes 2.4 s (9.1 before), the same as without them; no frame of it is
longer than the idle step. Points 1 and 2 below are done.

**Generate on the whole unit** (Rhino, scripts q1 to q3.txt): made again at each step of a drag a picture took 190 to 450 ms. So the lines follow when
the slider rests for 0.15 s: 4 ms a picture while it moves, one of 0.39 s at the rest. A set of more than 500 lines changes when it is let go (0.57 s
for 459 lines, from 695).

**The Rocks page since request 83 (2026-12-10, main 51f6d117 and the panel after it, scripts r2 to r8.txt, window behind, 1920 x 1080):**

| Click | Longest picture | The whole rock |
|---|---|---|
| Rocks, first time | 0.09 to 0.13 s (one run 0.17; 0.42 to 0.48 before) | 0.46 to 0.71 s; the page is there meanwhile |
| Rocks again | 0.09 to 0.10 s, a coarse rock stands there | 0.42 s a boulder, 1.2 s a cliff |
| Another kind (cliff), "Another one like this" | 0.10 to 0.11 s, coarse | 1.2 s |
| A slider dragged on a cliff | 0.10 to 0.11 s a step | 1.2 s after the release (2.3 before: it was made twice) |
| Another material | 0.05 s | 1.2 s a cliff |
| Undo, redo (request 84; 0.4 to 1.2 s before) | 0.02 to 0.07 s | 0.4 s a boulder, 1.3 s a cliff |
| Keep (request 84; 1.4 s before, a cliff) | 0.08 and 0.16 s | 0.4 to 0.6 s |

One run beside other programs had pictures of up to 0.6 s; three quiet ones had none.

**A long session (2026-12-10 21:15, `long.txt`, `long2.txt`, window behind):** ten rounds of six units, Textures, Parts with a turret set and
taken back, Lights, Sound, Effects, the Map's tools and Rocks, about 50 s a round. Private memory 3.60 GB at the start, 4.10 after the first six units,
4.38 after the second round, then 4.44 to 4.47 at the same point of rounds 3 to 10: it does not grow. No page's longest picture grows either
(units 0.12 s, Textures 0.12, Parts 0.08, Sound 0.01, Map 0.01, Rocks 0.10). Twelve rounds of drawing on one plate (48 strokes): 4.4 GB after the first, 4.3
after the last. The pictures there get slower, 30 to 148 ms the longest: every stroke of the place is painted again (request 85).

## The ranking

1. **Every change on a unit with many strokes (renderer, `PaintSheet::Paint` / `UnitSkin::Draw`).** It is what a hand
   feels: after Import the dots drag at about 3 pictures a second. Which part of it takes the time is not measured.
2. **Import itself.** Each of the 2,873 places asks `NearestOn`, which walks all triangles of the model (read in the
   code); the rest is the same redraw as in 1. How the 2 s divide is not measured.
3. **Private memory of 3.6 GB with only a map open.** What holds it is not measured.
4. **Idle behind another window:** small on the processor; 10 pictures a second could be fewer behind other windows.
5. The start: 6.4 s of the 7.4 are the map.

## The answer to a click (2026-12-10 15:42, window in front, Chris's yes)

Script `_scratch/ui/costs/t1.txt`, log `t1_front.log`, one run; nothing of ours beside it. Takumi drew without a wait, as under a
moving hand (4.4 ms a picture on the map). "Next picture": from the button's release until the picture after it is drawn.

| Click | Next picture |
|---|---|
| Map, Unit, Effects, Textures (opened before), the tools, a line's point, undo, redo, Compare | 4 to 20 ms |
| Sound, first time | 29 ms |
| Textures of a unit, first time | 20 ms, then one picture of 0.12 s |
| A colour stroke, 120 pictures | 8 ms a picture, the longest 24 |
| **Unit, first time** | **410 ms; now 5 to 7 ms** (two runs, behind): the unit list is read while the map loads, the map is not ready later |
| **Rocks** | **437 ms** (0.3 s twice when opened again): a full rock is made before the first picture; request 83 |

## Not covered

- Idle in front (30 pictures a second), other maps, sessions of hours, sounds played one after the other.
