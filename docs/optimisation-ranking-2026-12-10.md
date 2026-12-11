# Where the time goes: eight M28 on Seton's for two hours (engine, 2026-12-10, Opus 5.5 lead)

Measured to prepare the big optimisation pass. Nothing was changed.

## The runs

- Build: main ef65f476 (the lab's `_scratch/engine/m28long/build6/moho64.exe`, its `moho64.pdb` beside it).
- Game: `m28x8.lua` (eight M28 on SETONS_R, Chris's mods as in replay 42's session), seed 20261207, headless (no
  drawing: the renderer's side is not in these numbers).
- **pa**: 72,000 beats (2 hours), `MOHO64_PROFILE=1 MOHO64_STATS=1 MOHO64_PROFILE_HITCH=100`, default threads and
  placement (as a player's game). Script `prof6.sh pa 72000 a`; tables `pa_rank.txt` (by `rank6.py pa pb`).
- **pb**: 36,000 beats, the same game with `MOHO64_PROFILE_LUATOTAL` (Lua by function; a count hook, so only its
  shares count), 8 threads on CPUs 16-31. Totals `pb.luatot`.
- **Sampler**: the renderer's `_scratch/render/t1204/profile/sampler.py` on pa's sim thread for 40 s at about minute
  110 (11,286 samples), named with llvm-symbolizer: `samp_pa_named.txt`.
- NOT a quiet machine: the ui's test suite and the renderer's audit regress ran beside both games. Absolute
  milliseconds are somewhat high; the shares and the shape over time are what this is for. One seed, one run each.

## The whole game (pa)

Mean beat 57.0 ms (p50 48.8, p95 103.8, p99 461.5, longest 4,443 ms); 1.8 x game speed on average. Lua 35.7 %.
Peak working set 7.8 GB. 4,012 beats over 100 ms (over 100 ms = below +0 for that beat).

| ms per beat | 0-10 | 10-20 | 20-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | 90-100 | 100-110 | 110-120 min |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| whole beat | 6.0 | 11.1 | 16.4 | 33.0 | 60.3 | 59.4 | 68.0 | 64.6 | 56.9 | 64.4 | **125.6** | **118.6** |
| commands | 0.2 | 0.4 | 0.6 | 1.1 | 4.0 | 3.1 | 2.6 | 2.5 | 3.3 | 14.2 | **69.4** | **65.3** |
| threads (M28) | 3.4 | 5.4 | 7.3 | 13.0 | 19.8 | 21.6 | 25.9 | 25.5 | 22.1 | 22.1 | 27.2 | 26.7 |
| entitypass | 0.7 | 1.8 | 3.3 | 8.0 | 15.4 | 14.7 | 16.2 | 14.4 | 12.1 | 10.7 | 11.8 | 10.6 |
| navigators+paths | 0.9 | 1.7 | 1.9 | 3.6 | 7.2 | 6.8 | 8.0 | 7.6 | 6.1 | 5.3 | 5.4 | 5.0 |

Units: 956 at 10 min, 4,327 at 40, 5,963 at 70, 4,814 at 120. Lua heap 0.5 GB at 10 min, 2.3 GB from 100 min.

## The ranking

1. **The command stage in the late game: guards looking for a free spot (engine, C++).** 24.4 % of the whole
   game, nearly all of it after minute 95: 69 ms a beat on average at 100-110 minutes, and beats of 4.0 to 4.4 s
   (ticks 67477, 68086, 68189: the command stage 4,120 to 4,351 ms of them, its Lua 6 ms). The sampler at about
   minute 110: 72 % of the sim thread's time is one chain, `CommandStep -> TickBuildTask -> TickGuard ->
   EnsureAnchor -> PrepareMoveFor -> GroundPrepareMove (air.cpp) -> GroundSpotOk -> NoBlockingUnits ->
   Sim::ForUnitsInRect` (+ `ShapeBounds` per unit met). Many guarding engineers re-pick their anchor spot; each
   candidate spot of the ring search scans every unit within 32 of it (the margin added in NoBlockingUnits so a
   long hull is never missed; the original gathers by the grid cells the box covers), and measures each one's
   collision box. With 5,000+ units crowded at the bases that is many thousand box tests per guard per beat.
   This alone takes the end of the game below +0. Ideas for the pass, each to keep the same answers (the gate):
   a margin from the longest hull actually on the map instead of 32; each unit's box once a beat, not once per
   test; the spots refused for one guard of a target reused by the next of the same beat; an early end once a spot
   is found where the order allows it. Next step: the count of guards and tests per beat, to choose.
2. **M28's scripts (threads phase, 32 % of the game; 20-27 ms a beat from minute 40).** The AI phase (Chris's
   order: AI last). 95 % of that Lua is our M28 variant: land 20.5 %, engineers 15.1 %, unit info 11.6 %, navy
   9.9 %, air 8.9 %, map 7.8 %, conditions 6.7 %. Top functions by own time over the first hour (pb):
   `UpdateForAdjacentLandZone` (m28land 1656) 27.2 s, `GetCombatThreatRating` (m28unitinfo 748) 26.7 s,
   `GetAirThreatLevel` (m28unitinfo 1510) 17.2 s, `RecordClosestAdjacentEnemiesAndGetBestEnemyRange` (m28land 1617)
   15.4 s, the land-zone loop at m28land 11871 (255 s with what it calls), `UpdateUnitPositionsAndLandZone`
   (m28land 295) 14.7 s, the navy's adjacent ranges (m28navy 2516) 11.5 s, `ManageWaterZoneScouts` 11.1 s,
   `VariantHoverLabelOfSegment` (m28map 807) 10.8 s, `FilterToAvailableEngineersByTech` 10.5 s.
   In the long beats the land-zone loop m28land 11871 is the largest single script (67 s over 21,569 calls).
3. **The entity pass (17.5 %; 10-16 ms a beat from minute 40; Lua 18.6 % of it: unit callbacks).** Engine.
4. **Navigators and path searches (8.7 %; 5-8 ms a beat late).** Engine; the 12-08 fix (batch 234) holds: no
   whole-map preparation in one beat any more.
5. Then weapons 4.3 %, steering 3.4 %, destroy+sync 3.2 %, recon 2.3 %, advancecoords 2.2 %, formations 1.2 %.
6. **Memory:** the Lua heap grows from 0.5 to 2.3 GB over the game and the process peaks at 7.8 GB. Whether the
   heap's growth is M28 keeping more or something never freed is not known yet.

## Against Chris's yardstick (two hours at +0)

Up to minute 100 the mean beat stays under 70 ms (holds +0 on average, with some 1,000 single beats over 100 ms).
From minute 100 it is 118 to 126 ms: below +0, almost all of the difference item 1. Without item 1 the end of the
game would be near 55 to 60 ms a beat.

Not covered: the drawing (the renderer measures his side), a quiet machine, other seeds and maps.
