# terrain: a landscape generator for FA Remastered

Makes a whole map from one settings file: mountains with real drainage, rock beds, screes, beaches, rivers with running water, ground materials, and the land beyond the map's edge. What comes out opens in the game.

    py build.py                                          builds build\terrain.exe (Python and `pip install ziglang`, nothing else)
    py build.py --tests                                  builds and runs the checks of every step and of the map files
    build\terrain.exe run settings\setons_20.json --out out\mine --threads 8
    build\terrain.exe run settings\setons_20.json --out out\high --set rivers.top=300
    build\terrain.exe run settings\setons_20.json --out out\other --set seed=23
    build\terrain.exe run settings\setons_40.json --out out\look --coarse     the plan in seconds (out\look\plan.png), no map

The water and gravity steps run on the graphics card when there is one (Direct3D 12, no window, in portions of about 3 ms so that the PC stays usable), else on the processor. The card needs the shader compiler `dxcompiler.dll` (Microsoft, open source): `build.py` takes it from `build-render` when the renderer was built there, or name it with `--dxc`; without it the run says so and uses the processor. `--cpu` and `--gpu` choose, and `terrain test settings.json` compares the two. It builds and runs on Windows only so far. A 1024 map with 3072 of land around it takes about a minute and a half on 3 threads and a card.

The same settings and seed give the same land, bit for bit, with any number of threads on the same card or processor (the two differ from each other in the last digits). `run.json` in the output folder says what was made from what, with a fingerprint of the result; it is written last, so without it a folder's pictures and heights are of a run that did not end.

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

`level` ground and `ways` are promises: no later step carves them, but for a stream that crosses them as a shallow ford, and every run compares them with the finished map's own file (a point that is off is a fault, and so is ground that two places want more than 2 units apart; under that it gets the middle, and the run says so), says how deep streams cut into them on their way across (over `streams.ford_at_most`, 1.7 units, is a fault) and how many points of them the steps had moved and it brought back, and counts the squares on them that are too steep to cross (remarks). A plan needs a sea, on the map or in the land around it: the rivers run to it.

## Words worth knowing

| Word | What it does |
|---|---|
| `seed` | another number, another land on the same plan |
| `rivers.top` | how high the highest summit of all the land rises |
| `shape.edge` | mountains that grow toward the map's edge: `higher`, `steeper`, `from`, `to` |
| `shape.contrast` | the high rises faster and the low slower than drawn |
| `shape.islands` | land in the sea: outlines as `shape.sea` has them, [x, z, x, z, ...]; their hills are `ridges` like any other |
| `coast.cliffs` | 0 to 1: where high land meets the open sea the waves have cut it back: a steep face with ledges along its beds, clefts, a bare rock shelf at its foot, single stacks (`stacks`, 0 to 1). `cliffs_reach`: how far the face goes back, `cliffs_ledges`: how thick the beds are, `cliffs_steep`: rise over run |
| `rivers.steep_soft`, `steep_hard` | how steep soft and hard rock may stand (rise over run) |
| `moving_water.storms` | how many times the rain comes back after the slopes have settled |
| `streams.bars` | gravel inside the rivers' bends (0: the same on both banks) |
| `streams.bends` | how far streams swing to and fro on level land, in units (0: straight on) |
| `ground.snow_from` | snow from this height over the sea on; it slides off steep rock |
| `ground.bands` | the softer beds in the second rock's colour |
| `ground.arms` | traces of old river arms on level ground |
| `ground.dry` | how much of the grass is dry |
| `ground.patches` | dry swathes, dark herbs and stony places on the meadows, in groups (0: none) |
| `scenery.woods.cover` | how much of the ground where trees can live is wood |
| `game.starts`, `mass`, `hydrocarbon` | places as [x, z]; on a fair map one side is enough. Mass and hydrocarbon points go to the middle of their cell, where the game builds |
| `game.rock_from_the_side` | layers (numbers) whose picture the renderer lays on steep faces from the side; written to the map's `look.json` |
| `game.scenery_lod` | 0.25 to 8: trees and stones change to their simpler models as if they stood so many times as far away (1: by their size alone). Left out, the renderer takes 2 for maps with very many of them. Also in `look.json` |
| `game.plants` | colours of `tree`, `bush`, `grass`, `rock`: `brightness`, `color`, `strength`, `also`, `also_share`; written to the map's `overlay/materials.json`, which the renderer reads beside the map (the map tool shows and keeps it only for maps in its own folder) |

A word that no step knows is refused at the start; one that stands in the wrong part is named at the end (exit code 1). `terrain words` prints the settings worth a slider as JSON (name, limits, default, a sentence), for a program that shows them.

Heights are world units (a tank is about 1 long); a slope is rise over run; x runs east, z runs south.

## Checks

`py build.py --tests` runs the checks of the steps, most of them with a planted fault that they have to find. Every run checks its own map with the engine's map check (starts, mass points and ways: what is a fault and what a remark, it says itself), compares both sides of a fair map, in the land as it was made and in the file (and says how far apart they had come before a step made them the same: a river that finds another way on one side lets a gully lie a little elsewhere), and looks for trees and stones in the air, in water or on ground kept for bases. It prints what it finds and ends with exit code 1 on a fault; with a fault in the scenery no map is put in its place. `sh proof_scenery.sh` plants such faults, `py proof_words.py` tries steps switched off, nonsense values and every word of `terrain words` at its ends. `py proof_threads.py` makes the same settings with 3 and with 8 threads and compares every file. `sh proof_other_map.sh` sees to it that a map somebody else made under the same name is left as it was, and `py proof_place.py` to what becomes of the map that is there already. `py proof_odd.py` tries some 130 odd cases: broken files, parts of the wrong kind, too little memory, a folder that may not be written, a run stopped half way; `py proof_odd.py --random 40` makes plans with every word at random and looks their heights over.

## Where a map goes

A map is made in `out/.making` and put in its place, `out/maps/<name>`, as a whole folder when it is complete: a run that is stopped or fails leaves the old map as it was. (Stopped in the very moment between the two moves, the old map lies in `out/.before`; the next run brings it back.) One map at a time in one `out`. `terrain_files.txt` lies with it and lists its files. When they are not as this tool wrote them (somebody worked on the map in Takumi), the old map is moved to `out/changed/<name>_<number>` and nothing of it is lost. A map with faults does not replace one without: it goes to `out/faulty/<name>_<number>`. A map this tool did not make is never touched.

## Where the ideas come from

Written from published descriptions, with no line of anybody's code (the hash's constants are from xxHash and hash-prospector): rivers cutting by drainage area and slope (Braun and Willett 2013; Cordonnier and others 2016), draining hollows with a priority flood (Barnes and others 2014), running water through imagined pipes (Mei and others 2007; Stava and others 2008), slopes at rest (Musgrave and others 1989), exact distances (Felzenszwalb and Huttenlocher 2012; Meijster and others 2000), gradient noise (Perlin 2002).

The code is MIT. The ground materials and the scenery's models are made from CC0 scans, but for the bushes and the heather, which are this project's own work. `SOURCES.json` lists every scan and every paper with its page. The materials and models themselves are not here: a map names them by path in the maps they belong to (`scenery.models`, `scenery.tree_models`), and without those maps it has no trees or stones.

Built in from the repository's `third_party`, each under its own licence: zlib (pictures) and Lua's core (named by the engine's own files; nothing here runs Lua). The card's part includes Microsoft's `dxcapi.h`. The program needs a processor with AVX2 (since about 2013).
