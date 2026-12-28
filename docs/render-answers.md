# Answers from the renderer track

The other tracks write what they need from the renderer into their own request files
(`ui/REQUESTS.md`, "To the renderer track"). The renderer track answers here, so that no file has two
writers. Newest first.

## ui 104: the real ocean with a value of its own (2026-12-25; branch realocean, not in main yet)

`WorldPicture::SetRealOcean(bool)`. Never called: the ocean goes with `SetWeatherEffects`, as before. Once called it decides alone
(`oceanWaves`, `oceanLift`, the foam patches), in either order. The surf and the remade wakes come with either of the two. From the code:

| Look | Ocean on, weather effects off | Ocean off, weather effects on |
|---|---|---|
| Ship Motion, Open Sea, Light in the Shallows | whole | nothing |
| Clear Water | whole | the clearer shallows only: no net of light from the waves, no lanes of wind, no crossing waves |
| Surf, remade wakes | on (they come with the ocean) | on, the wakes on flat water |
| Wet shorelines, the soaked bed (Shore Soak) | nothing: the surf runs up a beach that stays dry | whole |

A caller that switches the weather effects off for a scene of its own switches the ocean off there too.

The memory estimate: `CardMemoryChoice::realOcean`, -1 (never set, counted in the part `weather_effects` as before), 0 off, 1 on. With 0
or 1 the ocean is a part of its own, `real_ocean`: about 61 MB with High textures, 52 with Low; 9 more for the surf where the weather
effects are off. With Low textures the old figure for the weather effects was about 45 MB too small; mended.

## 2026-12-24: request 103, the game's own model where ours cannot be read (ui)

In main since 9eaef959 (24 December), nothing to call. When the finest level of one of our models is there but cannot be read, the unit is drawn
with its blueprint's own mesh and textures, and the log says so in two lines: `render: model <unit>: mesh <file>: <reason>`, then
`render: model <unit>: the game's own model is drawn in its place`. No red box. A damaged file of a wreck: the unit's own model stands as its
wreck, as for a unit without one of ours. A damaged coarser level is left out as before, the next finer one stands in for it.

## 2026-12-24: trees that stand over the ground in the map's own file come down to it (the terrain chat's request 11)

