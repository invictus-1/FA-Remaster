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

## The ranking

1. **Every change on a unit with many strokes (renderer, `PaintSheet::Paint` / `UnitSkin::Draw`).** It is what a hand
   feels: after Import the dots drag at about 3 pictures a second. Which part of it takes the time is not measured.
2. **Import itself.** Each of the 2,873 places asks `NearestOn`, which walks all triangles of the model (read in the
   code); the rest is the same redraw as in 1. How the 2 s divide is not measured.
3. **Private memory of 3.6 GB with only a map open.** What holds it is not measured.
4. **Idle behind another window:** small on the processor; 10 pictures a second could be fewer behind other windows.
5. The start: 6.4 s of the 7.4 are the map.

## Not covered

- **The answer to a click.** Behind other windows Takumi draws every 110 ms, so nothing shorter can be seen here. It
  needs the window in front, so a quiet moment of Chris's PC.
- Idle in front (30 pictures a second), other maps and units, long sessions (does memory grow), the Sound and Rocks pages.
