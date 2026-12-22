# terrain: a landscape generator for FA Remastered

Makes a whole map from one settings file: mountains with real drainage, rock beds, screes, beaches, rivers with running water, ground materials, and the land beyond the map's edge. What comes out opens in the game.

    py build.py                                          builds build\terrain.exe (Python and `pip install ziglang`, nothing else)
    py build.py --tests                                  builds and runs the checks of every step
    build\terrain.exe run settings\setons_20.json --out out\mine --threads 8
    build\terrain.exe run settings\setons_20.json --out out\high --set rivers.top=300
    build\terrain.exe run settings\setons_20.json --out out\other --set seed=23
    build\terrain.exe run settings\setons_40.json --out out\look --coarse     the plan in seconds (out\look\plan.png), no map

The water and gravity steps run on the graphics card when there is one (Direct3D 12, no window, in portions of about 3 ms so that the PC stays usable), else on the processor. The card needs the shader compiler `dxcompiler.dll` (Microsoft, open source): `build.py` takes it from `build-render` when the renderer was built there, or name it with `--dxc`; without it the run says so and uses the processor. `--cpu` and `--gpu` choose, and `terrain test settings.json` compares the two. It builds and runs on Windows only so far. A 1024 map with 3072 of land around it takes about a minute and a half on 3 threads and a card.

The same settings and seed give the same land, bit for bit, with any number of threads on the same card or processor (the two differ from each other in the last digits). `run.json` in the output folder says what was made from what, with a fingerprint of the result.

## The steps

Every step reads its own part of the settings. The steps 2 to 7 (not `shape`), `fair`, `layers` and `scenery` with each of its parts can be switched off by themselves with `"on": false`; the words of a part that is off are not looked at.

| Step | Settings | What it does | File |
|---|---|---|---|
| 1 | `shape`, `fair` | A hand-drawn plan: seas, ridges, valleys, open country, level ground and ways for armies. `fair` makes the heights and places of the map the same turned half round (the colours of the ground and the trees differ, as in nature) | `src/shape.cpp` |
| 2 | `rivers` | Lifts the land and lets rivers cut it over ages, coarse to fine, so that every valley leads somewhere | `src/rivers.cpp` |
| 3 | `gravity`, `gravity_after` | What stands too steep breaks off and comes to rest as scree | `src/gravity.cpp` |
| 4 | `layers`, `crags` | Beds of hard and soft rock, tilted, folded, faulted: ledges, steps and cracks | `src/crags.cpp` |
| 5 | `moving_water` | Rain and running water that carries ground off and lays it down | `src/water.cpp` |
| 6 | `coast` | Beaches where the shore is low, cliffs where it is high, a sea floor that falls away | `src/maps.cpp` |
| 7 | `streams` | Finds the rivers' lines, digs their beds and lays running water in them | `src/streams.cpp` |
| 8 | `ground` | Which material lies where, from slope, height, shade, scree and water | `src/maps.cpp` |
| 9 | `scenery` | Woods with edges and gaps, single trees, bushes, boulders below cliffs, stones in the rivers, rock set in the walls; `scenery.around` does the same outside the map | `src/decor.cpp` |
| 10 | `game`, `around` | The map's files, and the land outside it for the renderer | `src/game.cpp`, `mapio/` |

`level` ground and `ways` are promises: no later step carves them, but for a stream that crosses them as a shallow ford, and every run compares them with what was asked before the streams are dug (a point that is off is a fault) and counts the squares on them that are too steep to cross afterwards (a remark). A plan needs a sea, on the map or in the land around it: the rivers run to it.

## Words worth knowing

| Word | What it does |
|---|---|
| `seed` | another number, another land on the same plan |
| `rivers.top` | how high the highest summit of all the land rises |
| `shape.edge` | mountains that grow toward the map's edge: `higher`, `steeper`, `from`, `to` |
| `shape.contrast` | the high rises faster and the low slower than drawn |
| `rivers.steep_soft`, `steep_hard` | how steep soft and hard rock may stand (rise over run) |
| `moving_water.storms` | how many times the rain comes back after the slopes have settled |
| `streams.bars` | gravel inside the rivers' bends (0: the same on both banks) |
| `streams.bends` | how far streams swing to and fro on level land, in units (0: straight on) |
| `ground.snow_from` | snow from this height over the sea on; it slides off steep rock |
| `ground.bands` | the softer beds in the second rock's colour |
| `ground.arms` | traces of old river arms on level ground |
| `ground.dry` | how much of the grass is dry |
| `scenery.woods.cover` | how much of the ground where trees can live is wood |
| `game.starts`, `mass`, `hydrocarbon` | places as [x, z]; on a fair map one side is enough. Mass and hydrocarbon points go to the middle of their cell, where the game builds |

A word that no step knows is refused at the start; one that stands in the wrong part is named at the end (exit code 1). `terrain words` prints the settings worth a slider as JSON (name, limits, default, a sentence), for a program that shows them.

Heights are world units (a tank is about 1 long); a slope is rise over run; x runs east, z runs south.

## Checks

`py build.py --tests` runs the checks of the steps, most of them with a planted fault that they have to find. Every run checks its own map with the engine's map check (starts, mass points and ways: what is a fault and what a remark, it says itself), compares the heights of both sides of a fair map, and looks for trees and stones in the air, in water or on ground kept for bases. It prints what it finds and ends with exit code 1 on a fault; a fault in the scenery leaves no scenery file. `sh proof_scenery.sh` plants such faults, `py proof_words.py` tries steps switched off, nonsense values and every word of `terrain words` at its ends. `py proof_threads.py` makes the same settings with 3 and with 8 threads and compares every file. `sh proof_other_map.sh` sees to it that a map somebody else made under the same name is left as it was.

## Where the ideas come from

Written from published descriptions, with no line of anybody's code (the hash's constants are from xxHash and hash-prospector): rivers cutting by drainage area and slope (Braun and Willett 2013; Cordonnier and others 2016), draining hollows with a priority flood (Barnes and others 2014), running water through imagined pipes (Mei and others 2007; Stava and others 2008), slopes at rest (Musgrave and others 1989), exact distances (Felzenszwalb and Huttenlocher 2012), gradient noise (Perlin 2002).

The code is MIT. The ground materials and the scenery's models are made from CC0 scans. `SOURCES.json` lists every scan and every paper with its page. The materials and models themselves are not here: a map names them by path.