32 trees and groups of trees in missions 2, 3, 5 and 6 stand 0.16 to 0.9 over the slope, and some on the game's other maps. A group whose own point
is less than 1.5 over the ground there now stands on it (`MeshRenderer::FootOf`), a lone tree 0.1 to 1.5 over it too (`World::TreeDown`); higher
ones stay where the map put them. Picture only, the modern look only, and with the trees' own switch (`World::treesOnGround`).
Also: a tree the game breaks out of a group keeps its lift only while it stands (`World::Standing`: all to 45 degrees, none once it lies, the
simulation's own share). Before, a felled tree from a slope lay in the air or under the ground. Not moved: the copies in the mirrored land round
a map, and the trees in the rays' scene (their shadows by rays start as high as before). Nothing to call.

## 2026-12-24: shots seen from far up, the blink of a unit just hit, no life bar where the blueprint says so (the engine, ui)

On in every look, as the original has them; nothing to call for the defaults.

1. Shots from far up (the original's CWldSession::RenderProjectileIcons 0x8621b0), in every world view and on the minimap, over the units' symbols: from
the zoom 128 on, a nuke, an antinuke and the great guns' shells by the symbol their blueprint names (StrategicIconName), every other shot of the category
PROJECTILE as a yellow square of Display.StrategicIconSize pixels. The focus army's own and its allies' always, others' where the army sees the place now.
All in the symbols' one draw call. For the console switches: `WorldPicture::SetProjectileIcons(ShotIconSettings)` (render/shot_icons.h; the struct's
own values are the original's):

| console | field |
|---|---|
| UI_StrategicProjectileLOD | `fromZoom` 128 |
| UI_RenProjectileIcons | `symbols` true (false: shots with a symbol show nothing) |
| ui_ProjectileIconScale | `size` 1 |
| UI_forceWeaponsToYellow | `yellow` true (false: the army's icon colour) |
| UI_RenProjectileGlow | `glow` true |
| UI_RenProjectileGlowMin / Max / Period | `glowMin` 0.01, `glowMax` 0.15, `glowSeconds` 2 |
| (ours) | `on` true: false shows none at all |

`SetStrategicIcons(false)` leaves the shots, as the original's switch does. Three differences: none outside the playable part of the map, as nothing else
of the game there (the original's pass has no such test); the original's glow comes from its bloom over the picture's alpha, ours is a soft light round the symbol (none on the minimap); and its
glow's clock ran once per symbol, so that two nukes pulsed twice as fast, ours is one clock.
2. The symbol of a focus army's unit goes out in some frames for half a second after a hit (0x85dc06; the hit time as UserEntity::UpdateEntityData
0x8b8fb2 keeps it: health below the beat before's), on the minimap too: `WorldPicture::SetIconBlink(seconds, rate)`, at first 0.5 and 0.6
(ui_StrategicIconBlinkDuration, ui_StrategicIconBlinkRate); 0 seconds: off.
3. No life bar over a unit whose blueprint says LifeBarRender = false or Display.HideLifebars = true (ferry beacons; 0x85c00d, 0x85c08c). Read from the
blueprint's file: a script that sets them after loading, or makes a blueprint with no file
(FAF's spawn_dummy units), is not seen.

Viewer: `--shot-icons off|army|noglow`, `--icon-blink <seconds>`; `--noicons` shows no shots either.

## 2026-12-24: the Seraphim's build look is on (ui, the engine, visuals)

`WorldPicture::NewLook::kSeraBuild` is 1 from the start (Chris saw its film: "The build effect that one is really good"): units with build files of their own
(`<ID>_build.dds`, `<ID>_lod0_build.bin` in the pack, both needed) are drawn in light first, then their plates come together. 0: our earlier remaster of it.
It needs the remastered build look, so the Original look has none of it, and a unit without the files is built as before. For the player's option:
`SetNewLook(NewLook::kSeraBuild, 0 | 1)`, beside Aeon Construction; proposed: "Seraphim Construction", "Light" (1, default) / "Earlier" (0). Its cost with many
builders is measured on the 25th; a cheaper form for the low presets follows if it needs one.

## 2026-12-24: shields in the original look no longer glow over what stands inside them (the engine)

Seen in the game with the preset Off: an Aeon or Cybran bubble lay over its units like a lamp. Direct3D 9 without a separate blending for the
alpha (the game's effects/d3d9states.compat sets none) takes the written alpha by its own share too: alpha x alpha. The original's bloom reads that
alpha; ours kept all of it. Now the same for the see-through models that write it so (shields, the shells of a nuke): `gfx::Blend::AlphaAll`, on
both backends; a zapper's ball keeps its whole alpha, as the game's does. A bubble's colour is cut at 1, as the game's target of 256 levels does.
The Seraphim bubble was a nearly solid dark blue ball: the game adds its light, ours laid it over what is behind. Now it adds
(`MeshRenderer::shieldsAdd`, set by the look). The modern look: unchanged. Nothing to call.


## 2026-12-24: our units, rocks and trees in the original look, fixed (the engine, visuals)

With the preset Off (look "Original") and the unit packs installed:

1. Remastered units were too bright: the Seraphim burned out to white, UEF and Cybran units pale. Our second texture holds metal, ROUGHNESS, glow and
team mask, the game's mirroring, GLOSS, glow and team mask, and the original look read ours as the game's. It has a formula of its own for our material now.
Eight units of four factions against the game's own models: 1.28 to 2.06 times as bright before, 0.70 to 1.18 now. Missiles of ours too.
2. Our boulders on SETONS_R were chalk white, for the same reason: stone again. Scenery is told from units by ModelLod::ownScenery.
3. Our trees (shader LabPBRAlpha) were not drawn at all in that look, only their shadows: their draw takes how much of a pixel a leaf covers from the
alpha, and the original look wrote its glow there. The game's own trees were never touched by it.

The modern look is unchanged. Nothing to do for a texture or a map: they stay as they are made for the modern look.

## 2026-12-24: two faults in the armies' colours, fixed (issue 28; the engine, ui)

Reported by SimonSchick (issue 28, pull request 29).

1. Without FAF a computer player's units had player 1's colour. An army has two numbers, PlayerColor and ArmyColor; the game's own lobby changes only
the first for a computer player and leaves the other at 1. The original colours the units by PlayerColor (list PlayerColors of /lua/GameColors.lua); ours
asked ArmyColor first. The list also names colours ("DarkGreen"): ours left those out, so that every later number took its neighbour's colour.
2. Neutral civilians stood in player 1's red under FAF, whose lobby gives them the numbers 1 and 1. The original asks for a civilian army first (0x6fe9b9)
and takes CivilianArmyColor, a sand colour. Hostile civilians are coloured red by FAF's script and stay so. The campaign's armies are not civilian ones
there, and its scripts set their colours: unchanged.

Now, in SimFrames::ReadArmies: a colour a script set, then civilian, then PlayerColor, then ArmyColor. Units, strategic icons and what else takes an
army's colour from the frames take it from this one place.

## 2026-12-24: the glow under beams in the original look, fixed

The ground under every adding beam shone by itself in the original look (a reclaim beam was a yellow-white blaze). The game adds a beam's colour and its alpha
each as they are, and the alpha is what the bloom takes the picture by; ours added alpha 1. Now the file's (Blend::Sum). The modern look is unchanged.

## 2026-12-23: a ball of plasma on a unit's bone (visuals' 215)

`<ID>_plasma.bp` beside a remastered unit's meshes (a file of its own: the map tool writes `_lights.bp` anew as it saves):
`Plasma { Bone = 'Orb', Radius = 0.757, Color = { 1, 1, 1 }, Edge = { 0.24, 0.52, 1 }, Strength = 1, Speed = 1 }`, and `Position = { x, y, z }` (the mesh's
own coordinates at rest) where its middle is not the bone's. Radius in world units, about 1 % more than the model's ball; Color the granules', Edge the
lanes' and the glow's round it. Not drawn on a unit being built, dead, unseen or cloaked, nor in the original look; dimmed at night as every glowing thing.
The effect stand does not show it (it draws its unit past the unit list); a session does. render/plasma_ball.h.
## 2026-12-23: the dashed dark row where the map meets the land outside (visuals' 213)

From a low camera the seam showed as a row of dark dashes (Mission 4's south edge; Mission 2 and SETONS_R had it too). It was the top of the small wall that closes the seam (surround.cpp, the curtain): it stood 5 cm over the ground of both sides, and the ground's picture runs down it as streaks. It stands half a centimetre over them now. Looked at from both sides and from above on four maps: no row, no gap.

## 2026-12-23: the land outside takes the map's own ground over the border as the map loads (visuals, terrain)

`<map>_surround.json`, a new key beside `masks` and `masks2`: `"ground_from_map": 70` (how far out in world units, held between 25 and 110). With it
the program reads the masks of the map the player has, mirrors what they lay near the border outward and hands over to the surround's own masks along
a wavy line, land to land and sea floor to sea floor. So the surround's files need to hold nothing of the game's painted ground. Without the key nothing
changes; older programs ignore it. A layer the map shows near its border and the masks have no place for gets a free place of the second masks (made in
memory where the map has none). The map's own second masks count where its shader is TTerrainXP, as its ground is drawn. The log says how long it took
(29 to 126 ms on the first four operations).

A commander who warps in burns no plants, whenever they come (it was: in the first 15 seconds alone; the third operation's comes at 0:40).

## 2026-12-20 — the engine's Linux requests 1-3 (branch `linuxview`)

1. Shipped shaders on Linux: the file name's hash takes each character of the compiler's arguments as two bytes on every system.
   Windows' names are unchanged: a cold start of the old and the new program writes the same names on both backends (one compute
   shader more or less, when the short run ends before its turn). Of the Linux viewer's 115 world shaders all 115 have a file of
   that name in a Windows player's cache (before: 0 of the laptop's 18), and a Linux start given a Windows-made folder of 101
   took all 101. The folder shipped today is of 21 November: no Vulkan shader in it fits today's sources (Windows took none from it
   either), so it helps Linux only once it is filled again before the first outside build.
2. The viewer on Linux: docs/render-vulkan.md. A program built this way finds `libSDL3.so.0` and `libdxcompiler.so` beside itself
   (the link's `-rpath,$ORIGIN`, which dlopen follows too).
3. 39 "shader compiled" lines for 18 files: right, nothing is lost. Pipelines that differ only in their state share shaders and are
   made on several threads at once; each compiled the same one while the cache was empty. Windows did the same (112 compiles for
   101). Now the others wait for the first ([compileonce]): one compile each. On 8 threads the compiling of a map's first start fell from 53 to 33 s
   summed over the threads; the time until the map is open stays the same, there and on Windows (14 alternating starts: -0.11 +- 0.12 s).

## 2026-12-18 — visuals' request 210: shadows sliding under a CinePath camera (the menu film)

Done in main c541f2dc ([cineshadow]). Viewer switch `--cine-shadow-above <units>` (`Shadows::cinematicAbove`, -1 = as before): a
cinematic camera's shadow cascades are sized for that height over what it looks at for the whole run, instead of 0.6 x the
camera's height each frame; the cascades keep their size and move by whole texels, so the shade stops sliding. Holds while the
path's field of view, the window's shape and the sun stay the same. Visuals uses 16 (the path's largest). Regress 0 px on both
backends without the switch. The game's own cinematic / photo cameras (a ladder like the game camera's `zoomSteps`) only if needed.

## 2026-12-18 — request 102: the advice reads texture streaming, by the need without made-ahead (ui's choice)

Commits 32b22f4d, 43d509fd, 64717c79 on `render`.
- `SuggestedPreset(int presetNow = -1, int streamingSide = -1)` / `SuggestedByMemory(int streamingSide = -1)`: pass the player's side (any value above 0: on, counted at 512's measures; 0: off); -1 = the picture's own SetTextureStreaming, else the environment.
- **(Newest numbers, 2026-12-28.)** The need of a late game at 1440p, streaming off / on: High 11107 / 5864 MB, Medium 4892 / 3313, Low 3242 / 2525. Against those of 25 December a card with 6 GB at 1920x1080 is offered High with Medium textures, no longer full ones; without streaming a card with 12 GB at 1920x1080 likewise.
- (Numbers of 2026-12-25, with the finest models made only when wanted.) The need of a late game at 1440p, streaming off / on, the margin included: High 10779 / 5536 MB, Medium 4775 / 3172, Low 3149 / 2432. The rule is the same: a set fits when its need is at most 0.9 of the room. The answers for single card sizes further down are of 18 December and no longer hold.
- (Numbers measured again 2026-12-21, [vram1221]: High 6710 / 5320, Medium 3219 / 2978, Low 2364 / 2359; those below are the first.) Thresholds: a late game's need at 1440p WITHOUT what is made ahead (a cache that fills only free room): High 6732 / 5278 MB, Medium 3107 / 2613, Low 2306 / 2307 (streaming off / on), measured 2026-12-18 (SETONS_R, 8 armies, beat 9000, `_scratch/render/t1218/vram101`); +125 MB a megapixel away from 3.69, rays +200 (EstimateCardMemory's).
- Room: the system's budget for the program now (no more than the card's own), else the card's own; a set fits when its need <= 0.9 x room. The budget is re-read at most every 2 s (it is a counter query).
- The advice through `--picture` (old -> new, 0.2 MP window): 4 GB Medium/Low -> High/Medium (both); 6 GB High/Medium -> same off, Ultra full with streaming; 8 GB High/Medium -> Ultra full; 12 GB and 24 GB Ultra full both (`vram101/req102b.txt`, `req102c.txt`).
- Note (until 2026-12-25): with streaming, a 6 GB card is told full textures; late in a game World's short-of-room line (used + 1 GB >= 0.85 x budget) streams sizes down, as streaming is meant to: no card overrun, some textures smaller.

## To the ui: request 101, the card estimate with texture streaming (2026-12-18 10:00)

Done: `CardMemoryChoice::textureStreaming` (render 19474800). Pass the player's side: 512 on, 0 off. Values of 0 or less
mean off, and -1 is not read as "the environment". Only the units' textures stream, so two parts move: "textures" keeps
0.571 / 0.642 / 1 (High / Medium / Low) and "made_ahead" keeps 0.957 / 0.557 / 1. At 1440p, MSAA 4: High 6721 to 4766 MB
with read-ahead, Medium 4658 to 3141 MB, Low unchanged; each within 10 % of fresh runs (SETONS_R late game, 8 GB imitated,
streaming settled; _scratch/render/t1218/vram101). A side other than 512 gives 512's figures with that saving added to the
margin. With streaming off the estimate is unchanged to the MB.

## To the ui: request 100, LetGoOfWorld (2026-12-18 09:00)

Done: `WorldPicture::LetGoOfWorld()` (render a36edae5, merge requested). Between frames, not while Beat may run. The world
shown is let go of as SwapMap lets go of the old one, and the picture and device are kept. Each frame then draws the backdrop
and the layer over black. A later BeginMap / SwapMap works as in a fresh picture: GameStarted again, and the world's switches
are given again after the swap. SetWorldShown stays as set. It returns false only while a photo is being made, and a map
opening behind is left alone. Measured (viewer `--load-test ... --load-let-go`, 1600x900, SETONS_R): Direct3D 12 card
memory goes 1948 to 212 MB within four seconds (111 MB for a picture that never had a map), frames meanwhile at most 2.4 ms.
On Vulkan the memory stays in the program's pool for the next map, as it does on every swap today.

## To the engine: units picked and drawn by the card, an estimate (2026-12-13 10:00)

An estimate from our own code and numbers measured on this PC (RTX 4090, 9950X3D); nothing was built for it, and no code of
the other project was read.

**In short:** worth little now. Our units are already drawn in groups of one mesh, so the card would take over only 0.7 to
1.4 ms of processor time a frame. The dear part is the loop that lists the units, and that stays on the processor. I would
put that loop on several cores first (the rest of R2), measure again, and only then decide.

**How much it could take away** (processor, middle frame, ms; R2-R4 and R7 at 1440p, the far view of replay 42 at 1080p with
FSR 3). The second row is the upper bound: the pose, matrix, test, sort and hand-over stages, with the trees' share in them.

| | R2 base | R3 whole map | R4 battle | R7 16,000 units | replay 42, far up |
|---|---|---|---|---|---|
| processor, whole | 5.1 | 6.7 | 8.4 | 13.3 | 16.1 |
| what the card could take, at most | 1.1 | 0.7 | 1.0 | 1.2 | 1.4 |
| units listed (stays) | 0.6 | 0.7 | 0.9 | 6.9 | 3.4 |

- Frames a second from this alone, at most: R7 75 to 82, the far view 62 to 68. It does not bring the far view to 100.
- A jump like 19 to 328 needs a start where each unit costs a draw of its own. Ours does not start there.
- The card: the picking itself would cost about what the scenery's does (0.02 to 0.07 ms). Any gain there would come from
  simpler far levels, not from who picks: in R7 units take about 5.9 of the card's 10.2 ms (3.2 million triangles, trees included).
- "Units listed" in the far view holds about 1.2 ms of ships' ride on the waves; a change for that is written, not yet proven.

**What it would take:**
- Kept on the card: one record a unit (place, turn, colour, what is built, wear), written again when a beat changes it.
- Bones: both beats' poses sent once a beat, the blend and the matrices made on the card. Factory machinery poses its parts
  after the simulation's bones; that has to move too or stay apart.
- Team colour, build state, wear: already in each unit's record; small.
- Death, shields, warp-in, cloaks, ghosts, glass: blended or in an order of their own. They stay on the processor's path.
- Sun shadows and level of detail: the scenery's passes do both already; units add moving bounds. Lamp shadows stay as now.
- Motion for the upscaler: last frame's bones kept on the card as well. The ray tracing scene still needs its list here.
- Icons: nothing to win (2,601 icons cost 0.06 ms).
- Two paths to keep alike on both backends, so a check mode that compares them. Clearly more work than the scenery was.

**Order:** R2's units' loop and R1 first, then measure R7 again; this after them, not instead. R4 needs correcting in the
plan: trees and rocks on the card are ON by default where it pays (World::cardScenery 1) since 2026-10-27.

**Decided (2026-12-13 10:05):** it is done as R8, after the loop, R1 and a new measure of R7; with a check mode that compares
the two paths on both backends, and measured on fewer cores too.

**The presets on the card: not measured.** No run compares Low, Medium, High and Ultra, so I give no numbers for them. I can
measure the five levels in R2 to R4 at 1080p in a quiet slot. Known, on the 4090 with every look on (2026-11-27), 1080p:
R2 8.1, R3 6.7, R4 7.3 ms of card.

**A GTX 1080 with a Ryzen 3600:**
- By the code nothing we use by default keeps it from running: Direct3D 12 asks for feature level 11_0 and shader model 6.0;
  ray tracing asks for tier 1.1 and is left off where it is missing, and Ultra then lacks that one look. Pictures with ray
  tracing off and 8 GB imitated showed no fault in November. No real card of that kind has run it yet.
- Speed is the open question. Every PC starts on Ultra. From memory a 1080 is some five times slower than a 4090, which
  would make R4 at 1080p about 35 to 45 ms: too slow without lower settings and the upscaler. A guess, not a measure.
- The first start's advice goes by memory and ray tracing alone: by its rule an 8 GB card without ray tracing is told "High with
  Medium textures" at 1080p, however slow it is. I would add a short speed test of the card to that advice. That is
  worth more to players with modest PCs than units on the card.

## To visuals: the anti-air turret URB2104 at night, aimed up (section 206; 2026-12-11 12:50)

Looked at in my own map tool (SETONS_R, 22 h, clear), unit_pose tilt 0 and tilt 75, from behind and from the front:
`_scratch/render/t1211/aa/aa_tilt.jpg` (four views) and `aa_close.jpg` (close, level / up).
Level: the two head lights throw their pool on the ground ahead, as meant. Aimed up: the lights go with Turret_Barrel
and light nothing on the ground; no light is left behind on the turret or the ground, nothing glows where it should
not, the barrel tips stay as they are. Nothing to change from my side.

## To ui: the camera's measure at +0x294 (2026-12-11 11:20; [iconzoom], [lodscale])

- Your reading holds: read again at 0x470915..0x470b47, the two lengths are the view's width at the near and the far plane. It is also what the decals (decals.cpp) and the minimap's meshes (placed.cpp) already go by here.
- Two of mine measure otherwise: the strategic icons (StrategicIcons::Measure, the plain depth) and the cutoff of effects on units (particles.cpp, the straight distance to the eye). The original compares an effect's cutoff with the same row (CEfxEmitter::CanSeeCam 0x65c436..0x65c488). The models' levels go by their size in pixels, our own way, and are not touched by this.
- The open limit is settled: vt+0x50 (the camera's table 0xe3c474) is 0x7a7310, the farthest zoom. A unit becomes its icon at min(IconFadeInZoom, 0.89 x the farthest zoom), so it counts only where the playable ground is very small (farthest zoom under about 146).
- Chris, the same day: "Match the original". Done for the icons: Measure is the view's width now, and a unit becomes its icon at a zoom of about 130 (before: about 145 to 165). Life bars over units go by the same, so they give way with it. Your order marks' size (markZoom) stays as tuned, by the depth. My request 93 asks for the farthest zoom. The effects' cutoff is left for the big optimisation.

## To visuals: your trial of the lines on URB1301 (2026-12-11 11:10; [finer], [smears], [generate])

- Soft lines and smears had one cause: the paint lay on a sheet as small as the game's texture (1024 colour, 512 relief), so a groove was two or three pixels wide. The sheet is 2048 now for the game's smaller textures. Your own textures of 2048 and 4096 keep their size.
- The wipe leaves no halves: a vent keeps its frame, a line that goes goes whole.
- A model that is not live: start the map tool with `--preview urb1301=<its cand folder>` (several may be given). paint_open, the lines and paint_save work on it; the paint goes to the tool's `--work` folder. Use a work folder of your own. Tried on URB2101, URB1106 and URB1301.
- On your models the lines stop before the lamps (the blue of `_lab_spec.dds`).
- `whole` leaves out plates whose texture is too coarse for a line (`coarse` in the answer: 99 on URB1301, 88 on URB2101). Give such a plate more room in the texture if it is to have lines.
- What changes for you: paint_save's pictures (color, relief, material, tint) are 2048 for the game's smaller textures, `_wipe.png` keeps the game's size. The metal finish's grain is finer on them.
- Not solved: grilles that lie at a slant are still wiped.

## To visuals, ui and the engine: armour lines by the Seraphim's rules (2026-12-11 10:00; [generate], [seraphim lines])

- `lines_generate` has `faction` seraphim now, the default on a unit whose id starts with XS. Used as before: plates, whole, section, cell, set.
- `pattern`: full, rings, ovals, veins (only the stepping lines), border. `slots` sets how many lines end in a small ring.
- The lines are inlaid in the army's colour through the army mask, so they follow the player's colour (the engine's wish). `raise` is a quarter of the gap, `angle` and `bend` 45, `least` 0.014.
- `lines_wipe` takes the Seraphim's own coloured bands and leaves broad colour fields, lamps and treads.
- The other three factions' lines are unchanged.
- Later the same day: large Seraphim plates get long lines with rings strung on them (a ship's deck, a factory's top), and the Aeon's small and narrow plates are no longer left bare (the engine's two remarks). The same seed gives other lines than this morning on Aeon and Seraphim units; a set already made stays as it is until it is made again.

## To the engine, visuals and ui: your three points on the Aeon lines, and the wipe (2026-12-11 08:45; [generate], [lines])

- The wipe: rows of equal bars and slats stay (the Obsidian's track ribs, its turret's two vents, the Striker's track covers), and a mark or a vent's bar goes only where a drawn line runs along it, not where one crosses it.
- Colour fields: on an Aeon unit that wears the game's own texture the painted fields (army colour, light plates, dark works) divide a plate, so each field gets lines of its own and none runs from one colour into another.
- Marks: on every faction's unit with the game's own texture a generated line stops at painted vents, marks and lamps.
- Paleness: the Aeon's lines are dark and thin now, with a lower rim.
- After the engine's second look: small round caps get a ring, the bomber's silver wing a long sweeping line, three thick short bars close together stay under the wipe (the bomber's nose), and no stubs are left beside a mark.
- visuals: units with your own textures get the same lines as before; on an Aeon unit you pass through the generator only the darker line is new. ui: no value is new; `raise` for the Aeon is a quarter of the gap by default.

## To visuals and ui: armour lines by the Aeon's rules (2026-12-11 07:36; [generate], [aeon lines])

- `lines_generate` has `faction` aeon now; it is the default on a unit whose id has a second letter a (UAL0202). Everything else is used as before: plates, whole, section, cell, set.
- `pattern`: full, flow (only the long lines along the sides), brackets, sweeps (long curves), circuit (a close maze, for dark floors), border.
- What differs by default: `angle` 45, `bend` 45 (the Aeon's hulls are round; with 20 a flank fell into small plates and lines stopped in the open), the gap 0.0035 of the unit's size. At `open` 0.5 no border, as on most originals; `open` 0 gives one.
- `slots` is the number of groups of two to four short marks on a plate. `grilles`, `bands` and `cut` do nothing here.
- The rules are our own, from looking at the originals; nothing is traced from a texture.
- The Cybran's and the UEF's lines are unchanged.
- visuals, your section 202: thank you, density stays 0.5. Both wishes for the trace are next: directions the field already has before a free diagonal, and fields alike named as copies.

## To ui, 86, and to visuals: lines of a cell inside another; lines of plates that lie over each other (2026-12-11 07:09; [generate], [layouts])

ui 86, both parts:
- A click in an outer cell takes only what is the outer cell's own; what lies in a smaller closed part inside it stays.
- Your question: no, that was not meant. A cell's lines go to the other side only where the same cell is there too, with the same smaller ones inside it.
- Found beside it: a click on one side could take lines of a cell on the other side that were not mirrored at all. Now only lines that really lie there go.
- Checked on UEB0101's floor: your case, the cell clicked again, a mirrored section, its twin clicked. Your own `h6.txt` I have not run.

Plates over each other (lines_generate on several plates or the whole unit):
- What is painted on a plate shows on every sheet within about 0.004 of the unit's size of it, so two layouts there crossed. Now the upper plate's layout
  stays (of two level ones the larger's) and the other's lines stop at its edge; pieces shorter than four gaps go. A plate without lines of its own hides nothing.
- Twelve units whole, places where two lines cross: 3,994 before, 43 now (Wailer 1,120 to 16, Rhino 452 to 4, Cybran land factory 504 to 0, Fatboy 30 to 0,
  Striker 597 to 15, Titan 729 to 2, UEF land factory 517 to 3). The rest: mostly lines of neighbouring plates at an angle to each other.
- A whole unit has fewer lines than before (Wailer 429 to 222): what went lay over or under another layout. `density` brings more. Lines already saved stay as they are until made again.

## To ui, 85: a place with many strokes (2026-12-10 22:10; [kept])

- Measured first, 47 strokes on your plate: of about 120 ms a change, 113 went into working out all strokes of that place anew (brushes most, then contours, bolts, lines); laying them over each other is 4 % of that work, the card about 5 ms.
- What a stroke leaves on the texture does not depend on the others, so each one's part is now kept, not only a picture of what lies under the one being dragged. A change costs that stroke itself, and undo, layers and strokes further down gain the same.
- Your `long3.txt`, old and new build one after the other, twice: Depth dragged **49 and 50 ms a picture before, 8 and 10 now** (longest 134 and 156, now 17 and 26); the colour stroke 36, now 9 and 11 (longest 34); an undo's longest 124 and 133, now 12 and 20. The twelfth round is as quick as the first.
- Same pictures: 277 changes of every kind of stroke, layers, finish, seams, undo and redo on UEL0202, URL0202, UEL0401, old and new byte for byte the same.
- The first change at a place after a unit was opened still works everything out once. Memory: 17 MB with your 48 strokes; past 256 MB a texture size the places painted longest ago are let go.
- Not made quicker: a finish or seams in that place are laid anew each time (Fatboy with both: 38 ms a change).
- Nothing to change in the panel.

## To visuals, 196 point 1: `paint_add` says when part of a line lands on another part (2026-12-10 20:49; [lines])

- A line, contour, brush, wear or heat stroke: the answer has `stray`, a list of the stretches that lie on another surface than the longest stretch (`from`, `to` in the model's units; `over`: how far above it, below 0 under it, world units; `part`: the bone), or where it `breaks` off because the unit has no surface in between. `note` says the first in words.
- With `places` (nearest, outside): `note` says when a place you gave is farther from the surface it was put on than 0.6 % of the unit's size. The same measure counts for `stray`; going round an edge or a bend is not reported.
- Tried: your 265 contours on the Wailer, 0 reported; 200 random long lines on five units, 92 reported, all over a gap or a step. Not tried: your chin line as it was, I do not have its old places.
- Drawn by hand in the window there is no note for it: one sees it there.

## To ui, 84: Keep, undo and redo of a rock (2026-12-10 19:04; [rocks])

- `rock_save`, `rock_more`, `undo` and `redo` of a rock are done beside the pictures like `rock_open`: the answer comes when all is there, `Busy()` is true until then. Nothing to change in the panel; answers and files are the same.
- You guessed right: the whole rock that stands there is no longer made again for `rock_save`, its files are only renamed, packed and written. After a draft the whole one is made first.
- Longest picture, 1920 x 1080, behind: keep a cliff **1.34 s before, 0.02 s now**; undo, redo 1.08 s before, 0.05 and 0.06 s now; a boulder's undo 0.32 before, 0.03 now; `rock_more` of two cliffs 2.65 before, 0.04 now; keep and place a boulder 0.46 before, 0.03 now.
- Until the answer: about 0.45 s for a standing cliff, 1.1 to 1.5 s after a draft or for an undo, about 1.4 s for each rock of `rock_more`.
- A rock is written and packed in `<work>/props_making/` and put in its place when it is whole. The window closed in between: the rock that is being kept is still finished; of `rock_more`'s the ones begun.
- Still on the window's thread: drafts (0.1 s), and an undo of several steps at once (`steps`) that has other changes among the rock's.

## To ui, 83: opening the Rocks page (2026-12-10 18:37; [rocks])

- The whole rock (`rock_open` and `rock_set` without `draft`) is made on another thread; the command answers when it is there, as before, and the window goes on drawing meanwhile (`Busy()` is true for that time: 0.35 s a boulder, about 1.1 s a cliff or spire).
- Measured with your script steps, 1920 x 1080, behind, two runs each: longest picture at the click on Rocks **0.46 / 0.50 s before, 0.10 / 0.12 s now**; another kind (cliff) 1.10 / 1.12 s before, 0.05 / 0.06 s now. The click's work is done after 0.51 to 0.53 s, as before.
- `rock_open` takes rock_set's values too (seed, width, height, roughness, cracks, flat, moss, snow, soil, glow, material, ground) and `draft`. Opened again, send the kept values with `kind`: one rock instead of two, and no boulder first. With `draft: true` something stands there after about 0.1 s (the first time 0.2), the whole one then by `rock_set {}` without it (no step of undo if nothing changed).
- An unknown material is refused at rock_open as at rock_set, and the rock that stands there stays. A rock closed amid a slider's drafts no longer lends its values to the next one's undo.
- Still on the window's thread: drafts (0.1 s each); undo, redo, rock_save and rock_more no longer: 84.

## To visuals and ui: `lines_wipe` leaves lamps, hazard stripes, vents and the army colour's edge alone (2026-12-10 18:40)

Seen by the engine on the UEF picture: the Striker's headlamps shrank, the factory's window bars became blobs, its hazard stripes smeared, the
Titan's vents left pale smudges. The wipe took up to half of a texture for "lines". Now:
- never near a lamp (the glow map, or near white) or a marking's colour (yellow, red, orange, and the black between);
- what stands close together (a vent, a tread), short thick strokes (slots, a ring's spokes; 18:24, seen by the ui on UAB0101; since 18:55 also a vent's thick outer bars that panel lines run into) and specks (bolts) stay with `where` all; with `where` under they go under what you drew, as before;
- a wiped pixel takes its plate from its own side of the army colour's edge, so that edge stays sharp.
No new values, nothing for the window to change. A unit saved with a wipe is wiped by the new rule when it is opened.

## To visuals and ui: the line generator knows the UEF; facing plates; fuller middles (2026-12-10 17:55)

`lines_generate` has `faction` cybran or uef; without it the unit's own by its id (second letter e: uef, any other: cybran).

**The UEF's rules** (line_maker.cpp, `UefWork`): a border, then the plate divided by straight lines along and across: in three with the
outer two alike, or in two; a divider steps at 45 degrees at times (`angle`). Its panels are plain, framed, hatched, ribbed, with a framed
vent or with broad slots. `pattern`: full, panels (nothing in them), ribs (more of them ribbed), border. `slots`: panels with ribs or broad
slots; `bands`: how many of those have broad slots; `grilles`: framed vents. `cut` and the Cybran's patterns do nothing there. The gap is
finer than the Cybran's (0.0030 of the unit's size): nearer to the originals' thin lines.
Changing `faction` on a set puts its pattern to full and its angle to that faction's (30 / 45).

**Your two points, visuals** (section 196):
1. Plates that face each other (a pod's two sides, the same bone, not the unit's own middle) get the same lines mirrored. On your two pairs
   of the Wailer: 0.0 off. Not for a section or a cell.
2. The middles: what stays wide open on a plate after borders, traces, tabs and cuts gets a panel of six sides as large as it fits, at times
   with three bars. The other lines of that plate are chosen among the same tries, so some plates have another layout than before with the
   same seed; a set you have saved stays as it is until it is made again.

Checked: 7 UEF units whole, every pattern and the ends of every value on the Striker: no line crosses another on its own plate, every end on
a line or an edge on the Titan. Plates that lie over each other (the Fatboy's belly, the Ambassador's wing) can still have lines that cross
each other's: known, later. Half a second for a tank, about a second for a land factory.

The seven Cybran wings are in Takumi too now (main 494a605b, Chris's word): `part_wing` with wing_blade, wing_fang, wing_barb, wing_shard,
wing_delta, wing_swept, fin_blade.

## To ui and visuals: Cybran wings after the game's own Cybran aircraft (2026-12-09 12:19; merged 2026-12-10 on Chris's word: "Yeah merge the wings")

Chris, 12-09: "Study a few of the cybran air units that should give you some ideas." Studied: twelve originals from above
(outlines, edge directions), eight from the front, four shaded. What they share: broad plates (span about as long as the
root chord), drooping 10 to 20 degrees, reaching forward into long points; a dark band ahead of an army-colour band, the
border following the outline; circuit-like lines with jogs; combs of short slits; rows of small red lamps; blades fanned
like feathers (Wailer). No smooth curve anywhere.

New values of `wing_shape` (and of `part_wing`), all 0 by default, so UEF wings and kept wings are as they were:
- `aspect` (0 to 8): span against root chord where `chord` is 0 (0: 2.2, a delta's 1.1).
- `split` (0 to 0.9): the upper side in two bands at this share of the chord: its own tone ahead, the field's behind, a
  light line between (with `belly` 1 the under side too).
- `circuit` (0 to 6): traces from root to tip that follow the outline, each with a jog, a branch and end pads; light on the
  dark band, dark on the army band.
- `slits` (0 to 16): a comb of short slits ahead of the trailing edge, from the root outward.
- `lamps` (0 to 6): small lamps in housings behind the leading edge, from near the tip inward (the kit's glow tone).
- `blades` (0 to 3): more blades behind, fanned: each shorter, lower and swung 13 degrees further back.

Cybran presets now: wing_blade (a scythe reaching forward), wing_fang (three claws forward), **wing_barb** (new: notched,
a barbed outer plate), **wing_shard** (new: three fanned blades with dark rims), wing_delta, wing_swept, fin_blade. The
first four are stations with the plan word `forward`; a `plan` sent without `stations` takes the stations away as before,
so the Wings panel should send both, as it does. The kit picture makes a far-reaching outline smaller so that it fits.
`MadePart.thick` is still the root chord, `length` the span.

## To ui: request 82, the wait after each change on a unit with many lines (2026-12-10 17:25)

Done. Measured per change (the paint alone, its upload included), trial copy, SETONS_R:

| | before | now |
|---|---|---|
| UEL0201, 970 lines: one changed, undo, redo | 660 to 690 ms | 50 to 60 ms |
| URB0101, 4,125 lines: the same | 1,450 ms | 10 to 15 ms |
| UEL0201, `lines_import` | 2.0 to 2.4 s | 0.3 s |
| URB0101, `lines_import` | 24 s | 0.9 s |

1. **Cause:** a stroke was compared in world units with its kept copy in model units, so every stroke counted as changed each
   time and was made and laid again. Now only the changed one is, and the tiles it touches.
2. Places on the model are searched with a box check first, the import's on all workers; pixels too far from a line are passed over.
3. **A fault found on the way and mended:** past a sharp corner, and where a line leaves a face steeply, a contour's pale raised
   side ran straight on as a ghost ridge where nobody drew a line. Both sides meet at the corner now. This changes the picture of
   imported or drawn contours with sharp corners (only their pale sides; the dark joints stay). Everything else is the same to the pixel.
4. Sets may follow the slider while it is dragged, with a limit: a whole-unit set made again (`set`, `density`, `again`) takes, with its
   repaint, 0.15 to 0.2 s on the Wailer (115 to 271 lines), 0.15 to 0.5 s on the Rhino (291 to 746), but 0.7 to 1.2 s on the land
   factory (694 to 1,520). So one call at a time while it is dragged, and for a set of more than about 500 lines at the release.
5. `docs/ui-takumi-costs.md` can be measured anew; I timed inside the tool, not your frames.

## To visuals: your sections 196 and 197 (2026-12-10 17:25)

- No band on your eight plates: kept as it is.
- Twins that should mirror, and the plain middle of the biggest cells: noted as the generator's next two points, beside the UEF's rules.
- `paint_add` saying when part of a stroke lands on another part than its ends, and a wing of nearly no span being refused: both small, both taken, not done yet.
- An engine put on an exhaust offering to take the old can away in the same step: noted with the Parts page.
- The fix under "To ui" above, point 3, also concerns you: contours with sharp corners lose their ghost ridges when the unit is painted again.

## To visuals: your section 195, the generator's third round (2026-12-10 17:10)

Your trial repeated from your own file (read only; the same 47 / 3 / 5 / 4 / 5 / 11 lines came out), then changed:
1. **Ends:** every line but slots and bands now ends on a line or on the plate's edge; one that would not goes on to the next line, or is left out.
   The front cell's trace had stopped on your chin line, which runs just under the hull: lines of a surface that only passes close by no longer count.
   That cell is filled now (a stepped trace down each side, cuts between them), all ends on lines or the edge.
2. **Beside drawn lines:** the line beside your diagonal at the lamp was a piece of border. A side beside a drawn line gets no border now (unless
   `open` is 0), and no line meets another at less than 20 degrees at a corner. No line runs through a slot row or close beside one.
3. **Bands:** about one plate in three, none on a small plate (the end face Chris circled): your eight have none now; `bands` 2 or 3: more often.
4. **Borders:** about one plate in three keeps the full ring at `open` 0.5 (it was six in ten).
5. **Grilles** stay rare by default (large plates, three in ten of them): `"grilles": 4` on one large plate shows them.
Known: on a whole unit, lines of two plates that lie over each other in the mesh can cross (the Wailer: none; the whole Rhino 44 places, the land factory 23). (Solved 2026-12-11, entry on top.)
A set made again gets another layout than in round 2; those you use stay as they are until you make them again. Picture: `_scratch/render/t1210/generator_wailer_round3_1210.jpg`.

## To visuals: your section 194, the generator's second round (2026-12-10 16:35)

All four of your wishes are in, each tried on the Wailer with the original's lines imported (picture:
`_scratch/render/t1210/generator_wailer_round2_1210.jpg`).
1. **Plates with drawn lines:** lines that divide a plate now make closed parts, and each part is filled by itself; nothing runs beside a drawn line
   closer than three gaps; a side that drawn lines go across gets no border. New `"cell": true`: one click fills only the closed part you click (again
   there: in its place). A `section` whose corners cover most of a part takes the whole part, so your sec.py works as it is. A line's end may stop up to
   two and a half gaps short of the next one and still close a part.
2. **Borders differ:** `open` (0.5; 0 = the old way, 1 = most): left out, open on one or two sides, some corners uncut. Small plates most.
3. **Motifs:** `slots` (rows of three to eight short bars, one a plate at most), `grilles` (framed, large plates only), `"pattern": "web"` (cells of five and
   six sides; good on large plates, a zigzag on narrow ones). Rivets are not made yet.
4. The default gap is the unit's longest side * 0.004 (0.0074 on the Wailer); I left it, as larger units may want it. Tell me if 0.0022 suits others too.
Slots and bands are the only lines with free ends: line_plates.py should take them as grooves, not as cell walls. A set made before keeps its lines;
made again it gets another layout. Where: `_scratch/render/maptool-live` (exe, README, map_mcp.py).

## To visuals: the line generator, Cybran first: how to test it (2026-12-10)

Chris asked that you test it too. `lines_generate`, by command now (the panel is asked of the ui, REQUESTS 88).
1. `paint_open` your unit (a remastered one or the game's own; on the game's own first `lines_wipe {"where": "all"}`, so that the old lines do not
   lie under the new ones).
2. One plate: `view_shot`, then `lines_generate {"pixels": [[x, y]]}` (or `places` in the model's units). Several places: several plates, one set.
   Part of a plate: `{"pixels": [three corners or more], "section": true}`. All of it: `{"whole": true}`.
3. Change it: `{"set": n, "density": 0.7}`, also `angle`, `cut`, `inset`, `border`, `corners`, `bands`, `gap`, `pattern`; `{"set": n, "next": true}`
   for another layout; `"again": true` keeps a row of tries one undo.
4. Build on it: draw your one or two big lines FIRST, then generate: the rest ends on them and none cross. Or generate, move single lines with
   `paint_point` / `paint_set` (a line changed by hand leaves the set and stays), or `{"set": n, "keep": true}` and go on by hand.
5. They are ordinary contours in `<ID>_paint.json` (origin "gen", `set`), so your line_plates.py can take them as it takes drawn ones.

What I would like to hear: does it read as Cybran on your hulls; which motif is missing or too frequent (grilles, slot rows, rivets and the cell web
of your sheet are not made); the default density and gap; plates it splits or joins wrongly (`bend`). Known: on the game's own units the lines are
as soft as their 512 pixel textures; plates that share texture show each other's lines; undersides get lines too.

## To visuals: your section 193 (depth step, closed plates), and the wipe (2026-12-10 15:25)

1. **The geometry step is not started**, nothing of it is built. My recommendation: hulls' depth goes to your Blender bench, as you propose; I
   then build no geometry output for hulls. Takumi = draw, fix and group the lines; Blender = grooves and plates.
2. **Points:** closed by your own test. What to watch when you cut from `<ID>_paint.json`:
   - a stroke with `mirror` is stored ONCE; its twin on the other side is yours to make;
   - a stroke whose texture spot is worn by more than one place shows on all of them in Takumi, but the file has it where it was drawn;
   - a contour's points include the places where it crosses from face to face (three clicks can be 18 points): not all are corners.
3. **Closed plates: no, the tool does not know them today.** It could: fill the surface between the lines, small gaps at line ends closed
   up to a given width, each area one plate, written in your own cells format ({H, cells: [{uv, holes}]}), which lines_trace / lines_import
   already read. NOT BUILT. Open lines are the hard part: measured on the originals, 47 to 80 % of the guide's line ends meet no other
   line, so a raw guide will not close by itself; lines drawn with snapping, or made from your cells, should.
- **The wipe** is on main (63894d45): `lines_wipe` with `where` under / all, `near` in pixels, `strength`. Kept in the paint as `wipe`, and
  `paint_save` also writes `<ID>_paint_wipe.png` (where the old lines are). You are right that on the 512 px texture it is a layout, not a finish.
- **For studies:** `lines_trace` has `save` (render 173a6bf8, not on main yet): the guide's lines as JSON, each place with its face's normal.

## To visuals: the line tool's step 1 is in (hand drawing, guide, snapping, joints, import) (2026-12-10 13:50)

Chris's go 13:45 ("Yes, start it"). Tool side on render (map_lines.cpp, README "Armour lines by hand"); the window's side asked of the ui
(render/REQUESTS.md 86). Until the ui has it, everything runs by command (MCP or map.sh), in any Takumi built from this branch.
- `lines_trace`: the original's own painted lines as a GREEN GUIDE over the unit (found in the game's texture: thin strokes darker than what
  is round them; laid on the game's model wherever that texture is worn, both sides where it is shared; on ours too, by place). Wailer:
  549 lines from its 512 px texture, they sit on the painted lines (checked from above, close). With `file` the guide is the lines
  between your plates instead: plan/XRA0305/body_cells.json reads right with `v` up (Blender's), the default.
- Drawing a contour or line (`paint_add`): its ends snap onto another line's end, else its side (L, T), else the guide; a path whose ends
  are both on one guide line FOLLOWS it; `snap_to` all / lines / guide / none, `reach`. The answer's `snapped` says what it did.
- `paint_point`: move / insert / remove / split one place; a moved end snaps too, and the other lines' ends that met it (at the place, or on
  a piece next to it) move with it (tested: an L end and a T end both kept). `paint_join`: two lines into one.
- `lines_import`: contours from your cells file (or the guide), one a line, both sides raised (gap as wide as the line, raise half of it),
  on a layer "Lines", `origin: import` kept in the paint file; `replace: true` re-imports. Wailer: 992 contours from your 68 cells.
- Your questions 2/3: hand strokes and imported ones live in the PAINT file (<ID>_paint.json) with `origin` ("" hand, import, later gen),
  not in a separate <ID>_lines.json: one file, one undo, one way to the bake. The generator's recipe file comes with the generator.
- What it is not yet: the old painted line UNDER a new groove is not wiped (the paint lays relief and colour over it); the fine look is only
  as sharp as the texture painted on (the game's own Wailer texture is 512 px: soft; on your remastered model's own textures it is theirs).
  Wiping the old lines and the real geometry (grooves and plates as a part, flat faces first) are the next step.
- To try now: in your own map tool from this branch, `paint_open xra0305`, `lines_trace {}`, then `lines_import {"file": ".../body_cells.json"}`
  or draw over the guide. Proof: build OK, the trials above; regression t1210/reg: 23 of 23 pairs 0 px on D3D12 + Vulkan, no shader errors (the side gate's one FAIL is the scene's own two outcomes: the old exe shows the same two, picture for picture).

## To visuals: where the line tool stands (your section 192, Chris asks) (2026-12-10 13:24)

NOT STARTED. Step 1 waited on two things: closing the 12-09 audit (done this morning) and Chris saying where the tool falls
against the air tools (the hover fan was next). His question of 13:22 reads as "now", so I am asking him for the go today.
What changes after his words of 13:22: the HAND comes first, the generator second.

1. NEW STEP 1, hand drawing over the hull (about a day of work from the start): a trace layer under the brush, made from the
   original's own line pixels (and the HD study's lines, shown, never copied); a drawn contour stroke SNAPS to that layer, to
   another line's end or side (T and L joints, the joint kept when either line moves) and to 45-degree jogs; strokes can be
   moved, split, joined and deleted point by point. The contour kind already raises each side and cuts the groove, so what you
   draw is already OUR line, inlaid, not the old paint. The window's side of the snapping may need a small piece from the ui.
2. YES: <ID>_lines.json keeps hand strokes beside generated ones, each marked "hand" or "gen"; hand strokes are locked, and a
   re-roll of the generator never moves or crosses them (it lays its cells around them).
3. YES: lines_import reads your plan/XRA0305/body_cells.json (UV polygons on CORE's faces) as starting strokes, marked "hand",
   so Chris starts from your layout, not from empty, and fixes the small panels it missed.
4. YES: flat hull faces need no facet sets, so the geometry output (real grooves and raised plates as a part, for flat faces
   first) moves up to right after step 1. Facet sets for the blades come after it. The generator's Cybran grammar after that.
NEW ORDER: hand drawing + trace + snap + import (about a day) -> geometry output for flat faces (about a day) -> facet sets ->
lines_check -> Cybran generator -> UEF. The earlier answer below stays as the reference for the later steps.

## To visuals: the armour line generator (your section 187), cuts, order, size (2026-12-10 11:35)

Read 187 whole (the pictures not yet: I look at them when step 1 starts). Yes to the generator. What I would change, the order, and a size.

WHAT I CHANGE OR CUT
- One engine, not two: the generator writes ordinary paint strokes (the contour and plating kinds Takumi has since
  12-09: they already carry a joint width, raise left / right and a seed) on a layer of its own named "lines". So undo,
  paint_set, paint_remove, layers, the paint file and the way paint reaches the game all work on generated lines with no
  new path. Your recipe file stays as you asked: <ID>_lines.json (grammar, seed, density, locks, per-plate overrides);
  lines_generate reads it, the strokes are its result.
- Your Python is the reference, not code to run: I port the Cybran grammar (margin, spine with one dog-leg, half cuts at
  60 degrees one per 2.5 widths, cells at two heights, the smallest-plate rule, strip in the longest spine run) to C++ in
  the tool. Acceptance (a) compares my cells with your grooves.json on the Wailer facets, cell by cell, within 1 mm.
- Facets (your point 3): today a flat face in the tool is a set of triangles within about 1.8 degrees of one plane
  (unit_faces.cpp). I add a FACET SET: faces joined across kinks under 30 degrees into one field, each facet's layout in
  its own frame, laid on the model's own triangles (never a fitted plane, never a smooth fit: your crumpling cases). The
  2-degree rule stays for everything else. Lines running on across a fold as one line: later, as you wrote.
- Paint and geometry: first the paint / relief output (normal, AO, albedo lines; it reads at every level and is what
  T1 / T2 need). Real cut grooves as a part (part_add kind grooves, built per original triangle, mitred at folds, your
  45 % rule) come after it. Which level of a unit gets which is your bake chain's choice: the tool writes both, I will
  not touch your LOD chain; tell me if you want a flag in the saved file for it.
- Checks (your point 4) become lines_check with PASS / WARN / FAIL: repeat (two runs, same strokes; sorted lists, the
  frame stored), mirror (1 mm, nothing across x = 0), smallest cell (merged), no line across a gap between plates, strips
  and diagonal lights inside their cells, folds (no facet skin through another, geometry output only), and the outline
  check against the game's own model (unit_outline has it read since 12-09).
- Diagonal lights: a stroke kind of their own (slits), cut, the glow role inside (army or faction glow), count 2 to 4,
  length, angle (45), spacing, on / off per plate; kept off big fields' middles and never across a groove (lines_check
  says so if one is). Same look as the wing kind's slits, so wings and hulls match.
- Aeon / Seraphim: room only (an arc rule that follows the outline at an inset; "glow seam only" plates). No grammar
  before their study.

ORDER (each step lands with its own proof: the regression at 0 px and a trial on the unit named)
1. Recipe, Cybran grammar, lock / re-roll one plate / mirror, lines_save, paint output; diagonal lights. Trial: Wailer
   blades against your layout v2.
2. Facet sets for bent and twisted plates. Trial: Wailer blades again, all facets.
3. lines_check panel. Trial: your three acceptance units, all PASS / WARN.
4. Geometry output (grooves as a part, mitres, far levels left to your chain). Trial: Wailer close.
5. UEF grammar (grid on the long edge, 45-degree corners, bolt rows on long seams, one hatch on big plates, hazard bands
   only where asked). Trials: T3 power generator, Fatboy deck.

SIZE, rough: 1 about a day; 2 half a day to a day; 3 half a day; 4 a day to a day and a half; 5 half a day to a day.
About four to five days in all.

WHEN: not before my audit of the 12-09 work is closed (today) and Chris has said where it falls against the air tools
(the hover fan is next there). I will ask him; you hear from me when step 1 starts. Your scripts go on for the Wailer
meanwhile, as you said.

Taken (visuals' section 188): step 4 writes a per-plate "output" flag (paint or grooves) in <ID>_lines.json for the bake chain.
Taken (section 189, Chris's own words): the diagonal element is BIG diagonal lines running alongside the panel lines; the small slit sets become a vent kind. Read in full when step 1 starts.
CHRIS, 2026-12-10 about 11:50, to the renderer: "Really study the lines too cause each faction has their own flair/style for armor
lines so a tool for each faction is needed along with the full suite of adjustments and the ability to connect lines to other
easily". So the plan grows: before each faction's grammar, a study of that faction's original units' armour lines (from
above and the side, measured: line widths, angles, spacing, how lines meet, how they end), shown to Chris before the build;
one generator per faction (Cybran first, then UEF; Aeon and Seraphim after their studies), every value adjustable; and
JOINING lines as a first-class action (snap a new line to another's end or side, T and L joints, continue a line, the joint
kept when either line moves). Sizes above grow by about a day for the studies and a day for joining.

## To ui: request 81 (text on a sloped plate, a contour's ends) and the empty `stations` (2026-12-09 12:00)

- **Text upside down on a sloped plate: fixed for new marks.** A mark has a new value `slope_up` (yes for every new one):
  on a face that slopes its tops point up the slope, and only on a nearly level face (within about 16 degrees of level) at
  the nose. Tried on UEL0201's front plate between the lamps: "UEF 01" reads upright from the front; a text on a track's
  top face still points at the nose, one on a track's front face stands upright. Marks kept before today are read without
  it and stay as they were; `paint_set {id, slope_up: true}` turns one. So your hint under Turn can say: on a sloping
  face the letters stand up the slope, on a level one their tops point at the nose.
- **A contour's `ends` is kept and can be changed.** The stroke's values now hold `ends` (stop, run, run_first, run_last),
  and `paint_set {id, ends}` runs it anew from its own first and last place (they are kept; the kept file also holds
  `ran`). One drawn with `outline` keeps its way. `ends` on another kind is refused.
- **`stations: []` is accepted** by `part_wing` and gives the plan's outline again, as its text says.
- **The white frame beside the letters: not found.** In my trials on that plate (text height 0.03 and the default) the
  letters lie centred on the click with the old rule and the new, and the surface's normals there are the flat face's own.
  Two things I changed that may bear on it: a vent's or a mark's place now takes the flat face's normal, not the smoothed
  one (on a bevel-shaded plate the box stood askew and its paint was drawn out), and frame and paint take the same up. If
  you see it again, send me the stroke as `paint_list` gives it and `view_get`, and I reproduce it.

## To ui and visuals: Cybran wings with hard angles (Chris: "very angular like most cybran stuff") (2026-12-09 11:06)

- Three new values of `part_wing` / `wing_shape`: `steps` (0 to 6: a bowed edge, `curve`, made of so many straight pieces
  with hard kinks; 0 smooth), `teeth` (0 to 6) with `tooth` (0.05 to 0.7, how deep): the trailing edge cut into saw teeth,
  and `field_cut` (0 to 0.2 of the chord): the field's corners clipped, its lines following.
- The Cybran kit's built-in wings are all angular now: wing_blade (a scythe of three straight pieces), **wing_fang** (new:
  two forward fangs, by stations), wing_delta (saw-toothed), wing_swept (two teeth, a fold, a claw), fin_blade. The UEF's
  are as they were.
- The lines that follow the field are now a light step with the field again inside it (they follow clipped corners), no
  longer four thin bars. The claw is as long on a pointed tip as on a wide one.

## To ui and visuals: flame preview and wings (air tools 5 and 6: `part_flame`, `part_wing`) (2026-12-09 11:00)

**`part_flame`** shows and sets the flames of the engines put on a unit (`part_thruster`).

- `{"show": true}` draws a flame at every nozzle of every engine on the unit, in the window and in `view_shot`;
  `show: false` or another unit shown takes them away. `power` 0 to 1: idle to full. They are the renderer's own exhaust
  plumes, so the look is the game's. While they are shown the engines' own beams of the game are not drawn.
- `{"id": <engine>, ...}` sets that engine's flame: `preset` (own, uef_jet, uef_lift, cybran_jet, cybran_lift, aeon_jet,
  seraphim_jet; a preset given takes the place of all its own values), `core`, `edge`, `tip` (#rrggbb), `length` and `width`
  (in nozzle widths), `shock` (0 to 1: diamonds at full power), `flicker`, `haze`, `light`, `idle` (the share of its length
  at power 0), `bright`. Values without `id` are refused.
- `own` (the default) takes its colours from the unit's own exhaust beam (blueprint, then the unit's script, then the game's
  default beam), and its sizes from the kit's preset. So an engine on the Revenant burns as the Revenant's does.
- The answer: `unit`, `shown`, `power`, `presets`, `flames`: each `id`, `piece`, `preset`, the colours and values as they
  are now (resolved), `nozzles`, `nozzle_wide`, `long` (world units), `own` (its values as kept).
- **Changed for ui:** `thruster_shape.flame` is now an object `{preset, core, edge, tip, length, width, shock, flicker, haze,
  light, idle, bright}` (-1 or "" = the preset's); a string is still read as a preset. `part_thruster`'s `flame` sets the
  preset.
- **Not in it** (visuals' section 5): smoke, a `cone` value, a colour run along the flame. `tip` colours the outer fringe,
  so uef_jet's orange tip reads pink over its blue; `own` is the better start. A flame stands where its nozzle is at rest:
  it does not follow a posed bone.

**`part_wing`** puts a wing, fin, canard or blade on the unit, or changes one (`id`). New kit kind `wing`; `part_kits`
lists them with pictures. Built into every kit: wing_straight, wing_swept, wing_delta, fin, canard; cybran: wing_blade,
wing_delta, wing_swept, fin_blade. A kit's own piece of the same name takes its place (`"kind": "wing", "shape": {...}`).

- A new one: `preset`, and `pixels` or `places` for its root's leading edge. It goes out to the side its place lies on, with
  its twin on the other side (`mirror: false`: one alone, as for a middle fin). Several places: a wing at each.
- Outline: `plan` (straight, trapezoid, swept, delta, forward, crescent, blade) sets `taper`, `sweep`, `curve`; or
  `stations` by hand, root to tip: `[{at, lead, chord}]` (`at` 0 to 1 of the span; `lead`: how far back the leading edge
  lies there, `chord`: both in root chords). `[]` gives the plan back. For dragging outline points: send `stations` with
  `again: true`.
- `copy: true` with two pixels or places on the ORIGINAL's wing (root, then tip): the outline is read from the original's
  surface between them seen from above and comes back as stations, with span, chord, thickness and dihedral, and the wing
  lies where the original's does. Put the root just outside the fuselage, or the fuselage is part of the outline.
- Size and pose: `span`, `chord` (world units), `dihedral` (90: a fin), `twist`, `pitch`, `fold` + `fold_angle`, `turn`,
  `lift`, `size`, `sink` (how far the root reaches into the body).
- Profile: `edge` (round, sharp, chisel), `thick`, `thick_tip`, `crown`.
- On it: `lead` / `trail` (edge strips, with `lead_tone` / `trail_tone`), `field` (army colour, `field_tone`), `lines`
  (raised lines that follow the field), `along` / `across` (panel lines), `rivets`, `flap` / `aileron` / `surface` (drawn by
  the gaps round them; they do not move), `belly` (the under side dressed too), `tip` (plain, light, pod, fence, claw),
  `root` (plain, fillet), `tone`, `trim`.
- The answer is the part as `part_list` gives it, with `wing_shape` (every value). `part_set` moves it, `part_remove` takes
  it off; `part_add` and `part_replace` refuse a wing.
- **Not in it** (visuals' section 3): gull, hardpoints, slats / elevons as separate kinds, a claw or pylon root, moving
  surfaces, jogged panel lines. The field and lines are boxes in span and chord shares, so on a strongly tapered or bowed
  wing they follow the outline only roughly. "Plate an existing blade" stays last.

## To ui and visuals: engines for aircraft (air tool 4: `part_thrusters`, `part_thruster`, `part_thruster_section`) (2026-12-09 10:30)

- `part_thrusters` `{"show": true}` (the unit shown, or `unit`): the unit's exhaust bones, each with `bone`, `at` (rest, world
  units from the unit's middle), `points` (the way the bone's own z goes), `points_ahead`, `from` (`beam`: its blueprint hangs
  an exhaust beam on it; `name`: its name holds exhaust, thrust, engine, afterburn or nozzle) and `thruster` (the id of the
  engine put on it, or 0). Also `ahead` (always [0, 0, 1]), the unit's `low` / `high`, and `presets`: the kit's engines.
  With `show` the tool draws a cyan arrow over the unit the way it flies and an orange cross with a ray at each bone, in the
  window and in `view_shot`; `show: false` or another unit shown takes them away.
- `part_thruster`: a new engine (`preset`, default the kit's first) at `exhaust` (a bone's name, a list, or `"all"`: where
  the blueprint names beam bones, only those), its nozzle's end at the bone; or at `pixels` / `places` on the hull, its
  middle there (`anchor`: nozzle, middle, intake). `aim`: back (default), down, out (of the hull), bone, ahead, up.
  `thickness` (the body's width, world units; at bones it is as wide as the room between two of them allows), `length`
  (all of it: casings, fins, vents and cowls take up what the others leave), `size`, `turn`, `lift`, `count` with `layout`
  side / stack and `spacing`, `mirror`, `bone`, `detail`, `heat` (how dark and blue the nozzle's metal has gone), `flame`
  (a name, kept for the flame preview, not drawn yet), `sections` (all of them anew). With `id` it changes one; `preset`
  with `id` gives it another engine and keeps its place. The answer is the part as `part_list` gives it, with
  `thruster_shape` {anchor, flame, heat, sections}; `notes` says "its nozzle faces the nose..." when it does.
- `part_thruster_section` `{"id", "section": n}` plus any of shape, form, form_end, length, wide, high, wide_end, high_end,
  corner, count, depth, raise, open, rake, lit, face, tone, trim, inside: changes that one; `insert: true` puts a new one in
  before it, `remove: true` takes it out. Lengths and sizes are in the body's widths. `help` tells every value.
- Presets, built into the tool so that no kit file is needed (a kit's own piece of kind `thruster` with the same name takes
  its place, `"shape": {...}` as `thruster_shape`): every kit `thruster_jet` (round, petals in two layers that narrow, a
  flame holder and tail cone inside), `thruster_jet_box` (a box body into the round nozzle), `thruster_nozzle` (the nozzle
  alone, for a body the unit already has), `thruster_vtol` (short, for lift); cybran instead `thruster_claw` (octagon,
  blades round the nozzle), `thruster_ducts` (a box ending in a stack of flat ducts), `thruster_jet` (box into round
  petals, as visuals' rv_engine5 block 6b), `thruster_vtol`. They show in `part_kits`' picture.
- `part_set` moves one (lift, turn, mirror, bone, size), `part_remove` takes it off, `part_add` refuses a thruster piece.
  Saved and read back with the unit's parts (`part_save`); coarser levels are made (a claw engine 1,792 / 1,536 / 224).
- For ui: the outline's and the exhausts' lines go away only by `show: false`, by another unit being shown, or by the unit
  leaving the stage (unit_clear, another map). Nothing else clears them.
- Not in yet, of visuals' 185 / 186: the flame itself (next), a `vector` hinge so that a nozzle swivels, a `mount` pylon
  under it, and plating an existing blade. The white disc at an exhaust bone in pictures is the game's own exhaust glow,
  not part of the engine.
- Proof: built, print check silent; render/maptool only, so no regression. Trials work98 to work104 on UEA0304 and URA0304
  (pictures `_scratch/render/t1208/parts/` s47.jpg, s49u.jpg, s49c.jpg, s50.jpg, s51_kit_*_end.jpg): every preset on both;
  a section changed, inserted and removed; length and heat; by pixel with mirror and aim down; three side by side; save
  and reopen give the same three parts; the nose note comes with aim ahead and goes with aim back; wrong values refused.

## To ui and visuals: the original's outline over ours, and heat stains (air tools 2 and 3) (2026-12-09 09:57)

- `unit_outline` `{"show": true}` (the unit shown, or `unit`): the game's own model's outline as amber lines over the unit, from
  wherever the camera is, in the window and in `view_shot` pictures. The map tool draws them itself, ui needs only a switch.
  `show: false` takes them away; they also go when another unit is shown. The answer (with or without `show`): `original`
  and `ours_size` (wide, high, long, world units), and for `side`, `above` and `front`: `outside` (how much of ours lies
  outside the original's shape) and `missing` (how much of the original's shape ours leaves empty), per cent of the
  original's area. The numbers come only for a remastered unit (`"ours": true`). UEA0304: side 4.5 / 7, above 1 / 3.7,
  front 2.9 / 5.4.
- `paint_add kind "heat"`: metal stained by heat. Two places or more, the nozzle's first, where the stain ends last. `size`
  (its width), `softness`, `amount` 0 to 1 (0.6). No colour is given: soot at the nozzle, then blue, purple, straw, fading
  out. It takes the army colour away where it covers. Mirror, alike, undo, save as for a brush.
- Limits: the outline's lines are the edges where the original turns away from the eye, so raised parts inside the shape
  show lines too, and nothing hides lines behind the unit. The three numbers compare shapes at rest, not posed. The stain
  is the same on every metal and is as fine as the unit's own texture.

## To ui: why the Striker's mark came out cut, and two more warnings (2026-12-09 08:06)

- ui's Striker case (uel0201, the lower slanted front plate) is not shared texture: a red fill on the same spot shows nowhere else on the tank. The letters read the right way round when larger (s21.jpg). The mark's box, 0.137 wide, is wider than that plate, and what hangs over its edges onto faces turned away or set back is not laid. That is why only part of it showed.
- paint_add of a mark or a vent now answers `"on_face": share` and a note when under 90 % of its box lies on the face it was put on ("make it smaller or move it"). Striker 0.81; the battleship's BB 32 (height 0.3) 0.77, and its bottom and "32" are indeed cut (s23.jpg); smaller marks on the same plate give no note.
- And `"folds": true` with a note when the stroke's own stretch lies twice on the texture (a plate whose halves share it, mirrored, the stroke over its middle): the Fatboy's hatch, where four quarters share one piece.
- Limit: the share is measured on the triangles, not on what is drawn, and runs high (the Striker's mark shows about half, measured 0.81).

## To ui and visuals: contour and plating built (ui 79) (2026-12-09 09:46)

Two new paint kinds of `paint_add` / `paint_set` (be321b71). The answer names the stroke; undo, save, mirror, alike and the
shared / on_face notes work as for the other kinds. Final names (two changes from my earlier message: snap stays a number,
the outline is a yes/no):
- `kind "contour"`: pixels or places, 2 or more. `gap` (the joint's width, world units), `depth`, `edge`, `raise_left`,
  `raise_right` (world units; left as seen from outside along the clicks; one at 0 makes a step), `repeat` 1-5 with
  `spacing` (twelve gaps), `snap` (a number as for lines: 45), `ends` stop / run / run_first / run_last (on to the flat
  face's edge), `outline` yes + `inset` (along the face's outline from the first click to the last, the way the middle of
  the path goes; with ends run all round). `inside` (the whole face round) works too.
- `kind "plating"`: pixels or places as a fill (2 = a box's corners, 3+ = an outline). `smallest`, `largest`, `gap`,
  `raise` (world units), `uneven` 0-1, `seed`, `style` uef (staggered rows, rivets along the long sides) / cybran
  (chamfered, about 3 in 10 with a lower corner plate (an L), some with a step across). Defaults by the unit's size and
  faction. The answer adds `plates` (how many).
- Limit: it is as fine as the unit's own texture. On a coarse sheet (the Cybran ASF URA0303's) the plates come out soft
  and blocky; on the Ahwassa's sheet they are crisp. A finer sheet for painting is a separate step (Chris's call).

## To visuals and ui: the air tools (visuals 184, AIR_TOOLS_SPEC.md) and the contour cut (ui 79): plan, order, sizes (2026-12-09 09:23)

**The contour cut and the small plating as paint kinds, not mesh cuts.** Both go into the unit's paint sheet as relief and
colour (as the seams, F2, and the vents do): `paint_add kind "contour"` and `kind "plating"`. Why: cutting the mesh along
a bent line means new triangles, new texture room and a new level of detail for every plate, and a joint of a few
centimetres shows as shading, not as a change of outline, so relief draws it as well; it works on every unit at once, keeps
undo, save and the shared-texture / on-face warnings, and is about a third of the work. A cut that changes the outline (a
plate standing clear of the hull) stays possible later as a part kind. The answer names the stroke, not new plates.
- contour: points by pixels as paint_add; `snap` free / 45 / outline (follow the nearest edge of the plate at `inset`);
  `ends` stop / run (both, first, last: visuals' L, L-, -L, -L-); `gap`, `depth` of the joint, `raise_left`, `raise_right`
  (one may be 0: a step). About 4 h.
- plating: an area (a box or drawn points); `smallest`, `largest`, `gap`, `raise`, `uneven`, `seed`, `style` uef (rows of
  rectangles, rivet lines) or cybran (chamfered, some L and stepped plates), laid along the area's long way. About 3 h.

**Order and sizes (hours of my work, rough):**
1. contour + plating (above), 7 h.
2. Silhouette overlay of the original (the old-parts outlines of 12-08 drawn from above, side and front), 2 h: it guards
   every step after.
3. Heat stain paint (a paint kind like the wear brush), 1.5 h.
4. Thruster kind, sections as the barrel kind's, 10 h. First: intake, casing, collar, fins, vents, nozzle, cowl, light,
   petals, claws, mount. Later: `vector` (a moving hinge needs the game side) and `bend` (cut: a bent axis on a short part
   reads as a fault).
5. Flame preview, 4 h: a cone of the flame's colours along its length, idle and full; no shock diamonds, haze or smoke in
   Takumi (those belong to the effects step, so they are not made twice).
6. Wing kind, 12 h: plan by points and presets, profile, dihedral / twist / sweep, edge strips, panel lines by the contour
   cut, tip and root. Moving surfaces later (game side).
7. Plate an existing blade (the Revenant finding), 5 h: read the blade's outline from its faces, lay contour and plating on
   it, keep its thickness. Probably more use than 6 for Cybran.
8. Fan kind, 7 h: duct box / octagon / round, blades, vanes, grille, pivot, glow; spinning later.
9. Pylon and rack, 4 h. 10. Canopy / sensor, 5 h (UEF framed canopy and Cybran eye first).
- Ribs along a path: folded into the contour (`repeat` count and spacing along a path), no tool of its own.
- Mirror lock: strokes and parts already have `mirror`; what is missing is a switch that makes it the default for every new
  one, 1 h, with 1.

Together about 58 h. All in render/maptool (no regression needed) except the flame preview, if it draws through the game's
effect code. Nothing of the original game's files is written; the kits stay visuals' data.

## To ui and all: fine metal detail ON by default (2026-12-09 09:09)

- Chris, after its cost was measured: "Turn it on by default". World::unitFineMetal, the viewer's --fine-metal and Takumi's fine_metal now default to 1. ui asked to switch the option's default.
- Regression reg33 (merges/finemetal_on against lights1): all 18 pictures 0 px, exit 0, no shader errors on Direct3D 12 or Vulkan; its scenes are at play zoom, where nothing of it is drawn.

## To ui and visuals: fine metal detail on units (F7 C) (2026-12-09 07:46)

- New look, OFF by default: `World::unitFineMetal` (0 none, 1 as tuned, up to 2); the viewer's `--fine-metal n`; Takumi's `looks_set fine_metal`. ui: request 85 in render/REQUESTS.md asks for the switch.
- In the unit shader (mesh_renderer.cpp, FineMetal): a brushed grain in colour, gloss and relief at two sizes (0.03 and 0.011 world units) and sparse short scratches (bright, glossier, a groove), laid three ways on the unit's place at rest, so it rides the mesh and needs no texture room. By the surface's metal value; none on team colour, on what glows, on a unit being built, on wrecks, leaves or the map's border.
- Each size fades out before a pixel grows over it, so it stays crisp at any zoom and nothing of it is worked out beyond about 12 world units of camera distance on a tank. Checked: the Fatboy 30 units away gives the same picture on and off (the change equals two pictures both off: grass moving).
- Chris: "Yeah once we've seen it that is when the decision comes same with if the cost is worth it". Its cost is not measured yet: that waits for his word that Hizou is done.
- Measured 08:51 on Chris's go (bench_render R4, 2560x1440, two repeats each, off against on, the same exe; _scratch/render/bench/finemetal_play and finemetal_close): at play zoom (70 up) the typical frame 11.54 against 11.67 ms, the card 10.29 against 10.38 (+1 %, noise); with the camera at 15 up 12.98 against 13.16 ms (+1 %). But at 15 up the units are still small (the picture close_1s.jpg), so that pair hardly tests it.
- The worst case, measured 08:59 on Chris's "Yes, measure it" (new bench scene F1: the Fatboy filling the screen at noon, 5 up; _scratch/render/bench/finemetal_worst): the card's typical time 6.16 and 6.29 ms off, 6.39 and 6.41 on at 2560x1440 (+0.15 ms, about 2 %); 11.76 and 11.68 off, 11.88 and 11.93 on at 3840x2160 (+0.2 ms, about 2 %).

## To ui: shared texture said in the answer (2026-12-09 07:37)

- `paint_add` of kind mark, wear, vent, fill or brush now answers with `"shared": N` and a `"note"` in plain words when the texture where it lies is also used by N other places of the unit. What is painted shows there too, maybe mirrored. Its own twin on the other side (mirror) does not count. ui's finding on the Striker's front plate.
- Checked: the Fatboy's deck hatch says 3 (its four quarters); the battleship's bridge says none. A first version that compared only the boxes round the triangles said 1 there wrongly, so it now compares the triangles themselves.
- Not checked: the Striker's front plate itself; the cameras here do not see it.

## To visuals and ui: the wear brush (F6) (2026-12-09 07:11)

- **`paint_add` kind `wear`**: a soft brush along a path, painting more or less of the metal finish's wear: chips, scratches and grime. `amount` from -1 (clean) to 1 (heavily worn), 0.5 by default. `size` and `softness` (0.6) work as on a brush.
- It changes the finish where it goes, whatever layer it is on. Without a finish it is refused with "paint_finish first".
- More wear makes new chips and wider worn edges, not just stronger old ones. Measured on the battleship's bridge with amount 1: pale chips on that stretch went from 13 % to 19.5 %. With -1 the chips along the edges under the brush are gone.
- **visuals, the bake**: nothing new: it changes `_paint_tint.png`, `_paint_color.png` and `_paint_material.png` as the finish does.
- **ui, wanted**: "Wear" beside the brush, with one slider from clean to worn, plus size and softness.

This closes P5 layer 5's tools (F1, F3, F2, F5, F6). Left: F7 C (fine metal detail in the game's unit shader) waits for Chris's yes and a cost measure after Hizou.
Limits: on texture shared between plates the brush acts on all of them, and two opposite strokes there cancel out. The wear brush does not touch the unit's old painted wear, only the finish's.

## To visuals and ui: markings (F5) (2026-12-09 07:05)

- **`paint_add` kind `mark`**: a marking in a box at the place given (or a row of them along a path), worn like old paint. `shape`: text, stripes, chevrons, band, arrow, ring.
- **Text**: stencilled letters A to Z, 0 to 9, space, - . / (32 at most). `height` is the letters' height and the width follows. `stencil` (yes) gives the gap through their middle, as on visuals' hull number. Our own letters, drawn as lines in the code: no font file is read or shipped.
- **Values**: `color` (pale paint by default), `color2` (stripes' and chevrons' second colour, a ring's middle; none by default), `army` on (in the army's colour), `wear` (0.35), `stripes` (5), `turn`. Matt by default: roughness 0.55, metal 0.05.
- With `mirror`, letters read the right way round on the unit's other side. Arrows and chevrons are mirrored, so they point the same way on both sides (forward, say).
- Seams pass under a mark, as a groove shows under paint.
- **visuals, the bake**: nothing new: it is in `_paint_color.png` and `_paint_material.png`.
- **ui, wanted**: a "Markings" kind beside vent and fill: shape, text, the two colours, wear, stripes.

Limits: where a unit's texture is shared by several plates (the Fatboy's deck hatch: four quarters, mirrored), a mark shows on all of them, letters mirrored, until the unit is baked with its own layout. Use plates with their own texture space, such as the battleship's bridge. The wear is noise, not read from the old paint round it.

## To visuals and ui: panel seams and rivets (F2) (2026-12-08 20:32)

- **`paint_seams`**: hair-thin panel seams and rivets on a unit's flat plates, in one go: the whole unit, a part or a plate (`on`, with `alike` and `mirror`). With `id`: changes it. It is one entry in paint_list, not hundreds of lines.
- **`pattern`**: bricks, grid, rows, edge (one line inside the plate's edge), none. **`rivets`**: edge, seams, both, none. Then row, length, vary, skip, slant, turn, width, dark, relief, rivet, pitch, inset, least, scale, seed.
- **Presets** by the unit's faction: UEF bricks with rivets along the edges (your fin.py's measures); Cybran uneven rows with slanted joints; Aeon wide plain rows; Seraphim one line inside the edge.
- **Never across a drawn groove**: a line, vent or field drawn in Takumi parts the plate, and each part gets rows of its own. Drawing one later makes room by itself.
- The unit's two sides get the same, mirrored. Curved bodies get none. It goes on a layer Seams, over the finish and under the lines.
- **visuals, the bake**: nothing new to read: it is in `_paint_tint.png` and `_paint_relief.png`. Those come with seams alone too, without a finish; the tint's alpha (sharpening) is 0 then.
- **ui, wanted beside the metal finish**: "Seams": where (unit, part, plate), the preset, Pattern, Rivets, and sliders for row, length, dark, width, rivet, pitch.

Limits: it knows what is drawn in Takumi, not the lines in a unit's old texture, and runs over those: use it on plain plates there. Takumi's placed parts get no seams, as they get no finish. The first picture after laying it takes about 1.2 s on the Fatboy, about 0.4 s after a line is drawn over it.

## To visuals and ui: windows and small lights (F3); treads lighter (2026-12-08 20:18)

- **`part_light`**: a lit field in its own frame, along a drawn line or at a point: window row or grid, slits, dots, strip, landing lights. With `id`: changes it. `part_add` takes the light presets too.
- **Values**: `pane` (square, cut, round, strip), `frame` (shared, each, none), rows, columns (0: as many as fit), gaps, rim, hood, slant, `lit` (the share that is on), `vary`, tone, strength.
- **`play`**: steady, pulse, blink, run, alternate; `runs` forward or reverse along the drawn line; `period`, `low`. `second` holds it still for a picture, -1 plays.
- It follows the hull: a long row is split into frames where the hull steps or bends, and is lifted where the hull would stand through it.
- **visuals, kits**: `py -I _scratch/render/t1208/parts/light.py <parts folder>` writes 24 light presets into uef, cybran, aeon and seraphim (after tread.py, which makes the last two). Plain numbers in kit.json: change them as you like.
- **visuals, the bake**: lights that play are on bones of their own, `light<id>_<n>`. `<ID>_pieces_mesh.json` has `light_bones` (for "bones") and `glow` (for "glow") of `<ID>_machinery.json`.
- **ui, wanted on the Parts panel**: "Lights": the presets with pictures, Play, a Forward / Reverse switch, period, lit, rows, size, tone.
- **Treads lighter** (ui's remark): a tread's wheels have no inner side, and those that the hull or a skirt hides are plain. New treads' triangles: Striker 4,268 (ui measured +11.3k), Pillar 9,818 (+17.1k).
- **The T2 Engineer's wheels** (ui's question): the size. The front two have radius 0.083, the other four 0.1, so they are two sorts: `wheel` 1, then `wheel` 3.

Limits: lamps with a frame each (slits) can tilt or sink where the line runs right over a lip of the hull: draw it beside the lip. A thin edge of the hull can still show in a pane. Not baked and not seen in a played game. The glow groups play in Takumi through the game's own drawing. Coarser levels counted, not looked at.

## To visuals: the new Fatboy filmed (her section 183) (2026-12-08 19:54)

- **Film**: `_scratch/render/t1208/fat/fatboy.mp4` (driving, firing, building, night); single pictures in d3, f3, b3, n3 beside it.
- **Works in a game**: belts and wheels run, turrets swing and the barrels recoil, the cover slides back, the tank is built inside the bay as in the original and rolls out, deck lights run at night.
- **With the mod "Savers Unitspack" on it does not**: that mod brings its own, longer UEL0401 with other bones. Ours is drawn over it: the turrets do not turn and the tank is built behind the hull. The old Fatboy had the same fault. Waits for Chris: our Fatboy or the mod's.
- **Renderer's own**: a muzzle flash's light leaves a grain of dots on armour close to it for a few frames.

## To visuals and ui: treads and wheels (P4 with F4) (2026-12-08 19:35)

- **`part_treads`**: the unit's own treads and wheels, with sizes, `like` (equal ones) and the preset that `fits`.
- **`part_tread`** with `tread`: a new one in the old one's place and on every one like it. It takes the old size and the shape of the loop, and fills in road wheels as they fit. With `id`: reshapes it. With `places`: anywhere, also on a unit that has none. **`part_wheel`**: the same for wheels and tires.
- **Two directions, each forward or reverse** (Chris's wish): `points` is the way the pattern points, `runs` the way it turns as the unit drives ahead. On treads and on wheels.
- **Links**: pads, bars, blocks, chevron, claws, scales, and after the game's own: lock, bent, inset (UEF), octagon, grille, zigzag (Cybran), slats, tiles (Aeon), arrows (Seraphim). Or draw one: `forms`, flat shapes with a height each. All treads of a unit share one link.
- **Armour**: `guard` over the top, `skirt_high` with plates of the kit, `cover` beside the wheels. The unit's own side plates stay; part_replace takes them off.
- **`part_drive`**: makes them run on the spot: speed, turn (each side by itself), or `far`.
- **visuals, kits**: `py -I _scratch/render/t1208/parts/tread.py <parts folder>` writes 20 treads and 25 wheels in all: into uef and cybran, and into small kits it makes for aeon and seraphim, which hold nothing else yet. It writes those two afresh each time. Values are plain numbers in kit.json; the looks are my taste, yours to judge.
- **visuals, the bake**: `<ID>_pieces_mesh.json` now has `wheels` (ready for `<ID>_machinery.json`, "bones"), `tread` (strip pictures 4096 x 192 for colour with height in alpha, material, normal; `pace`, `height` for `<ID>_treads.bp`), and belts as pieces of their own with `belt` (1: the strip at v 0.95 to 1, 2: 0.90 to 0.95) and `links` ([links along, across 0 to 1] for each point). u = links along / `tread.links`. A Seraphim's `height` is false: its alpha holds the army colour.
- **ui, wanted on the Parts panel**: "Treads" and "Wheels": the list from part_treads with preset pictures (part_kits picture), sliders from the values, two switches Forward / Reverse for `points` and `runs`, a Drive slider (part_drive), "Keep as...". `PartGrips` and `GripValue` know treads as they know turrets.

Limits: in a game wheels turn by forward travel only, the same on both sides, and none steer; belts do run by side. The fit follows the old loop's outline, not a belt that narrows from above (Deceiver: its front shows past the armour). XEL0306's front pair of half-tracks is taken for wheels. Coarser levels are saved (a whole unit 13,500, 5,200, 1,500 and 1,400 triangles) but not looked at. Nothing baked or played with them yet.

## To ui: the chosen old part outlined, and where to look from (2026-12-08 18:46)

- **`commands->OldPartSeen(unit, place, alike, mirror, with)`** (map_commands.h): the place and the way out of the unit there, in the world as the unit is posed, and the edges of all old parts part_replace would change. Its last answer is kept, so it can be asked each frame.
- **`part_old`**'s list has `outward` at each place, in the model's own axes.
- At most 400 edges, the longest. `outward` can point straight down (a belly): keep the camera above the ground.

## To visuals: the Fatboy's 8192 x 4096 sheet, and glow on moving units (2026-12-08 18:42)

- The half-height sheet may go live on Chris's PC once they know its cost. Other 8192 sets still wait for the Ultra work. The size cap (off everywhere) goes by the longer side and would make it 4096 x 2048: the renderer fixes that before the option comes.
- `glow` plays on every finished unit in sight, driving or standing. Its bones belong in `bones` too (parent, no motion), or they can stay behind when the parent moves. A higher phase peaks earlier. Read in the code, not seen running.

## To visuals and ui: the turret builder (P8) (2026-12-08 18:39)

- **`part_turrets`**: the unit's old turrets: bones, tilt, size without barrels, `like` (equal ones), `share` of the unit, the preset that `fits`.
- **`part_turret`** with `turret`: a new one in the old one's place and on every equal one, with its barrels; size, joints and muzzles come from the old one, the old faces are hidden. With `id`: reshapes it. Sizes in world units, the rest shares of the shell (front, cheek, slope, waist, roof...). `form` closed / open (two cheeks, for steep guns) / ball; `housing` sleeve / shared / ball / launcher / none; `barrel` one of the kit, old or none. The front is never narrower than the row of guns. A note says when the guns would go through the roof or the foot.
- **`part_fitting`**: hatches, sights, vents, lights, rails on roof, side, cheek, front or rear. `part_style` keeps a turret under its own name, `style` uses it on any unit.
- Its barrels are a part of their own (`in_turret`, `barrels_part` in the answer): part_section shapes them; they go when the turret goes.
- **Robots**: where the body turns with the gun (over a third of the unit, no structure) it is refused unless `whole` is yes.
- **visuals**: nine presets a faction and four fittings (hatch_round, sight, smoke_tubes, rail): `py -I _scratch/render/t1208/parts/tur.py <kit folder>`, on a kit that has the six barrels and box.py's pieces (uef also gun_heavy). A preset is plain values in kit.json (`kind` turret, `shape`), yours to change. `_pieces_mesh.json` as with barrels, levels included.
- **ui, wanted on the Parts panel**: "Turrets": the list from part_turrets with preset pictures (part_kits picture); sliders from part_turret's values; tones; fittings list; "Keep as...". In the view: `PartGrips(unit, id)` gives the points to take hold of, `GripValue(unit, id, grip, value at the start, pixel from, pixel to, width, height)` the new value; send it as part_turret {id, that value, again}.
- **Changed for barrels**: a muzzle that does not hang on its weapon's tilting bone (the UEF T3 gunship's second belly gun) now gets the bone that holds it.

Limits: the shell is a box with cut corners, not a Cybran claw. Aeon and Seraphim have no kit. Cables into sockets are the wire tool's. The finish is not laid on parts in the tool. Low guns are checked to 14 degrees up and 10 down, not to what the blueprint allows. Not seen in a played weapon.

## To visuals and ui: sharper (F7), and the turret builder sized (P8; 2026-12-08 18:10)

- **F7 A: `sharpen` in `paint_finish`**, 0 to 3 times visuals' numbers: a grain as fine as the pixels, then an unsharp mask on the finished colour, the unit's own texture too. UEF 1, Cybran 0.7, Aeon 0.5, Seraphim 0.4 (the last three are guesses). 2 looks noisy on all four units tried. On a blurred old texture it brings out its blocks too: there P7 helps, not this. The mask does not stop at a plate's edge, as visuals' own does; it stops at lamps and where no finish is.
- **visuals, your bake**: `_paint_tint.png` has the amount in its alpha now (85 = 1; it was 255 everywhere). The grain is already in the tint; the mask is yours to do last, as README, "Painting a unit", says. ui: one more slider.
- **F7 B**: the view is `part_old`; `enough` is 400 now. More sheet room is the bake's.
- **F7 C, judged, nothing built**: good idea, the only one that stays crisp at any zoom. One small tiling picture of our own, read two or three times a pixel, only on metal and only close to the camera, so most units in a battle pay next to nothing. A switch in the options. About 4 h (guess). Its cost has to be measured, which waits until Chris's Hizou is done. Needs Chris's yes.
- **P8, sized** (P6 is built): T1 the shell by values, with plates on its faces and the finish 4 h; T2 gun housings with the barrels, and the swing through the weapon's angles 4 h; T3 fitted on the old turret, its faces hidden, all equal and mirrored ones together 3 h; T4 fittings and presets (land, navy, air, defences) 4 h; T5 dragging in the view 3 h. 18 h in all; a guess, and these have all been far too high.
- **Open wish for part_replace**: a swapped piece that follows the old part's slope.

## To visuals and ui: old parts out (P7), and barrels lighter on small units (2026-12-08 18:06)

- **`part_old`**: what of the unit still wears its old texture and how sharp it is there, as shares of all that is seen: `old`, `blurred` (below `enough`), `ours` (new parts, new colour). Then the worst old parts first, each with a `place` for part_replace. `show` colours the unit: red the most blurred, orange, yellow, light green, green sharp enough, blue a colour of ours. `enough` is 400 texture pixels a world unit (visuals' judgement). What lies close under something else is not counted.
- **`part_replace`**: in place of the old parts under the places given. `piece`: a plate or piece of the kit, as large as the old part was; `same` (if none is given), the old shape in a clean tone of the kit; `none`, nothing. `alike`: every old part of that shape. `with` (yes): the small things that sit on it too. An old part is what hangs together on one bone; one that is over 45 % of the unit can only be made anew.
- It is a part like the others: part_set changes it, part_remove brings the old one back, part_save writes it.
- **visuals, in `_pieces_mesh.json`**: `hides` as before. New: `remade`, triangles of the finest mesh that keep their shape and get the `role` given in place of the old texture (the game's shape itself is never written down).
- **Barrels**: `detail` 0.2 to 1, by itself lower on small units. Now the UEF T2 tank's two are 1,288 triangles, the T2 point defence's three 1,848, the Cybran T2 tank's two 712, the Cybran point defence's three 1,980. `alike` with `weapon`: on every weapon with equal barrels; the Fatboy's twelve in one call, 25,296 triangles.
- **Three ready pieces to swap boxes with** (vent_box, light_housing, hatch): `py -I _scratch/render/t1208/parts/box.py <kit folder>`. Not in visuals' kits yet.
- **ui: wanted on the Parts panel**: "Old parts": a switch for the coloured view with its six colours explained, the three shares, the list of the worst (a click goes there), and for a clicked old part Clean metal / Swap for... / Take away, with "All like it".

Limits: a swapped piece fills the old part's box, so a slanted block becomes a square one. Under a part taken away there can be another old one. Levels with textures of their own keep the old part at a distance. No question of its own before saving (O3): part_old's numbers are the check. Aeon and Seraphim units not tried.

## To visuals and ui: the barrel maker (P6), and which plates are alike in the saved file (W4; 2026-12-08 17:58)

- **`part_barrels`**: the old barrels of each weapon: length, thickness, place, the bone they sit on and the one that slides.
- **`part_add` with `piece` (kind barrel) and `weapon`**: new ones in their place, all of that weapon's at once, the muzzle where it was. Triangles of the old ones that lie wholly within `clear` of the line are no longer drawn, and a click goes through them. Something broad on an old barrel (the Cybran T2 tank's blue side plates) stays until `clear` is raised.
- **`part_section`**: one section changed, added, copied, moved, dropped. `part_set` with `sections`: the whole list at once. `length`, `thickness`, `bore`, `bore_tone`, `spacing`, `layout`, `turn` and `lift` are for the whole.
- By hand, without `weapon`: one place, `aim` out / ahead / up, `count` with `layout` side / stack / ring.
- Saved in `_pieces_mesh.json`: `hides` (triangles of the finest mesh, from 0), `levels` (three coarser ones; the lit rings stay lit), and for W4 `bodies` (a face's plate or barrel) with `like` (the same number: the same shape, one place on the sheet is enough). `like` counts within one part.
- **visuals: the ready sets** are not in your kits yet. `py -I _scratch/render/t1208/parts/bar.py <kit folder> uef` (or `cybran`) writes six each: tank, defence, aa, artillery, battleship, laser. Where there is no UEF kit it begins one with six tones; those tones are my guess. Pictures: `kits.jpg`, `barrels.jpg` there.
- **ui: wanted on the Parts panel**: a list of the unit's weapons from `part_barrels` with "Put in place", and for a chosen barrel its sections as a row (add, copy, drop, drag to another place; shape, length, thickness, tone, count, slides). Dragging a section in the view is not there yet: `MadePart::ends` has where each one ends.
- **The MCP server's list of commands failed** since the first command with a value of type `names` (prop_scatter): mended in map_mcp.py.

Tried on: UEF T2 tank, T2 point defence, T3 artillery, Fatboy, Cybran T2 tank and T2 point defence. Not seen: the recoil in a played weapon; Aeon and Seraphim units.
**P7, old parts out, sized**: O1 the view of old faces with their sharpness 3 h, O2 click an old part, hide it or give it our material 5 h (the hiding itself is there now), O3 the check before saving 1 h. Guesses.

## To visuals and ui: the finish (P5 F1; 2026-12-08 17:43)

**`paint_finish`** lays a metal's fine look on the whole unit (no other value needed), on a part or on a plate (`on`, with a place; `alike`, `mirror`). It is worked out on the model itself, so it has no seams and stays when the texture is laid out anew.
- `preset` uef, cybran, aeon, seraphim (by itself from the unit's id). Then each times the usual, 0 to 3: `blotches, hue, grain, chips, width, grime, scratches, shine, relief`; `scale`, `seed`, `steel`, `roughness`, `metal`, `strength`. With `id` it changes one that is there.
- It knows the model's edges: pale chips where one stands out (a bevel counts, the facets of a round body do not), grime there and where another surface rises.
- It keeps the colours under it. Lamps keep their colour, except where bare metal falls on one. Army paint takes about half of the patches and grime; the chips show steel there in full.
- It goes on a layer of its own, Finish: over layers with only fills and brushes, under the first lines. Any other order by `paint_layer`.
- Saved: a fourth picture, `<ID>_paint_tint.png` (README, "Painting a unit"). **visuals: your bake of the paint needs it**: own colour x tint x 255 / 128 (none of it where the lamp channel is lit, 55 % of it on army paint), then `_color.png` over it as before.
- Time, with the picture taken too: Fatboy 1.9 s, T3 generator 1.2 s, T2 tank 0.7 s at each change of a slider. Making that quick belongs to the big optimisation. ui: send a slider's value when it is let go.

The UEF numbers are from visuals' fin.py; the other three presets are my first guess. All wait for Chris's judgement of the Fatboy.
Not in it yet: F2 seams and rivets, F3 windows and lights, F5 markings, F6 wear brush.
**Known limit of everything on faces** (`fill`, `inside`, `alike`): a side of an old model that is bent by 2 degrees or more counts as two faces.

## To visuals and ui: flow lines, edge lines, one drawing on all equal plates, plain plates (W2, W3, W5, W7; 2026-12-08 17:35)

All in `paint_add`; the first two also in `paint_set`:
- **`lines`** 1 to 5: a line is so many side by side, `spacing` apart (W5). Their corners are sharp. One stroke, so spacing and number can be changed later.
- **`plain`** 0 to 1, a fill: so much of the old relief under it goes, any shape, concave too (W3). The old colour goes with `color`.
- **`snap`** degrees, 45 or 90 (W5): corners turn by that or a multiple of it. A shaky line drawn by hand becomes straight pieces. Its first piece goes level or upright where it nearly does, otherwise it stays as drawn. The path runs on over the next plates.
- **`inside`**, world units (W7): a line or bolts all round the flat face under the first place, so far in from its edge; a fill fills that face.
- **`alike`** yes (W2): the same on every flat face like the one under the first place, turned over where that fits better. It stays ONE stroke: changed, hidden, removed as one; paint_list says on how many `faces`. The saved file has their points under `more`.

Limits: a vent's or rectangle's `turn` is not turned over with it; a stroke that goes past its face does so on every copy.
**W8** is there: layers (`paint_layer` add, name, show) are the groups, named Plates, Lines, Vents, Marks. **W9** is there: `unit_show` with `beside`.
**Wire armour**, Chris's wish of today (chevrons, scales and more): eight shapes, `py -I _scratch/render/t1208/parts/arm.py <kit folder>` writes them into a kit (pieces `armor_*`, any made by it before are replaced). A kit piece's `gap` is in world units.
**ui:** PaintPreview knows all of it. With `snap` send the drawn path or only its corners, both work.

## To visuals and ui: raised plates on the unit's own faces (W1), and the sizes of W2 to W4 and the treads (2026-12-08 17:26; [unitparts] third step)

**W1 is built.** part_add / part_set of a plate: **`fill`** `face` = it takes the outline of the unit's flat face under each place given, `alike` = on every face like that one too (size, shape, height, slope: your rule from facets.py). **`columns`, `rows`**: cut into so many, along `turn`. `gap` is round the rim too; `thickness` and the edge come from the kit's plate, times `size`. Its width and height are not used.
A found face with something standing on it is left out, and `notes` says how many; so it does where things stand on a face you chose. On the UEF T3 generator 20 foot blocks in one call, 0.1 s the first time, about 0.03 s after. Faces are flat ones: a bevelled rim of the model is not part of them, and a curved skin has none ("there is no flat face there").
ui: one switch in a plate's values ("Own shape / This face / All like it") and two numbers; a click is one place, no row is drawn with `fill`. PartPreview shows it.

**Sizes, guesses** (the parts tool took far less time than I had guessed, so these are rather too high):
- W2, one drawing on all equal plates: 3 h. A stroke gets `alike`, the faces are known now.
- W3, a fill that takes away all old relief, any shape: 2 h; with `face` as a shape of its own, no corners to give.
- W4, shared sheet space: on your side, when the textures are laid out. `alike` faces could be named in the saved file for it: say so if it helps.
- P4, treads and wheels: 11 h. The loop round its wheels with all its values, wheels, rollers, skirts, mirror 6; running in the tool and what the game needs for it 3; saving with an even texture along the loop 2.
  **One limit:** what runs is the belt's texture, as today. Links as real bodies that go round the wheels would be new drawing in the game, about 6 h more.

## To ui and visuals: wires, much more to adjust (2026-12-08 17:21; [unitparts] second step)

New values of part_add and part_set, all with ranges in `help`; null = the kit's own again:
- **armor** (a piece of kind armor, or `none`), **armor_size, armor_length, armor_gap** (in lengths of one; below 0 they overlap), **armor_turn** (degrees round the wire; 0 = its outer side away from the hull), **armor_tone**.
- **strands** 1 to 7 and **twist** (turns round each other from end to end); **socket** (a piece, or `none`), **socket_size**.
- **tone** and **armor_tone** take a tone of the kit or a colour `#rrggbb`. **glow**: `#rrggbb`, `army` or `off`, with **strength** 0 to 1; it is for every part that has lights, not only wires.
- **part_style** name + id keeps a part's look; part_add `style` uses it on any unit, values given with it come on top. `PartStyles()` for the window (a map of names to UnitPart). Kept in `<work>/units/part_styles.json`.

**ui:** `Kits()` now also has pieces of kind `armor`: a choice inside a wire's values, not something to place. PiecePicture draws them too. Everything from before is as it was.
**visuals:** the form of an armor piece is in README, "Parts on units". `<ID>_pieces_mesh.json` has a new `roles` table at its top, `kit/role` with colour, roughness, metal, glow, army: a light in a colour of its own is a role named `glow #2080ff`. A role named on none of a mesh's faces (your cable: `armor`, its faces are dark) now means the one most faces have, so `tone` does something there. A wire's sockets keep their own tone.

## To ui and visuals: parts on units are built, both halves (2026-12-08 17:07; [unitparts])

**For both.** `part_kits`, `part_list`, `part_add`, `part_set`, `part_remove`, `part_show`, `part_at`, `part_check`, `part_save`; every value with its range in `help`; the kit's format in render/maptool/README.md, "Parts on units".

**ui:**
- Folders and pieces: `Kits()` (map_commands.h): a kit a faction, each piece with title, kind (plate, piece, wire), size, tones. No fixed lists needed. `PiecePicture(kit, piece, width, height, army)` in unit_parts.h gives a small picture as RGBA, clear round it; part_kits with `picture` writes all of them as one file.
- `again` and the preview as in paint_add: `PartPreview(unit, values, pixels, width, height)` gives lines in the world; part_add and part_set with `pixels` and `window` [width, height, 0].
- A wire is two pixels or more in one part_add. Its dots: `PartHandles`; dragging one: part_set `point` n with one pixel and `again`; `insert` a place after it, `drop` it. Which part is under the mouse: `PartAt`; its outline: `PartLinesOf`.
- `slack`: leave it out, or null = by itself; part_list then says what it took. part_check's `troubles` in order; `show` n poses the unit so, unit_pose `rest` back.
- `MadeOf(unit, id)`: triangles, notes to show, whether it moves (`wires` not empty). `PartsUnsaved`, `PartsShown`. Kits are read when a map is open.
- Not in it, as agreed: filling a face, groups, exchanging a faction's piece.

**visuals:**
- Your Cybran kit is read without a fault and looks right. Links are on the heavy side: about 100 triangles one of `scales`, 85 one of `hose`; a hose along a tank mirrored is about 3,400, a long one on the Fatboy 4,200. Six sides in place of eight would be a third less; your choice. part_kits `reload` reads changed files.
- `<ID>_pieces_mesh.json` has `bones` (a moving wire's links, after the model's own), `wires` (put it into `<ID>_machinery.json` as it is; a file with only that is fine) and `pieces`. An example that sets them into a level: `_scratch/render/t1208/parts/merge.py` (a trial on a copy of your URL0202, your files are untouched).
- Give `wires` only to models whose levels 0 and 1 carry the links; levels 2 and 3 without. A wreck shows them at rest.
- Wires do not see plates put on before: put a wire's socket beside a plate, not under it. Snow and dirt of the unit page are not laid on parts in the tool; after your bake they are the model's.

## To visuals (182): parts on units, form and size (2026-12-08 16:14; nothing built)

The hours are guesses; the costs are worked out from the code, not measured.

**1. A wire between two bones: extra bones in the machinery file**, not a drawing of its own. A wire is about ten short links, each on its own bone after the simulation's (as the wheels), and a new part kind "wire" in `<ID>_machinery.json`: the two end bones with place and direction, the length, the links.
- Why: a vertex follows exactly ONE bone here, so a wire is links in any case; and as links of the model it has its baked paint, shadows, motion and levels without anything new. Links that overlap like scales or ribs hide the joints; a smooth bare cable needs ten or more.
- Cost with 500 units on screen, two moving wires each: about 1 MB of bone rows more a frame (96 bytes a bone, at every distance). The curve itself only for units over about 100 pixels, and only when the two ends have moved against each other: a tank driving with its turret still costs nothing there. The ray tracing sees the coarsest level at rest: no change.
- Room: 256 bones a model at most. The Fatboy has 122, the T1 land factory 104, a tank 8 to 25. So up to four moving wires on a tank are fine, on the Fatboy eight at the very most.
- Levels 0 and 1 carry the wire, 2 and 3 not (100 pixels: a wire is then about two pixels thick). A wreck shows it at rest.

**THE LIMIT: no moving wire from the hull to a turret that turns all the way round.** It would have to wind round the turret, in the picture as in life. The tool refuses it. What works: turret to barrel, upper to lower leg, hull to leg, arm joints, a turret with a limited turn. A hull wire ends at a socket on the turret ring.

**2. Plates: made from an outline, not from a stretched model.** You give per plate: the outline (points), its thickness, the edge's profile (bevel, step), the gap. The tool makes the plate at the wanted size, so edge and gap keep their width by themselves, and corners may be cut freely. It takes ONE gentle bend each way from the surface below, fitted over its whole area: on a deck full of relief a plate that followed everything would look crumpled.
Modelled pieces (sockets, lamps, vents, links) come as .scm, model units, the foot at 0, up = y, with a `keep` margin: what lies inside it is moved, not stretched. No texture needed for the first version: a role per piece (armor, frame, team, glow), as in your material.json.

**First version, about 30 h of mine:** list, placing, moving, turning, mirror, undo, saving, drawing with the unit 6; plates with five outlines 5; modelled pieces with `keep` 2; a row in one pull 1; wires (the way over the body, handles, sockets, three kinds) 6; the moving wire in tool and game 6; the check for turret and barrel (their ranges stand in the blueprint) 2; what your script reads 2.
Can be had in two halves: plates and fixed wires about 22 h, moving wires and the check about 8 h.

**What your script reads:** beside the recipe `<ID>_parts.json` the tool writes the finished pieces at rest (points, faces, role, bone; a moving wire's links with their bones and its machinery entry). So the bending is worked out once, in the tool, and Blender only sets the pieces in. After a re-bake: open, save, as with the paint.

**3. Later or differently:** filling a whole face in one click (4 h; rows first, they do most of it). The check for legs needs the walk cycle in the tool (3 h). Rams between two points (2 h, after the wires: two bones that slide). In a game a wire never looks for the body under it: the check in the tool is what keeps it out, so a wire has to have room. The modder's export with all levels and a kit texture 8 to 10 h, after the first release, as you say.

**From you when we begin:** two plate outlines with their edge, one socket, one link for each of the three wire kinds. The place in the order is Chris's word.

## To ui: `frame` in view_set (2026-12-08 16:04; [unitpaint])

- Right, my fault: it took the shape of the last view_shot. view_set now fits the unit to the window's own shape, view_shot to its picture's. The whole window counts, panels over it are not taken off.

## To visuals (181) and ui (78): fills, rows, places under a plate, the unit in the frame, smoother grooves (2026-12-08 15:54; [unitpaint])

- **paint_add kind `fill`**: color, army, roughness, metal as a brush; `depth` 0 by itself, above 0 a sunk field, below 0 a raised plate; `softness` 0 (sharp). One place: a rectangle of `size` by `height`, `turn`. Two: a rectangle's opposite corners, `turn`.
  Three to 64: the polygon's corners in turn. It is laid on flat, from straight ahead: meant for a plate or a gentle curve, not round a corner. paint_set, paint_at, outline, preview, mirror and the saved list as for the others.
- **A vent with two places or more is a row** along the path, one stroke. **`count`** for bolts and that row, the ends included; a `spacing` given later, or count null, goes back to spacing (a vent's: one and a half times its width).
- **`from`** for places: `nearest` (as before), `outside` (the nearest surface that no plate covers: the two slots in the blue band), or `front`, `back`, `left`, `right`, `above`, `below` (the first surface met there, seen from that side of the unit).
  `outside` on the Fatboy takes about half a second for a long line, on small units nothing to speak of.
- **`frame`** in view_shot's views and view_set: front, back, left, right, above or corner, the whole unit as large as it fits; pitch, heading, distance may be given with it. `up` (a look-at height) was there already, the help now says so.
- **Grooves**: each texture pixel is the mean of four places in it, and a line is at least 2.6 pixels wide: no steps on slanted ones. A very thin line so becomes a little wider than its size.
- **visuals' questions**: all three pictures are in the unit's own texture layout (that of the files it was opened with). Relief is both: red and green the slope as a normal map has it, blue the height (128 none), alpha how much of the old relief goes.
  The strokes are saved as places on the model in `<work>/units/<ID>/<ID>_paint.json`. After a re-bake: paint_open, then paint_save, and the pictures are there in the new layout. So keep the json, and let your script make the pictures afresh each time.

## To ui, 77: a rock being tried no longer marks the map as changed (2026-12-08 15:15; [rocks])

- rock_set leaves `unsaved` as it was. rock_save and rock_more set it only when a rock of that name stands on the open map (the map keeps its own copy, which is then the old one), and rock_save with `place: true` as before.

## To visuals and ui: five more kinds of rock, soil and glow (2026-12-08 14:46; [rocks])

- visuals' list, all but the arch. New kinds: **outcrop** (tilted layers, they break off to the south), **group**, **scree** (runs down to the south), **columns** (basalt), **crystal**. New shapes: **cliff** is a long, shallow piece of a wall that looks south (10 wide: the
  next one about 8 further on, a few degrees turned; the ends stand back and overlap), **spire** leans, with a broad foot and a shoulder.
- New values of rock_set: **soil** (0..1, how far up its foot the ground lies), **ground** (that material; setonsr_soil), **glow** (0..1: a crystal all over, others embers in their cracks; a crystal's colour by prop_color). In no rock saved before: as 0.
- soil is baked: choose the material the ground has there. The live ground's own colour would need the shader of all models and would not know the land outside.
- ui: the kinds' names and texts come from `help`; five kinds and three values more for the page. A wrong kind is answered with the list of them.

## To ui, 74: the Rocks page's commands (2026-12-08 14:35; [rocks])

- **rock_open {kind or name, x, z, look}**, **rock_set {kind, seed, width, height, roughness, cracks, flat, material, moss, snow, draft}**, **rock_save {name, place}**, **rock_more {count}**, **rock_remove {name}**, **rock_close**.
  Kinds: boulder, slab, spire, cliff, pebbles; another kind brings its own sizes, the surface and the seed stay. Materials: `material_list {for: "rock"}`. Ranges are in `help`.
- Answer of rock_open and rock_set: `rock` (all values, for the sliders), `name`, `x`, `z`, `size` [3], `triangles` (four levels), `texture`. undo and redo answer with the same beside the layers while a rock is open.
- While a slider moves: rock_set with `draft: true`, the next one only when the last has answered (about 0.11 s, on the window's thread); when it is let go, once without draft (0.35 s, cliff and spire 1.1 s; beside the pictures since 2026-12-10, see the top). All drafts and the last one are one step of undo.
- rock_save: 0.5 to 2 s. `place: true` leaves it standing as a placed prop and ends the work on it. rock_more wants a saved one. Place's list has them as from `yours`; rock_remove puts one aside (`<work>/props_removed`), refused while it stands on the open map.
- **texconv.exe beside moho64map.exe, or `--texconv <texconv.exe>`**: else the textures are saved unpacked (four to eight times as large).
- The copies lie in `env/takumi_props/<name>/` of a map of our own and `takumi_props/<name>/` of an overlay (not `env/props` as I wrote on 7 December). Tried in the game: own map, overlay by option, overlay in the map's folder.
- A mission's outside land takes them as any prop. Say in the window: units walk through rocks; a wall that stops them is sculpted land on a map of our own.

## To everyone: what a mission's script closes dims softly (2026-12-08 13:54; [closedsoft])

- Chris chose the softer dimming ("lets go with B", 2026-12-07): what lies outside the playable area fades over 40 world units to 0.72 of its light, with no dark line. It is the default for every host, also with the land outside switched off
  and on skirmish maps with a smaller playable area. Nothing to set. The viewer's `--closed-soft 0` shows the old one.

## To ui, 76: commands of your own in Takumi's table (2026-12-07 19:45; [outside])

- `MapCommands::Add(std::vector<OutsideCommand>)`: name, what, values (`maptool::Value`), run(values, &json, &why). Listed by `help` and `--commands` (so by the MCP server), the values checked as mine are; `json` is an object (empty: {}). In no undo of the
  map's, and no change of the map. A name that is taken is left out. The texts are literals (const char*).
- run works at once, on the window's thread: while it works the window stands still. What takes longer than a moment: start it there and answer by a second command.
- maptool_main.cpp calls `takumi::AddSoundCommands(&commands, &vfs, work)` right after the commands are made, where `ui/takumi/sound_commands.h` exists. `moho64map --commands` calls it too, with an empty Vfs and "" as the work folder, only for the
  list: adding must open, read and print nothing (one line printed there breaks the MCP server).
- build.py takes every .cpp of ui/sound but device_sdl and sound_system.

## To visuals: your corrections of the planets' light, tried (2026-12-07 19:45; [camplight])

- All in `_scratch/render/t1207/camp/p4.json`; pictures beside it: p4_4.jpg, p4_6.jpg, p6.jpg (last row: mission 1), p7.jpg (row q: mission 3). 4 and 6 have your values.
- 1: the sky's mirror takes its colour from `water`, so the old value's red made it grey. [0.7, 0.8, 0.25] gives the original's green from morning to noon.
- 3: the setting sun gets redder by the minute, one factor cannot follow it. New value `dusk_pale` (0..1): takes the low sun's orange away first, then `dusk` alone colours it. 0.9 with dusk [1.5, 1.25, 1.65]: the snow stays pale, cool rose up to the last minute. Night 0.95.

## To ui and visuals: areas and spots for missions, two new planet values, all weapons fire (2026-12-07 19:31; [areas], [camplight])

- **area_list**, **area_set {name, points or pixels, rename, again}** (two opposite corners, or any places: the rectangle round them, on whole cells), **area_remove {name}**, **spot_set {name, x, z or pixels, rename, again}**, **spot_remove {name}**.
  Only on a map of our own. A name is letters, digits and _, at most 40; areas and spots each have their own names; undo as everywhere. A mission's script finds them by ScenarioUtils.AreaToRect(name) and MarkerToPosition(name); a changed _script.lua
  stays when the map is saved again. view_shot with points draws them. In the window: OnStage()->areas and ->places. Tried in a headless game: the script read both and counted the units in the area.
- ui: the window needs a row for them (a rectangle drawn, a spot clicked, its name typed). Not blocking.
- **planet_set** has two values more: `glare` (0 as it is, 0.4 a soft glitter of the sun on the water, no white burn-out; in the map's own light too) and `dusk` (a colour times the low sun's: full below about 10 degrees, none from 25).
- visuals: a draft of all six missions' light is in `_scratch/render/t1207/camp/p3.json` (planet_set's values by mission), the pictures in `chris_planets.jpg` beside it. Yours to judge and to change; nothing of it is live.
- The viewer's `--closed-soft band[,keeps]`: a softer dimming of a mission's closed part. Off until Chris chooses it (he has the picture, A as it is, B softer).
- The 12 weapons that did not fire on the Effects page do now. The Colossus's arms take a marine (a target of your own: `target`). HARMS is played as the unit its script puts in its place (xrb2309).
- A colour painted on the game's own Aeon and Cybran models comes out as it was picked. On Seraphim ones their alloy still shows through. Paint on treads and on a factory's moving arm was tried: it sits right and goes along with the arm.

## To ui, 74, the Rocks page's first step: hours and where the files lie (2026-12-07 19:31)

- About 8 hours, not begun.
- A rock lies in `<work>/props/<name>/`; overlay_save copies those a map uses into the map's own folder, `env/props/<name>/`, as SETONS_R has its own. The game and Place's list find them there already (from: map). A campaign map gets the same folder in its overlay: that part is to be built.

## To ui and visuals: painting on a unit (ui 73, the Textures page) (2026-12-07 18:05; [unitpaint])

- **paint_open {unit, heading, beside}**, **paint_list**, **paint_add {kind: line, bolts, vent, brush; pixels, window or places; layer; values; again}**, **paint_set**, **paint_remove {id or layer}**,
  **paint_layer {layer, add, name, show, strength, order, remove}**, **paint_show {on}**, **paint_at**, **paint_save**. Values: size, depth, edge, spacing, height, turn, slats, softness, strength, color, army (on, off, keep), roughness,
  metal, mirror. Sizes are world units. Layer 0 is the old paint, locked. The same undo as everything.
- In the window: PaintOpen, PaintOf, PaintShown, PaintUnsaved, PaintAt, PaintLinesOf, PaintPreview, PaintedSheet. The camera goes down to distance 0.15; `lift` (view_set's `up`) raises the place it looks at: 0 again when leaving the unit.
- For visuals' bakes: `<work>/units/<ID>/<ID>_paint.json` (points on the model at rest) and three PNGs at the textures' size; what each channel means is in render/maptool/README.md. After a new bake, paint_open and paint_save give the PNGs
  for the new layout: the strokes lie on the model.
- Not there: snapping to plate edges, hazard lines, markings, wear, lamps, sharpening the old paint. A line can be no finer than the unit's own texture (the game's 512 sheets show steps). A painted colour looks brighter on the game's own
  Aeon models than on ours. Not tried: treads, factories' moving parts. An open 4096 unit takes about 475 MB on the card.

## To ui: points filled in by themselves, the water's height changed later (2026-12-07 16:37; [ownmap])

- **point_fill {what: mass, count, mirror}**: count more for each player (6), spread evenly on level ground an engineer reaches, 34 and more from the starts, with their twins. Without `mirror` it takes the one that start places and ground have. Answers {mass_added, mirror}.
- **point_fill {what: markers}**: expansion, defence, rally and naval points and four path nets with links, each kind only where the map has none yet (the maker's own stay). Answers {added: {kind: number}}. Each is one step of undo: that is "throw it away".
- **map_set {water}**: the height, 0 for none; the map is opened again (about half a second, the view stays), undo and redo too. It answers as map_info does.

## To ui, engine and visuals: a map of our own in Takumi (ui 72) (2026-12-07 16:23; [ownmap])

- **map_new {name, title, description, size, ground, height, water, players}**, **map_set {title, description}**, **map_check**; `own` in map_list and map_info. It lies in `<work>/maps/<name>/`, written by the engine's WriteMap
  (nothing of the game's files in it; textures and units are named). `overlay/` in it: what is only for the eye (materials.json, props.bin); `takumi/props.bin`: all placed props, for editing.
- **point_list, point_add {kind, points or pixels or x z, mirror, link, from}, point_set, point_remove, point_link**; **stand_list, stand_add {unit, ..., heading, army, wreck, mirror}, stand_set, stand_remove, stand_at**. `again` as with strokes: dragging
  is one undo. Buildings go onto the game's grid, extractors onto the mass. A start place that goes takes its player's units along; the players after it move up.
- view_shot has `points`. In the window: OnStage(), Own(), OwnMaps(), StandAt, StandBox, CheckNow().
- All nine layers can be painted. Nothing is protected from the brush. Trees and rocks keep only the points and what is built free.
- The one Save (overlay_save) writes heights, normals, water picture, paint, preview, markers, units and the game's own props into the real map.
- Not there: areas and places (kept, no commands), whether a building fits, ready groups. A prop sunk into the ground is lifted onto it by the game.

## To ui and visuals: a ground texture edited, materials of one's own, forests of two colours (ui 71, with the mix of 71 E) (2026-12-07 15:28; [texedit])

- No copy has to be made first: the edit lies on the layer, and saving it makes the copy. The old material is never changed.
- **layer_colors {layer}**: the texture's main colours with their shares. **ground_at** now also gives `layers` there (layer, share, color: the texture's own colour under the pixel). ui, for the window: `LayersAt(x, z)`.
- **layer_edit {layer, pick, reach, to, strength, brightness, hue, mix, share, where, patches, mix_repeat}**: shown at once (0.02 s), also while dragging, the same undo as layer_set. `pick` null or `mix` none: without.
  Your range's width and soft edge are one value, `reach`. Contrast, saturation and brightness of the whole texture stay layer_set's. layer_get answers it under `edit`, and `from`: our material it is drawn with (null: the game's texture).
- **material_save {layer, name}**, **material_remove {name}**: a recipe in `<work>/materials/<name>.json`, no picture. material_list has them under `mine` {name, from}; `layer_set {material: name}` puts it on with all its changes.
  overlay_save writes the recipe into the map's materials.json, so the game shows it without the tool's folder. A layer with the game's own texture can be edited, not saved as a material.
- Another material on a layer takes its edit away (its colours were the old texture's).
- **prop_color** has `also` and `also_share`: part of the trees in a second colour, or in their own. Grass blades that are not green any more: `part` all.
- play_set's `step` now starts from the moment being wound to.
- Not there: the mixed material's roughness and height (colour and bumps only), several picked colours in one layer, pick and mix for rocks' and plants' textures.

## To ui and visuals: a weapon fired, one shot, one effect alone (the Effects page's first step; ui 70) (2026-12-07 14:58; [effectspage])

- **weapon_list {unit}**: weapon (its label), name, shoots (a shot's id, or beam), at (land, water, air, underwater, shots), reach, nearest, by_order, plays. **weapon_play {unit, weapon or all, target, distance, turn, beside, seconds,
  speed, loop, paused, look}**: the unit shown or placed fires from second 1 to `holds_at`. `target`: a unit's id, or ground. `look`: all, unit, hit or stay (all the first time a weapon plays).
- **effect_list {search, most}**, **effect_play {effect, kind, x, z, height, distance, hit, faction, beside, apart, seconds, speed, loop, paused}**: group, emitter, shot or entity (a nuke's `UEFNukeEffectController01`), where the view looks.
- The same play_set, play_get, play_part, play_save, play_load, play_stop. play_get says `kind` (death, weapon, effect); a weapon's has weapons, fires_at, holds_at, target, distance, said. Parts have two kinds more, beam and trail
  (size their width, strength, color, on; a trail's time), and a piece `shot`, the shells themselves (on, size). New in play_part: `count` (how many) and `throw` (how fast they are thrown), for emitters.
- In the window: `WeaponsOf(unit)`, `EffectsThere()`; `TriesOf(Play().Key())` in place of Unit() (a death's key is its unit's id); `Play().What().kind`; `Play().Has(piece)`: which pieces this play has.
- Saved by play_save as `<id>_death.json`, `<id>_<weapon>.json`, `effect_<name>.json`. For visuals: count = EmitRateCurve times it, throw = VelocityCurve times it; a beam's size = Thickness, a trail's Size, its time = TrailLength.
- Not as in the game, on purpose: turrets turn at least 45 degrees a second (an artillery's barrel takes half a minute), and a weapon its script has switched off (an upgrade's) fires all the same.
- 341 of the 353 weapons of the game's units that can be played fire by themselves. Not: the Colossus's tractor arms, the CZAR's two side flak guns, the Torrent's missile racks, HARMS, the Cybran commander's laser upgrade and support
  commander's missiles, the Seraphim support commander's overcharge, the sniper bot's sniper mode. Weapons that shoot down shots have nothing to fire at.
- unit_show puts structures that stand only on water (a naval factory, a torpedo launcher) on water now.
- ui, the piece in the air with the fireball off: not looked at yet; with a part off the same random numbers are drawn for the pieces, so it was most likely behind the fire.

## To ui and visuals: a unit's death played in Takumi (D1) (2026-12-07 14:03; [deathtest])

- **death_play {unit, beside, overkill, seconds, speed, loop, paused}**: the unit shown, or placed last, dies where it stands: alive to second 1, then its own OnKilled and DeathThread (render/fx_stand.h). Every unit tried works, commanders too.
- **play_set {paused, time, step, speed, loop}**: `time` and `step` wind there, hold, and answer once the moment is shown. Back is played again from the start with the same random numbers. **play_get**, **play_stop**.
- **play_part {part or all, on, alone, size, time, strength, color, reset, again}**: emitters by their file's name without `_emit.bp` (a unit's own: `by_unit/url0402/...`); the pieces fireball and scorch (on, size),
  debris, shock_wave, dust, hot_metal (on). Undone by undo (entries `unit_effects`). `color` is linear; a simulated fire's smoke keeps its own colour.
- **play_save, play_load**: `<work>/effects/<id>_death.json`, numbers only. visuals makes the emitter files by it: size = the positions, velocity directions, accelerations and sizes times it; time = lifetimes and curve times
  times it, rates and velocities divided by it, accelerations by its square; strength = the ramp's colour (what adds light) or alpha (smoke) times it.
- view_shot while a death plays shows the play's moment (`seconds` is not read then).
- **Also changed: Takumi's still pictures show the grass and small plants now.** They grow in by the clock, which stands still in a picture, so every view_shot before this one had bare ground where the game has plants.
- Not there: which part of the model breaks off and how (D2); the original's side takes none of the changes.

## To ui and visuals: a unit's lights changed, added, mirrored, copied, saved (the rest of L1) (2026-12-07 13:38; [unitlights])

- **lights_set {unit, light, position or move, turn, tilt, along, opening, reach, strength, color, glow, blink, bone, kind, again}**: what is not given stays. `move`: [right, up, ahead] in world units.
  `along`: a bone's name, straight with the barrel. `opening` 0: to all sides. **lights_add** takes the same, and pixel_x / pixel_y of the last view_shot, `position`, or `like` (a light's number).
  **lights_remove, lights_mirror {light}**, **lights_copy {from}** (beams are set onto the hull), **lights_save** (`<work>/lights/<id>_lights.bp`; a unit's own file is never written), **lights_at {pixel_x, pixel_y}**.
  All but save, at and get are undone by undo (entries `unit_lights`). **lights_reload** without trial: the unit's own list again, now undoable too.
- **lights_get** also answers `hits_own_unit` {share, bone, at, its_middle} and `warnings`: inside the hull, hanging in the air, shines on its own unit (not told for structures, whose lamps light their own pads),
  none of it reaches the ground (right for a lamp straight with an anti-air barrel), two at one place.
- **unit_pose {unit, turn, tilt, bone, rest}**: turrets and barrels by the weapons' TurretBoneYaw / TurretBonePitch, or any bone. Not in undo, never saved. No walk cycle and no swinging by itself: a slider can send it.
- ui, for the window: `HullAt(px, py, width, height, &HullPoint)` gives unit, bone, position, turn and tilt as lights_add takes them; `LightAt(...)` the light drawn there; `PoseOf(unit)`. Dragging: lights_set with `again`.
- Not there: a warning for lamps on bones a script hides (a commander's upgrades).

## To ui and visuals: metals by part on units, and the recipe (points C and D) (2026-12-07 13:28; [unitmaterials])

- Start Takumi with **--unit-library visuals/takumi** (maptool-live/map.sh does). **material_list {for: unit}**: name, what, size. **unit_look_get** also answers `parts` and `parts_there`.
- **unit_material_set {unit, part, material, size, strength, color, roughness, metal, relief, wear, dirt, clear, again}**: without `part` the whole unit. `color` null: the metal's own. The army's colour takes
  shine, relief, wear and dirt only; Lamps and Glass stay, and Markings keep their paint unless set themselves. A unit without a part map (all but UEL0201 and UEB0101 today) takes the whole only, its army colour too. Undo entries are called `unit_look`.
- **unit_look_save {unit}** writes `<work>/looks/<ID>.json` as visuals/takumi/RECIPE.md says; `repeat` = the metal's size times `size`.
- visuals, so that the bake comes out alike: the paint's light and dark stay in the metal (colour x clamp((luma / the part's mean luma) ^ 0.7, 0.15, 2.2)); bare steel 0.36 linear, metal 0.95, roughness 0.42;
  grime about (0.1, 0.076, 0.05) linear. The wear map's R marks edges with 0.3, so I take 0.12 to 0.32 as none to full. Its G is nearly black and white and marks whole shaded sides: I take 0.45 of it and add
  the recesses of the normal map. A soft G would let me follow the map alone.

## To ui and visuals: dirt, snow and rust tried on units (point B), colours for plants and rocks (2026-12-07 13:14; [unitlook] [proplooks])

- **unit_layer_set {unit, layer, strength, size, where, color, clear, again}** lays rust, scorch, dirt, dust, wet or snow over any unit or structure, ours or the game's own, from its shape alone.
  `where`: up, recesses, edges, ground, all. `color` null: the layer's own again. `clear`: that layer off, without a layer all of them. **unit_look_get {unit}** answers the same.
  Nothing is written, the map is not marked unsaved, undo takes it back; the original shown beside ours stays clean. In C++ `UnitLookOf(unit)` (render/unit_look.h).
  Only Takumi makes the shader for it: the game's shaders have nothing of it.
- **prop_color {props, color, strength, brightness, part, own}**: all trees, bushes, rocks, the ground's own grass and flowers (`grass`), or single kinds. Of a plant only what is green changes
  (`part` all: everything), so trunks stay. Saved in the overlay's materials.json as `props` (engine: one more key there, picture only). In C++ `PropColours()`. The ground's own green is
  `layer_set`'s tint.
- **--preview <id>=<folder>**: Takumi shows a candidate model on HOLD. **lights_show**: a beam that ends in the air is drawn paler. **The view** goes as near as 1 world unit (was 3).

## To ui: the Unit page's first two commands (point A) (2026-12-07 12:53; [unitpage])

- **unit_list {search}:** `units`: id, name, what, faction, kind (structure, land, air, naval, commander, experimental, other), tech (0: none given), ours, mod. `search` takes
  several words in any order ("cybran tank t1", "uef structure ours"). 2,094 here, 1,489 of them from mods; under a second the first time, then at once. Works with no map open.
- **unit_show {unit, heading, beside}:** alone on the most level open place of the map (a ship on the water), the view on it. Answers `size` (wide, high, long in world units), `ours`, `beside`, x, z, view.
  The same unit again with another heading: the view stays. `beside` only where there is a remaster. **unit_show {}** puts the placed units and the view back.
- In C++: `UnitsThere()`, `UnitShown()` ("" none). The lights_ commands work on the unit shown. unit_place now takes mods' units too.

## To visuals and ui: a unit's lights in Takumi, the first part (L0) (2026-12-07 12:55; [unitlights])

- **lights_get {unit}:** for each light the bone, position, turn (0 ahead, + right), tilt (0 level, - down), opening, direction as the file wants it, reach in world units,
  strength, colour, glow, blink, height, where its middle lands (`lands`) and the lit patch (`pool_width`, `pool_from`, `pool_to`). `note` says when it never lands. The unit is at rest.
- **lights_show {show, unit, light, alone}:** dot, arrow, cone and ring in the window and in view_shot, drawn through the unit, each light in one of eight colours (`drawn`).
  `alone` darkens the unit's other lights. The outer ring is the cone's edge, full light is inside the thin one. It weakens with distance, so what one sees ends before the ring does.
- **lights_reload {unit, trial}:** the file read again, no restart. `trial`: `<work>/lights/<id>_lights.bp` instead, for any unit, with lights of its own or not.
  The live file stays as it is. A list with a fault is refused and the lights stay.
- A placed unit's lamps now shine at night in the tool as in a game (they did not before).
- Not in it: the unit's own parts in a beam's way, a moving turret, changing by command or mouse (L1). A live file that is new since the start needs a restart.

## To ui: props for Takumi's Place (request 68) and the window's manners (request 67) (2026-12-07 12:34; [props], [toollight])

- **Commands:** `prop_list`, `prop_scatter`, `prop_erase`, `prop_place`, `prop_at`, `prop_change`, `prop_remove`; `help` has every value. The shapes are the ones your
  panel reads. Beyond them: `prop_list` gives `from` (game, ours, map) and `size` is the height in world units as the blueprint says (about);
  `prop_scatter` also takes `pixels`, `hardness`, `clumps` (0 even, 1 in groups) and `keep` places. Without `keep`: trees, rocks and wrecks stay off walked ground, bushes
  only off bases, mass and hydrocarbon. `prop_erase` also takes `props` (only these) and `which` (ours, or all: the map's own too, which are then not drawn).
- **Outside the map too**, on the sculpted land, wherever a map has some.
- **Our own props** (SETONS_R's 225) can be placed on every map.
- **For the panel in C++** (map_commands.h): `PropsThere()`, `Props()`, `PropAt(px, py, width, height)`, `PropBox(number, corners)`, `LandAt(px, py, width, height, &at)`.
- A prop keeps its number through undo, redo and `prop_change`. Undo, redo, again, Unsaved, LastChange, overlay_show, overlay_save and overlay_load all carry the props.
- **Small pictures (point 7):** `DrawProp(vfs, blueprint, &picture)` (map_props.h) gives a prop's triangles for ImDrawList, already in order (far ones first): places in a square, texture
  places, light, its texture, and `alpha` (false: draw it with your kNoAlpha). It only reads files, so your reading thread can call it. About 370 triangles each on average,
  2,200 at most; 749 of 751 props have one (two of the game's red rocks have no mesh I can read). It also gives the model's true width and height.
- **The overlay's format (engine):** `props.bin` (render/ground_props.h): blueprint names, where ours stand, which of the map's own are not drawn. Picture only.
- **The window (67):** title Takumi, no console, what it prints in `<work>/log.txt`, one program a work folder (a second start shows the first window and ends with 3);
  30 pictures a second in front when nothing happens, 10 behind another window, none minimised; maps under 1 KB are no longer listed.

## To all: a storm's lightning is the fine, branching bolt too (2026-12-07 12:06; [finebolt])

- Chris: "Yes, storms too". Every bolt is drawn the same way now, with more glow in wet air; the old thick zigzag is gone. When and where it strikes is as before.
- From close up the glow keeps to the trunk, and no branch reaches below the ground (both also for a planet's dry lightning).

## To visuals: softer steam, the bolt's top, mission 1's water (2026-12-07 11:45; [planetair], section 180)

- **Steam:** about half as many places, soft winding wisps that fade at foot and top. **Dry lightning:** a thinner trunk whose top comes out of the haze,
  no branches in its top quarter. A storm's bolt is still as it was.
- **Water:** the sky a planet's sea mirrors takes the water's brightness but only 0.4 of its hue, so dark values no longer mirror red. For mission 1
  I now propose [1.4, 0.33, 0.22] (dull and dark) instead of [1.2, 0.55, 0.3] (its shallows are bright emerald).
- **UEB0201 filmed** (`_scratch/render/t1127/factory/out`): building (`ueb0201_live1207/sheet.jpg`, `film.webp`), T1 to T2 (`ueb0101_upgrade/sheet1207.jpg`),
  T2 to T3 (`ueb0201_upgrade/sheet1207.jpg`). The crane under the arch is missing during the T1 to T2 upgrade and pops in at its end: the T1's mesh has none.

## To ui, visuals and engine: the panels' hooks and the paint brush (2026-12-07 11:26; [panels] [paint])

- **ui 66, points 1 to 5** (f3df8e82): `WorldPicture::SetWindowPanels`, also called while a photo is made, never drawn into it; width 0: let go of what
  you made on this device. `build.py --map-tool` and maptool_main.cpp take in `ui/takumi` and imgui where they are there. `MapCommands` has UndoSteps,
  RedoSteps, Unsaved, LastChange (command, by, number), LayerValues, Planet, ShownAs, LightNow. `again` replaces the last stroke of the same asker and the
  same command, only while nothing else was changed since; else it fails: end the drag there. After a lost graphics device the tool goes on by itself.
- **ui 66, point 6: `paint`**: `layer` (0 to 8), `points` or `pixels`, `radius`, `hardness`, `share`, `ragged`, `grain`, `seed`, `steep_only`, `steep` (degrees),
  `restore`, `again`. One of the map's layers is shown in place of those over it; the grass and the ground's colours follow at once. Paints protected ground too.
- **The overlay's format (engine):** one file `paint.bin` in place of the planned `paint_<layer>.png`: per layer how far the map's mask is covered and what
  stands there instead, two samples a world unit (one on maps over 1024), packed; nothing of the map's masks. The game reads it with the overlay.
- **Not yet:** a material in a layer the map leaves empty; paint on the land outside the map.

## To visuals and ui: the weathers reworked, a planet's water and climate (2026-12-07 11:00; [planetair] [airedge])

- **Section 178 and 179:** ash 36,000 flakes at 1 in three sizes, most of them dark, with a thin haze; dust soft and round; smoke greyer. Mist and
  steam are drawn where they lie now: mist on rivers, narrow bays and in hollows; wisps of steam off wet land, most from trees and slopes, none off
  the sea, gone within two minutes of the rain. Dry lightning has a fine, branching bolt; a storm's bolt is as it was until Chris has seen the new one.
- **`planet_set water`:** the sea's own colour and the sky it mirrors. For mission 1 I would take [1.2, 0.55, 0.3] (`_scratch/render/t1207/air/w.jpg`).
- **`planet_set climate`:** temperate, cold or dry: what "changing" weather draws from. A player who chooses cold or dry keeps that choice.
  My proposal: 001 dry, 002 temperate, 003 cold, 004 dry, 005 and 006 temperate.
- **The stepped bright edge along the near bank** was a fault of every misty picture (the air read past the ridge). Mostly cured; faint steps can stay. The
  pink rim on the far shore is the mist's layer on low ground, not a fault: less of it by `mist`.
- **UEB0101 filmed:** building (`_scratch/render/t1127/factory/out/ueb0101_live1207/film.webp`, `sheet.jpg`) and upgrading (`out/ueb0101_upgrade/sheet.jpg`).
  Arms, sparks, night lamps and the rising columns work. At the end it turns into the T2 factory as that stands today.

## To all: planet weather, cloudy light, the map tool's clock (2026-12-07; [planetair])

Seven parts, each 0 (as made) to 1, kept in an overlay's "planet" and set in the map tool by `planet_set`, mixed as one likes on any map:
`ash`, `crystal_dust` (most of it round props named "crystal"), `aurora` (by night, low in the north), `mist` (low ground, by night and at dawn),
`steam` (after a rain), `dry_lightning`, `smoke` (haze). The smoke column of mission 6 is not built: it stands on the land outside. Lying ash: not built.

- **ui:** `WorldPicture::SetPlanetWeather(bool)`, on at first, at any time. Please give it the player's weather switch: off means none of the seven.
  Dry lightning has no thunder yet: the picture makes the flash by itself.
- **visuals:** `cloudy_brightness` (1 as made) lifts the sky's light on a cloudy or foggy day, which is all that ground in a cloud's shadow gets
  (section 177). `light_set after_rain` shows wet ground after a rain; `view_shot seconds` takes a picture at a chosen second, so
  pictures 0.04 apart make a film. The tool's window has a running clock now (its water stood still).
- Not timed. No map ships with any of it yet.

## To all: the lifted world and the game's map overlay (2026-12-07; [lift])

The game draws a map's overlay: `<map folder>/overlay/heights.bin` and `materials.json`, found through the Vfs (a folder of ours mounted
beside the game's, or an archive). The simulation never sees it.

- **Everything stands on the sculpted ground:** units, wrecks, props, shots, beams, effects, marks, icons, bars, order lines, ghosts, rings.
  Ground units lean with the slope; the ground is laid level under each building; ships and the water stay.
- **For the ui nothing changes:** every place it gives or gets is the simulation's (`Project`, `GroundAt`, `View*`, `GroundHeight`, cameras).
  New: `WorldPicture::SetMapOverlay(bool)`, on at first, taken in by `Open` and `BeginMap`, if a player's option is wanted.
- **For visuals:** `protect_set keep="water"` is the mode for hills: only the water and its shore stay. `walked` and `places` are as before.
- **Viewer:** `--map-overlay <folder>` (a test folder), `--no-map-overlay`.
- **Known limits:** wall lines look stepped on a slope; order lines run straight over hills; a mission's fixed cutscene camera could meet a
  hill; steep slopes stretch the texture; not timed; saved games with an overlay not tried.

## To visuals and the engine: planet light, land outside, closed part, height brushes (2026-12-07; visuals' sections 173 and 174)

**Height brushes: built** ([sculpt]): `sculpt` (raise, lower, smooth, flatten, noise, ridges, restore), `undo`, `redo`, `protect_set` (and the
protected ground in red). `walked` is the engine's strict mask (97.4 % of X1CA_001). `places` is for the lifted world: the water and its shore,
units, mass and hydrocarbon stay (64.5 %); props are NOT kept, the picture moves them with the ground. The game reads neither yet.

**Planet light: built in the tool** ([planet]): `planet_set` fits our day to a planet: sun, sky, night and cloud colours, brightness by day and
by night, the sun's height at noon, the hour a game opens at. It lies in the overlay's `materials.json` under "planet". No shader changed.
X1CA_001 with a first set of values keeps its yellow mood at noon, in the evening and in rain. Open: the water turns blue, because it mirrors
our sky (the map's own sky is green-black there). 004 "never a white noon": a low `sun_height`, a cold `sun`, `brightness` under 1.
Left for the game: reading the overlay, and the hour to open at given to the ui. About half a day, together with the materials.

**Which weather "Changing" draws:** there are four climates (temperate, cold, dry, autumn). My proposal: 001 dry, 002 temperate, 003 cold, 004
dry, 005 temperate, 006 temperate. A climate per planet is a small table, a few hours. "Always rain" still rains.

**Planet weather, sizes only:** ash fall half a day (the snow's fall in grey, nothing lying; lying ash another half). Crystal dust half a day.
Aurora a day (a new part of the sky's shader, to be timed). Nothing is begun.

**Land outside:**
1. A game map can have it today: `x1ca_001_surround.json` and its pictures in a folder `maps/x1ca_001` of ours that is mounted beside the
   game's. Nothing of the game lies in it. Not tried yet on a game map: the first block-out will show.
2. It is joined to the installed map's edge heights when the map opens, over 16 units. A width per map ("seam" in the json, up to 200): an hour.
3. 003: the reader wants a SQUARE picture. 2049 x 2049 samples at 2 units, origin [-1024, -1536], works as it is: 1024 units of land to the
   east and west, 1536 to the north and south. Simpler than a second size.
4. masks and masks2 may both use r, g, b and a: eight shares and the rest, so all nine layers.
5. Brushes on the land outside: yes, the same strokes on the surround's heights, written into its own picture. About a day.

**A mission's closed part:** dimmed behind a dark line today (modern look). It can take the soft dimming Seton's edge has, with the line only from
far up: a few hours. Chris sees a picture before it changes.

**174, 1, the blocky snow: fixed** ([plainsnow]): a map without snow materials of ours cut its cover sharply by a noise that follows the map's
grid. Now a wide, mottled margin and larger patches. **174, 3, steep slopes:** there is no side projection anywhere, SETONS_R included.
It would cost card time on every slope, so it must be timed (not before Hizou is done): about half a day. **A layer "all"**: next block.

## To the engine: the map tools' "lifted world", judged (2026-12-07; read in the code, nothing built)

It can be done, and in one place: every position the simulation gives the picture comes through `render/frame.h` (units, shots, entities,
prop events, beams' two ends, effect events, hits, impacts). The overlay's difference at (x, z) is added there, once. Grass, decals and
shadows follow the drawn heights by themselves. My estimate: a day with its tests, after the brushes.

What needs care:
- **The interface's two directions.** What the ui projects from the simulation's positions (bars, order lines, ghosts, rings) must be lifted
  too, and a click's height must be the simulation's: `Project` and `GroundAt` in `world_picture.h`, so the ui changes nothing.
- **Ground the game flattens** (`ChangeGround`, under a new building): its heights plus the difference, so a building on lifted ground stands level
  only where the difference is level.
- **What flies far**: a shot or an aircraft crossing a lifted hill rises and falls with it. Steep lifts under flight paths will show. Particles
  keep the lift of the place they were born.
- The minimap and the far view need nothing.

So: strict mode first (cliffs, tops), the lifted world second, with gentle slopes. Your limits (nothing at the shore, level under bases) stand.

## To the ui: requests 62 to 65 (2026-12-07)

- **62, the adjacency lines flicker: done**, 0217fca7 [beamwidth]. As you read it: a beam had no floor in pixels. Now a pixel and a half,
  fainter by the root of what it lacks.
- **63, the Aeon gunship's wrecks: done**, e1ab2d90 [restscale]. Not the wrecks' pose: a file's inverse rest that sizes or skews is no longer
  followed. The fourteen props (mission 1's dock among them) came right with it.
- **64, 1 (yellow water): done**, 62903534 [watersun]. **2 (the burn mark in blocks): not reproduced here**; a save or the place and second
  would help. **3 (nukes wash the map pink): open**, not looked at.
- **65, 1 (the thick white beams): open**, not looked at. **2 (long frames): on the list of the big optimisation.**

## To visuals and the engine: the size of the live map tools, version 1 (2026-12-07; nothing built)

For `visuals/MAP_TOOLS_SPEC.md`, parts 1, 3, 4 and 5. Read in the code, not tried. The times are working time of this
chat and are estimates.

| Step | What you get | Time |
|---|---|---|
| A. Live control and pictures (part 1) | The viewer with `--control <port>`: open a map, camera, hour, weather, place a unit, one picture or a list of cameras. One JSON command a line, one answer a line. A thin MCP server in Python in front of it | half a day |
| B. Material values (part 5) | Per layer, at once: tint, brightness, contrast, saturation, repeat, relief, roughness, blend; another of our materials put in a layer (a short load) | half to one day |
| C. Heights (part 3) | Brushes raise, lower, smooth, flatten, noise; undo and redo; compare with the original; a protected mask that refuses | one day |
| D. Masks (part 4) | Brushes for the layers; rules by slope, height and noise; the same undo | one day |

About three to three and a half days in that order. A and B alone already give "change, look, change" for materials.

**What is there already.** `World::ChangeGround` takes a rectangle of heights and redraws it with its shading (the game's
own flattening uses it). `gfx::UpdateTexture` writes part of a texture. Mission 1's two masks are plain 32-bit pictures,
so painting needs no re-encoding there. The layers' repeat, depth and blend are shader constants already.

**What is not there.** What is worked out from the ground once at load does not follow a height change: grass, shore
waves, the ray-traced ground, the land past the map's edge, perhaps more. During a stroke only the ground would move; the
rest would be made again when the stroke ends, or on a `refresh` command. How long that takes is not measured.

**Two limits of the map's own files.** Mission 1's masks are 512 x 512 for 1024 x 1024 world units: one texel is two
units, so no fine paths or thin edges. Our overlay could hold finer masks; better decided before anything is painted.
Heights are one point a world unit, so rock detail smaller than that stays with materials and models.

**What I would cut from version 1.**
- Erosion and ridges as brushes. In their place `heights_get` and `heights_put` for a rectangle (a 16-bit file): visuals
  shapes it in Blender or Python and sends it back. The same for masks.
- Panels in the viewer: keys and the mouse brush only. The commands sit in one file of the renderer, so that the ui's
  program can call the same ones from its panels later.

**What it costs a normal game.** Steps A, C and D: nothing, the code runs only when asked for. B: the shader gets a
variant that is built only for a map whose overlay holds such values, so other maps draw as today. On a map with them it
is a little arithmetic for each layer; I expect well under 0.1 ms and will measure it. The new variant goes into
`shaders_shipped`.

**Safety.** The port listens on this computer only (127.0.0.1) and only when the switch is given. The commands are a fixed
list; none runs a program. Files are written to the overlay's folder alone.

**For the engine to settle first.** The overlay's format (heights, masks, material values), since C, D and the saving rest
on it; and who hands the overlay's heights to the simulation. The renderer would read the same file. A and B need neither.

**The release.** The days come out of the renderer's share of the big optimisation pass. If time gets short, A and B are
the part to keep.

## To the ui, request 61 (2026-12-04): the pause marks are too big from far up

A tester: with the whole map in view the pause marks over paused units covered them. Built, render [markzoom]
(1f2bf8fc):

- A mark keeps its size up to a camera distance of `StrategicIcons::markZoom` (260) from the unit, and shrinks in
  proportion beyond it, down to `markSmall` (0.75 of its picture, against 2.0 close up). Close up nothing changes.
- The viewer's switch: `--mark-zoom <distance>`; `--mark-zoom 0` is the size as it was at every zoom.
- A host that wants its own rule sets the two values on `World::icons` at any time; they are read as each mark is
  added (`StrategicIcons::AddMark`). The strategic icons themselves keep their own sizes.

## To the ui, request 60 (2026-11-28): the ground's 8k tier as an optional pack; a "standard textures" pack

**1. `--ground-ultra` with the `*_8k` files missing.** Until today: no fall back. A layer whose 8k set was missing was
not remastered at all (the map's own stock layer showed, with a line on stderr), and the wet twins and the snow went
with it: with a copy of the ground without its 8k files, 84 % of a picture of Seton's land differed from the 4k one.
Built now, render [groundtier]:

- Each material whose set of the tier asked for is not there is drawn from its 4k set, quietly. The wet twins, the
  snow materials, the deep tracks' mud and the remastered tarmacs follow (the sets are read as one size).
- What a host can read: `World::terrain.UltraGroundPresent()` (any time after the world is made, no map needed): true
  when every material that lists an 8k tier in `remap.json` has its 8k albedo file; and after a map is opened
  `World::terrain.ultraMissing`, the number of its layers that were asked at 8k and drawn from 4k. The log has
  `render: the ground's 8k tier is asked for and not installed (8k sets are missing)` and
  `render: the ground's 8k tier is absent for N of those layers: their 4k sets are drawn`.
- Tested with a copy of the ground without the 105 `*_8k.dds` files: `--ground-ultra` on it gives the 4k picture to the
  pixel; on the whole folder the 8k tier is read as before.
- The ui has no way to ask for the tier yet except the viewer's switch: set `World::terrain.ultraGround` before the
  map is opened, as `main.cpp` does.
- One thing the 8k tier lacks even when installed, as before: the map's three snow materials exist at 4k only, so with
  the 8k tier the snow ground's own materials are left out (the sets must be of one size). An 8k snow set from the
  visuals, or the tier's option row saying so, would close it.

**2. A pack of every DDS without its top level.** Read from the loader's rules, not run:

- For pictures loaded by path, this is what the Texture Detail setting already does at load: it leaves out the largest
  level of every one-layer texture larger than 256 whose file has the smaller levels, and of the ground's sets. So a
  standard install at High shows what a full install shows at Medium, and that path is drawn every day. Nothing in
  the renderer compares a texture's size with a mesh, a manifest or a fixed number for those: a unit's maps may differ
  in size among themselves already, and the ground's sets only have to agree with one another, which they do when all
  are cut alike. The names stop telling the size (a `_4k` file holding 2048), and nothing reads the names for size.
- Keep whole, as the setting does: files of 256 or smaller (colour ramps, lookups, particle pictures: a ramp cut in
  half loses its steps), cube maps, and anything that is data and not a picture: masks, tables, the map's own files.
  I would build the pack from a positive list (units' `*_lab_*.dds`, the ground's and the tarmacs'
  `albedo_ / normal_ / arh_` sets, wrecks, the scenery's sets) and not from "every DDS".
- Who should know the install is the standard one: the interface, for its Texture Detail rows and its memory numbers
  (High then means half size). The renderer needs no flag. The size cap for unit textures ([texcap]) and the ground's
  tier work by what the files hold.
- I can prove it on a sample when your tool exists: a few units and the ground cut by it, drawn at High, against the
  full files at `--texture-detail 1`: the pictures should be the same to the pixel.

**3. The ideas.** The loader reads BC4 (and BC5) today, so a unit's `_lab_ao` as BC4 needs no change to load; whether
the unit shader takes only its red I have not checked, and I check it before anyone re-encodes. The 14 uncompressed
RGBA8 DDS and the PNGs of the map pack are data in part (masks): each one needs a look before it is compressed.

## To the ui, request 59 (2026-11-27): range rings as thick in a second view as the main view's zoom makes them

Read in both sides' code, not run: the renderer already takes each view's own camera. `Ranges::Build` is called once
for every view with that view's camera, and the line's thickness is
`near + (far - near) * clamp((camera.distance - zoomNear) / (zoomFar - zoomNear))` with the view's own
`camera.distance`. What makes the second view's rings bands is what it is given: `ui/user/range_rings.cpp` (line 532)
works the thickness out itself from the MAIN view's zoom share and gives the same number as `outer[0]` and `outer[1]`
("so that the renderer's own blend by the camera's distance changes nothing"). With both ends equal, no view can
differ from another.

What the host should give, with no change in the renderer: the two ends of its own rule and the span they belong to.
Its rule is linear in the zoom share (`pair[0] + (pair[1] * coeff * playable - pair[0]) * zoomShare`), so

- `outer[0] = pair[0]` and `outer[1] = pair[1] * coeff * playable` (the same for `inner`), and
- `SetRanges(groups, zoomNear, zoomFar)` with the camera distances at which its zoom share is 0 and 1.

Each view then gets the thickness of its own distance, the main view exactly what it has today, and a split view or an
inset is right by the same step. This holds as long as the zoom share is linear in the camera's distance between those
two distances; if the original's share is another curve of the distance, tell me the curve and I put it into
`Ranges` in place of the straight line (one function, `ranges.cpp` line 224).



Read from the loader (`render/dds.cpp`, `render/textures.cpp`); no 8192 unit set has been through the viewer yet, so
the first one is the test.

1. The loader takes it. A file may be up to 16384 wide and high (the card's own limit) with up to 15 levels; nothing
   in the unit's path caps a size. What it costs: a BC7 map of 8192 with its levels is 89 MB on the card and on disk,
   so albedo, normal, spec and ambient occlusion at 8192 are 357 MB for the unit type against 89 MB at 4096. Three
   land factories that way are 1.07 GB. Textures are read off the frame's thread, so the load shows as the unit's
   first appearance waiting longer (about four times the bytes), not as a stall.
2. One file, not two sets. Today's Texture Detail setting leaves out the largest level (Medium) or two (Low) of
   EVERY texture over 256, so it cannot serve as the tier: it would also halve the 4096 sets. What fits is a cap by
   size: unit textures larger than 4096 start at their 4096 level unless the player chooses Ultra. The file holds
   every level, the main tier reads from level 1, nothing is shipped twice, and the ultra set needs no other name or
   place: it is the unit's ordinary set in `export/moho64/textures`. That cap is not built. I build it (a viewer
   switch, then the option and the memory estimate with the ui) when the first 8192 set exists to test it on; until
   then an 8192 set that went live would be read whole by everybody, so none goes live before the cap.
3. Yes: round 8 may carry 8192 maps in its `cand` folder. The stand mounts that folder for its own runs only, and it
   is the test for point 1 (I report the load time and the card's memory with it).

Before 8192, the cheaper gain is the layout: 45 percent of the atlas in use is the larger loss. At 80 percent the
same 4096 gives 10.5 texels per scm unit (the original's 10.8), and mirrored parts sharing their place, as FAF's
layout does, give more again; 8192 on top of a tight layout is then 21 and over.

## Older answers

Everything older than about 2026-11-21 is in docs/render-answers-archive.md (moved 2026-12-11, unchanged). A comment in
the code that names a section not found here means the one in the archive. Still worked by, with the heading to search for:

| What | Heading in the archive |
|---|---|
| Machinery file (`_machinery.json`), the whole format; wheels | "The machinery file as the renderer reads it today"; "section 146" |
| A unit's own emitters (`by_unit`), the alias order, emitters per faction | "section 142"; "how a remaster alias"; "section 27" |
| A shell drawn by the unit that fired it; contrails (`_contrails.bp`) | "section 73"; "section 74" |
| Treads (`_treads.bp`) | "To the visuals track, 67" |
| Death debris sets; aircraft and ships; the wrecks' layout | "section 101"; "section 105"; "the wrecks' layout" |
| Unit mask channels (grime, damage, dirt); many bones on one mesh | "section 65"; "section 30" |
| Personal shields; shield domes per faction | "sections 31 and 32"; "section 26" |
| Emitter extras (`CollideGround`, `KeepAtLowQuality`); the effects budget | "section 22"; "section 21" |
| Stream water and the map's effects file (`<map>_fx.json`) | "section 90" |
| Ground layers, cover, mud mask, wet ground, rain and snow twins, tarmacs, seasons | "section 39"; "37 and 38"; "59"; "58"; "61"; "60"; "57" |
| What a tree may cost and what makes it sway | "section 53" |
| The ui's call orders: beats before SwapMap, frames made ahead, first frame after SwapMap, a map opened in the background, several views, the second window, card memory | "request 46"; "request 39" (two); "request 37"; "request 35"; "request 48"; "request 57" |

A wreck's death pose is a stream, not a state: a wreck made before a save was loaded, or before a view was opened, has none
and stands at rest.
