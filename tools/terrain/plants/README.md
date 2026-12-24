# Plants: trees and bushes for the game from a species' name

`plant_make.mjs` makes one plant set: models at four levels, their pictures, blueprints, and a report with what each level loses against the full tree. Needs Node 24 or newer and `texconv`.

    node plant_make.mjs ORDER.json
    node plant_make.mjs --list GENERATOR SPECIES.json      (the species there are, with their kind)

The full tree (some 60,000 to 180,000 triangles) is grown by **TreeGen Studio** by SamG-Coder (MIT licence), which is not part of this folder: the order names where it lies. Its files are read, never changed, and
its licence is copied beside every set. Everything after the full tree is this folder's own work. The generator runs under `node --permission`: it can read itself, this folder and its order, and write the set's
folder, nothing else.

## How a level is made

1. The full tree's leaves are put into as many groups as there are cards to spend: always the group is cut in two whose leaves lie farthest apart.
2. The groups most like all the others are drawn, wood and all, as twig pictures (eight for the near levels, four larger boughs for the third), and the whole tree from two sides and from above for the farthest.
   Smaller versions of the pictures keep the leaves' coverage, so a crown does not thin out with distance.
3. Each card takes the picture most like its own group. Cards lean to the sky, and so does their light, since the game looks from above.
4. Trunk and limbs are tubes along the generator's own branch lines; the branches that show most get their triangles first.
5. A meter draws the level beside the full tree at the size it is for, from play cameras, with the pictures as small as the game reads them. It picks how many triangles go to wood, how large the cards are and
   whether they stand crossed, and it evens out the light of the pictures so that no level is lighter or darker than the next.

**Loss** is the mean difference in patches of a twentieth of the tree's height: their colour, and half as much how it varies inside them. Under 5 % is hard to tell apart at that size; that no leaf lies where it lay is
not counted.

## The order

| word | what | when left out |
|---|---|---|
| `name` | small letters, digits, `_`: the set's name and folder | needed |
| `species` | one of the generator's species, "Scots Pine" | needed |
| `out`, `virtual` | the folder to write, and how the game names it (`/maps/takumi_props/tree_scots`) | needed |
| `treegen`, `texconv` | the generator's `src` folder; texconv.exe | needed |
| `seeds` | one tree each; they share the pictures of the first | `[1]` |
| `height`, `heights` | world units; a factor for each seed | `2.6` |
| `slim` | the full tree made narrower, 0.6 to 1 | `1` |
| `metres` | how tall the real one is (bushes: 1 to 3), which sets how large its leaves are | `12` |
| `levels`, `px` | triangles of each level, and how many pixels high the plant is when it is used | `[850, 250, 64, 6]`, `[160, 64, 32, 16]` |
| `leaf`, `bark` | the colour the leaves and the bark show, `[70, 84, 38]` of 255 | the generator's, calmer and darker for the game's sun |
| `groups` | `[{name, count, radius, apart, seed}]`: many trees (256 at most) as one model, a bone each, so that each sways and stands on its own ground | none |
| | with `places` `[[x, z, height], ...]` in place of count and radius: a tree on each of these spots (another `seed` puts the plants on them in another order, so that groups on the same spots differ) | |
| `sink` | how far the trunk goes into the ground, world units (for slopes) | `0` |
| `own` | `true`: laid out as a prop of one's own for Takumi (flat, the first plant named as the folder, file names in the blueprints without a folder, so that the set can be copied into a map) | a map's `env/trees` layout |
| `curve` | `false`: no loss curve | made |
| `recipe` | values handed to the generator as they are | none |
| `size`, `relief`, `depth`, `soft`, `up`, `sky`, `through`, `rough`, `grain` | the pictures' size and how leaves take the light | see `core.mjs` |

## What it writes

`<plant>_lod0..3.scm`, `<plant>_prop.bp`, `<name>_albedo / _normal / _spec / _ao.dds`, `LICENSE_TreeGen_Studio.txt`, `<name>_<x>_sheet.png` (full tree and levels, large and at their size), `<name>_atlas.png`, and
`<name>.json`: per plant and level `triangles, wood, cards, px, loss, cover, light`; `curve` = the loss at the first level's size for a quarter to four times its triangles; the groups. The last line it says is `PLANT READY <report>`.
When something fails it ends with another code than 0 and the last line is the reason. The order is looked over before anything is grown: a word
nobody knows, a number out of its limits or a name used twice is refused.

A set is made in `<out>/.making_<process>` and changes places with the older set of its name when it is whole: the older one's files (the report lists them in `files`) go to `<out>/.before_<name>`, the new ones come in, blueprints and
report last, then the older ones are deleted. A run that fails puts the older set back; after one that was killed in that moment the next run of that name does. One run a set at a time (a second one is refused); sets of different names
may be made in one folder at the same time. A file that is there and not of this set is never written over: the run says which one and ends. The generator's licence stands once beside all sets of a folder and is left where it is.

`py proof_odd.py GENERATOR_SRC TEXCONV` tries some 60 odd orders, runs that fail, are killed at many moments, come two at once, or find a file open in another program or somebody else's, and looks over what they leave.
