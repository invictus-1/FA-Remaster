# Interface track: roadmap

Condensed 2026-12-12. The stages as they were planned on 2026-10-12, with their old state lines, are unchanged in
`docs/archive/ui-roadmap-until-2026-12-12.md`. What exists today: `ui/README.md`. Open requests: `ui/REQUESTS.md`.

| Stage | Result | State |
|---|---|---|
| 1 | The front end can be used by hand | done |
| 2 | A skirmish can be set up completely | done |
| 3 | The in-game interface on a running game | done |
| 4 | The world on screen inside the interface | done |
| 5 | Units selected and ordered | done; the orders' buttons by the original's rules since 2026-12-11 |
| 6 | Sound and movies | done; the remastered sounds are an option |
| 7 | Around a match: score, restart, replays, saved games, campaign | done; saved games since 2026-12-07 |
| 8 | The modern pass: sharp at every size, no stutter | in the optimisation pass (`docs/engine-optimisation-progress.md`, rows U1 to U9) |
| 9 | Multiplayer and FAF | dropped as a goal (Chris, 2026-11-09); what is built stays in the code, frozen, no promise |

## What is next

1. The optimisation pass: the interface's own cost, then Takumi's (`docs/ui-takumi-costs.md`).
2. The big test after it, its fixes, then the first release (packaging: `docs/engine-distribution.md`).

## Decisions that stand

1. The player's existing game profile (name, options, key bindings) is taken over once, on first start. The original's
   file is only read, never written.
2. Determinism stays in every change: gates, replays, saved games and the AI need it.
3. Every screen is compared with the original's at the same settings wherever that is possible.
