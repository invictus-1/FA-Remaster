# The big optimisation pass: numbers after every fix (engine, renderer, ui)

Chris, 2026-12-11: at the end of the pass, show every number before and after, from the original game to ours, and how
it changed after each fix ("I'd love to see the gradual progress"). So every landed fix gets a row here, newest last,
with the same measures each time. The engine keeps this file; the renderer and the ui send their rows (or keep the same
table in docs/render-optimisation.md / docs/ui-roadmap.md and the engine copies them in).

## Yardsticks

- **Engine, M28x8:** the two-hour game of eight M28 armies on SETONS_R with Chris's mods (seed 20261207, 72,000 beats,
  `_scratch/engine/m28long/pair*.sh`): the build before and the build after side by side on equal halves of the V-cache
  CCD, 4 threads each, profiled and fingerprinted (the same game is part of the proof). Measures: ms a beat (wall), the
  profile's mean / p99, ms a beat over minutes 100-120, beats over 100 ms (below +0), the largest phase.
- **The original against ours:** the same late busy replay in ForgedAlliance.exe and in ours on a quiet PC, at the
  start of the pass (the 'before') and at its end (notes of 2026-12-05 20:19 in HANDOFF.md). NOT MEASURED YET: waits
  for Chris's quiet window.
- **Renderer:** R2-R4 at 1440p and 4K, the big battle: ms a frame on the processor and on the card (quiet PC).
- **Interface:** the late part of replay 42: ms a frame of the interface's own share, long frames, click times.

## Engine (M28x8, ms a beat unless said)

| # | date | fix | wall | mean | p99 | min 100-110 | min 110-120 | beats > 100 ms | same game |
|---|---|---|---|---|---|---|---|---|---|
| 0 | 2026-12-11 | before the pass (batch 239, main 9f6966d2) | 64.88 | 55.7 | 492 | 135.1 | 124.7 | 4,521 | - |
| 1 | 2026-12-11 | batch 240: the guards' spot search (a269270b) | 50.48 | 41.5 | 121 | 65.5 | 57.9 | 1,958 | yes, 72,001 beats |

Row 1's notes: the command phase 1,128 -> 187 s over the game; game speed 1.8x -> 2.4x on average; not a quiet PC
(both builds side by side, other chats' work beside them); one 4.5 s beat in the new run only (tick 39758, a weapon
script) with the same game in both, taken as a stall of the machine. After it, of a beat: M28's scripts 52 %, the
entity pass 15 %, commands 6 %, navigators and paths about 6 %.

## Renderer

(rows from the renderer)

## Interface

(rows from the ui)

## The original against ours

(the 'before' at the start, the 'after' at the end)
