// (map_commands.h)
#include "map_commands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <utility>

#include "../bp_reader.h"
#include "../remasters.h"
#include "../world.h"
#include "core/vfs.h"
#include "map_textures.h"
#include "picture_file.h"
#include "sim/terrain.h"
#include "unit_marks.h"
#include "unit_seams.h"

namespace maptool {

using render::JsonValue;

namespace {

constexpr float kDegree = 3.14159265f / 180.0f;

struct Command {
  const char* name;
  const char* what;
  std::vector<Value> values;
};

// [unitpaint] Very close up nothing near is cut away.
float NearFor(float distance) { return std::min(0.25f, distance * 0.15f); }

const std::vector<Value>& CameraValues() {
  static const std::vector<Value> values = {
      {"x", "number", false, -4096, 8192, "the place looked at, west to east, world units (0: the map's west edge)"},
      {"z", "number", false, -4096, 8192, "the place looked at, north to south, world units (0: the map's north edge)"},
      {"distance", "number", false, 0.15, 6000, "from the eye to that place, world units (0.5 a plate of a tank, 2 a tank, 40 close to units, 150 a base, 1100 a whole map of 1024)"},
      {"pitch", "number", false, 2, 90, "degrees above the horizon: 90 straight down, 55 a slant, 15 along the ground"},
      {"heading", "number", false, -360, 360, "degrees: 0 looks north (north is up), 90 looks west, 180 south, 270 east"},
      {"up", "number", false, 0, 200, "how far above the ground that place is, to look at a part of a unit (0)"},
      {"frame", "text", false, 0, 0, "instead of x, z and up: the whole unit shown (unit_show, paint_open), as large as fits, from its front, back, left, right, above or corner; pitch, heading and distance may still be given"},
  };
  return values;
}

const std::vector<Command>& Commands() {
  static const std::vector<Command> commands = {
      {"help", "Every command with its values.", {}},
      {"status", "What the tool shows: the map, the view, the light, the looks, the time the card takes for a frame.", {}},
      {"map_list", "The maps there are, by name; own: those made here (map_new).", {{"search", "text", false, 0, 0, "only names that contain this"}}},
      {"map_open",
       "Opens a map and shows the whole of it. Answers when it is shown (some seconds). Says no while the map shown has changes that are not saved, unless discard.",
       {{"map", "text", true, 0, 0, "its name as map_list gives it, such as X1CA_001"},
        {"discard", "yesno", false, 0, 0, "yes: what is not saved of the map shown (and a rock being made) may be lost (no: the command says no while there is some)"}}},
      // [ownmap]
      {"map_new",
       "Makes a map of your own and opens it: level ground with nine layers to paint with, start places in a ring, each with four mass points and a hydrocarbon. On it sculpted land is real: the game walks on it. "
       "overlay_save writes it as a map the game plays, in <work>/maps. Says no while the map shown has changes that are not saved, unless discard.",
       {{"name", "text", true, 0, 0, "letters, digits and _, at most 40"},
        {"discard", "yesno", false, 0, 0, "yes: what is not saved of the map shown (and a rock being made) may be lost (no: the command says no while there is some)"},
        {"title", "text", false, 0, 0, "as the lobby shows it (the name)"},
        {"description", "text", false, 0, 0, "for the lobby"},
        {"size", "number", false, 256, 2048, "cells a side: 256 (5 km), 512 (10 km), 1024 (20 km) or 2048 (40 km) (512)"},
        {"ground", "text", false, 0, 0, "grass, desert, snow, red, lava or crystal (grass)"},
        {"height", "number", false, 0, 200, "of the level ground, world units (20)"},
        {"water", "number", false, 0, 200, "the water's height; land lower than it is sea (none)"},
        {"players", "number", false, 1, 16, "start places (2)"}}},
      {"map_set",
       "The title, description and water of a map of our own.",
       {{"title", "text", false, 0, 0, "as the lobby shows it"},
        {"description", "text", false, 0, 0, "for the lobby"},
        {"water", "number", false, 0, 200, "the water's height, world units (0: none)"}}},
      {"point_fill",
       "Puts points on a map of our own by itself, from where units can go: more mass, spread evenly and alike for all players, or the AI markers (expansion, naval, defence and rally points, path nodes with their links) of each kind the "
       "map has none of yet. One step of undo. M28 needs the mass alone; the markers are for other AIs.",
       {{"what", "text", true, 0, 0, "mass or markers"},
        {"count", "number", false, 1, 64, "mass: so many more for each player, where there is room (6)"},
        {"mirror", "text", false, 0, 0, "mass: none, turn, left_right, top_bottom or four (the one that start places and ground have)"}}},
      {"map_check",
       "Looks the map over as the game sees it: start places, mass and AI markers with a fault, path links with no way between their nodes, and how much of the map each kind of unit can stand on.",
       {}},
      {"point_list",
       "The map's start places, mass, hydrocarbon and AI markers, and the kinds there are. Of a map that is not our own: to look at (its path links are not read).",
       {{"kind", "text", false, 0, 0, "only these"}}},
      {"point_add",
       "Puts start places, resources or AI markers on a map of our own and answers with their numbers. The first start place is player 1's.",
       {{"kind", "text", true, 0, 0, "start, mass, hydrocarbon, Expansion Area, Naval Area, Defensive Point, Rally Point, Land Path Node and more (point_list)"},
        {"points", "points", false, 0, 8192, "where: [[x, z], ...], 1 to 200 places in world units, one at each"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"x", "number", false, 0, 8192, "instead of points, one place: west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"mirror", "text", false, 0, 0, "twins too: none, turn (half a turn about the map's middle), left_right, top_bottom or four (all three) (none)"},
        {"link", "yesno", false, 0, 0, "path nodes: each linked with the one before it (no)"},
        {"from", "number", false, 1, 4294967295.0, "path nodes: the first is linked with this node, its twins with that node's twins where they stand"}}},
      {"point_set",
       "Moves a start place, a resource or an AI marker of a map of our own.",
       {{"number", "number", true, 1, 4294967295.0, "which"},
        {"x", "number", false, 0, 8192, "west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"again", "yesno", false, 0, 0, "your last move of it is taken back first (dragging: one undo)"}}},
      {"point_remove",
       "Takes away one, or all within a radius. A start place takes its player's units with it.",
       {{"number", "number", false, 1, 4294967295.0, "which"},
        {"x", "number", false, 0, 8192, "or all round a place: west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"radius", "number", false, 0.5, 4096, "world units"}}},
      {"point_link",
       "Links two path nodes of one kind: units may go from one to the other.",
       {{"from", "number", true, 1, 4294967295.0, "one"}, {"to", "number", true, 1, 4294967295.0, "the other"}, {"off", "yesno", false, 0, 0, "no longer (no)"}}},
      {"stand_list", "The units and buildings that stand on a map of our own from its start.", {{"search", "text", false, 0, 0, "only those with this in them, such as ueb or hostile"}}},
      {"stand_add",
       "Stands units or buildings of any faction on a map of our own, civilian ones too, whole or as wrecks; answers with their numbers. They are there in the game. Buildings go onto the game's grid, extractors onto the mass next "
       "to them. A twin (mirror) of a player's unit belongs to the player on that side.",
       {{"unit", "text", true, 0, 0, "its id (unit_list)"},
        {"points", "points", false, 0, 8192, "where: [[x, z], ...], 1 to 200 places in world units, one at each"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"x", "number", false, 0, 8192, "instead of points, one place: west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"mirror", "text", false, 0, 0, "twins too: none, turn (half a turn about the map's middle), left_right, top_bottom or four (all three) (none)"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0)"},
        {"army", "text", false, 0, 0, "neutral, hostile, or a player's number, such as 1 (neutral)"},
        {"wreck", "yesno", false, 0, 0, "its wreck instead (no)"}}},
      {"stand_set",
       "Moves, turns or gives to another army one unit of a map of our own; what is not given stays.",
       {{"number", "number", true, 1, 4294967295.0, "which"},
        {"x", "number", false, 0, 8192, "west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"heading", "number", false, -360, 360, "degrees"},
        {"army", "text", false, 0, 0, "neutral, hostile, or a player's number"},
        {"wreck", "yesno", false, 0, 0, "as a wreck"},
        {"again", "yesno", false, 0, 0, "your last change of it is taken back first (dragging: one undo)"}}},
      {"stand_remove",
       "Takes away one, or all within a radius.",
       {{"number", "number", false, 1, 4294967295.0, "which"},
        {"x", "number", false, 0, 8192, "or all round a place: west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"radius", "number", false, 0.5, 4096, "world units"}}},
      {"stand_at",
       "The unit of a map of our own under a pixel of the last view_shot; number 0: none.",
       {{"pixel_x", "number", true, 0, 7680, "from the picture's left edge"}, {"pixel_y", "number", true, 0, 4320, "from its top edge"}, {"picture", "number", false, 1, 12, "which of its pictures (1)"}}},
      // [areas]
      {"area_list",
       "A map of our own's areas (named rectangles) and spots (named places), for a mission's script: the game's ScenarioUtils.AreaToRect(name) and ScenarioUtils.MarkerToPosition(name) find them.",
       {}},
      {"area_set",
       "Makes an area on a map of our own, or changes the one of this name: where the fight begins, what a script watches, the part of the map a mission opens.",
       {{"name", "text", true, 0, 0, "letters, digits and _, at most 40, such as NIS_Opening"},
        {"points", "points", false, 0, 8192, "[[x, z], [x, z]]: two opposite corners in world units, or any places: the rectangle round them all"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"rename", "text", false, 0, 0, "its new name"},
        {"again", "yesno", false, 0, 0, "your last change of it is taken back first (dragging: one undo)"}}},
      {"spot_set",
       "Makes a spot on a map of our own, or moves the one of this name: where a script lands units, sends them or turns the camera.",
       {{"name", "text", true, 0, 0, "letters, digits and _, at most 40, such as Convoy_Start"},
        {"x", "number", false, 0, 8192, "west to east"},
        {"z", "number", false, 0, 8192, "north to south"},
        {"pixels", "points", false, 0, 7680, "instead of x and z: [[pixel_x, pixel_y]] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"rename", "text", false, 0, 0, "its new name"},
        {"again", "yesno", false, 0, 0, "your last change of it is taken back first (dragging: one undo)"}}},
      {"area_remove", "Takes an area away.", {{"name", "text", true, 0, 0, "which"}}},
      {"spot_remove", "Takes a spot away.", {{"name", "text", true, 0, 0, "which"}}},
      // [unitpaint]
      {"paint_open",
       "Opens a unit to paint on: shows it alone as unit_show does, ours where there is one, with what paint_save kept of it. Lines, bolts, vents and colour go over its own paint in layers; the unit's "
       "files stay as they are. Answers as paint_list.",
       {{"unit", "text", true, 0, 0, "its blueprint id, such as urs0302 (unit_list)"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0)"},
        {"beside", "yesno", false, 0, 0, "the game's own model to the right of ours, where there is one of ours (no)"}}},
      {"paint_list", "A unit's layers from the bottom up, the old paint (0) locked, with their strokes and the strokes' values.", {{"unit", "text", false, 0, 0, "its blueprint id (the one open)"}}},
      {"paint_add",
       "Paints one stroke on the unit (where the texture there is shared with other places of the unit, the answer says so: shared, note), over its edges and onto the next plate, whatever its texture's layout. contour: an armour joint along the path, a groove with each side raised its own height (one at 0: a step); snap 45 for jogs, ends to run on to the plate's edge, outline to follow the plate's edge. plating: an area (as a fill's) of small raised plates on a dark bed, uef or cybran. heat: metal stained by heat, from the nozzle (the first place) out to the last: soot, blue, purple, straw. line: a panel line, a real groove along the path. bolts: a row of them along it. vent: one at "
       "the first place, or a row of them along the path. brush: colour, the army's colour, roughness or metal along it. fill: the same, filled in with sharp corners: one place is the middle of a rectangle of size by height, two are its "
       "opposite corners, more are the corners of any shape in turn; with depth a sunk field or (below 0) a raised plate. mark: a marking in a box of size by height at the first place (a row along the path): stencilled letters, stripes, chevrons, a band, an arrow or a ring, worn like old paint; a text's height is its letters'. wear: more or less of the metal finish's wear along the path (chips, scratches, grime), soft-edged as a brush; it needs a finish (paint_finish). Between two pixels the path is straight on the picture. Answers with its id.",
       {{"kind", "text", true, 0, 0, "line, bolts, vent, brush, fill, mark, wear, contour, plating or heat"},
        {"pixels", "points", false, 0, 7680, "where: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (paint_at's place), each put on the surface nearest to it"},
        {"from", "text", false, 0, 0, "places: nearest; outside (the nearest surface no plate covers); or front, back, left, right, above, below: the first surface met there, seen from that side of the unit (nearest)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"layer", "number", false, 1, 4294967295.0, "on which (the top one; the first stroke makes one)"},
        {"size", "number", false, 0.0005, 100, "world units: a line's, brush's or bolt's width, a vent's, fill's or mark's width (by the unit's size)"},
        {"depth", "number", false, -3, 3, "of its relief, times the usual (1; a fill 0, only paint); below 0 a line or a fill stands out and bolts go in"},
        {"edge", "number", false, 0, 1, "pale worn edges (0.5)"},
        {"spacing", "number", false, 0.0005, 100, "bolts, vents in a row, lines side by side: from one to the next (three times size; vents one and a half times)"},
        {"count", "number", false, 1, 2000, "bolts, vents in a row: so many from the first place to the last, instead of spacing"},
        {"height", "number", false, 0.0005, 100, "a vent's, a fill's, a mark's (a text's: its letters')"},
        {"turn", "number", false, -360, 360, "a vent's, a mark's or a rectangle's, degrees (0: level; on a deck across the unit)"},
        {"slats", "number", false, 1, 40, "a vent's (5)"},
        {"lines", "number", false, 1, 5, "a line: so many side by side, spacing from one to the next (1)"},
        {"plain", "number", false, 0, 1, "a fill: how much of the old relief under it goes (0)"},
        {"softness", "number", false, 0, 1, "a brush's edge (0.3; wear 0.6), a fill's (0: sharp)"},
        {"strength", "number", false, 0, 1, "of all of it (1)"},
        {"color", "colour", false, 0, 1, "red, green and blue as they should look; null: none of its own"},
        {"army", "text", false, 0, 0, "a brush, fill or mark: on paints the army's colour, off takes it away, keep leaves it (keep; a colour takes its place)"},
        {"roughness", "number", false, 0, 1, "0 a mirror, 1 matt; null: as it is"},
        {"metal", "number", false, 0, 1, "0 paint, 1 bare metal; null: as it is"},
        {"amount", "number", false, -1, 1, "wear: more of the finish's wear (up to 1) or less (down to -1: clean) (0.5); heat: how strong the stain is, 0 to 1 (0.6)"},
        {"slope_up", "yesno", false, 0, 0, "mark: on a face that slopes its tops point up the slope, and only on a nearly level one at the nose (a new one: yes; no: at the nose on every face that looks more up than sideways, as marks kept before were)"},
        {"shape", "text", false, 0, 0, "mark: text, stripes, chevrons, band, arrow or ring (text)"},
        {"text", "text", false, 0, 0, "mark: its letters, A to Z, 0 to 9, space, - . / (32 at most); height is theirs, the width follows"},
        {"color2", "colour", false, 0, 1, "mark: the second colour of stripes and chevrons, a ring's middle; null: none (none)"},
        {"wear", "number", false, 0, 1, "mark: how worn its paint is (0.35)"},
        {"stripes", "number", false, 1, 40, "mark: how many stripes or chevrons (5)"},
        {"stencil", "yesno", false, 0, 0, "mark: letters with the stencil's gap through their middle (yes)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"gap", "number", false, 0, 10, "contour: the joint's width (its size); plating: between its plates; world units"},
        {"raise_left", "number", false, 0, 10, "contour: its left side raised so far (seen from outside along its way), world units"},
        {"raise_right", "number", false, 0, 10, "contour: its right side raised so far (0: a step, that side stays low)"},
        {"repeat", "number", false, 1, 5, "contour: so many side by side, spacing apart (1; spacing twelve times its gap)"},
        {"raise", "number", false, 0, 10, "plating: how far its plates stand out, world units"},
        {"smallest", "number", false, 0.0005, 100, "plating: its plates' smallest side, world units"},
        {"largest", "number", false, 0.0005, 100, "plating: its plates' largest side, world units"},
        {"uneven", "number", false, 0, 1, "plating: how much its plates differ in size and height (0.5)"},
        {"seed", "number", false, 0, 1000000, "plating: another one of the same sizes (1)"},
        {"style", "text", false, 0, 0, "plating: cybran (chamfered, some L and stepped plates) or uef (rows of rectangles with rivets) (by the unit's faction)"},
        {"ends", "text", false, 0, 0, "contour: stop at its first and last place, or run on to the flat face's edge: run, run_first, run_last (stop)"},
        {"outline", "yesno", false, 0, 0, "contour: along the flat face's outline from the first place to the last, inset from it (the way the middle of the path goes); with ends run all round (no)"},
        {"inset", "number", false, 0, 100, "contour with outline: so far in from the face's edge, world units (four times its gap)"},
        {"snap", "number", false, 0, 90, "corners turn by this many degrees or a multiple of it (45, 90), and the path is straight between them; its first piece goes level or upright where it nearly does (0: as given)"},
        {"inside", "number", false, 0, 100, "a line or bolts: all round the flat face under the first place, so far in from its edge, world units; a fill: that face filled"},
        {"alike", "yesno", false, 0, 0, "the same on every flat face like the one under the first place; it stays one stroke (no)"},
        {"snap_to", "text", false, 0, 0, "a line or contour: all, its ends onto another line's end or side, else onto the guide (lines_trace) where it is shown; lines: the other lines only; guide: the guide only; none (all)"},
        {"reach", "number", false, 0, 100, "how near a line or the guide must be to be snapped to, world units (ten pixels of the view; places: about a 160th of the unit)"},
        {"follow", "yesno", false, 0, 0, "a line or contour whose ends both lie on one guide line follows it between them (yes)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (dragging: one undo)"}}},
      {"paint_set",
       "Changes a stroke's values; what is not given stays.",
       {{"id", "number", true, 1, 4294967295.0, "which"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"layer", "number", false, 1, 4294967295.0, "onto this one"},
        {"size", "number", false, 0.0005, 100, "world units: a line's, brush's or bolt's width, a vent's, fill's or mark's width (by the unit's size)"},
        {"depth", "number", false, -3, 3, "of its relief, times the usual (1; a fill 0, only paint); below 0 a line or a fill stands out and bolts go in"},
        {"edge", "number", false, 0, 1, "pale worn edges (0.5)"},
        {"spacing", "number", false, 0.0005, 100, "bolts, vents in a row, lines side by side: from one to the next (three times size; vents one and a half times)"},
        {"count", "number", false, 1, 2000, "bolts, vents in a row: so many from the first place to the last, instead of spacing"},
        {"height", "number", false, 0.0005, 100, "a vent's, a fill's, a mark's (a text's: its letters')"},
        {"ends", "text", false, 0, 0, "contour: stop at its first and last place, or run on to the flat face's edge, anew from its own places: run, run_first, run_last, stop (one drawn with outline keeps its way)"},
        {"turn", "number", false, -360, 360, "a vent's, a mark's or a rectangle's, degrees (0: level; on a deck across the unit)"},
        {"slats", "number", false, 1, 40, "a vent's (5)"},
        {"lines", "number", false, 1, 5, "a line: so many side by side, spacing from one to the next (1)"},
        {"plain", "number", false, 0, 1, "a fill: how much of the old relief under it goes (0)"},
        {"softness", "number", false, 0, 1, "a brush's edge (0.3; wear 0.6), a fill's (0: sharp)"},
        {"strength", "number", false, 0, 1, "of all of it (1)"},
        {"color", "colour", false, 0, 1, "red, green and blue as they should look; null: none of its own"},
        {"army", "text", false, 0, 0, "a brush, fill or mark: on paints the army's colour, off takes it away, keep leaves it (keep; a colour takes its place)"},
        {"roughness", "number", false, 0, 1, "0 a mirror, 1 matt; null: as it is"},
        {"metal", "number", false, 0, 1, "0 paint, 1 bare metal; null: as it is"},
        {"amount", "number", false, -1, 1, "wear: more of the finish's wear (up to 1) or less (down to -1: clean) (0.5); heat: how strong the stain is, 0 to 1 (0.6)"},
        {"slope_up", "yesno", false, 0, 0, "mark: on a face that slopes its tops point up the slope, and only on a nearly level one at the nose (a new one: yes; no: at the nose on every face that looks more up than sideways, as marks kept before were)"},
        {"shape", "text", false, 0, 0, "mark: text, stripes, chevrons, band, arrow or ring (text)"},
        {"text", "text", false, 0, 0, "mark: its letters, A to Z, 0 to 9, space, - . / (32 at most); height is theirs, the width follows"},
        {"color2", "colour", false, 0, 1, "mark: the second colour of stripes and chevrons, a ring's middle; null: none (none)"},
        {"wear", "number", false, 0, 1, "mark: how worn its paint is (0.35)"},
        {"stripes", "number", false, 1, 40, "mark: how many stripes or chevrons (5)"},
        {"stencil", "yesno", false, 0, 0, "mark: letters with the stencil's gap through their middle (yes)"},
        {"gap", "number", false, 0, 10, "contour: the joint's width (its size); plating: between its plates; world units"},
        {"raise_left", "number", false, 0, 10, "contour: its left side raised so far (seen from outside along its way), world units"},
        {"raise_right", "number", false, 0, 10, "contour: its right side raised so far (0: a step, that side stays low)"},
        {"repeat", "number", false, 1, 5, "contour: so many side by side, spacing apart (1; spacing twelve times its gap)"},
        {"raise", "number", false, 0, 10, "plating: how far its plates stand out, world units"},
        {"smallest", "number", false, 0.0005, 100, "plating: its plates' smallest side, world units"},
        {"largest", "number", false, 0.0005, 100, "plating: its plates' largest side, world units"},
        {"uneven", "number", false, 0, 1, "plating: how much its plates differ in size and height (0.5)"},
        {"seed", "number", false, 0, 1000000, "plating: another one of the same sizes (1)"},
        {"style", "text", false, 0, 0, "plating: cybran (chamfered, some L and stepped plates) or uef (rows of rectangles with rivets) (by the unit's faction)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"paint_finish",
       "Lays a metal's fine look on a unit, a part of it or a plate, in one go: patches, brushed grain along each plate, worn pale edges, grime in corners, scratches, in colour, relief and shine together. "
       "It keeps the colours there and leaves lamps alone; it knows the model's real edges. It goes on a layer Finish under the drawn lines. With id: changes that one. Answers with its id and values.",
       {{"id", "number", false, 1, 4294967295.0, "change this one; what is not given stays"},
        {"preset", "text", false, 0, 0, "uef, cybran, aeon or seraphim: all values below as that faction's metal has them (by the unit's faction)"},
        {"on", "text", false, 0, 0, "unit; part, what moves with the place given; face, the flat plate there (unit; with a place: face)"},
        {"pixels", "points", false, 0, 7680, "part, face: where, [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"alike", "yesno", false, 0, 0, "face: on every plate like it too (no)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"blotches", "number", false, 0, 3, "lighter and darker patches, times the usual (the preset's)"},
        {"hue", "number", false, 0, 3, "how far their hue plays, times the usual (the preset's)"},
        {"grain", "number", false, 0, 3, "brushed grain along each plate, times the usual (the preset's)"},
        {"chips", "number", false, 0, 3, "pale bare metal at edges that stand out, and spots of it, times the usual (the preset's)"},
        {"width", "number", false, 0, 3, "of those edges, times the usual (the preset's)"},
        {"grime", "number", false, 0, 3, "dark dirt along edges and where surfaces meet, times the usual (the preset's)"},
        {"scratches", "number", false, 0, 3, "times the usual (the preset's)"},
        {"shine", "number", false, 0, 3, "how much the roughness plays, times the usual (the preset's)"},
        {"relief", "number", false, 0, 3, "how deep the grain is to the light, times the usual (the preset's)"},
        {"sharpen", "number", false, 0, 3, "crisper: a grain as fine as the texture's pixels, and small differences in colour made stronger, the unit's own too; times the usual, 0 none (the preset's)"},
        {"scale", "number", false, 0.1, 10, "of all its patterns (1)"},
        {"seed", "number", false, 1, 9999, "another one: other patterns of the same kind (1)"},
        {"steel", "colour", false, 0, 1, "the bare metal's colour (the preset's)"},
        {"roughness", "number", false, 0, 1, "what the shine plays about; null: near the unit's own"},
        {"metal", "number", false, 0, 1, "0 paint, 1 bare metal; null: near the unit's own"},
        {"strength", "number", false, 0, 1, "of all of it (1)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"paint_seams",
       "Lays hair-thin panel seams and rivets on a unit's flat plates by a pattern, in one go: on the whole unit, a part or a plate. A line, vent or field drawn there parts the plate: no seam runs across it, and drawing one later makes room by itself. "
       "Both sides of the unit get the same, mirrored. It goes on a layer Seams over the finish, under the drawn lines. Curved surfaces get none. With id: changes that one. Answers with its id and values.",
       {{"id", "number", false, 1, 4294967295.0, "change this one; what is not given stays"},
        {"preset", "text", false, 0, 0, "uef, cybran, aeon or seraphim: all values below as that faction's (by the unit's faction)"},
        {"on", "text", false, 0, 0, "unit; part, what moves with the place given; face, the flat plate there (unit; with a place: face)"},
        {"pixels", "points", false, 0, 7680, "part, face: where, [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"alike", "yesno", false, 0, 0, "face: on every plate like it too (no)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"pattern", "text", false, 0, 0, "bricks: rows with staggered joints; grid: joints in line; rows: no joints; edge: one line inside the plate's edge; none (the preset's)"},
        {"rivets", "text", false, 0, 0, "edge: along the plate's edges; seams: beside the seams; both; none (the preset's)"},
        {"row", "number", false, 0.2, 10, "how far apart the rows are, or the line from the edge, times the usual (the preset's)"},
        {"length", "number", false, 0.2, 10, "from joint to joint, times the usual (the preset's)"},
        {"vary", "number", false, 0, 1, "how uneven rows and joints are (the preset's)"},
        {"skip", "number", false, 0, 1, "the share of joints left out (the preset's)"},
        {"slant", "number", false, -60, 60, "the joints' lean, degrees (the preset's)"},
        {"turn", "number", false, -180, 180, "the whole pattern, degrees from the plate's longest edge (0)"},
        {"width", "number", false, 0.2, 10, "of a seam, times the usual (1)"},
        {"dark", "number", false, 0, 1.8, "how dark it is, times the usual (the preset's)"},
        {"relief", "number", false, 0, 3, "how deep seams and how high rivets are to the light, times the usual (1)"},
        {"rivet", "number", false, 0.2, 10, "a rivet's size, times the usual (1)"},
        {"pitch", "number", false, 0.3, 10, "from rivet to rivet, times the usual (1)"},
        {"inset", "number", false, 0.2, 10, "how far they are from the edge or seam, times the usual (1)"},
        {"least", "number", false, 0.1, 20, "the smallest plate that gets any, times the usual (1)"},
        {"scale", "number", false, 0.1, 10, "of all of it (1)"},
        {"seed", "number", false, 1, 9999, "another one: the same kind, laid otherwise (1)"},
        {"strength", "number", false, 0, 1, "of all of it (1)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"paint_remove",
       "Takes a stroke off, or all of a layer.",
       {{"id", "number", false, 1, 4294967295.0, "which"},
        {"layer", "number", false, 1, 4294967295.0, "or all strokes of this layer"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"again", "yesno", false, 0, 0, "one undo with the change before it"}}},
      {"paint_layer",
       "Adds, names, hides, weakens, moves or removes a layer of a unit's paint. Answers as paint_list.",
       {{"layer", "number", false, 1, 4294967295.0, "which"},
        {"add", "yesno", false, 0, 0, "a new one, on top (no)"},
        {"name", "text", false, 0, 0, "its name"},
        {"show", "yesno", false, 0, 0, "shown"},
        {"strength", "number", false, 0, 1, "of all its strokes (1)"},
        {"order", "number", false, 1, 50, "its place from the bottom, 1 right over the old paint"},
        {"remove", "yesno", false, 0, 0, "away with it and its strokes (no)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"paint_show", "All that is painted on units shown, or only their old paint: before and after. Nothing changes.", {{"on", "yesno", false, 0, 0, "shown (yes)"}}},
      {"paint_at",
       "What is under a pixel of the last view_shot: the stroke there (0: none), and the surface: its bone, its place on the model and on its texture.",
       {{"pixel_x", "number", true, 0, 7680, "from the picture's left edge"}, {"pixel_y", "number", true, 0, 4320, "from its top edge"}, {"picture", "number", false, 1, 12, "which of its pictures (1)"}}},
      // [lines]
      {"paint_point",
       "Changes one place of a stroke: moves it, puts a new one after it, takes it out, or splits a line or contour in two there. A line's end moved snaps as a drawn one's does (snap_to); the ends of other "
       "lines that met it, at that place or on a piece next to it, go with it. Answers with the stroke's id (split: the new one's too).",
       {{"id", "number", true, 1, 4294967295.0, "which stroke"},
        {"point", "number", true, 0, 100000, "which of its places, from 1 (insert: after it; 0 before the first)"},
        {"do", "text", false, 0, 0, "move, insert, remove or split (move)"},
        {"places", "places", false, -10000, 10000, "move, insert: to where, [[x, y, z]] in the model's own units"},
        {"pixels", "points", false, 0, 7680, "or [[pixel_x, pixel_y]] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixel is of its view, [width, height, 0])"},
        {"snap_to", "text", false, 0, 0, "all, lines, guide or none (all)"},
        {"reach", "number", false, 0, 100, "snapping: how near, world units (ten pixels of the view)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (dragging: one undo)"}}},
      {"paint_join",
       "Joins two lines, or two contours, into one: the second's places go on from the first's end nearest them (turned round if need be); the second is taken away. Answers with the id kept.",
       {{"id", "number", true, 1, 4294967295.0, "the one kept, its values too"},
        {"with", "number", true, 1, 4294967295.0, "the one joined on"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"},
        {"again", "yesno", false, 0, 0, "one undo with the change before it"}}},
      {"lines_trace",
       "The original's own painted lines over the unit as a guide, green, the faces turned away left out: thin dark strokes found in the game's own texture (darker than what is round them, so wide "
       "dark fields and shading are none), thinned, followed, and laid on the game's own model wherever that texture is worn (both sides where it is shared), on ours too. Or from a layout of plates (file): "
       "the lines between them. A line or contour drawn while it is shown snaps to it (paint_add snap_to) and follows it. Nothing of the paint changes. Answers how many lines, their length.",
       {{"show", "yesno", false, 0, 0, "shown (yes); no: hidden, kept"},
        {"from", "text", false, 0, 0, "original (the game's own texture) or file (file given: file)"},
        {"file", "text", false, 0, 0, "a layout of plates: JSON {H: its picture's side, cells: [{uv: [[u, v], ...], holes: [[[u, v], ...], ...]}, ...]} on the game's own texture"},
        {"v", "text", false, 0, 0, "the layout's v: up (from the picture's foot, as Blender has it) or down (from its top, as the game) (up)"},
        {"contrast", "number", false, 0.005, 1, "original: how much darker than round it a line is, 0 to 1 (0.05)"},
        {"darkest", "number", false, 0, 1, "original: no line is brighter than this, 0 to 1 (1: any)"},
        {"width", "number", false, 1, 32, "original: the widest line, pixels each side (2; 3 on a texture of 2048); file: how wide the line between plates is, pixels (6 at 2048)"},
        {"least", "number", false, 0, 1000, "a line shorter than so many pixels of the texture is left out (8)"},
        {"save", "text", false, 0, 0, "a file: the guide's lines written there as JSON, each place on our model at rest with its face's outward normal (x, y, z, nx, ny, nz)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open, or shown)"}}},
      {"lines_wipe",
       "Wipes the original's own painted lines off the open unit (the game's model and texture; not on a remastered one): those under what is painted here (within a line's width, or `near`, of a "
       "groove sunk here: a contour's joint, a line), or all of them. Where its texture has them (found as lines_trace finds them), its colour, relief and material are those of the plain plate beside them, and what is painted lies over that. Lamps, coloured markings (a hazard's yellow and the black between), and what stands close together, in a row of equals or is a speck (vents, treads, bolts, marks) stay; one goes only where a line is drawn along it, not where one crosses it. Kept in the paint (paint_save: the values, and _wipe.png where they are). One undo. "
       "Answers how many pixels of lines.",
       {{"strength", "number", false, 0, 1, "how much (1); 0: none, the old lines back"},
        {"contrast", "number", false, 0.005, 1, "a line is darker than what is round it by so much, 0..1 (0.05)"},
        {"width", "number", false, 0, 8, "lines as wide as twice this, in the texture's pixels (0: 2; 3 at 2048 pixels and more)"},
        {"where", "text", false, 0, 0, "under (the old lines under what is painted here) or all (under)"},
        {"near", "number", false, 0, 32, "under: a line counts within so many of the paint pictures' pixels of a groove (0: the lines' width)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"}}},
      {"lines_generate",
       "Makes armour lines by a faction's own rules on the plates named, or on every plate (whole), as contours like those drawn by hand: the Cybran's a border inside the plate's edge with cut corners, traces along it that step "
       "sideways, tabs, steep cuts, some in threes, slot rows, grilles, broad bands, or a web of cells; the UEF's straight panels side by side, some framed, with ribs, vents and hatches in them; the Aeon's long lines along the plate's sides that step at 45 degrees, brackets on its edge, pairs straight across, long curves, short thick marks; the Seraphim's rings and pointed ovals, and lines between them that step and fork, in the army's colour. Every line but slots, ribs, marks and bands ends on another, none cross. Two plates that face each other (a pod's two sides) get the same lines mirrored. Lines that are there already stay: where they "
       "divide a plate each closed part is made by itself (cell: only the one clicked), and nothing is laid closer to them than three gaps. On a unit that wears the game's own texture a line stops at a painted vent, mark or lamp, and an Aeon unit's painted colour fields divide a plate too (not with cell). "
       "Kept as a set: with set its values change and it is made again (again: one undo while dragging); another seed gives another layout. A line of it changed by hand leaves the set and stays. Naming a plate "
       "that a set has lines on makes that plate anew. One undo. Answers with the set, its lines and plates.",
       {{"set", "number", false, 1, 4294967295.0, "this one again with the values given (none: a new one)"},
        {"remove", "yesno", false, 0, 0, "set: taken away (no)"},
        {"keep", "yesno", false, 0, 0, "set: its lines become ones drawn by hand, the set is gone (no)"},
        {"pixels", "points", false, 0, 7680, "a place on each plate: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units, each on the plate nearest to it"},
        {"section", "yesno", false, 0, 0, "the places (three or more) are the corners of a part of one plate: lines only within them (no)"},
        {"cell", "yesno", false, 0, 0, "each place means only the closed part it lies in, between the lines that are there (no)"},
        {"whole", "yesno", false, 0, 0, "every plate of the unit that is large enough; those another set has stay as they are, and of plates that wear the same part of the texture only the largest is taken (no)"},
        {"least", "number", false, 0.005, 1, "whole: the narrowest plate, in shares of the unit's longest side (0.025; seraphim 0.014)"},
        {"faction", "text", false, 0, 0, "whose rules: cybran, uef, aeon or seraphim (the unit's own by its id; cybran for any other). Changed on a set: pattern, angle and bend become that faction's"},
        {"pattern", "text", false, 0, 0, "cybran: full, traces (the border and what runs along), cuts (the border, tabs and cuts), border or web (the border and cells of five and six sides); uef: full, panels (the border and panels, nothing in them), ribs (more of them ribbed), border; aeon: full, flow (the long lines alone), brackets, sweeps (the curves), circuit (a close maze), border; seraphim: full, rings, ovals, veins (the lines alone), border (full)"},
        {"density", "number", false, 0, 1, "how many lines: 0 few and wide apart, 1 many (0.5)"},
        {"inset", "number", false, 0, 10, "how far the border lies from the plate's edge, world units (0: by the plate's width)"},
        {"border", "number", false, 0, 2, "lines of the border: 0 none, 1, or 2 side by side (1)"},
        {"corners", "number", false, 0, 2, "how much of the border's sharp corners is cut off, 0 none (1)"},
        {"open", "number", false, 0, 1, "how often a border is left out, open on a side or keeps corners uncut: 0 never, every plate alike (0.5)"},
        {"slots", "number", false, 0, 4, "rows of three to eight short bars on a plate, at most; uef: panels with ribs or broad slots; aeon: groups of two to four short marks; seraphim: small rings at lines' ends, twice as many (1)"},
        {"grilles", "number", false, 0, 4, "framed grilles on a plate, at most; on large plates only; uef: framed vents (1)"},
        {"angle", "number", false, 10, 80, "the angle a trace steps sideways at, degrees to the plate's long way (30; the others 45)"},
        {"cut", "number", false, 20, 90, "cybran: the angle the cuts stand at, degrees to the plate's long way (60)"},
        {"bands", "number", false, 0, 6, "broad bands on a plate, at most (1: about one plate in three has one); uef: how many of the bar panels have broad slots instead of ribs"},
        {"gap", "number", false, 0.0005, 10, "each joint's width, world units (by the unit's size)"},
        {"raise", "number", false, 0, 10, "each side raised so far, world units (half the gap; aeon and seraphim a quarter)"},
        {"seed", "number", false, 1, 1000000, "another layout of the same values (1)"},
        {"next", "yesno", false, 0, 0, "set: the next seed (no)"},
        {"bend", "number", false, 1, 60, "surfaces that turn no more than so many degrees are one plate (20; aeon and seraphim 45: their hulls are round)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side; a plate across the middle is made the same on both its halves (yes)"},
        {"layer", "text", false, 0, 0, "the layer's name (Lines; made on top when there is none)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"}}},
      {"lines_import",
       "Makes contours of lines: of the guide shown (lines_trace), the original's own lines (from original) or a layout of plates (file), one contour a line, both its sides raised, on a layer of their own "
       "(Lines). Each is marked origin import; then they are lines like any other (paint_point, paint_set). One undo. Answers how many.",
       {{"from", "text", false, 0, 0, "shown, original or file (the guide shown; file given: file)"},
        {"file", "text", false, 0, 0, "a layout of plates, as lines_trace's"},
        {"v", "text", false, 0, 0, "the layout's v: up or down (up)"},
        {"contrast", "number", false, 0.005, 1, "original: as lines_trace's (0.05)"},
        {"darkest", "number", false, 0, 1, "original: as lines_trace's (1)"},
        {"width", "number", false, 1, 32, "as lines_trace's"},
        {"least", "number", false, 0, 1000, "as lines_trace's (8)"},
        {"layer", "text", false, 0, 0, "the layer's name (Lines; made on top when there is none)"},
        {"replace", "yesno", false, 0, 0, "what was imported on that layer before goes first (no)"},
        {"gap", "number", false, 0.0005, 10, "each contour's joint width, world units (as wide as the lines: a layout's width, the original's a pixel and a half)"},
        {"raise", "number", false, 0, 10, "each side raised so far, world units (half the gap)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one open)"}}},
      {"paint_save",
       "Keeps the open unit's paint for whoever bakes its textures: <work>/units/<ID>/<ID>_paint.json, every stroke with its values and its points on the model, and three pictures at its textures' size, "
       "_color, _relief and _material.png. paint_open reads it again.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one open)"}}},
      // [unitparts]
      {"part_kits",
       "The kits of parts for units, one for each faction: plates and ready-made pieces that sit on a unit's surface, and wires. Sizes in world units.",
       {{"kit", "text", false, 0, 0, "only this one"}, {"reload", "yesno", false, 0, 0, "their files read again, and what is on the units made again (no)"}, {"picture", "yesno", false, 0, 0, "a picture of each kit's pieces too, in their order, five in a row (no)"}}},
      {"part_list",
       "The parts on a unit with their values, and the triangles of the unit and of the parts. First reads what part_save kept of it.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_add",
       "Puts a part on the unit shown (unit_show or paint_open first) and answers with its id. A plate or a piece: one place, or several: a row along that path; it lies on the surface there and bends with it. A wire: its start, places it "
       "passes over if any, its end; a socket sits at each end. With both ends on one part of the unit it is laid round what is in its way; between two that move against each other (hull and barrel) it moves with them, in the game too. "
       "The unit's files stay as they are.",
       {{"piece", "text", false, 0, 0, "of the kit (part_kits); needed without a style"},
        {"style", "text", false, 0, 0, "begins with the values kept under this name (part_style)"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"pixels", "points", false, 0, 7680, "where: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_at's place)"},
        {"from", "text", false, 0, 0, "places: outside (the nearest surface nothing covers), nearest, or front, back, left, right, above, below: the first surface met there, seen from that side (outside)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"alike", "yesno", false, 0, 0, "a barrel with weapon: on every weapon with equal barrels too (no)"},
        {"weapon", "number", false, 1, 100, "a barrel: in place of the old ones of this weapon (part_barrels), no places needed: their line, length, thickness and bones are taken, and they are no longer drawn"},
        {"size", "number", false, 0.02, 50, "all of it, times the kit's (1)"},
        {"width", "number", false, 0.0005, 100, "world units; edges, corners and bolts keep their size; a wire's: how thick it is (the kit's, times size; null: that again)"},
        {"height", "number", false, 0.0005, 100, "the same, to its top end"},
        {"thickness", "number", false, 0.0005, 100, "the same, out of the surface"},
        {"turn", "number", false, -360, 360, "degrees on the surface (0: its top end up; on a deck ahead)"},
        {"lift", "number", false, -10, 10, "world units farther out (0)"},
        {"tone", "text", false, 0, 0, "another of the kit's tones for it (part_kits), or a colour, #rrggbb; null: its own"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"count", "number", false, 1, 400, "a row: so many from the first place to the last; plates fill it from end to end (as many as fit)"},
        {"gap", "number", false, 0, 100, "a row: between two, world units; fill: round the plate too (the kit's)"},
        {"fill", "text", false, 0, 0, "a plate: face, it takes the shape of the unit's flat face under each place; alike, on every face like that one too; null: its own shape"},
        {"columns", "number", false, 1, 60, "fill: cut into so many side by side, along turn (1)"},
        {"rows", "number", false, 1, 60, "fill: and so many above each other (1)"},
        {"bone", "text", false, 0, 0, "it rides on this bone (the one it lies on); null: that again"},
        {"slack", "number", false, 0, 2, "a wire: how much longer than its shortest way, 0.1 a tenth (0.06; one that moves: as much as its turrets' turns ask for); null: that again"},
        {"stiff", "number", false, 0, 1, "a wire: 0 limp, 1 in wide bows (the kit's)"},
        {"sag", "number", false, 0, 1, "a wire: 1 hangs down by its weight, 0 bows outward (the kit's)"},
        {"strands", "number", false, 1, 7, "a wire: so many side by side (1)"},
        {"twist", "number", false, -100, 100, "strands: so many turns round each other from end to end (0)"},
        {"socket", "text", false, 0, 0, "a wire: the piece at its ends, or none; null: the kit's"},
        {"socket_size", "number", false, 0.1, 10, "times the usual (1)"},
        {"armor", "text", false, 0, 0, "a wire: what goes over it, a piece of kind armor, or none; null: the kit's"},
        {"armor_size", "number", false, 0.3, 5, "how far it stands out, times the usual (1)"},
        {"armor_length", "number", false, 0.1, 10, "along the wire, times the usual (1)"},
        {"armor_gap", "number", false, -0.8, 20, "between two, in lengths of one; below 0 they overlap; null: the kit's"},
        {"armor_turn", "number", false, -360, 360, "degrees round the wire; 0: its outer side away from the hull"},
        {"armor_tone", "text", false, 0, 0, "as tone, for the armour"},
        {"length", "number", false, 0.001, 1000, "a barrel: world units; in place of an old one it goes back from its muzzle (the old one's, or the kit's); null: that again"},
        {"sections", "sections", false, 0, 0, "a barrel: all its sections from its foot to its muzzle, each {shape, length, thick, thick_end, tone, bevel, sides, count, moves} (the kit's; part_section changes one); null: the kit's again"},
        {"detail", "number", false, 0.2, 1, "a barrel: 1 all of it, less: fewer sides and cut edges (by the unit's size); null: that again"},
        {"spacing", "number", false, 0.001, 100, "a barrel, count of them side by side: world units between two (as near as they go)"},
        {"layout", "text", false, 0, 0, "a barrel, count of them: side, stack or ring (side)"},
        {"aim", "text", false, 0, 0, "a barrel put there by hand: out of the surface, ahead or up (out)"},
        {"bore", "number", false, 0, 0.95, "a barrel: its muzzle's opening, a share of its end, 0 closed (the kit's)"},
        {"bore_tone", "text", false, 0, 0, "a barrel: inside it: a tone, glow, or #rrggbb lit in that colour (dark)"},
        {"keep_old", "yesno", false, 0, 0, "a barrel with weapon: the old one stays to be seen too (no)"},
        {"clear", "number", false, 0.001, 100, "a barrel with weapon: what of the old one lies this near its line is taken away, world units (as thick as it was)"},
        {"glow", "text", false, 0, 0, "the colour of its lights: #rrggbb, army (the army's) or off; null: the kit's"},
        {"strength", "number", false, 0, 1, "of its lights; null: the kit's"},
        {"again", "yesno", false, 0, 0, "in place of the last change (dragging: one undo)"}}},
      {"part_set",
       "Changes a part; what is not given stays. With pixels or places it is put elsewhere, or (point) one of its places is: a wire's end or what it passes over.",
       {{"id", "number", true, 1, 4294967295.0, "which"},
        {"piece", "text", false, 0, 0, "another piece of its kit in its place"},
        {"point", "number", false, 1, 100000, "which of its places, from 1"},
        {"insert", "yesno", false, 0, 0, "a new place after that one (no)"},
        {"drop", "yesno", false, 0, 0, "that place away (no)"},
        {"pixels", "points", false, 0, 7680, "where to: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_at's place)"},
        {"from", "text", false, 0, 0, "places: outside (the nearest surface nothing covers), nearest, or front, back, left, right, above, below: the first surface met there, seen from that side (outside)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"size", "number", false, 0.02, 50, "all of it, times the kit's (1)"},
        {"width", "number", false, 0.0005, 100, "world units; edges, corners and bolts keep their size; a wire's: how thick it is (the kit's, times size; null: that again)"},
        {"height", "number", false, 0.0005, 100, "the same, to its top end"},
        {"thickness", "number", false, 0.0005, 100, "the same, out of the surface"},
        {"turn", "number", false, -360, 360, "degrees on the surface (0: its top end up; on a deck ahead)"},
        {"lift", "number", false, -10, 10, "world units farther out (0)"},
        {"tone", "text", false, 0, 0, "another of the kit's tones for it (part_kits), or a colour, #rrggbb; null: its own"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"count", "number", false, 1, 400, "a row: so many from the first place to the last; plates fill it from end to end (as many as fit)"},
        {"gap", "number", false, 0, 100, "a row: between two, world units; fill: round the plate too (the kit's)"},
        {"fill", "text", false, 0, 0, "a plate: face, it takes the shape of the unit's flat face under each place; alike, on every face like that one too; null: its own shape"},
        {"columns", "number", false, 1, 60, "fill: cut into so many side by side, along turn (1)"},
        {"rows", "number", false, 1, 60, "fill: and so many above each other (1)"},
        {"bone", "text", false, 0, 0, "it rides on this bone (the one it lies on); null: that again"},
        {"slack", "number", false, 0, 2, "a wire: how much longer than its shortest way, 0.1 a tenth (0.06; one that moves: as much as its turrets' turns ask for); null: that again"},
        {"stiff", "number", false, 0, 1, "a wire: 0 limp, 1 in wide bows (the kit's)"},
        {"sag", "number", false, 0, 1, "a wire: 1 hangs down by its weight, 0 bows outward (the kit's)"},
        {"strands", "number", false, 1, 7, "a wire: so many side by side (1)"},
        {"twist", "number", false, -100, 100, "strands: so many turns round each other from end to end (0)"},
        {"socket", "text", false, 0, 0, "a wire: the piece at its ends, or none; null: the kit's"},
        {"socket_size", "number", false, 0.1, 10, "times the usual (1)"},
        {"armor", "text", false, 0, 0, "a wire: what goes over it, a piece of kind armor, or none; null: the kit's"},
        {"armor_size", "number", false, 0.3, 5, "how far it stands out, times the usual (1)"},
        {"armor_length", "number", false, 0.1, 10, "along the wire, times the usual (1)"},
        {"armor_gap", "number", false, -0.8, 20, "between two, in lengths of one; below 0 they overlap; null: the kit's"},
        {"armor_turn", "number", false, -360, 360, "degrees round the wire; 0: its outer side away from the hull"},
        {"armor_tone", "text", false, 0, 0, "as tone, for the armour"},
        {"length", "number", false, 0.001, 1000, "a barrel: world units; in place of an old one it goes back from its muzzle (the old one's, or the kit's); null: that again"},
        {"sections", "sections", false, 0, 0, "a barrel: all its sections from its foot to its muzzle, each {shape, length, thick, thick_end, tone, bevel, sides, count, moves} (the kit's; part_section changes one); null: the kit's again"},
        {"detail", "number", false, 0.2, 1, "a barrel: 1 all of it, less: fewer sides and cut edges (by the unit's size); null: that again"},
        {"spacing", "number", false, 0.001, 100, "a barrel, count of them side by side: world units between two (as near as they go)"},
        {"layout", "text", false, 0, 0, "a barrel, count of them: side, stack or ring (side)"},
        {"aim", "text", false, 0, 0, "a barrel put there by hand: out of the surface, ahead or up (out)"},
        {"alike", "yesno", false, 0, 0, "in place of old parts (part_replace): every one of that shape"},
        {"with", "yesno", false, 0, 0, "the same: what sits on them too"},
        {"bore", "number", false, 0, 0.95, "a barrel: its muzzle's opening, a share of its end, 0 closed (the kit's)"},
        {"bore_tone", "text", false, 0, 0, "a barrel: inside it: a tone, glow, or #rrggbb lit in that colour (dark)"},
        {"keep_old", "yesno", false, 0, 0, "a barrel with weapon: the old one stays to be seen too (no)"},
        {"clear", "number", false, 0.001, 100, "a barrel with weapon: what of the old one lies this near its line is taken away, world units (as thick as it was)"},
        {"glow", "text", false, 0, 0, "the colour of its lights: #rrggbb, army (the army's) or off; null: the kit's"},
        {"strength", "number", false, 0, 1, "of its lights; null: the kit's"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider or a dot being dragged: one undo)"}}},
      {"part_barrels",
       "The old barrels of the unit's weapons: how long and thick each is, where it begins and ends, the bone it sits on and the one that slides with the recoil. part_add's weapon puts a new barrel in their place.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_section",
       "Changes one section of a barrel; what is not given stays. Lengths and thicknesses are in barrels' thicknesses. Tubes, jackets and cones take up what length the others leave.",
       {{"id", "number", true, 1, 4294967295.0, "the barrel"},
        {"section", "number", false, 0, 40, "which, from its foot, 1 the first (1)"},
        {"insert", "yesno", false, 0, 0, "a new one after that one; after 0: before the first (no)"},
        {"copy", "yesno", false, 0, 0, "the same: a copy of it after it (no)"},
        {"drop", "yesno", false, 0, 0, "that one away (no)"},
        {"to", "number", false, 1, 40, "moved to this place in the row"},
        {"shape", "text", false, 0, 0, "tube, jacket (flat sides), cone, collar, ribs, light (lit rings between collars), vents or brake"},
        {"length", "number", false, 0.01, 100, ""},
        {"thick", "number", false, 0.05, 10, "1: as thick as the barrel"},
        {"thick_end", "number", false, 0, 10, "at its other end (0: the same)"},
        {"tone", "text", false, 0, 0, "a tone of the kit or #rrggbb; a light's: #rrggbb, army or off; null: its own"},
        {"bevel", "number", false, 0, 1, "how much its edges are cut"},
        {"sides", "number", false, 0, 32, "4 to 32 (0: round 20, a jacket 8)"},
        {"count", "number", false, 0, 24, "ribs, lit rings, vents round it, a brake's openings (0: the shape's)"},
        {"moves", "yesno", false, 0, 0, "it slides with the recoil"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"part_turrets",
       "The unit's turrets as it has them: the bones they turn and tilt on, how far their guns tilt, their size without the barrels, how many others are like them; and the presets that fit. For part_turret.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_turret",
       "Puts a new turret in place of an old one (turret, from part_turrets), with its barrels, or changes one (id); what is not given stays. It has the old one's size and joints, the muzzles stay where they were, the old one is no longer drawn. "
       "Shares are of the shell's own length, width and height. Its barrels are a part of their own (part_section shapes them). part_fitting puts hatches, vents and lights on it; part_style keeps it under a name of its own.",
       {{"turret", "number", false, 1, 100, "a new one in place of this old one"},
        {"id", "number", false, 1, 4294967295.0, "or: change this one"},
        {"preset", "text", false, 0, 0, "a turret of the kit (the one that fits the unit)"},
        {"style", "text", false, 0, 0, "or one kept with part_style"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"alike", "yesno", false, 0, 0, "a new one: on every turret like it too (yes)"},
        {"form", "text", false, 0, 0, "closed; open, two cheeks with the guns between them, for guns that tilt up far; ball"},
        {"length", "number", false, 0, 100, "world units (0: as the old one)"},
        {"width", "number", false, 0, 100, "the same"},
        {"height", "number", false, 0, 100, "the same"},
        {"ahead", "number", false, -50, 50, "the shell's middle from its joint, world units"},
        {"lift", "number", false, -50, 50, "its foot from its joint, world units"},
        {"front", "number", false, 0.1, 1, "how wide the front is, of the width; never narrower than its guns"},
        {"rear", "number", false, 0.1, 1, "how wide the rear is"},
        {"cheek", "number", false, 0.02, 0.9, "how far back the slanted corners ahead reach, of the length"},
        {"rear_cheek", "number", false, 0.02, 0.9, "the same behind"},
        {"waist", "number", false, 0.05, 0.95, "where it is widest, of the height"},
        {"foot", "number", false, 0.3, 1.3, "how wide it begins, of the width"},
        {"roof", "number", false, 0.2, 1.2, "how wide the roof is, of the width"},
        {"slope", "number", false, 0, 0.7, "how far the roof stays behind the front, of the length"},
        {"rear_slope", "number", false, -0.2, 0.5, "the same behind"},
        {"tilt", "number", false, -0.4, 0.6, "how far the roof falls towards the front, of the height"},
        {"ring", "number", false, 0, 1.5, "the ring it turns on, of the width (0: none)"},
        {"ring_height", "number", false, 0, 4, "of the height"},
        {"plate", "number", false, 0, 0.2, "how thick its raised plates are, of the width (0: none)"},
        {"gap", "number", false, 0, 0.1, "round each plate, of the width"},
        {"roof_plates", "number", false, 1, 6, "rows of plates on the roof"},
        {"floor", "number", false, 0.05, 0.95, "open: how high the part between the cheeks is, of the height"},
        {"housing_size", "number", false, 1, 8, "in barrels' thicknesses"},
        {"housing_length", "number", false, 0, 12, "how far out of the front, in barrels' thicknesses"},
        {"columns", "number", false, 1, 8, "a launcher's tubes across"},
        {"rows", "number", false, 1, 6, "and up"},
        {"housing", "text", false, 0, 0, "what the guns come out of: sleeve (one each), shared, ball, launcher (a block of tubes), none"},
        {"barrel", "text", false, 0, 0, "a barrel of the kit; old, the old ones stay; none"},
        {"barrel_size", "number", false, 0.2, 5, "how thick, times the old ones (1)"},
        {"side_tone", "text", false, 0, 0, "a tone of the kit, army or #rrggbb"},
        {"cheek_tone", "text", false, 0, 0, "the slanted corners ahead"},
        {"roof_tone", "text", false, 0, 0, ""},
        {"roof_front_tone", "text", false, 0, 0, "the roof's foremost row of plates"},
        {"rear_tone", "text", false, 0, 0, ""},
        {"housing_tone", "text", false, 0, 0, ""},
        {"detail", "number", false, 0.2, 1, "1 all of it, less: fewer sides (by the unit's size)"},
        {"keep_old", "yesno", false, 0, 0, "the old one stays to be seen (no)"},
        {"whole", "yesno", false, 0, 0, "even if it is most of the unit, as a robot's body is (no)"},
        {"grip", "text", false, 0, 0, "with id and pixels: a value dragged as with the mouse: length, width, height, front, rear, cheek, rear_cheek, waist, roof, slope, rear_slope, tilt, foot or ahead"},
        {"pixels", "points", false, 0, 7680, "grip: from where to where, [[pixel_x, pixel_y], [pixel_x, pixel_y]] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"part_treads", "The unit's treads and wheels as it has them, with their size and which are alike, and the kit's presets. For part_tread and part_wheel.", {{"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_tread",
       "Puts a new tread in place of an old one (tread, from part_treads) and those like it, or anywhere (places), or changes one (id); what is not given stays. It takes the old one's size and the shape of its loop. Shares are of its own height, width or length. "
       "All treads of a unit have the same links. part_drive makes them run.",
       {{"tread", "number", false, 1, 100, "a new one in place of this old one"},
        {"id", "number", false, 1, 4294967295.0, "or: change this one"},
        {"places", "places", false, -10000, 10000, "or: new ones here, [[x, y, z], ...] in the model's own units, the middle of each on the ground; give length, width and height"},
        {"mirror", "yesno", false, 0, 0, "places: on the other side too (yes)"},
        {"bone", "text", false, 0, 0, "places: what it rides on (the unit's root)"},
        {"preset", "text", false, 0, 0, "a tread of the kit (the one that fits the unit)"},
        {"style", "text", false, 0, 0, "or one kept with part_style"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"alike", "yesno", false, 0, 0, "a new one: in place of every old one like it, so on both sides (yes)"},
        {"drive", "text", false, 0, 0, "its wheels, from the kit, or none: the one that drives it"},
        {"idler", "text", false, 0, 0, "the one at the other end"},
        {"road", "text", false, 0, 0, ""},
        {"roller", "text", false, 0, 0, ""},
        {"drive_at", "text", false, 0, 0, "front or rear"},
        {"points", "text", false, 0, 0, "which way its links point: forward or reverse"},
        {"runs", "text", false, 0, 0, "which way it runs, with its wheels, as the unit drives ahead: forward or reverse"},
        {"pattern", "text", false, 0, 0, "its links: pads, bars, blocks (rubber), chevron, claws, scales; after the game's own: lock, bent, inset (UEF), octagon, grille, zigzag (Cybran), slats, tiles (Aeon), arrows (Seraphim); own: drawn with forms"},
        {"skirt", "text", false, 0, 0, "a plate of the kit on each skirt plate, or none"},
        {"link_tone", "text", false, 0, 0, "a tone of the kit, army or #rrggbb"},
        {"pad_tone", "text", false, 0, 0, "what is raised on a link"},
        {"lit_tone", "text", false, 0, 0, "the light between them"},
        {"guard_tone", "text", false, 0, 0, ""},
        {"skirt_tone", "text", false, 0, 0, ""},
        {"length", "number", false, 0, 200, "world units"},
        {"width", "number", false, 0, 100, "the same"},
        {"height", "number", false, 0, 100, "the same"},
        {"ahead", "number", false, -100, 100, "moved, world units"},
        {"lift", "number", false, -50, 50, "the same"},
        {"out", "number", false, -50, 50, "away from the unit's middle, the same"},
        {"front", "number", false, 0.15, 1, "the foremost wheel with the belt on it, of the height"},
        {"front_lift", "number", false, 0, 0.85, "how far that is off the ground, of the height"},
        {"rear", "number", false, 0.15, 1, "the last wheel"},
        {"rear_lift", "number", false, 0, 0.85, ""},
        {"road_front", "number", false, 0, 0.5, "where the belt leaves the ground ahead: from its end, of the length"},
        {"road_rear", "number", false, 0, 0.5, "the same behind"},
        {"roads", "number", false, 0, 12, "road wheels"},
        {"road_size", "number", false, 0.12, 1, "of the height"},
        {"rollers", "number", false, 0, 8, "under the belt's upper run"},
        {"top", "number", false, 0.2, 1, "how high that run is, of the height"},
        {"sag", "number", false, 0, 0.2, "how far it hangs between them"},
        {"thick", "number", false, 0.02, 0.25, "the belt, of the height"},
        {"wheels", "number", false, 0.2, 1.1, "how wide the wheels are, of the belt"},
        {"link", "number", false, 0.05, 2, "a link's length, of the belt's width"},
        {"columns", "number", false, 1, 6, "pads side by side"},
        {"link_gap", "number", false, 0.02, 0.6, "between two links, of one"},
        {"bar", "number", false, 0.1, 0.95, "how much of a link is raised"},
        {"relief", "number", false, 0, 0.6, "how deep the links look"},
        {"wear", "number", false, 0, 1, "bright worn edges"},
        {"lit", "number", false, 0, 1, "light between the links"},
        {"bolts", "number", false, 0, 4, "on each link"},
        {"guard", "number", false, 0, 0.4, "the guard over it, how thick, of the height (0: none)"},
        {"guard_front", "number", false, 0, 120, "how far it goes round the front, degrees"},
        {"guard_rear", "number", false, 0, 120, "the same behind"},
        {"guard_out", "number", false, 0, 0.6, "over the belt's outer side, of the width"},
        {"skirt_high", "number", false, 0, 1, "plates beside it: how far down, of the height (0: none)"},
        {"skirt_plates", "number", false, 1, 16, ""},
        {"skirt_gap", "number", false, 0, 0.2, "of the length"},
        {"skirt_thick", "number", false, 0.01, 0.3, "of the height"},
        {"stagger", "number", false, 0, 1, "every second column so far ahead, of a link"},
        {"cover", "number", false, 0, 1.2, "a panel inside the belt beside its wheels, how far out: 1 level with the belt (0: none)"},
        {"cover_in", "number", false, 0, 0.6, "its rim from the belt, of the height"},
        {"cover_tone", "text", false, 0, 0, ""},
        {"forms", "sections", false, 0, 0, "a link of your own, flat shapes each over those before it: [{points: [[along, across], ...], height, slope, part}, ...]. along and across 0 to 1 (across 1 is the belt's middle where it has two columns), height 0 a groove's floor to 1 the top, slope its edge's width (0.05), part link, pad or lit"},
        {"grip", "text", false, 0, 0, "with id and pixels: a value dragged as with the mouse: length, width, height, front, rear, front_lift, rear_lift, road_front, road_rear or skirt_high"},
        {"pixels", "points", false, 0, 7680, "grip: from where to where, [[pixel_x, pixel_y], [pixel_x, pixel_y]] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"detail", "number", false, 0.2, 1, "1 all of it, less: fewer sides (by the unit's size)"},
        {"keep_old", "yesno", false, 0, 0, "the old one stays to be seen (no)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"part_wheel",
       "Puts new wheels in place of the unit's own (wheel, from part_treads), or anywhere (places), or changes them (id); what is not given stays. A tread's own wheels are its values drive, idler, road and roller.",
       {{"wheel", "number", false, 1, 100, "new ones in place of this old one"},
        {"id", "number", false, 1, 4294967295.0, "or: change this one"},
        {"places", "places", false, -10000, 10000, "or: new ones here, [[x, y, z], ...] in the model's own units, their middles; give radius and width"},
        {"mirror", "yesno", false, 0, 0, "places: on the other side too (yes)"},
        {"bone", "text", false, 0, 0, "places: what it rides on (the unit's root)"},
        {"preset", "text", false, 0, 0, "a wheel of the kit (the one that fits the unit)"},
        {"style", "text", false, 0, 0, "or one kept with part_style"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"alike", "yesno", false, 0, 0, "a new one: in place of every old one like it, so on both sides (yes)"},
        {"pattern", "text", false, 0, 0, "the tire's: none, blocks, chevron, zigzag, ribs, paddles"},
        {"face", "text", false, 0, 0, "disc, spokes, dish, armor (plates) or rings"},
        {"points", "text", false, 0, 0, "which way its tire's pattern points: forward or reverse"},
        {"runs", "text", false, 0, 0, "which way it turns as the unit drives ahead: forward or reverse"},
        {"tire_tone", "text", false, 0, 0, "a tone of the kit, army or #rrggbb"},
        {"rim_tone", "text", false, 0, 0, ""},
        {"hub_tone", "text", false, 0, 0, ""},
        {"cap_tone", "text", false, 0, 0, ""},
        {"ring_tone", "text", false, 0, 0, "the lit ring's"},
        {"radius", "number", false, 0, 50, "world units (0: as it was)"},
        {"width", "number", false, 0, 50, "the same"},
        {"tire", "number", false, 0, 0.7, "how thick the tire is, of the radius (0: none)"},
        {"shoulder", "number", false, 0, 1, "how round its edges are"},
        {"blocks", "number", false, 4, 60, "round it"},
        {"block_height", "number", false, 0, 0.3, "of the radius"},
        {"dish", "number", false, -0.3, 0.45, "how deep the face lies, of the width"},
        {"spokes", "number", false, 3, 24, "or an armor face's plates"},
        {"hub", "number", false, 0.05, 0.8, "of the radius"},
        {"hub_out", "number", false, 0, 1, "how far it stands out"},
        {"bolts", "number", false, 0, 24, ""},
        {"cap", "number", false, 0, 1, "an armour cap over the face, of the radius (0: none)"},
        {"cap_sides", "number", false, 3, 24, ""},
        {"ring", "number", false, 0, 0.4, "a lit ring round the hub, of the radius (0: none)"},
        {"split", "number", false, 0, 0.6, "a gap round its middle, of the width: a double wheel"},
        {"teeth", "number", false, 0, 40, "a drive wheel's (0: none)"},
        {"tooth", "number", false, 0, 0.4, "how long, of the radius"},
        {"lugs", "number", false, 0, 12, "blocks on its face round the hub (0: none)"},
        {"lug", "number", false, 0.04, 0.5, "how large, of the radius"},
        {"lug_tone", "text", false, 0, 0, ""},
        {"lift", "number", false, -50, 50, "moved out, world units"},
        {"detail", "number", false, 0.2, 1, "1 all of it, less: fewer sides (by the unit's size)"},
        {"keep_old", "yesno", false, 0, 0, "the old one stays to be seen (no)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"part_drive",
       "Lets the new treads and wheels run as if the unit drove; it stays where it is. Never saved.",
       {{"speed", "number", false, -100, 100, "world units a second (0: it stands)"},
        {"turn", "number", false, -360, 360, "degrees a second, + to its right: each side by itself"},
        {"far", "number", false, -100000, 100000, "or: as it is after so many world units, and stands"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_thrusters",
       "The unit's exhaust bones (those its blueprint hangs its exhaust beams on, and those named so): where each lies, which way it points, whether that is ahead, and the engine put there. With show, they are drawn on the unit with an arrow the way it flies. presets: the kit's engines.",
       {{"show", "yesno", false, 0, 0, "draw them, or no longer"}, {"kit", "text", false, 0, 0, "a faction's (the unit's own)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_thruster",
       "An engine on the unit: a row of sections from its intake to its nozzle, at an exhaust bone (its nozzle's end there), or where pixels or places say (its middle there), or changes one (id); what is not given stays. "
       "A note says when its nozzle faces the nose. part_thruster_section changes one section, part_set moves it, part_remove takes it off.",
       {{"id", "number", false, 1, 4294967295.0, "change this one; without it: a new one"},
        {"preset", "text", false, 0, 0, "of the kit, kind thruster (part_thrusters lists them): thruster_jet, thruster_vtol... (the first)"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"exhaust", "names", false, 0, 0, "a bone or several of part_thrusters, or all: an engine at each"},
        {"pixels", "points", false, 0, 7680, "or where: [[pixel_x, pixel_y], ...] on a picture of the last view_shot, an engine at each"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_at's place)"},
        {"from", "text", false, 0, 0, "places: as part_add's (outside)"},
        {"thickness", "number", false, 0, 50, "how wide its body is, world units (0: by the unit's size)"},
        {"length", "number", false, 0, 200, "all of it, world units: its casings take up what the other sections leave (0: its sections' own)"},
        {"size", "number", false, 0.05, 20, "all of it, times that"},
        {"aim", "text", false, 0, 0, "which way its flame goes: back, down, out (of the hull at its place), bone (as its bone points), ahead, up (back)"},
        {"anchor", "text", false, 0, 0, "what lies at its place: nozzle, middle or intake (at a bone: nozzle; else middle)"},
        {"turn", "number", false, -360, 360, "degrees round its line"},
        {"lift", "number", false, -50, 50, "world units up (at a bone) or out of the hull"},
        {"count", "number", false, 0, 8, "several side by side"},
        {"layout", "text", false, 0, 0, "side or stack (side)"},
        {"spacing", "number", false, 0, 50, "between two of them, world units (0: as much as they need)"},
        {"detail", "number", false, 0, 1, "1 all of it, less: fewer corners (0: by the unit's size)"},
        {"heat", "number", false, 0, 1, "how dark and blue its nozzle's metal has gone"},
        {"flame", "text", false, 0, 0, "its flame's preset (part_flame lists them and sets the rest)"},
        {"sections", "sections", false, 0, 0, "all its sections from its intake on, each {shape, form, form_end, tone, trim, inside, face, length, wide, high, wide_end, high_end, corner, count, depth, raise, open, rake, lit} (part_thruster_section tells them)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"bone", "text", false, 0, 0, "it rides on this bone"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "your last change of the unit's parts is taken back first (dragging: one undo)"}}},
      {"part_wing",
       "A wing, fin, canard or blade on the unit: its root's leading edge where pixels or places say, out to the side that place lies on, with its twin on the other side (mirror: no for one alone); or changes one (id); "
       "what is not given stays. Its outline is its plan's (taper, sweep, curve) or your own stations; shares are of its chord unless said. part_set moves it, part_remove takes it off.",
       {{"id", "number", false, 1, 4294967295.0, "change this one; without it: a new one"},
        {"preset", "text", false, 0, 0, "of the kit, kind wing (part_kits lists them): wing_straight, wing_swept, wing_delta, fin, canard; cybran, after the game's own Cybran aircraft (drooping plates that reach forward and end in points): wing_blade, wing_fang, wing_barb, wing_shard, wing_delta, wing_swept, fin_blade (the first)"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"pixels", "points", false, 0, 7680, "where its root lies: [[pixel_x, pixel_y]] on a picture of the last view_shot (several: a wing at each)"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_at's place)"},
        {"from", "text", false, 0, 0, "places: as part_add's (outside)"},
        {"copy", "yesno", false, 0, 0, "yes with two pixels or places on the shown model's own wing (ours where there is one), its root and its tip: its outline (as stations), span, chord, thickness and rise are read from the original between them, seen from above, and it lies where the original's does"},
        {"plan", "text", false, 0, 0, "straight, trapezoid, swept, delta (its trailing edge stays straight; its chord is 0.9 of its span unless said), forward, crescent (bowed back) or blade (hooked forward): sets its taper, sweep and curve and takes your stations away"},
        {"span", "number", false, 0, 200, "root to tip, world units (0: a quarter of the unit's size)"},
        {"chord", "number", false, 0, 200, "its root's, front to back, world units (0: by aspect)"},
        {"aspect", "number", false, 0, 8, "its span against its root's chord where chord is 0 (0: 2.2, a delta's 1.1); a broad Cybran plate has about 1"},
        {"taper", "number", false, 0.02, 3, "its tip's chord against its root's"},
        {"sweep", "number", false, -70, 75, "its leading edge's, degrees back (less than 0: forward)"},
        {"curve", "number", false, -3, 3, "how its leading edge bows: 0 straight, 1 a crescent, 2 with a forward sweep: a blade"},
        {"steps", "number", false, 0, 6, "a bowed edge made of so many straight pieces, with hard kinks (0: smooth)"},
        {"teeth", "number", false, 0, 6, "its trailing edge cut into so many saw teeth (0: none)"},
        {"tooth", "number", false, 0.05, 0.7, "how deep each tooth is cut, a share of its chord there (0.25)"},
        {"field_cut", "number", false, 0, 0.2, "its field's corners clipped so far, a share of its chord (0: square corners)"},
        {"stations", "sections", false, 0, 0, "its outline by hand, root to tip: each {at (0 to 1 of its span), lead (how far back its leading edge lies there, in root chords), chord (in root chords)}; []: its plan's again"},
        {"edge", "text", false, 0, 0, "its profile: round, sharp (a diamond) or chisel (flat, a bevel up from its under side's front)"},
        {"thick", "number", false, 0.01, 0.6, "its thickness, a share of its chord (0.09)"},
        {"thick_tip", "number", false, 0, 0.6, "at its tip (0: as its root)"},
        {"crown", "number", false, 0.15, 0.7, "how far back its thickest place lies (0.35)"},
        {"dihedral", "number", false, -90, 90, "degrees up from level; 90: it stands, a fin (less than 0: down)"},
        {"twist", "number", false, -30, 30, "its tip's nose up, degrees"},
        {"pitch", "number", false, -45, 45, "all of it nose up, degrees"},
        {"fold", "number", false, 0, 0.95, "from this share of its span on it bends (0: none)"},
        {"fold_angle", "number", false, -80, 80, "down by so many degrees (less than 0: up)"},
        {"lead", "number", false, 0, 0.4, "a strip along its leading edge in another tone, so wide (0: none)"},
        {"trail", "number", false, 0, 0.4, "the same along its trailing edge"},
        {"field", "number", false, 0, 0.3, "an army-colour field on it, so far inside its outline (0: none)"},
        {"lines", "number", false, 0, 3, "raised lines inside the field that follow it"},
        {"split", "number", false, 0, 0.9, "its upper side in two bands that follow its outline: ahead of this share of its chord its own tone, behind it its field's (0: one tone)"},
        {"circuit", "number", false, 0, 6, "so many circuit traces: lines from root to tip that follow its outline, each with a jog, a branch and end pads"},
        {"slits", "number", false, 0, 16, "a comb of so many short slits ahead of its trailing edge"},
        {"lamps", "number", false, 0, 6, "a row of so many small lamps in housings behind its leading edge, from near its tip inward"},
        {"blades", "number", false, 0, 3, "so many more blades behind it, fanned: each shorter, lower and swung further back"},
        {"along", "number", false, 0, 8, "panel lines from root to tip"},
        {"across", "number", false, 0, 12, "panel lines from front to back"},
        {"rivets", "number", false, 0, 1, "1: rivets round it"},
        {"flap", "number", false, 0, 0.8, "a flap inboard over so much of its span, drawn by the gaps round it (0: none)"},
        {"aileron", "number", false, 0, 0.8, "an aileron outboard, the same"},
        {"surface", "number", false, 0.08, 0.5, "their chord (0.24)"},
        {"belly", "number", false, 0, 1, "1: its field and lines on its under side too"},
        {"tip", "text", false, 0, 0, "plain, light (a lamp in a housing), pod, fence (a small fin across it) or claw (drawn out into a hook)"},
        {"root", "text", false, 0, 0, "plain or fillet (wider and thicker where it meets the body)"},
        {"sink", "number", false, 0, 0.5, "how far its root reaches into the body, a share of its span (0.04)"},
        {"tone", "text", false, 0, 0, "one of the kit's, army, or a colour #rrggbb (the piece's own)"},
        {"trim", "text", false, 0, 0, "its lines', rivets', tip's (the kit's lightest)"},
        {"lead_tone", "text", false, 0, 0, "its leading strip's (trim)"},
        {"trail_tone", "text", false, 0, 0, "its trailing strip's (trim)"},
        {"field_tone", "text", false, 0, 0, "its field's (army)"},
        {"size", "number", false, 0.05, 20, "all of it, times that"},
        {"turn", "number", false, -360, 360, "all of it swung back round its root, degrees"},
        {"lift", "number", false, -50, 50, "world units up"},
        {"detail", "number", false, 0, 1, "1 all of it, less: fewer pieces along a bowed edge (0: by the unit's size)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (a new one: yes)"},
        {"bone", "text", false, 0, 0, "it rides on this bone"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "your last change of the unit's parts is taken back first (dragging: one undo)"}}},
      {"part_flame",
       "The flames at a unit's engines' nozzles: shown in the tool (show; power 0 at rest to 1 full) and kept with each engine for the effects made later. With id it sets one engine's; what is not given stays. "
       "A flame has a hot core, a body (edge) and a far end (tip); while flames are shown the game's own exhaust beams are not drawn. The answer: every engine's flame with every value said, and the presets.",
       {{"id", "number", false, 1, 4294967295.0, "the engine whose flame is set (without it: nothing is changed)"},
        {"preset", "text", false, 0, 0, "own (the colours of the unit's own exhaust beam), uef_jet, uef_lift, cybran_jet, cybran_lift, aeon_jet, seraphim_jet; it takes the place of all the engine's own values (own where the unit has a beam, else its kit's)"},
        {"core", "text", false, 0, 0, "its hot middle, #rrggbb (the preset's)"},
        {"edge", "text", false, 0, 0, "its body (the preset's)"},
        {"tip", "text", false, 0, 0, "its far end (the preset's)"},
        {"length", "number", false, 0, 60, "at full power, in the nozzle's widths (0: the preset's)"},
        {"width", "number", false, 0, 5, "in the nozzle's widths (0: the preset's)"},
        {"shock", "number", false, -1, 1, "shock diamonds at full power, 0 none to 1 (-1: the preset's)"},
        {"flicker", "number", false, -1, 4, "(-1: the preset's)"},
        {"haze", "number", false, -1, 4, "how much the air behind it bends (-1: the preset's)"},
        {"light", "number", false, -1, 4, "its light on the hull and the ground (-1: the preset's)"},
        {"idle", "number", false, -1, 1, "its length at rest, a share of all (-1: the preset's)"},
        {"bright", "number", false, -1, 4, "(-1: the preset's)"},
        {"show", "yesno", false, 0, 0, "the unit's flames drawn, or no longer"},
        {"power", "number", false, 0, 1, "how they are drawn: 0 at rest to 1 full (1)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "your last change of the unit's parts is taken back first (dragging: one undo)"}}},
      {"part_thruster_section",
       "Changes one section of an engine, puts one in before it (insert) or takes it out (remove); what is not given stays. Lengths and sizes are in the body's widths (1: as wide as the engine). "
       "Casings, fins, vents and cowls take up what length the others leave when the engine has a length of its own.",
       {{"id", "number", true, 1, 4294967295.0, "the engine"},
        {"section", "number", false, 1, 25, "which, from its intake, 1 the first (1)"},
        {"insert", "yesno", false, 0, 0, "a new one before it"},
        {"remove", "yesno", false, 0, 0, "it goes"},
        {"shape", "text", false, 0, 0, "intake (an open mouth), casing (count: ribs), collar (count bands), light (a lit ring between collars), fins, vents (louvres over a dark or lit bed), cowl (armour over its top half), "
                                      "nozzle (the open end), petals (a round nozzle of count plates that narrows), claws (a nozzle with count blades round it), ducts (count flat ducts one over the other)"},
        {"form", "text", false, 0, 0, "its cross-section: round, box or octagon (as the one before ends)"},
        {"form_end", "text", false, 0, 0, "at its end, so that a box runs into a round (as form)"},
        {"length", "number", false, 0.02, 20, "along the engine"},
        {"wide", "number", false, 0.05, 10, "across"},
        {"high", "number", false, 0, 10, "(0: as wide)"},
        {"wide_end", "number", false, 0, 10, "at its end (0: as it begins; petals: by open)"},
        {"high_end", "number", false, 0, 10, "the same"},
        {"corner", "number", false, 0, 0.95, "a box's cut corners, a share of its smaller half (0.3)"},
        {"count", "number", false, 0, 48, "ribs, bands, fins, vents, petals, claws, ducts; an intake's fan blades or bars (0: the shape's own)"},
        {"depth", "number", false, 0, 10, "how deep its opening goes; how far fins stand out; how far claws reach past the end; how far back a cowl goes (0: the shape's own)"},
        {"raise", "number", false, 0, 1, "ribs, a cowl: over the body; a collar's grooves: how deep (0: the shape's own)"},
        {"open", "number", false, 0, 1, "petals: 0 closed to 1 wide; claws: how far their tips curl in (0.5)"},
        {"rake", "number", false, -2, 2, "an intake's top reaches so far ahead of its foot; ducts: each reaches so far past the one below"},
        {"lit", "number", false, 0, 1, "1: its vents' bed or its intake's well glows"},
        {"face", "text", false, 0, 0, "what its opening shows: dark, glow; an intake's fan, grille or cone; a nozzle's vanes or holder (a flame holder and tail cone)"},
        {"tone", "text", false, 0, 0, "one of the kit's, army, or a colour #rrggbb (the piece's own)"},
        {"trim", "text", false, 0, 0, "its ribs', fins', rims', every second petal's (the kit's lightest)"},
        {"inside", "text", false, 0, 0, "its opening's walls (the kit's darkest)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "your last change of the unit's parts is taken back first (dragging: one undo)"}}},
      {"part_light",
       "Windows and small lights on the unit, in a frame of their own: at one place, or along a line (as many as fit from end to end), or changes them (id); what is not given stays. They lie on the hull and bend with it. "
       "Lengths are in panes' heights where nothing else is said. part_set moves them, part_remove takes them off, part_style keeps them under a name.",
       {{"id", "number", false, 1, 4294967295.0, "change this one; without it: a new one"},
        {"preset", "text", false, 0, 0, "of the kit, kind light in part_kits: window_row, window_grid, dot_row, strip, landing_lights... (the first)"},
        {"style", "text", false, 0, 0, "or one kept with part_style"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"pixels", "points", false, 0, 7680, "where: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_at's place)"},
        {"from", "text", false, 0, 0, "places: as part_add's (outside)"},
        {"pane", "text", false, 0, 0, "square, cut, round, or strip: one as long as its frame"},
        {"frame", "text", false, 0, 0, "shared, one round them all; each; none"},
        {"height", "number", false, 0, 20, "a pane's, world units (0: by the unit's size, times scale)"},
        {"scale", "number", false, 0.1, 20, "times the usual height"},
        {"width", "number", false, 0.2, 60, "a pane's; a strip's at one place: its length"},
        {"columns", "number", false, 0, 200, "side by side (0: as many as fit the line)"},
        {"alone", "number", false, 1, 60, "side by side at one place, with columns 0"},
        {"rows", "number", false, 1, 30, "above each other"},
        {"gap", "number", false, 0.05, 40, "between two side by side"},
        {"row_gap", "number", false, 0.05, 20, "between two rows"},
        {"rim", "number", false, 0.05, 3, "how wide the frame is round them"},
        {"raise", "number", false, 0.02, 4, "how far it stands out of the hull"},
        {"depth", "number", false, 0, 3, "how deep the panes lie in it"},
        {"corner", "number", false, 0, 1, "the frame's corners, of half its height"},
        {"corner_sides", "number", false, 1, 6, "1: cut, more: round"},
        {"hood", "number", false, 0, 2, "a lip over each pane"},
        {"bulge", "number", false, 0, 1, "a lens"},
        {"slant", "number", false, -1.5, 1.5, "how far the top end leans along the row"},
        {"lit", "number", false, 0, 1, "the share of panes that shine; the others are dark glass"},
        {"vary", "number", false, 0, 1, "how unlike in brightness they are"},
        {"seed", "number", false, 1, 1000, "which ones"},
        {"glow", "text", false, 0, 0, "the light: #rrggbb, army or off; null: the kit's"},
        {"strength", "number", false, 0, 1, "the light's; null: the kit's"},
        {"tone", "text", false, 0, 0, "the frame's: a tone of the kit, army or #rrggbb; null: its own"},
        {"inside", "text", false, 0, 0, "its inner walls' (dark)"},
        {"play", "text", false, 0, 0, "steady, pulse, blink, run (along the row) or alternate (every second one)"},
        {"period", "number", false, 0.1, 60, "play: seconds"},
        {"low", "number", false, 0, 1, "play: how strong at the weakest"},
        {"steps", "number", false, 2, 12, "run: groups along the row"},
        {"runs", "text", false, 0, 0, "run: forward, as the line was drawn, or reverse"},
        {"second", "number", false, -1, 100000, "all units' lights that play stand still at that second, for a picture (-1: they play)"},
        {"size", "number", false, 0.02, 50, "all of it, times (1)"},
        {"turn", "number", false, -360, 360, "degrees on the surface"},
        {"lift", "number", false, -10, 10, "world units farther out (0)"},
        {"mirror", "yesno", false, 0, 0, "the same on the unit's other side (no)"},
        {"bone", "text", false, 0, 0, "it rides on this bone (the one it lies on); null: that again"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (a slider being dragged: one undo)"}}},
      {"part_fitting",
       "Something of the kit on a turret: adds one, changes one (fitting) or takes one off.",
       {{"id", "number", true, 1, 4294967295.0, "the turret"},
        {"fitting", "number", false, 1, 40, "which, from 1; without it: a new one"},
        {"drop", "yesno", false, 0, 0, "that one away (no)"},
        {"piece", "text", false, 0, 0, "a piece of the kit: hatch, sight, vent_box..."},
        {"face", "text", false, 0, 0, "roof, side, cheek, front or rear (roof)"},
        {"x", "number", false, -1, 1, "from the face's middle to its rim; on the sides ahead (0)"},
        {"y", "number", false, -1, 1, "the same, up; on the roof ahead (0)"},
        {"size", "number", false, 0.01, 2, "its longer side, of the turret's width (0.2)"},
        {"turn", "number", false, -360, 360, "degrees (0)"},
        {"both", "yesno", false, 0, 0, "on the other side too (no)"},
        {"tone", "text", false, 0, 0, "a tone of the kit, army or #rrggbb"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (one undo)"}}},
      {"part_replace",
       "In place of old parts of the unit, under the places given: a plate or a piece of the kit as large as the old part was, or (same) the old part's own shape in a clean tone of the kit, without its old texture, or (none) nothing. "
       "An old part is what hangs together. It is a part like the others: part_set changes it, part_remove brings the old one back.",
       {{"piece", "text", false, 0, 0, "a plate or piece of the kit, same or none (same)"},
        {"pixels", "points", false, 0, 7680, "where: [[pixel_x, pixel_y], ...] on a picture of the last view_shot, each on an old part, on the side that looks out"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"window", "place", false, 0, 16384, "(the window's own: the pixels are of its view, [width, height, 0])"},
        {"places", "places", false, -10000, 10000, "instead of pixels: [[x, y, z], ...] in the model's own units (part_old's place)"},
        {"from", "text", false, 0, 0, "places: as part_add's (outside)"},
        {"alike", "yesno", false, 0, 0, "every old part of that shape too (no)"},
        {"with", "yesno", false, 0, 0, "what sits on it too, bolts and small boxes (yes)"},
        {"mirror", "yesno", false, 0, 0, "the one on the unit's other side too (no)"},
        {"kit", "text", false, 0, 0, "a faction's (the unit's own)"},
        {"tone", "text", false, 0, 0, "a tone of the kit or #rrggbb"},
        {"size", "number", false, 0.02, 50, "of its edges and rims, times the kit's (1)"},
        {"width", "number", false, 0.0005, 100, "world units (as wide as the old one)"},
        {"height", "number", false, 0.0005, 100, "the same"},
        {"thickness", "number", false, 0.0005, 100, "the same"},
        {"turn", "number", false, -360, 360, "quarters, 90, 180 or 270: its top end to another side (0)"},
        {"lift", "number", false, -10, 10, "world units farther out (0)"},
        {"glow", "text", false, 0, 0, "the colour of its lights: #rrggbb, army or off"},
        {"strength", "number", false, 0, 1, "of its lights"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"},
        {"again", "yesno", false, 0, 0, "in place of the last change (one undo)"}}},
      {"part_old",
       "What of the unit still wears its old texture and how sharp it is there: shares of all that is seen (old; blurred, below enough; ours, new parts and new colour), and the worst old parts first, each with a place for part_replace and the way out of the unit there (outward). "
       "show colours them on the unit: red the most blurred, then orange, yellow, light green, green sharp enough; blue in a colour of ours.",
       {{"show", "yesno", false, 0, 0, "coloured, or no longer"}, {"enough", "number", false, 1, 100000, "texture pixels a world unit that are sharp enough (400, or the last given)"}, {"most", "number", false, 0, 500, "so many old parts listed (12)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_remove",
       "Takes a part off, or all of them.",
       {{"id", "number", false, 1, 4294967295.0, "which"}, {"all", "yesno", false, 0, 0, "all of them (no)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}, {"again", "yesno", false, 0, 0, "one undo with the change before it"}}},
      {"part_style",
       "Keeps a part's looks under a name, to be used again on any unit (part_add's style; part_kits lists them).",
       {{"name", "text", true, 0, 0, "the style's"}, {"id", "number", false, 1, 4294967295.0, "the part"}, {"remove", "yesno", false, 0, 0, "that style away (no)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_show", "The parts shown on the units, or not: before and after. Nothing changes.", {{"on", "yesno", false, 0, 0, "shown (yes)"}}},
      {"part_at",
       "The part under a pixel of the last view_shot (0: none), and the unit's surface there: its bone and its place on the model.",
       {{"pixel_x", "number", true, 0, 7680, "from the picture's left edge"},
        {"pixel_y", "number", true, 0, 4320, "from its top edge"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_check",
       "Turns every turret and barrel of the unit through all its weapons let it and looks where a wire gets too short or goes into the unit, or a part goes into another: each fault with the pose where it is worst (unit_pose's turns).",
       {{"show", "number", false, 1, 1000, "poses the unit as this one of the faults has it (unit_pose with rest: back again)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"part_save",
       "Keeps the unit's parts for whoever builds its model: <work>/units/<ID>/<ID>_pieces.json, every part with its values and places, and <ID>_pieces_mesh.json, the finished pieces at rest, each on its bone, with the moving wires' bones "
       "and their entry for the unit's machinery file. part_list reads the first again.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"map_info", "The map shown: its size, water, light, ground layers (texture and repeat) and counts.", {}},
      {"view_get", "The window's camera.", {}},
      {"view_set", "Moves the window's camera. What is not given stays as it is.", CameraValues()},
      {"view_whole", "Shows the whole map in the window.", {}},
      {"view_shot",
       "Makes one or several pictures of the map. Without views: what the window looks at. The window stays where it is.",
       {{"views", "views", false, 0, 0, "up to 12 cameras, each with x, z, distance, pitch, heading, up, or frame; what is not given is the window's"},
        {"whole", "yesno", false, 0, 0, "one picture of the whole map from above in the map's own shape, north up; width is then its longer side"},
        {"width", "number", false, 64, 7680, "pixels (1280)"},
        {"height", "number", false, 64, 4320, "pixels (720)"},
        {"name", "text", false, 0, 0, "the files' name: letters, digits, - and _ (shot)"},
        {"seconds", "number", false, 0, 86400, "the moment of the water, wind and weather shown, in seconds; pictures at 0, 0.04, 0.08 and so on make a film (0)"},
        {"points", "yesno", false, 0, 0, "with the start places, resources, AI markers and their links, areas and spots drawn on it (no)"},
        {"png", "yesno", false, 0, 0, "PNG, exact and large, instead of JPEG"}}},
      {"light_set",
       "The hour and the weather shown. Without any value, or with own: the map's own light.",
       {{"hour", "number", false, 0, 24, "6 sunrise, 12 noon, 18 sunset, 0 night"},
        {"weather", "text", false, 0, 0, "clear, fair, cloudy, overcast, rain, storm, fog or snow (fair)"},
        {"strength", "number", false, 0, 1, "how hard it rains or snows, how thick the fog is (0.5)"},
        {"after_rain", "yesno", false, 0, 0, "the ground still wet from a rain that has stopped (no)"},
        {"own", "yesno", false, 0, 0, "the map's own light"}}},
      {"planet_set",
       "The planet's own light, for our day (light_set with an hour; the map's own light stays as it is). What is not given stays; without any value: what is set. overlay_save keeps it.",
       {{"sun", "colour", false, 0, 4, "the sunlight's colour times this, such as [1.1, 0.95, 0.7] (1, 1, 1)"},
        {"dusk", "colour", false, 0, 4, "the low sun's at sunrise and sunset, times this on top of sun: [0.85, 1, 2.2] rose in place of orange"},
        {"dusk_pale", "number", false, 0, 1, "how far the low sun loses its orange before dusk colours it: 1 white, so that dusk alone is its colour up to the last minute (0)"},
        {"sky", "colour", false, 0, 4, "the day sky's, and so the shadows'"},
        {"night", "colour", false, 0, 4, "the moon's and the night sky's"},
        {"clouds", "colour", false, 0, 4, "the clouds', on top of the sun's"},
        {"water", "colour", false, 0, 4, "the water's own colour times this, shallow and deep; the sky it mirrors gets darker or brighter with it. [1.2, 0.55, 0.3] a green sea, [1.4, 0.33, 0.22] a dull dark one"},
        {"climate", "text", false, 0, 0, "what a game's changing weather draws from: temperate, cold (snow, no rain) or dry (hardly any rain); none: as the player set it"},
        {"brightness", "number", false, 0, 4, "the day's light times this (1)"},
        {"night_brightness", "number", false, 0, 8, "the night's (1)"},
        {"cloudy_brightness", "number", false, 0.25, 4, "the sky's light on a cloudy or foggy day times this: lifts what lies in the clouds' shadow (1)"},
        {"glare", "number", false, 0, 4, "the sun's mirror image on the water at most this bright, so that it does not burn out: 0.4 soft, 1 bright; in the map's own light too (0: as it is)"},
        {"sun_height", "number", false, 18, 90, "degrees over the horizon at noon: 25 a low sun all day (55)"},
        {"opens", "number", false, 0, 24, "the hour a game on this map begins at (kept for the game, which does not read it yet)"},
        {"ash", "number", false, 0, 1, "grey ash drifting down, nothing lying (0)"},
        {"crystal_dust", "number", false, 0, 1, "small glints in the air, most of them round the map's crystals (0)"},
        {"mist", "number", false, 0, 1, "mist on low ground by night, most of it from 5 to 7 in the morning (0)"},
        {"steam", "number", false, 0, 1, "steam off the wet ground after a rain (0)"},
        {"dry_lightning", "number", false, 0, 1, "lightning without rain: a stroke every minute and a half (near 0) to every 22 seconds (1) (0)"},
        {"smoke", "number", false, 0, 1, "smoke haze: the distance lost sooner, a browner light (0)"},
        {"aurora", "number", false, 0, 1, "green light low in the northern sky by night (0)"},
        {"own", "yesno", false, 0, 0, "everything as our own sky again"}}},
      {"looks_set",
       "Switches the remastered looks, all on at first. What is not given stays.",
       {{"atmosphere", "yesno", false, 0, 0, "light in the air, clouds, sky"},
        {"soft_shadows", "yesno", false, 0, 0, "soft shadows"},
        {"ray_tracing", "yesno", false, 0, 0, "bounced light by ray tracing, where the card can"},
        {"weather_effects", "yesno", false, 0, 0, "rain, waves, surf"},
        {"ground_detail", "yesno", false, 0, 0, "grass, plants and fine ground detail"},
        {"fine_metal", "number", false, 0, 2, "a fine tiling detail on units' metal close up (grain, scratches): 0 none, 1 as tuned (the game's default)"}}},
      {"layer_get", "The ground layers' values as the tool has them, with the repeat each is drawn at.", {}},
      {"layer_set",
       "Changes a ground layer, shown at once (another material: after some seconds). What is not given stays. overlay_save keeps it.",
       {{"layer", "number", true, 0, 9, "0 the ground under all others, 1 to 8 painted by masks, 9 the wide tint over all (map_info lists them)"},
        {"material", "text", false, 0, 0, "one of material_list in the layer's place (one of your own brings its changes with it); own: the map's own again"},
        {"tint", "colour", false, 0, 4, "red, green and blue times these, such as [1.1, 1, 0.8] (1, 1, 1)"},
        {"brightness", "number", false, 0, 4, "the colour times this (1)"},
        {"contrast", "number", false, 0, 4, "0 one flat colour, 2 twice the difference to its mean (1)"},
        {"saturation", "number", false, 0, 4, "0 grey, 2 twice as colourful (1)"},
        {"repeat", "number", false, 0, 4096, "world units one repeat of its texture is wide; 0: as the map has it"},
        {"relief", "number", false, 0, 4, "how strongly its bumps stand out, 0 flat (1)"},
        {"roughness", "number", false, -1, 1, "added to its own: -0.3 shinier, 0.3 duller (0)"}}},
      {"layer_colors", "The main colours of a ground layer's texture as it is without changes, the commonest first, each with its share: what layer_edit's pick is chosen from.", {{"layer", "number", true, 0, 9, "which"}}},
      {"layer_edit",
       "Edits a ground layer's texture, shown at once: one of its colours given another (the grass, not the stones in it; light and dark stay), a second material mixed into it, all its colours turned. "
       "What is not given stays. The texture's file stays as it is; undo takes it back, overlay_save keeps it, material_save makes it a material of your own.",
       {{"layer", "number", true, 0, 9, "which (layer_get)"},
        {"pick", "colour", false, 0, 1, "the colour to change, one of layer_colors; null: none"},
        {"reach", "number", false, 0, 1, "how unlike it a colour may be and still change: 0.15 only it, 0.3 its neighbours, 1 nearly all (0.3)"},
        {"to", "colour", false, 0, 1, "what it becomes, as it should look, such as [0.5, 0.2, 0.6]; null: its own"},
        {"strength", "number", false, 0, 1, "how far it goes there (1)"},
        {"brightness", "number", false, 0, 4, "the changed part's brightness, times its own (1)"},
        {"hue", "number", false, -180, 180, "all its colours turned round the colour wheel, degrees (0)"},
        {"mix", "text", false, 0, 0, "a second material of material_list laid into it; none: without"},
        {"share", "number", false, 0, 1, "about how much of the ground the second covers (0.5)"},
        {"where", "text", false, 0, 0, "patches (at first), hollows (between the stones) or tops"},
        {"patches", "number", false, 4, 64, "how many patches lie side by side in one repeat of the texture (16); few large ones show as a pattern: paint does those better"},
        {"mix_repeat", "number", false, 1, 8, "how often the second repeats in one repeat of the first (1)"}}},
      {"layer_reset", "A layer, or all of them, as the map has it.", {{"layer", "number", false, 0, 9, "without it: all, and the blend"}}},
      {"layer_blend", "How layers with a material of ours meet.", {{"blend", "text", true, 0, 0, "soft (they fade), height (stones stand out of sand) or own (as listed for the map)"}}},
      {"sculpt",
       "One stroke of a height brush along a path, shown at once; undo takes it back. Heights are changed beside the map, never in it. "
       "Protected ground (protect_set) stays as it is. A mountain: ridges along its crest with a wide radius, then raise, then smooth its foot.",
       {{"tool", "text", true, 0, 0, "raise, lower, smooth, flatten (to height), noise (bumps up and down), ridges (sharp crests, only up) or restore (back to the map's own)"},
        {"points", "points", false, -512, 8704, "the path: [[x, z], ...], 1 to 200 places in world units; one place is a dab"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"radius", "number", false, 1, 1024, "world units from the path to where the stroke ends (20; a tank is about 1 wide)"},
        {"hardness", "number", false, 0, 1, "the share of the radius with the full effect; 0 a soft hill, 0.8 a steep rim (0.2)"},
        {"amount", "number", false, 0, 200, "world units up or down at the full effect: raise, lower, noise, ridges (3)"},
        {"share", "number", false, 0, 1, "how far it goes at the full effect: smooth, flatten, restore (0.5; restore 1)"},
        {"height", "number", false, 0, 512, "flatten: the height to go to (the ground's at the first place)"},
        {"grain", "number", false, 1, 512, "noise, ridges: the width of the largest bumps; smooth: how wide it evens out (half the radius)"},
        {"edge", "number", false, 0, 200, "world units over which the stroke fades out toward protected ground (6)"},
        {"seed", "number", false, 0, 100000, "noise, ridges: another number, other bumps (1)"},
        {"again", "yesno", false, 0, 0, "yes: your last stroke is taken back first and this one put in its place, as one step of undo (only while nothing else was changed since)"}}},
      {"paint",
       "One stroke of a paint brush along a path: one of the map's layers shown there (layer_get lists them; layer_set changes what a layer looks "
       "like), in place of those over it. Shown at once; undo takes it back. Kept beside the map, never in it. Paints everywhere, protected ground too.",
       {{"layer", "number", false, 0, 8, "which layer is painted; 0 is the ground under all others. With restore: only this one, or every layer"},
        {"restore", "yesno", false, 0, 0, "the map's own paint again instead"},
        {"points", "points", false, -512, 8704, "the path: [[x, z], ...], 1 to 200 places in world units; one place is a dab"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"radius", "number", false, 0.5, 4096, "world units from the path to where the stroke ends (10; a tank is about 1 wide)"},
        {"hardness", "number", false, 0, 1, "the share of the radius with the full effect; 0 fades from the middle, 0.95 a sharp edge (0.5)"},
        {"share", "number", false, 0, 1, "how much of it is laid on at the full effect; 0.3 lets the ground below show through (1)"},
        {"ragged", "number", false, 0, 1, "how torn the edge is: 0 even, 1 long tongues; looks natural with a hardness of 0 to 0.5 (0)"},
        {"grain", "number", false, 0.5, 512, "how wide the edge's tongues are, world units (a third of the radius)"},
        {"seed", "number", false, 0, 100000, "ragged: another number, another edge (1)"},
        {"steep_only", "yesno", false, 0, 0, "only where the ground is steep: rock on cliffs alone"},
        {"steep", "number", false, 1, 89, "steep_only: from about how many degrees on (30)"},
        {"again", "yesno", false, 0, 0, "your last paint stroke is taken back first and this one put in its place, as one step of undo (only while nothing else was changed since)"}}},
      {"rock_open",
       "Begins a rock of your own: one stands on the ground and is made again at every rock_set. rock_save keeps it as a prop to place. The answer has its values, its size, and the triangles of its four levels of detail.",
       {{"kind", "text", false, 0, 0, "boulder, slab (a wide, low plate), spire (a leaning tooth with a shoulder), cliff (a long, shallow piece of a wall that looks south; several overlap to a cliff), outcrop (tilted layers that come out of a slope), group (a large rock with smaller ones), pebbles, scree (a fan of broken stones for a cliff's foot, it runs down to the south), columns (basalt) or crystal (shards) (boulder)"},
        {"name", "text", false, 0, 0, "instead: one of your own, to change it"},
        {"x", "number", false, -4096, 12288, "where it stands, world units (where the view looks, or where the last one stood)"},
        {"z", "number", false, -4096, 12288, "the same, north to south"},
        {"look", "yesno", false, 0, 0, "the view goes there; rock_close brings it back (yes)"},
        {"seed", "number", false, 0, 1000000, "as rock_set's (the kind's own)"},
        {"width", "number", false, 0.2, 60, "as rock_set's (the kind's own)"},
        {"height", "number", false, 0.05, 60, "as rock_set's (the kind's own)"},
        {"roughness", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"cracks", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"flat", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"moss", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"snow", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"soil", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"glow", "number", false, 0, 1, "as rock_set's (the kind's own)"},
        {"material", "text", false, 0, 0, "as rock_set's"},
        {"ground", "text", false, 0, 0, "as rock_set's"},
        {"draft", "yesno", false, 0, 0, "quicker, with coarser textures: a rock_set without it makes the whole one (no)"}}},
      {"rock_set",
       "The rock's values; what is not given stays. Shown at once, undo takes it back.",
       {{"kind", "text", false, 0, 0, "another kind, with that kind's sizes"},
        {"seed", "number", false, 0, 1000000, "another number, another rock of the same sort"},
        {"width", "number", false, 0.2, 60, "world units (a tank is about 1 wide)"},
        {"height", "number", false, 0.05, 60, "world units above the ground"},
        {"roughness", "number", false, 0, 1, "0 smooth and sharply cut, 1 weathered"},
        {"cracks", "number", false, 0, 1, "0 none, 1 split all over"},
        {"flat", "number", false, 0, 1, "how much of its top is cut level"},
        {"material", "text", false, 0, 0, "its surface: material_list with for rock"},
        {"moss", "number", false, 0, 1, "how much moss lies on what faces up"},
        {"snow", "number", false, 0, 1, "the same for snow"},
        {"soil", "number", false, 0, 1, "how far up its foot the ground's material lies, so that it sits in the ground"},
        {"ground", "text", false, 0, 0, "that material: the one the ground has there (setonsr_soil)"},
        {"glow", "number", false, 0, 1, "a light of its own: a crystal all over, others in their cracks; prop_color gives it another colour"},
        {"draft", "yesno", false, 0, 0, "quicker, with coarser textures, and in no undo: while a slider moves. Send the last one without it"}}},
      {"rock_save",
       "Keeps the rock as a prop of your own: prop_list has it (from yours), prop_place and prop_scatter take it on every map. One of that name is replaced.",
       {{"name", "text", true, 0, 0, "small letters, digits and _, a letter first, at most 40"}, {"place", "yesno", false, 0, 0, "it stays where it stands as a placed prop, and the work on it ends (no)"}}},
      {"rock_more",
       "More of the same sort, each another rock and a little larger or smaller, saved as <name>_2, <name>_3 ...: together a set for prop_scatter. rock_save first.",
       {{"count", "number", true, 1, 12, "how many more"}}},
      {"rock_remove", "Takes one of your own rocks out of the list (it is put aside, not deleted). Maps that have it keep their copy.", {{"name", "text", true, 0, 0, "which"}}},
      {"rock_close", "Ends the work on the rock; what was not saved is lost.", {}},
      {"prop_list",
       "What can be placed: trees, bushes, rocks, wrecks and others, by name; from the game, ours (the remastered ones), yours (rock_save) or the open map's own. Those this map has come first (here). size: its height in world units, about.",
       {{"search", "text", false, 0, 0, "only names or kinds (tree, bush, rock, wreck, other) that contain this"}}},
      {"prop_scatter",
       "One stroke that sets props along a path, turned and sized by chance, on the map or the land outside it. Picture only: units walk through them and "
       "nobody reclaims them, so trees and rocks stay off walked ground (on a map of our own the game's own props really stand there: only its points and buildings stay free). Shown at once; undo takes it back; overlay_save keeps them.",
       {{"props", "names", true, 0, 0, "one name of prop_list or a list of up to 50; each place gets one of them by chance (a name given twice comes twice as often)"},
        {"points", "points", false, -4096, 12288, "the path: [[x, z], ...], 1 to 200 places in world units, on the map or the land outside it; one place is a dab"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"radius", "number", false, 0.5, 2048, "world units from the path to where the stroke ends (20)"},
        {"hardness", "number", false, 0, 1, "the share of the radius that is full; from there on fewer and fewer (0.5)"},
        {"spacing", "number", false, 0.3, 500, "world units between two (2; a single tree or bush is about 0.6 wide: 1 a thick wood, 4 loose)"},
        {"size_from", "number", false, 0.05, 20, "the smallest, times the prop's own size (0.8)"},
        {"size_to", "number", false, 0.05, 20, "the largest (1.2)"},
        {"clumps", "number", false, 0, 1, "0 spread evenly, 1 in groups with bare ground between (0)"},
        {"steep", "number", false, 1, 90, "none where the ground is steeper than this, degrees (40)"},
        {"keep", "text", false, 0, 0, "ground that stays free: walked (all that units walk on), places (bases, mass, hydrocarbon) or nothing (walked; for bushes and on a map of our own places)"},
        {"water", "yesno", false, 0, 0, "under water too (no)"},
        {"seed", "number", false, 0, 100000, "another number, other places (1)"},
        {"again", "yesno", false, 0, 0, "your last scatter stroke is taken back first and this one put in its place, as one step of undo (only while nothing else was changed since)"}}},
      {"prop_erase",
       "Takes away the props under a stroke: those placed here, or the map's own too (they are only not drawn; in the game they are still there).",
       {
        {"points", "points", false, -4096, 12288, "the path: [[x, z], ...], 1 to 200 places in world units, on the map or the land outside it; one place is a dab"},
        {"pixels", "points", false, 0, 7680, "instead of points: [[pixel_x, pixel_y], ...] on a picture of the last view_shot"},
        {"picture", "number", false, 1, 12, "which of its pictures (1)"},
        {"radius", "number", false, 0.5, 2048, "world units from the path (10)"},
        {"props", "names", false, 0, 0, "only these"},
        {"which", "text", false, 0, 0, "ours (those placed here) or all (ours)"},
        {"again", "yesno", false, 0, 0, "your last erase stroke is taken back first and this one put in its place"}}},
      {"prop_place",
       "Stands one prop on the ground and answers with its number.",
       {{"prop", "text", true, 0, 0, "its name (prop_list)"},
        {"x", "number", true, -4096, 12288, "west to east, world units"},
        {"z", "number", true, -4096, 12288, "north to south, world units"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0)"},
        {"size", "number", false, 0.05, 20, "times its own (1)"}}},
      {"prop_at",
       "The prop placed here that stands at a place or under a pixel of the last view_shot; number 0: none.",
       {{"x", "number", false, -4096, 12288, "west to east, world units"},
        {"z", "number", false, -4096, 12288, "north to south, world units"},
        {"pixel_x", "number", false, 0, 7680, "instead of x and z: the pixel from the picture's left edge"},
        {"pixel_y", "number", false, 0, 4320, "the pixel from its top edge"},
        {"picture", "number", false, 1, 12, "which of the last view_shot's pictures (1)"}}},
      {"prop_change",
       "Moves, turns or resizes one prop placed here; what is not given stays. It keeps its number.",
       {{"number", "number", true, 1, 4294967295.0, "which (prop_place, prop_at)"},
        {"x", "number", false, -4096, 12288, "west to east, world units"},
        {"z", "number", false, -4096, 12288, "north to south, world units"},
        {"heading", "number", false, -360, 360, "degrees it is turned"},
        {"size", "number", false, 0.05, 20, "times its own"}}},
      {"prop_color",
       "Colours a kind of prop on the whole map, the map's own and those placed here: red trees, blue ferns, darker rocks. Of a tree or a bush only what is green changes, so trunks stay; light and dark stay. "
       "What is not given stays; without any value: what is set. Undo takes it back; overlay_save keeps it.",
       {{"props", "names", false, 0, 0, "tree, bush or rock (all of that kind), grass (the blades, ferns and flowers the ground grows by itself; the ground's own green is layer_set's tint), or names of prop_list; a name's own colour goes before its kind's"},
        {"color", "colour", false, 0, 1, "red, green and blue as they should look, such as [0.8, 0.1, 0.05]; null: its own"},
        {"strength", "number", false, 0, 1, "0 its own colour, 1 wholly the new one (1)"},
        {"brightness", "number", false, 0, 4, "times its own (1)"},
        {"also", "colour", false, 0, 1, "a second colour, which some of them have, one here and one there; null: their own (not for grass)"},
        {"also_share", "number", false, 0, 1, "how many have the second one: 0 none, 0.3 about a third (0)"},
        {"part", "text", false, 0, 0, "green (only what is green; trees and bushes at first) or all (rocks at first; for plants that are not green)"},
        {"own", "yesno", false, 0, 0, "back to its own colours; without props: all of them"}}},
      {"prop_remove", "Takes away one prop placed here.", {{"number", "number", true, 1, 4294967295.0, "which"}}},
      {"protect_set",
       "Which ground no brush changes, and whether it is shown in red (in pictures too).",
       {{"keep", "text", false, 0, 0, "walked (at first: all ground units can stand on, the water and its shore, everything placed), places (the water and its shore, bases, mass and hydrocarbon; trees and rocks go up and down with the ground), water (the water and its shore alone: for hills; in the game units, shots and trees follow the ground and it is laid level under each building) or nothing"},
        {"show", "yesno", false, 0, 0, "the protected ground in red"}}},
      {"undo", "Takes back the last stroke or change of a prop, a layer or the planet's light.", {{"steps", "number", false, 1, 1000, "how many (1)"}}},
      {"redo", "Does again what undo took back.", {{"steps", "number", false, 1, 1000, "how many (1)"}}},
      {"material_list",
       "Our ground materials, for layer_set.",
       {{"search", "text", false, 0, 0, "only names that contain this"}, {"for", "text", false, 0, 0, "ground (as without), unit (what unit_material_set takes) or rock (what rock_set takes)"}}},
      {"material_save",
       "Keeps a ground layer as it is now, its changes and its edited texture, as a material of your own beside ours; layer_set takes it on any map. A small recipe, no new picture.",
       {{"layer", "number", true, 0, 9, "which; it must have one of our materials (layer_get: from)"}, {"name", "text", true, 0, 0, "small letters, digits and _, at most 40; one of your own of that name is replaced"}}},
      {"material_remove", "Takes one of your own materials out of the list. Maps that use it keep their look.", {{"name", "text", true, 0, 0, "which"}}},
      {"overlay_save", "Keeps the changes to this map in the tool's own folder (the game's files are never written). Read again when the map is opened.", {}},
      {"overlay_load", "The changes last saved for this map; what was not saved is lost.", {}},
      {"overlay_show",
       "Which ground is shown, to compare: take the same view_shot after each.",
       {{"show", "text", true, 0, 0, "ours (with the changes), map (without them) or game (the game's own ground textures)"}}},
      {"decals_set",
       "Which of the map's own decals are drawn: painted roads and stains, cracks and ruts. Takes some seconds.",
       {{"show", "text", true, 0, 0, "all, relief (bumps only), painted (colour only), off, or own (as listed for the map; relief where nothing is)"}}},
      {"ground_at",
       "The ground at a place of the map, or under a pixel of the last view_shot: where it is, its height, the water's depth over it, its slope, and the ground layers seen there with their textures' own colour at that place (for layer_edit's pick).",
       {{"x", "number", false, 0, 8192, "west to east, world units"},
        {"z", "number", false, 0, 8192, "north to south, world units"},
        {"pixel_x", "number", false, 0, 7680, "instead of x and z: the pixel from the picture's left edge"},
        {"pixel_y", "number", false, 0, 4320, "the pixel from its top edge"},
        {"picture", "number", false, 1, 12, "which of the last view_shot's pictures (1)"}}},
      {"unit_place",
       "Stands a unit on the map, to see its size beside the ground. Only a figure: it is not saved.",
       {{"unit", "text", true, 0, 0, "its blueprint id, such as uel0201 (a tank), uel0001 (a commander), ueb0101 (a factory)"},
        {"x", "number", true, 0, 8192, "west to east, world units"},
        {"z", "number", true, 0, 8192, "north to south, world units"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0)"},
        {"lift", "number", false, 0, 500, "so high over the ground or the water (0)"}}},
      {"unit_clear", "Takes the placed units away.", {}},
      {"unit_list",
       "The units there are, the mods' too: id, name, what it is, faction, kind (structure, land, air, naval, commander, experimental, other), tech, ours (there is a remastered model), mod.",
       {{"search", "text", false, 0, 0, "only those with these words, in any order, such as uef structure, or cybran tank"}}},
      {"unit_show",
       "One unit alone on a level place of the open map (a ship on the water, where there is some), the view on it; answers with its true size. Without unit: back to the units placed and the view as "
       "they were. Nothing of it is saved. The lights_ commands work on it.",
       {{"unit", "text", false, 0, 0, "its blueprint id; left out: no more"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0: it faces south, toward a view of heading 0)"},
        {"beside", "yesno", false, 0, 0, "the game's own model to the right of ours, where there is one of ours (no)"},
        {"original", "yesno", false, 0, 0, "the game's own model alone, in the place of ours and with the same view, to look at it closely (no)"}}},
      {"unit_layer_set",
       "Tries dirt, dust, snow, wet, rust or scorch over a unit or structure, ours or the game's own, to see how it looks: nothing is written and the unit stays as it is. Every one of that unit "
       "placed or shown wears it (the original beside ours stays clean). What is not given stays; without layer: what it wears. Undo takes it back.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"},
        {"layer", "text", false, 0, 0, "dirt, dust, snow, wet, rust or scorch"},
        {"strength", "number", false, 0, 1, "0 none, 1 all it can (0.5 the first time)"},
        {"size", "number", false, 0.1, 10, "its patches, times their own size (1)"},
        {"where", "text", false, 0, 0, "where it gathers first: up (what faces up), recesses, edges, ground (from the ground up), all"},
        {"color", "colour", false, 0, 1, "red, green and blue as they should look; for wet what the water tints with; null: its own"},
        {"clear", "yesno", false, 0, 0, "takes that layer off, its values as made again; without layer: all of them"},
        {"again", "yesno", false, 0, 0, "in place of the last one (a slider being dragged: one undo for all of it)"}}},
      {"unit_material_set",
       "Tries a material on a part of a unit (parts_there of unit_look_get; a unit without a part map: the whole of it), its panel lines kept. The unit's files stay as they are. What is not given stays. "
       "Army colour takes the shine, relief, wear and dirt only; lamps and glass stay. Undo takes it back.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"},
        {"part", "text", false, 0, 0, "such as Steel, Light steel, Tracks; left out: every part without values of its own"},
        {"material", "text", false, 0, 0, "one of material_list with for unit; own: its own paint"},
        {"size", "number", false, 0.05, 20, "times the material's own (1)"},
        {"strength", "number", false, 0, 1, "how much of the material or the colour (1)"},
        {"color", "colour", false, 0, 1, "red, green and blue the material, or without one the part's own paint, is tinted with; null: none"},
        {"roughness", "number", false, -1, 1, "-1 a mirror, 0 as it is, 1 matt"},
        {"metal", "number", false, -1, 1, "-1 no metal, 0 as it is, 1 all metal"},
        {"relief", "number", false, 0, 4, "the material's, times its own (1)"},
        {"wear", "number", false, 0, 1, "paint rubbed off its edges down to bare metal (0)"},
        {"dirt", "number", false, 0, 1, "dark dirt in its recesses (0)"},
        {"clear", "yesno", false, 0, 0, "that part as it was; without part: all of them"},
        {"again", "yesno", false, 0, 0, "in place of the last one (one undo for both)"}}},
      {"unit_look_save",
       "Keeps what a unit wears as a recipe, <work>/looks/<ID>.json, for whoever makes its textures; the unit itself stays as it is.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"}}},
      {"unit_look_get", "What is tried on a unit (unit_layer_set, unit_material_set), and the parts it has.", {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"}}},
      {"lights_reload",
       "A placed unit's list of lights (<id>_lights.bp) read again from the disk and shown at once; answers as lights_get.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"},
        {"trial", "yesno", false, 0, 0, "the list <id>_lights.bp in the folder lights of the tool's own folder instead, for any unit, with lights of its own or not; the unit's own file stays as it is (no: the unit's own)"}}},
      {"lights_show",
       "Draws the placed units' lights, in the window and in view_shot: a dot at each, an arrow along its middle, its cone, and the ring it makes on the ground or the water (full light inside "
       "the thin ring, weaker with the distance: at the end of its reach nothing; a ring in the air is that end). Each has the colour lights_get names. They shine at night: light_set hour 23.",
       {{"show", "yesno", false, 0, 0, "draw them (yes)"},
        {"unit", "text", false, 0, 0, "only this unit's (all)"},
        {"light", "number", false, 0, 16, "only this one, by its number of lights_get (0: all)"},
        {"alone", "yesno", false, 0, 0, "the unit's other lights go dark, and this one does not blink; with show no, nothing is drawn over it (no)"}}},
      {"lights_get",
       "A placed unit's lights in numbers, the unit at rest. turn: degrees, 0 straight ahead, + to its right; tilt: 0 level, - down; opening: the whole cone; reach, height and distances in world units; "
       "lands: where its middle meets the ground; pool_width, pool_from, pool_to: the lit patch there. hits_own_unit: the share of the beam that falls on the unit itself first, on which bone and how far "
       "ahead. warnings: what is probably wrong with it. turn and tilt are the unit's at rest, the rest as unit_pose has it.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"}}},
      {"lights_set",
       "Changes one light of a placed unit, shown at once; what is not given stays. Any unit, ours or not. Nothing is written before lights_save, and the unit's own file never; undo takes it back.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"},
        {"light", "number", true, 1, 200, "its number of lights_get"},
        {"position", "place", false, -10000, 10000, "where it is in the model's own units, as the list has it: [x, y, z], -x to its right, z ahead"},
        {"move", "place", false, -1000, 1000, "instead: moved by [right, up, ahead] in world units"},
        {"turn", "number", false, -360, 360, "degrees, 0 straight ahead, + to its right"},
        {"tilt", "number", false, -90, 90, "degrees, 0 level, - down"},
        {"along", "text", false, 0, 0, "instead of turn and tilt: as this bone points at rest (straight with a barrel)"},
        {"opening", "number", false, 0, 178, "the whole cone, degrees; 0: it shines to all sides"},
        {"reach", "number", false, 0.01, 500, "how far it shines, world units"},
        {"strength", "number", false, 0, 50, "1 a strong lamp, 0.3 a marker, 3 a floodlight"},
        {"color", "colour", false, 0, 1, "its light, linear: [red, green, blue]"},
        {"glow", "number", false, 0, 1, "a beam's share that shines to all sides close by"},
        {"blink", "number", false, 0, 60, "seconds for one on and off; 0: steady"},
        {"bone", "text", false, 0, 0, "the bone it rides on; unit: the unit itself"},
        {"kind", "text", false, 0, 0, "head, hull (its faint glow, in the army's colour), work, beacon or another word; none: no word"},
        {"again", "yesno", false, 0, 0, "in place of the last change of its lights (one undo for both)"}}},
      {"lights_add",
       "A new light on a placed unit: under a pixel of the last view_shot it sits on the surface there, faces outward and rides on that bone; or at position. The other values as lights_set. "
       "At most 16 are lit, the first ones of the list.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"},
        {"like", "number", false, 1, 200, "with the values of this light of it"},
        {"pixel_x", "number", false, 0, 7680, "the pixel of the last view_shot from its left edge"},
        {"pixel_y", "number", false, 0, 4320, "from its top edge"},
        {"picture", "number", false, 1, 12, "which of the last view_shot's pictures (1)"},
        {"position", "place", false, -10000, 10000, "where it is in the model's own units, as the list has it: [x, y, z], -x to its right, z ahead"},
        {"move", "place", false, -1000, 1000, "instead: moved by [right, up, ahead] in world units"},
        {"turn", "number", false, -360, 360, "degrees, 0 straight ahead, + to its right"},
        {"tilt", "number", false, -90, 90, "degrees, 0 level, - down"},
        {"along", "text", false, 0, 0, "instead of turn and tilt: as this bone points at rest (straight with a barrel)"},
        {"opening", "number", false, 0, 178, "the whole cone, degrees; 0: it shines to all sides"},
        {"reach", "number", false, 0.01, 500, "how far it shines, world units"},
        {"strength", "number", false, 0, 50, "1 a strong lamp, 0.3 a marker, 3 a floodlight"},
        {"color", "colour", false, 0, 1, "its light, linear: [red, green, blue]"},
        {"glow", "number", false, 0, 1, "a beam's share that shines to all sides close by"},
        {"blink", "number", false, 0, 60, "seconds for one on and off; 0: steady"},
        {"bone", "text", false, 0, 0, "the bone it rides on; unit: the unit itself"},
        {"kind", "text", false, 0, 0, "head, hull (its faint glow, in the army's colour), work, beacon or another word; none: no word"},
        {"again", "yesno", false, 0, 0, "in place of the last change of its lights"}}},
      {"lights_remove", "Takes a light off a placed unit.", {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"}, {"light", "number", true, 1, 200, "its number of lights_get"}}},
      {"lights_mirror", "Gives a light its twin on the unit's other side, on the bone there.", {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"}, {"light", "number", true, 1, 200, "its number of lights_get"}}},
      {"lights_copy",
       "Gives a placed unit another unit's lights in place of its own, at the same places by the two models' size. Bones it does not have: they ride on the unit itself.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"}, {"from", "text", true, 0, 0, "the other unit's blueprint id"}}},
      {"lights_save", "Writes a unit's lights as they are now to <work>/lights/<id>_lights.bp, where lights_reload with trial finds them. Its own file stays as it is.", {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"}}},
      {"lights_at", "What is under a pixel of the last view_shot: the number of a light drawn there (0: none), and the place on the unit's surface.",
       {
        {"pixel_x", "number", true, 0, 7680, "the pixel of the last view_shot from its left edge"},
        {"pixel_y", "number", true, 0, 4320, "from its top edge"},
        {"picture", "number", false, 1, 12, "which of the last view_shot's pictures (1)"}}},
      {"unit_outline",
       "The game's own model's outline over the unit shown, as lines, from wherever the view is (pictures too), and how far our shape has gone from it, both at rest: seen from above, from the side and from the front, "
       "how much of ours lies outside the original's outline (outside) and how much of the original's ours leaves bare (missing), per cent of the original's area there; and both sizes.",
       {{"show", "yesno", false, 0, 0, "the lines on, or off (as they are)"}, {"unit", "text", false, 0, 0, "its blueprint id (the one shown)"}}},
      {"unit_pose",
       "Turns a placed unit's turrets, or one bone with all that hangs on it; its lights go along. It stays so until it is changed, and is never saved.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the unit placed last)"},
        {"turn", "number", false, -180, 180, "degrees, + to its right"},
        {"tilt", "number", false, -90, 90, "degrees, + up"},
        {"bone", "text", false, 0, 0, "this bone about its own axes (the turrets and barrels its weapons name)"},
        {"rest", "yesno", false, 0, 0, "everything back to rest first"}}},
      {"death_play",
       "Plays a unit's death where it stands (unit_show or unit_place first), as the game plays it, by the unit's own script: alive for a second, then the explosion, the pieces, the wreck. The map and "
       "the files stay as they are. view_shot shows the play's moment: play_set with time, then view_shot. Answers with the play's state, as play_get.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"},
        {"beside", "yesno", false, 0, 0, "the game's own unit dying to the right of ours, where there is one of ours (as unit_show has it)"},
        {"overkill", "number", false, 0, 10, "how far over its health the last hit went: above 1 no wreck stays (0.2)"},
        {"seconds", "number", false, 2, 90, "how long the play is (12; a commander's explosion goes on for a minute and more)"},
        {"speed", "number", false, 0.02, 4, "1 as in the game, 0.1 ten times slower (as it was)"},
        {"loop", "yesno", false, 0, 0, "from the start again at its end (as it was)"},
        {"paused", "yesno", false, 0, 0, "held at its first moment (no)"}}},
      {"weapon_list",
       "A unit's weapons: label, name, what it shoots (a shot's id, or beam), what it can hit, its reach, whether an order fires it (overcharge, a missile).",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"}}},
      {"weapon_play",
       "A unit fires one of its weapons where it stands (unit_show or unit_place first), by its own script, as in the game: it gets its target at second 1. play_get then gives the parts (muzzle, shot, trail, beam, "
       "hit), play_part changes them, play_set steers it. The map and the files stay as they are.",
       {{"unit", "text", false, 0, 0, "its blueprint id (the one shown, else the unit placed last)"},
        {"weapon", "text", false, 0, 0, "its label of weapon_list, or all: every one that shoots at the ground (the first)"},
        {"target", "text", false, 0, 0, "a unit's id to stand there and be hit, or ground (ground; an aircraft or a submarine for what hits only those)"},
        {"distance", "number", false, 1, 500, "how far ahead of it (well within its reach)"},
        {"turn", "number", false, -180, 180, "degrees to its right from straight ahead: its turret has to turn (where the weapon points by itself: 180 for a rear turret)"},
        {"beside", "yesno", false, 0, 0, "the game's own unit and effects to the right of ours, where there is one of ours (as unit_show has it)"},
        {"seconds", "number", false, 3, 90, "how long the play is; it stops firing 2.5 before its end (10; 16 by an order)"},
        {"speed", "number", false, 0.02, 4, "1 as in the game, 0.1 ten times slower (as it was)"},
        {"loop", "yesno", false, 0, 0, "from the start again at its end (as it was)"},
        {"paused", "yesno", false, 0, 0, "held at its first moment (no)"},
        {"look", "text", false, 0, 0, "the view from the side on: all (it and what it fires at), unit, hit, or stay: the view as it is (all the first time a weapon plays, then stay)"}}},
      {"effect_list",
       "The effects that effect_play plays alone: group (the game's name for effects that go together, as a flash or a hit), emitter (one effect), shot (a shell or missile, flying and hitting), entity (a nuke's "
       "explosion and its like). Beams and trails play with their weapon or shot.",
       {{"search", "text", false, 0, 0, "words its name or kind must contain (ours: where we made one)"}, {"most", "number", false, 1, 2000, "how many at most (200)"}}},
      {"effect_play",
       "Plays one effect alone on the map, where the view looks or at x, z. play_get, play_part, play_set, play_save and play_stop work on it as on a death.",
       {{"effect", "text", true, 0, 0, "its name of effect_list"},
        {"kind", "text", false, 0, 0, "group, emitter, shot or entity, where two have one name"},
        {"x", "number", false, 0, 8192, "where (what the view looks at)"},
        {"z", "number", false, 0, 8192, "where"},
        {"height", "number", false, -20, 200, "above the ground or the water (0; a shot 1.5)"},
        {"distance", "number", false, 1, 200, "a shot: how far it flies (12)"},
        {"hit", "text", false, 0, 0, "a shot: what it meets: land, unit, water, underwater, shield, air or none (land)"},
        {"faction", "text", false, 0, 0, "as that faction plays it, where we made one of its own: uef, aeon, cybran or seraphim"},
        {"beside", "yesno", false, 0, 0, "the game's own to the right of ours (no)"},
        {"apart", "number", false, 1, 100, "how far apart the two are (8)"},
        {"seconds", "number", false, 2, 90, "how long the play is (6; an entity 30)"},
        {"speed", "number", false, 0.02, 4, "1 as in the game, 0.1 ten times slower (as it was)"},
        {"loop", "yesno", false, 0, 0, "from the start again at its end (as it was)"},
        {"paused", "yesno", false, 0, 0, "held at its first moment (no)"}}},
      {"play_set",
       "Steers what plays: hold it, slow it, go to a moment, step on or back. Going to a moment or stepping holds it there unless paused is given as no; it answers when the moment is shown.",
       {{"paused", "yesno", false, 0, 0, "yes holds it, no lets it go on (from the start, at its end)"},
        {"time", "number", false, 0, 90, "to this second of the play (the unit dies at 1)"},
        {"step", "number", false, -90, 90, "seconds on, or back with a minus: 0.033 is one frame"},
        {"speed", "number", false, 0.02, 4, "1 as in the game, 0.1 ten times slower"},
        {"loop", "yesno", false, 0, 0, "from the start again at its end"}}},
      {"play_get",
       "What plays, its moment, and its parts: each effect by name with its kind (glow, smoke, dark, shimmer, beam, trail), when it first came, how often, whether it is ours, and what is tried on it. "
       "in_fireball: the big explosion is drawn in its place. Parts come into the list as the play reaches them.",
       {}},
      {"play_part",
       "Changes a part of what plays, or switches it off, to try it: shown at once, the play wound back to its moment. The files stay as they are; undo takes it back. What is not given stays.",
       {{"part", "text", true, 0, 0, "its name of play_get, or all: every part"},
        {"on", "yesno", false, 0, 0, "no: without it"},
        {"alone", "yesno", false, 0, 0, "yes: all other parts off; no: all on again"},
        {"size", "number", false, 0.05, 10, "times its own size"},
        {"time", "number", false, 0.1, 10, "2: twice as long, 0.5: half as long"},
        {"strength", "number", false, 0, 10, "times its own brightness, or thickness for smoke"},
        {"count", "number", false, 0, 10, "times as many (not for beams, trails and pieces)"},
        {"throw", "number", false, 0, 10, "how fast they are thrown, times their own speed (as count)"},
        {"color", "colour", false, 0, 1, "another colour, linear: [red, green, blue]; null: its own again"},
        {"reset", "yesno", false, 0, 0, "first as its file has it"},
        {"again", "yesno", false, 0, 0, "in place of the last change of its parts (one undo for both)"}}},
      {"play_save", "Writes what is tried on what plays to <work>/effects (<id>_death.json, <id>_<weapon>.json, effect_<name>.json), for the effects' files to be made by it.", {}},
      {"play_load", "Tries what play_save wrote for what plays.", {}},
      {"play_stop", "Ends the play: the unit stands there again and the ground is clean.", {}},
      {"quit",
       "Closes the map tool. Says no while something is not saved (the map, a rock being made, a unit's paint or parts), unless discard.",
       {{"discard", "yesno", false, 0, 0, "yes: what is not saved may be lost (no: the command says no while there is some)"}}},
  };
  return commands;
}

const Command* Find(const std::string& name) {
  for (const Command& c : Commands())
    if (name == c.name) return &c;
  return nullptr;
}

std::string Number(double v) {
  char text[40];
  snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string YesNo(bool v) { return v ? "true" : "false"; }
std::string Triple(const render::Vec3& v) { return "[" + Number(v.x) + "," + Number(v.y) + "," + Number(v.z) + "]"; }

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
constexpr char kOwnMap[] = "/maps/takumi_own/takumi_own.scmap";  // [ownmap]

// A file written beside the old one, then in its place; its folder is made.
bool WriteWhole(const std::string& to, const std::string& text, std::string* why) {
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(to).parent_path(), error);
  std::ofstream out(to + ".new", std::ios::binary);
  out << text;
  out.close();
  if (out) std::filesystem::rename(to + ".new", to, error);
  return out && !error ? true : (*why = to + " could not be written", false);
}

// [wholesave] The files of one save, all of them or none: each is written beside its target first (".new"), and only once all are there
// do they take their targets' places, a copy of the old ones kept beside them (".old") until Keep. What is not kept by then is taken back
// when the set goes: the new files away, the old ones in their places again. A target is never missing, not even if the program ends
// half-way: the old one is copied, not moved, and the new one goes over it in one rename.
class SaveSet {
 public:
  SaveSet() = default;
  SaveSet(const SaveSet&) = delete;
  SaveSet& operator=(const SaveSet&) = delete;
  ~SaveSet() {
    Back(nullptr);
    std::error_code no;
    // Only a file of ours: a folder by that name is not touched.
    for (const File& f : files_)
      if (std::filesystem::is_regular_file(std::filesystem::path(f.to + ".new"), no)) std::filesystem::remove(std::filesystem::path(f.to + ".new"), no);
  }
  // `to`'s new bytes, beside it for now (its folder is made); false: they could not be written.
  bool Add(const std::string& to, const std::string& bytes) {
    Known(to);
    std::error_code no;
    std::filesystem::create_directories(std::filesystem::path(to).parent_path(), no);
    std::ofstream out(std::filesystem::path(to + ".new"), std::ios::binary);
    out << bytes;
    out.close();
    return static_cast<bool>(out);
  }
  // One whose new file something else writes beside it (`to` + ".new").
  void Added(const std::string& to) { Known(to); }
  // All in their targets' places. False: one could not be (`why`: which, and what the system said), and every old file is in its place again.
  bool Place(std::string* why) {
    for (File& f : files_) {
      const std::filesystem::path to(f.to), fresh(f.to + ".new"), old(f.to + ".old");
      std::error_code error;
      f.had = std::filesystem::exists(to, error);
      if (error) return *why = f.to + ": " + error.message(), Back(why), false;
      if (f.had) {
        // An .old left by an earlier save (one that could not be put back, or a stop before Keep) may be the only copy of an older file:
        // it is kept under the first free name <file>.old1, .old2 ..., never overwritten.
        // (status and is_regular_file with an error code report a missing file as an error; exists does not: here a missing one is none)
        const std::filesystem::file_type was = std::filesystem::symlink_status(old, error).type();
        if (was == std::filesystem::file_type::not_found) error.clear();
        if (!error && was == std::filesystem::file_type::regular) {  // (a folder by that name is not ours: copy_file below fails on it)
          std::filesystem::path aside;
          for (int n = 1; !error && (aside.empty() || std::filesystem::exists(aside, error)); ++n) aside = f.to + ".old" + std::to_string(n);
          if (!error) std::filesystem::rename(old, aside, error);  // (a name that cannot be looked at is never renamed over)
        }
        if (error) return *why = f.to + ".old: " + error.message(), Back(why), false;
        std::filesystem::copy_file(to, old, std::filesystem::copy_options::none, error);
        if (error) return *why = f.to + ": " + error.message(), Back(why), false;
      }
      std::filesystem::rename(fresh, to, error);
      if (error) {
        std::error_code no;
        if (f.had) std::filesystem::remove(old, no);  // its old one is still in place: the copy goes
        return *why = f.to + ": " + error.message(), Back(why), false;
      }
      f.placed = true;
    }
    return true;
  }
  // After Place: the old files in their places again (as on a failure), one that cannot be is added to `why`.
  void Undo(std::string* why) { Back(why); }
  // The new files stay: the old ones away.
  void Keep() {
    std::error_code no;
    for (File& f : files_) {
      if (f.placed && f.had) std::filesystem::remove(std::filesystem::path(f.to + ".old"), no);
      f.placed = false;
    }
  }

 private:
  struct File {
    std::string to;
    bool had = false, placed = false;  // an old file was there; the new one is in its place
  };
  // The old files in their places again, the last placed first; where there was none, the new one away. One that cannot be put back
  // is added to `why` (its old one stays as <file>.old).
  void Back(std::string* why) {
    for (auto f = files_.rbegin(); f != files_.rend(); ++f) {
      if (!f->placed) continue;
      std::error_code error;
      if (f->had) std::filesystem::rename(std::filesystem::path(f->to + ".old"), std::filesystem::path(f->to), error);
      else std::filesystem::remove(std::filesystem::path(f->to), error);
      if (error && why) *why += "; and " + f->to + " could not be put back as it was (" + error.message() + (f->had ? ": the old one is " + f->to + ".old)" : ")");
      f->placed = false;
    }
  }
  // A target once only: named again (in another case too), its new bytes replace the earlier ones, as the last written won before.
  void Known(const std::string& to) {
    auto low = [](std::string s) {
      for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c == '\\' ? '/' : c)));
      return s;
    };
    for (const File& f : files_)
      if (low(f.to) == low(to)) return;
    files_.push_back({to});
  }
  std::vector<File> files_;
};

// "/maps/x1ca_001/x1ca_001.scmap" -> "x1ca_001"
std::string NameOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  const std::string file = path.substr(slash == std::string::npos ? 0 : slash + 1);
  return file.substr(0, file.rfind('.'));
}

// Is everything in `v` one of `values`, of its kind and in its range?
bool Check(const std::vector<Value>& values, const JsonValue& v, std::string* why) {
  if (v.kind != JsonValue::Object && v.kind != JsonValue::Null) {
    *why = "the values must be an object";
    return false;
  }
  for (const auto& m : v.members) {
    const Value* known = nullptr;
    std::string names;
    for (const Value& k : values) {
      if (m.first == k.name) known = &k;
      names += (names.empty() ? "" : ", ") + std::string(k.name);
    }
    if (!known) {
      *why = "there is no value \"" + m.first + "\"" + (names.empty() ? " (this takes none)" : "; there are: " + names);
      return false;
    }
    const std::string type = known->type;
    if (m.second.kind == JsonValue::Null) continue;
    if (type == "number") {
      if (m.second.kind != JsonValue::Number || !std::isfinite(m.second.number) || m.second.number < known->low || m.second.number > known->high) {
        *why = m.first + " must be a number from " + Number(known->low) + " to " + Number(known->high);
        return false;
      }
    } else if (type == "text") {
      if (m.second.kind != JsonValue::String || m.second.text.size() > 200) {
        *why = m.first + " must be a text of at most 200 letters";
        return false;
      }
    } else if (type == "yesno") {
      if (m.second.kind != JsonValue::Bool) {
        *why = m.first + " must be true or false";
        return false;
      }
    } else if (type == "colour" || type == "place") {
      bool right = m.second.kind == JsonValue::Array && m.second.items.size() == 3;
      for (const JsonValue& n : m.second.items) right = right && n.kind == JsonValue::Number && n.number >= known->low && n.number <= known->high;
      if (!right) {
        *why = m.first + " must be three numbers from " + Number(known->low) + " to " + Number(known->high) + (type == "place" ? ": [x, y, z]" : ": [red, green, blue]");
        return false;
      }
    } else if (type == "points") {
      bool right = m.second.kind == JsonValue::Array && !m.second.items.empty() && m.second.items.size() <= 200;
      for (const JsonValue& pair : m.second.items) {
        right = right && pair.kind == JsonValue::Array && pair.items.size() == 2;
        for (const JsonValue& n : pair.items) right = right && n.kind == JsonValue::Number && n.number >= known->low && n.number <= known->high;
      }
      if (!right) {
        *why = m.first + " must be a list of 1 to 200 pairs of numbers from " + Number(known->low) + " to " + Number(known->high) + ": [[100, 200], [120, 210]]";
        return false;
      }
    } else if (type == "places") {
      bool right = m.second.kind == JsonValue::Array && !m.second.items.empty() && m.second.items.size() <= 200;
      for (const JsonValue& three : m.second.items) {
        right = right && three.kind == JsonValue::Array && three.items.size() == 3;
        for (const JsonValue& n : three.items) right = right && n.kind == JsonValue::Number && n.number >= known->low && n.number <= known->high;
      }
      if (!right) {
        *why = m.first + " must be a list of 1 to 200 places: [[x, y, z], [x, y, z]]";
        return false;
      }
    } else if (type == "sections") {  // (what each holds: ReadSections)
      if (m.second.kind != JsonValue::Array || (m.second.items.empty() && m.first != "stations") || m.second.items.size() > 40) {  // (a wing's stations: none is its plan's again)
        *why = m.first + " must be a list of 1 to 40 objects";
        return false;
      }
    } else if (type == "names") {
      bool right = m.second.kind == JsonValue::String || (m.second.kind == JsonValue::Array && !m.second.items.empty() && m.second.items.size() <= 50);
      for (const JsonValue& n : m.second.items) right = right && n.kind == JsonValue::String;
      if (!right) {
        *why = m.first + " must be a name or a list of 1 to 50 names";
        return false;
      }
    } else {  // views
      if (m.second.kind != JsonValue::Array || m.second.items.empty() || m.second.items.size() > 12) {
        *why = m.first + " must be a list of 1 to 12 cameras";
        return false;
      }
      for (const JsonValue& item : m.second.items) {
        std::string wrong = "must be an object";
        if (item.kind == JsonValue::Object && Check(CameraValues(), item, &wrong)) continue;
        *why = "a camera of " + m.first + ": " + wrong;
        return false;
      }
    }
  }
  for (const Value& k : values)
    if (k.needed && v[k.name].kind == JsonValue::Null) {
      *why = std::string(k.name) + " is missing: " + k.what;
      return false;
    }
  return true;
}

bool Yes(const JsonValue& v, bool fallback) { return v.kind == JsonValue::Bool ? v.boolean : fallback; }
// Was it given as null: back to its own?
bool NullGiven(const JsonValue& v, const char* name) {
  return std::any_of(v.members.begin(), v.members.end(), [&](const auto& m) { return m.first == name && m.second.kind == JsonValue::Null; });
}

// A name from outside that becomes part of a path: letters, digits and (`more`) - and _ only.
bool Plain(const std::string& s, size_t most, bool more) {
  if (s.empty() || s.size() > most) return false;
  for (const char c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && !(more && (c == '-' || c == '_'))) return false;
  return true;
}

}  // namespace

std::string Quoted(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char code[8];
      snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += code;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

// [viewer] What --viewer leaves: looking at maps, units and effects. None of them writes anything but view_shot's pictures, and none takes a path.
static bool ForLooking(const std::string& name) {
  static const std::vector<std::string> these = {"help", "status", "map_list", "map_open", "map_info", "view_get", "view_set", "view_whole", "view_shot", "light_set", "looks_set", "ground_at", "unit_list", "unit_show",
                                                 "unit_place", "unit_clear", "unit_pose", "death_play", "weapon_list", "weapon_play", "effect_list", "effect_play", "play_get", "play_stop", "quit"};
  return std::find(these.begin(), these.end(), name) != these.end();
}

// [viewer] What --shape-maps adds: the ground, its layers and props, the planet, maps of one's own. All of it is kept below the work folder, under
// names that are checked (letters, digits and _); the maps that are there are never written. No command that takes a path, none of the units' own.
static bool ForShaping(const std::string& name) {
  static const std::vector<std::string> these = {
      "map_new", "map_set", "map_check", "point_fill", "point_list", "point_add", "point_set", "point_remove", "point_link", "stand_list", "stand_add", "stand_set", "stand_remove", "stand_at",
      "area_list", "area_set", "area_remove", "spot_set", "spot_remove", "planet_set", "layer_get", "layer_set", "layer_colors", "layer_edit", "layer_reset", "layer_blend", "sculpt", "paint",
      "rock_open", "rock_set", "rock_save", "rock_more", "rock_remove", "rock_close", "prop_list", "prop_scatter", "prop_erase", "prop_place", "prop_at", "prop_change", "prop_color", "prop_remove",
      "protect_set", "undo", "redo", "material_list", "material_save", "material_remove", "overlay_save", "overlay_load", "overlay_show", "decals_set"};
  return std::find(these.begin(), these.end(), name) != these.end();
}

std::string MapCommands::List() const {
  auto values = [](const std::vector<Value>& list) {
    std::string out = "[";
    for (const Value& v : list) {
      out += std::string(out.size() > 1 ? "," : "") + "{\"name\":" + Quoted(v.name) + ",\"type\":" + Quoted(v.type) + ",\"needed\":" + YesNo(v.needed);
      if (std::string(v.type) == "number" || std::string(v.type) == "colour" || std::string(v.type) == "place" || std::string(v.type) == "points" || std::string(v.type) == "places") out += ",\"low\":" + Number(v.low) + ",\"high\":" + Number(v.high);
      out += ",\"what\":" + Quoted(v.what) + "}";
    }
    return out + "]";
  };
  std::string out;
  auto add = [&](const auto& c) { out += std::string(out.empty() ? "" : ",") + "{\"name\":" + Quoted(c.name) + ",\"what\":" + Quoted(c.what) + ",\"values\":" + values(c.values) + "}"; };
  for (const Command& c : Commands())
    if (!viewer || ForLooking(c.name) || (shaping && ForShaping(c.name))) add(c);
  for (const OutsideCommand& c : outside_)
    if (!viewer) add(c);
  return "{\"commands\":[" + out + "],\"camera\":" + values(CameraValues()) + "}";  // (camera: what each of a list of views holds)
}

MapCommands::MapCommands(render::WorldPicture* picture, moho::Vfs* vfs, const std::string& work) : picture_(picture), vfs_(vfs), work_(work), player_(picture, vfs) {
  if (!vfs_) return;  // (only for its list)
  for (const std::string& name : OwnProps()) ServeProp(name);  // [rocks]
  maps_ = vfs_->FindFiles("/maps", "*.scmap");
  // (FAF's co-op missions on a map of the game hold a file of some letters in the map's place: no map)
  std::erase_if(maps_, [vfs](const std::string& path) {
    const auto info = vfs->GetFileInfo(path);
    return !info || info->size < 1024;
  });
  vfs_->MountMemoryFile(kOwnMap, "");  // [ownmap]
  ApplyLooks();
}

void MapCommands::Add(std::vector<OutsideCommand> commands) {
  for (OutsideCommand& c : commands)
    if (c.run && !Find(c.name) && !Outside(c.name)) outside_.push_back(std::move(c));
}

bool MapCommands::HasMap(const std::string& name) const {
  const std::vector<std::string> own = OwnMaps();
  const std::string wanted = Lower(name);
  return std::any_of(maps_.begin(), maps_.end(), [&](const std::string& path) { return Lower(NameOf(path)) == wanted; }) ||
         std::any_of(own.begin(), own.end(), [&](const std::string& n) { return Lower(n) == wanted; });
}

bool MapCommands::TakeMap(const std::string& path) {
  const std::string there = moho::Vfs::Normalize(path);
  if (HasMap(NameOf(there)) || !vfs_->Exists(there)) return false;
  maps_.insert(std::upper_bound(maps_.begin(), maps_.end(), there), there);
  return true;
}

const OutsideCommand* MapCommands::Outside(const std::string& name) const {
  for (const OutsideCommand& c : outside_)
    if (name == c.name) return &c;
  return nullptr;
}

void MapCommands::Run(const std::string& name, const JsonValue& values, Answer answer, const char* by) {
  const bool there = !viewer || ForLooking(name) || (shaping && ForShaping(name));  // [viewer]
  const Command* c = there ? Find(name) : nullptr;
  const OutsideCommand* outside = c || viewer ? nullptr : Outside(name);
  std::string why;
  if (!c && !outside) return answer(false, Quoted("there is no command \"" + name + "\"; help lists them"));
  if (!Check(c ? c->values : outside->values, values, &why)) return answer(false, Quoted(name + ": " + why));
  if (queue_.size() >= 200) return answer(false, Quoted("200 commands are waiting already"));
  queue_.push_back({name, values, std::move(answer), by});
}

void MapCommands::Done(const std::string& json) {
  static const std::vector<std::string> quiet = {"help", "quit", "status", "map_list", "map_check", "point_list", "area_list", "stand_list", "stand_at", "map_info", "view_get", "view_whole", "view_set", "view_shot", "layer_get", "layer_colors", "material_list", "material_save", "material_remove", "rock_save", "rock_more", "rock_remove", "ground_at", "overlay_save", "prop_list", "prop_at", "lights_reload", "lights_show", "lights_get", "lights_at", "lights_save", "unit_pose", "death_play", "weapon_list", "weapon_play", "effect_list", "effect_play", "play_set", "play_get", "play_save", "play_stop", "unit_list", "unit_show", "unit_look_get", "unit_look_save", "paint_list", "paint_at", "paint_save", "lines_trace", "paint_show", "paint_open", "part_kits", "part_list", "part_old", "part_turrets", "part_treads", "part_drive", "part_barrels", "part_show", "part_at", "part_check", "part_save", "part_style"};
  const Job& job = queue_.front();
  if (std::find(quiet.begin(), quiet.end(), job.name) == quiet.end()) {
    last_ = {job.name, job.by, last_.number + 1};
    if (job.name != "sculpt" && job.name != "paint" && job.name != "prop_scatter" && job.name != "prop_erase") stroke_ = {};
  }
  job.answer(true, json);
}
void MapCommands::Failed(const std::string& why) { queue_.front().answer(false, Quoted(queue_.front().name + ": " + why)); }

void MapCommands::Step(double tick) {
  if (there_) picture_->world()->standingHidden = !unitShown_.empty();  // [ownmap] (one unit alone is looked at)
  if (there_) picture_->world()->unitFineMetal = fineMetal_;  // [finemetal]
  if (there_ && !picture_->PhotoAtWork()) LayOutline(camera);  // [outline]
  if (there_ && !picture_->world()->beforePasses) picture_->world()->beforePasses = [this](render::gfx::Device& d) { DrawPaint(d); };  // [unitpaint]
  // (what takes no frames is done at once, as many as wait)
  while (!quit_) {
    ShowParts();  // [unitparts] (a change before the picture that shows it)
    // [ridges] (strokes and their undoing change how fine the ground is drawn: counted before a picture is taken, or a second after the last)
    if (ridgesOld_ == 1) ridgesOld_ = 2, ridgesFrom_ = tick;
    if (ridgesOld_ == 2 && there_ && (tick - ridgesFrom_ > 10 || (!begun_ && !queue_.empty() && queue_.front().name == "view_shot"))) {
      picture_->world()->terrain.CountRidges();
      ridgesOld_ = 0;
    }
    if (queue_.empty()) return;
    if (!begun_ && player_.Seeking() && queue_.front().name == "view_shot") return;  // (a play being wound to its moment)
    const bool done = begun_ ? GoOn(tick) : Begin(tick);
    begun_ = !done;
    if (!done) return;
    queue_.pop_front();
  }
}

struct MapCommands::Away {
  std::vector<render::World::Figure> figures;
  render::World::LightMarks marks;
};

bool MapCommands::Recover(std::string* why) {
  StopPlay();
  // (a map being opened behind the one shown: given up and said so. What is shown comes back by itself, from its own file: maps of ours
  // are all served under one name, so the one shown could not be opened again while that name stood for the other)
  if (there_ && begun_ && opening_) {
    picture_->CancelMap();
    ground_ = before_;
    ServeOwn();  // [ownmap]
    again_ = opening_ = begun_ = false;
    settle_ = 0;
    Failed("the graphics card was lost while the map opened: ask for it again");
    queue_.pop_front();
  }
  // (what stands there is kept beyond this try: one that fails leaves no world to take it from at the next)
  if (HaveMap() && picture_->world()) {
    // (the map's own heights on it as it goes: ours are laid on again below, and what stands on the ground goes up with them)
    const std::string shown = ground_.shown;
    ground_.shown = "map";
    ShowHeights(false);
    ground_.shown = shown;
    away_ = std::make_shared<Away>(Away{picture_->world()->figures, picture_->world()->lightMarks});
  }
  if (picture_->DeviceLost()) {
    skins_.clear();  // [unitpaint] (their textures went with the device)
    hiddenFaces_.clear();  // [barrels] (and their buffers: a new model may stand where the old one stood)
    reopening_ = false;
    if (!picture_->RecoverDevice(why)) return false;
  }
  if (!HaveMap()) return true;
  if (!picture_->world()) {  // (the device is there and the map did not open again with it: opened here, as often as it takes)
    why->clear();
    if (!reopening_) {
      picture_->CancelMap();
      reopening_ = OpenMap(ground_.path);
      opening_ = false;
      if (!reopening_) return *why = "the map could not be begun again", false;
    }
    std::string failed;
    if (picture_->MapFailed(&failed)) {
      picture_->CancelMap();
      reopening_ = false;
      return *why = "the map could not be opened again: " + failed, false;
    }
    if (!picture_->MapReady() || !picture_->SwapMap()) return false;
    reopening_ = false;
  }
  if (away_) picture_->world()->figures = std::move(away_->figures), picture_->world()->lightMarks = std::move(away_->marks);
  away_.reset();
  TryLightsAgain();
  ShowHeights(true);
  if (!ownLight_) picture_->SetPhotoMoment(hour_, weather_, strength_, afterRain_ ? 1.0f : -1.0f);
  return true;
}

void MapCommands::StepAway() {
  while (!quit_ && queue_.size() > (begun_ ? 1u : 0u)) {  // (one already begun waits)
    const auto at = queue_.begin() + (begun_ ? 1 : 0);
    const Job job = std::move(*at);
    queue_.erase(at);
    if (job.name == "quit" && Yes(job.values["discard"], false)) quit_ = true, job.answer(true, "{\"closing\":true}");
    else job.answer(false, Quoted(job.name + ": the graphics card is not back yet. What is not saved waits in the program and can be saved once it is; quit with discard closes the program without it"));
  }
}

// [surroundcam] The ground a camera's height over the ground (`up`, `lift`) is measured from: past the map's edge the
// surround's ground where the picture knows it there (WorldPicture::SurroundGround), else the simulation's ground at the
// nearest place of the map, as before.
static float CameraGround(const render::WorldPicture& picture, float x, float z, float w, float h) {
  float y = 0;
  if (picture.SurroundGround(x, z, &y)) return y;
  return picture.GroundHeight(std::clamp(x, 0.0f, w), std::clamp(z, 0.0f, h));
}

// [surroundcam] A camera placed `up` over the ground it looks at, the same for Settle and CameraFrom. Where its target or
// its eye is past the map's edge over the surround, the target is raised until the eye is at least half a unit over the
// ground under it, and a little more than the near plane's distance, so that it never looks up from under the ground.
// Over the map with its eye over the map too, it is placed as before.
static void PlaceCamera(render::WorldPicture& picture, render::Camera* c, float w, float h, float up) {
  if (c->cinematic) {
    c->target.y = picture.GroundHeight(std::clamp(c->target.x, 0.0f, w), std::clamp(c->target.z, 0.0f, h)) + up;
    return;
  }
  float ground = 0;
  const bool targetPast = picture.SurroundGround(c->target.x, c->target.z, &ground);
  c->target.y = (targetPast ? ground : picture.GroundHeight(std::clamp(c->target.x, 0.0f, w), std::clamp(c->target.z, 0.0f, h))) + up;
  const render::Vec3 eye = c->Eye();
  float under = 0;
  if (!picture.SurroundGround(eye.x, eye.z, &under)) {
    // The eye is over the map, or past the edge where the surround is not known: the first is measured from the drawn
    // ground of the map, the second is left as it is.
    const bool eyeOver = eye.x >= 0 && eye.z >= 0 && eye.x <= w && eye.z <= h;
    const render::World* world = picture.world();
    if (!targetPast || !eyeOver || !world) return;
    under = world->GroundHeight(eye.x, eye.z);
  }
  const float clearance = std::max(0.5f, c->zNear + 0.05f);
  c->target.y += std::max(under + clearance - eye.y, 0.0f);
}

// [surroundcam] The height over the ground asked for by a view (CameraFrom's `up`): none where it gives a place, else the
// height kept.
static float AskedUp(const JsonValue& v, float lift) {
  return static_cast<float>(v["up"].NumberOr(v["x"].kind == JsonValue::Number || v["z"].kind == JsonValue::Number ? 0 : lift));
}

void MapCommands::Settle() {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  camera.distance = std::clamp(camera.distance, 0.15f, 6000.0f);
  camera.zNear = NearFor(camera.distance);
  camera.pitch = std::clamp(camera.pitch, 2 * kDegree, 90 * kDegree);
  if (w <= 0) return;
  camera.target.x = std::clamp(camera.target.x, -0.25f * w, 1.25f * w);
  camera.target.z = std::clamp(camera.target.z, -0.25f * h, 1.25f * h);
  PlaceCamera(*picture_, &camera, w, h, lift);
}

void MapCommands::WholeMap() {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  camera = render::Camera();
  lift = 0;
  camera.target = {w * 0.5f, 0, h * 0.5f};
  camera.distance = 1.1f * std::max(w, h);
  camera.pitch = 90 * kDegree;
  Settle();
}

static render::Quat Back(const render::World::Figure& f);
// The unit shown alone, whole and as large as it fits a picture of this shape (width by height).
bool MapCommands::FrameUnit(const JsonValue& v, float shape, render::Camera* c, std::string* why) const {
  const std::string side = Lower(v["frame"].text);
  const std::vector<std::string> sides = {"front", "left", "back", "right", "above", "corner"};
  const size_t which = static_cast<size_t>(std::find(sides.begin(), sides.end(), side) - sides.begin());
  if (which == sides.size()) return *why = "frame is front, back, left, right, above or corner", false;
  if (v["x"].kind == JsonValue::Number || v["z"].kind == JsonValue::Number || v["up"].kind == JsonValue::Number) return *why = "either frame or x, z and up", false;
  const render::World& world = *picture_->world();
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return g.unit == unitShown_; });  // (ours first, where both stand)
  if (unitShown_.empty() || f == world.figures.end()) return *why = "no unit is shown alone: unit_show or paint_open first", false;
  const render::Model* model = picture_->world()->models.Unit(unitShown_, f->original);
  const float turn = which < 4 ? static_cast<float>(which) * 90 : which == 4 ? 0.0f : 35.0f;
  c->heading = v["heading"].kind == JsonValue::Number ? static_cast<float>(v["heading"].number) * kDegree : f->heading + turn * kDegree;
  c->pitch = static_cast<float>(v["pitch"].NumberOr(which < 4 ? 8 : which == 4 ? 90 : 25)) * kDegree;
  const render::Vec3 half = (model->boundsMax - model->boundsMin) * (model->scale * 0.5f), middle = (model->boundsMax + model->boundsMin) * (model->scale * 0.5f);
  const render::Quat stands = Conjugate(Back(*f));
  c->target = f->position + Rotate(stands, middle);
  const float sh = std::sin(c->heading), ch = std::cos(c->heading), sp = std::sin(c->pitch), cp = std::cos(c->pitch);
  const render::Vec3 ahead{-sh * cp, -sp, -ch * cp}, across{ch, 0, -sh}, up{-sh * sp, cp, -ch * sp};
  const float tall = std::tan(c->fovY * 0.5f) * 0.9f, wide = tall * shape;
  float away = 0.15f;
  for (int k = 0; k < 8; ++k) {
    const render::Vec3 p = Rotate(stands, render::Vec3{k & 1 ? half.x : -half.x, k & 2 ? half.y : -half.y, k & 4 ? half.z : -half.z});
    away = std::max(away, std::max(std::fabs(Dot(p, across)) / wide, std::fabs(Dot(p, up)) / tall) - Dot(p, ahead));
  }
  c->distance = static_cast<float>(v["distance"].NumberOr(away));
  c->zNear = NearFor(c->distance);
  return true;
}

bool MapCommands::CameraFrom(const JsonValue& v, float shape, render::Camera* c, std::string* why) const {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  if (v["frame"].kind == JsonValue::String) return FrameUnit(v, shape, c, why);
  const float up = AskedUp(v, lift);
  c->target.x = static_cast<float>(v["x"].NumberOr(c->target.x));
  c->target.z = static_cast<float>(v["z"].NumberOr(c->target.z));
  c->distance = static_cast<float>(v["distance"].NumberOr(c->distance));
  if (v["pitch"].kind == JsonValue::Number) c->pitch = static_cast<float>(v["pitch"].number) * kDegree;
  if (v["heading"].kind == JsonValue::Number) c->heading = static_cast<float>(v["heading"].number) * kDegree;
  if (c->target.x < -0.25f * w || c->target.x > 1.25f * w || c->target.z < -0.25f * h || c->target.z > 1.25f * h) {
    *why = "x " + Number(c->target.x) + ", z " + Number(c->target.z) + " lies far outside the map, which is " + Number(w) + " x " + Number(h);
    return false;
  }
  c->zNear = NearFor(c->distance);  // (first: the eye's clearance there follows the near plane)
  PlaceCamera(*picture_, c, w, h, up);
  return true;
}

float MapCommands::HeightOver(const render::Camera& c) const {  // [surroundcam]
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  return w > 0 ? c.target.y - CameraGround(*picture_, c.target.x, c.target.z, w, h) : 0;
}

std::string MapCommands::View(const render::Camera& c) const {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  const float up = w > 0 ? c.target.y - CameraGround(*picture_, c.target.x, c.target.z, w, h) : 0;  // [surroundcam] (as PlaceCamera measures it)
  float heading = std::fmod(c.heading / kDegree, 360.0f);
  if (heading < 0) heading += 360;
  return "{\"x\":" + Number(c.target.x) + ",\"z\":" + Number(c.target.z) + ",\"distance\":" + Number(c.distance) + ",\"pitch\":" + Number(c.pitch / kDegree) +
         ",\"heading\":" + Number(heading) + (up > 0.001f ? ",\"up\":" + Number(up) : "") + "}";
}

std::string MapCommands::Looks() const {
  std::string light = "\"the map's own\"";
  if (!ownLight_)
    light = "{\"hour\":" + Number(hour_) + ",\"weather\":" + Quoted(render::WorldPicture::WeatherKinds()[static_cast<size_t>(weather_)]) + ",\"strength\":" + Number(strength_) + "}";
  return "\"light\":" + light + ",\"looks\":{\"atmosphere\":" + YesNo(atmosphere_) + ",\"soft_shadows\":" + YesNo(softShadows_) + ",\"ray_tracing\":" +
         YesNo(rayTracing_ && picture_->RayTracingSupported()) + ",\"weather_effects\":" + YesNo(weatherEffects_) + ",\"ground_detail\":" + YesNo(groundDetail_) + ",\"fine_metal\":" + Number(fineMetal_) + "}";
}

void MapCommands::ApplyLooks() {
  picture_->SetAtmosphere(atmosphere_);
  picture_->SetSoftShadows(softShadows_);
  picture_->SetRayTracing(rayTracing_);
  picture_->SetWeatherEffects(weatherEffects_);
  picture_->SetGroundDetail(groundDetail_);
}

std::string MapCommands::Info() const {
  const render::MapData& m = picture_->world()->map;
  const std::string own = ground_.own ? ",\"title\":" + Quoted(ground_.stage->title) + ",\"description\":" + Quoted(ground_.stage->description) : "";  // [ownmap]
  std::string out = "{\"map\":" + Quoted(ground_.map) + ",\"own\":" + YesNo(ground_.own != nullptr) + own + ",\"players\":" + std::to_string(ground_.stage->Players()) + ",\"units\":" + std::to_string(ground_.stage->units.size()) + ",\"width\":" + Number(m.width) + ",\"height\":" + Number(m.height) + ",\"ground_shader\":" + Quoted(m.shader);
  if (!m.heights.empty()) {
    const auto ends = std::minmax_element(m.heights.begin(), m.heights.end());
    out += ",\"lowest\":" + Number(*ends.first * m.heightScale) + ",\"highest\":" + Number(*ends.second * m.heightScale);
  }
  out += ",\"water_height\":" + (m.water.present ? Number(m.water.elevation) : std::string("null"));
  out += ",\"sun\":{\"toward\":" + Triple(m.lighting.sunDirection) + ",\"colour\":" + Triple(m.lighting.sunColor) + ",\"fill\":" + Triple(m.lighting.shadowFill) +
         ",\"ambience\":" + Triple(m.lighting.sunAmbience) + ",\"multiplier\":" + Number(m.lighting.multiplier) + "}";
  out += ",\"layers\":[";
  bool first = true;
  for (int i = 0; i < 10; ++i) {
    if (m.albedo[i].texture.empty()) continue;
    out += std::string(first ? "" : ",") + "{\"layer\":" + Number(i) +
           ",\"is\":" + (i == 0 ? "\"the ground under all others\"" : i == 9 ? "\"the wide tint over all\"" : "\"painted by its mask\"") +
           ",\"texture\":" + Quoted(m.albedo[i].texture) + ",\"repeat\":" + Number(m.albedo[i].scale);
    if (i < 9 && !m.normal[i].texture.empty()) out += ",\"normals\":" + Quoted(m.normal[i].texture);
    out += "}";
    first = false;
  }
  return out + "],\"decals\":" + Number(static_cast<double>(m.decals.size())) + ",\"props\":" + Number(static_cast<double>(m.props.size())) + "}";
}

std::string MapCommands::OverlayFile(const char* name) const { return ground_.own ? OwnFolder() + "/" + ground_.map + "/overlay/" + name : work_ + "/overlays/" + ground_.map + "/" + name; }

bool MapCommands::ReadOverlay(const std::string& keep, std::string* why) {
  ++changed_;  // [ownmap]
  ServeOwn();
  if (!ground_.own) {
    Stage others = Stage::From(moho::MarkersOf(vfs_->ReadFile(ground_.path.substr(0, ground_.path.rfind('.')) + "_save.lua").value_or("")));
    others.locked = true;
    ground_.stage = std::make_shared<Stage>(std::move(others));
  }
  ground_.layers = render::LayerLooks();
  ground_.planet = render::PlanetLight();
  ground_.propLooks = {};
  ground_.now = ground_.saved = ++marks_;  // [savemark] (as read: nothing to save)
  ground_.sculpture = std::make_shared<Sculpture>();
  if (!ground_.sculpture->Open(*vfs_, ground_.path, keep, why)) return *why = "the map's own file cannot be read: " + *why, false;
  ground_.paint = std::make_shared<render::GroundPaint>();
  ground_.paint->Begin(ground_.sculpture->overlay.width(), ground_.sculpture->overlay.height());
  if (std::ifstream painted(OverlayFile("paint.bin"), std::ios::binary); painted) {
    const std::string file((std::istreambuf_iterator<char>(painted)), std::istreambuf_iterator<char>());
    if (!ground_.paint->Read(file, why)) return *why = OverlayFile("paint.bin") + " cannot be read: " + *why, false;
  } else if (FileThere(OverlayFile("paint.bin"))) {
    return *why = HeldNow(OverlayFile("paint.bin")), false;
  }
  ground_.props = std::make_shared<render::OverlayProps>();
  const bool ownProps = ground_.own && FileThere(OwnFolder() + "/" + ground_.map + "/takumi/props.bin");  // [ownmap] (with those that really stand there)
  if (std::ifstream props(OverlayFile(ownProps ? "../takumi/props.bin" : "props.bin"), std::ios::binary); props) {
    const std::string file((std::istreambuf_iterator<char>(props)), std::istreambuf_iterator<char>());
    if (!ground_.props->Read(file, ground_.paint->width / ground_.paint->per, ground_.paint->height / ground_.paint->per, why)) return *why = OverlayFile("props.bin") + " cannot be read: " + *why, false;
  } else if (const std::string file = OverlayFile(ownProps ? "../takumi/props.bin" : "props.bin"); FileThere(file)) {
    return *why = HeldNow(file), false;
  }
  FetchOwnProps(ground_.own ? OwnFolder() + "/" + ground_.map + "/env/takumi_props" : OverlayFile("takumi_props"));  // [rocks]
  if (FileThere(OverlayFile("heights.bin")) && !ground_.sculpture->overlay.ReadHeights(OverlayFile("heights.bin"), why)) return *why = OverlayFile("heights.bin") + " cannot be read: " + *why, false;
  std::ifstream in(OverlayFile(), std::ios::binary);
  if (!in) return !FileThere(OverlayFile()) || (*why = HeldNow(OverlayFile()), false);  // (none saved)
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  JsonValue json;
  if (!render::ReadJson(text, &json, why)) return *why = OverlayFile() + " cannot be read: " + *why, false;
  ground_.layers = render::ReadLayerLooks(json);
  ground_.planet = render::ReadPlanetLight(json["planet"]);
  ground_.propLooks = render::ReadPropLooks(json["props"]);
  return true;
}

bool MapCommands::OpenMap(const std::string& path) {
  picture_->SetLoadBudget(12);  // (nothing is played beside it: the map's share of each frame may be large)
  return opening_ = picture_->BeginMap(path, [looks = Shown(), stock = ground_.shown == "game", decals = ground_.decals](render::World& w) {
    w.terrain.looks = looks;
    w.terrain.stockGround = stock;
    w.mapDecalsWanted = decals;
    w.mapOverlay = false;  // (the tool shows its own)
  });
}

bool MapCommands::ShowGround(bool* again) {
  render::World& world = *picture_->world();
  const render::LayerLooks looks = Shown();
  *again = world.terrain.stockGround != (ground_.shown == "game") || world.mapDecalsWanted != ground_.decals;
  for (size_t i = 0; i < looks.layers.size(); ++i) *again = *again || looks.layers[i].material != world.terrain.looks.layers[i].material;
  if (ground_.own && served_ != ground_.own) ServeOwn(), *again = true;  // [ownmap] (other water)
  if (*again) return again_ = OpenMap(ground_.path);
  world.terrain.looks = looks;
  return true;
}

bool MapCommands::Under(const render::Ray& ray, bool beyond, render::Vec3* at, float* far) const {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  // (over: the ray's height over the ground; off the land the edge's)
  auto point = [&](float s) { return ray.origin + ray.direction * s; };
  auto over = [&](float s) {
    const render::Vec3 p = point(s);
    return p.y - picture_->world()->LandHeight(p.x, p.z);
  };
  float before = 0;
  for (float s = 0; s < 20000; s += std::max(0.25f, 0.002f * s)) {
    if (over(s) > 0) {
      before = s;
      continue;
    }
    float behind = s;
    for (int i = 0; i < 24; ++i) (over((before + behind) / 2) > 0 ? before : behind) = (before + behind) / 2;
    *at = point(behind);
    if (far) *far = behind;
    return beyond ? picture_->world()->LandThere(at->x, at->z) : at->x >= 0 && at->z >= 0 && at->x <= w && at->z <= h;
  }
  return false;
}

void MapCommands::ShowHeights(bool fresh) {
  if (fresh) heightsOurs_ = false;
  render::World& world = *picture_->world();
  const Sculpture& s = *ground_.sculpture;
  const bool ours = ground_.shown == "ours";
  const Sculpture::Rect r = s.Changed();
  if (ours != heightsOurs_ && !r.Empty()) {
    world.SetHeights(r.x0, r.z0, r.x1, r.z1, s.Heights(r, ours));
    world.terrain.CountRidges();  // [ridges] (as the game counts them: it opens with these heights)
  }
  heightsOurs_ = ours;
  if (fresh) paintOurs_ = false;
  if (ours != paintOurs_) {
    render::GroundPaint bare;  // (the map's own masks: paint of the same size, with nothing in it)
    bare.width = ground_.paint->width, bare.height = ground_.paint->height, bare.per = ground_.paint->per;
    world.SetPaint(ours ? *ground_.paint : bare, bare.All());
  }
  paintOurs_ = ours;
  if (fresh) propsOurs_ = false;
  if (ours != propsOurs_) ShowProps();
  world.planet = ours ? ground_.planet : render::PlanetLight();
  world.SetPropLooks(ours ? ground_.propLooks : render::PropLooks());
  ShowStage();  // [ownmap]
  world.terrain.Mark(showProtected_ ? s.overlay.protectedVertices : std::vector<uint8_t>());
}

bool MapCommands::ShowPatch(const Sculpture::Patch& patch) {
  if (patch.rect.Empty()) return false;
  const Sculpture::Rect& r = patch.rect;
  if (heightsOurs_) picture_->world()->SetHeights(r.x0, r.z0, r.x1, r.z1, ground_.sculpture->Heights(r, true)), ridgesOld_ = 1;
  if (ground_.own) ++changed_, ShowStage();  // [ownmap]
  return true;
}

void MapCommands::ShowPaint(const render::PaintRect& samples) {
  if (paintOurs_) picture_->world()->SetPaint(*ground_.paint, samples);
}

bool MapCommands::PathFrom(const JsonValue& v, std::vector<std::pair<float, float>>* points, std::string* why, bool beyond) const {
  for (const JsonValue& p : v["points"].items) points->emplace_back(static_cast<float>(p.items[0].number), static_cast<float>(p.items[1].number));
  if (!points->empty()) return true;
  const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
  if (v["pixels"].items.empty()) return *why = "points (or pixels of a picture) are needed", false;
  if (which >= shots_.size() || shotMap_ != ground_.map) return *why = "there is no such picture of this map: view_shot first", false;
  for (const JsonValue& p : v["pixels"].items) {
    render::Vec3 at;
    if (!Under(shots_[which].camera.PixelRay(static_cast<float>(p.items[0].number), static_cast<float>(p.items[1].number), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_)), beyond, &at))
      return *why = std::string("there is no ") + (beyond ? "land" : "ground of the map") + " under the pixel " + Number(p.items[0].number) + ", " + Number(p.items[1].number), false;
    points->emplace_back(at.x, at.z);
  }
  return true;
}

const std::vector<PropKind>& MapCommands::PropsThere() {
  if (there_ && propsOf_ != ground_.map) {
    std::vector<std::string> used;
    for (const render::World::MapPropPlace& p : picture_->world()->MapPropsIn(-1e9f, -1e9f, 1e9f, 1e9f)) used.push_back(*p.blueprint);
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    propKinds_ = PropKinds(*vfs_, ground_.path.substr(0, ground_.path.rfind('/') + 1), used);
    propsOf_ = ground_.map;
  }
  return propKinds_;
}

bool MapCommands::LandAt(float px, float py, float width, float height, render::Vec3* at) const { return there_ && Under(camera.PixelRay(px, py, width, height), true, at); }

uint32_t MapCommands::PropAt(float px, float py, float width, float height) const {
  if (!there_ || !propsOurs_) return 0;
  const render::Ray ray = camera.PixelRay(px, py, width, height);
  render::Vec3 at;
  float far = 20000;
  Under(ray, true, &at, &far);
  const uint32_t number = picture_->world()->OverlayPropAt(ray, far);
  return ground_.props->Find(number) ? number : 0;  // ([rocks] not the one being made)
}

bool MapCommands::PropBox(uint32_t number, render::Vec3 corners[8]) const { return there_ && propsOurs_ && picture_->world()->OverlayPropBox(number, corners); }

void MapCommands::ShowProps() {
  propsOurs_ = ground_.shown == "ours";
  if (!propsOurs_ || !rock_) return picture_->world()->SetOverlayProps(propsOurs_ ? *ground_.props : render::OverlayProps());
  render::OverlayProps all = *ground_.props;
  AddTried(&all);
  picture_->world()->SetOverlayProps(all);
}

void MapCommands::ChangeProps(Change change) {
  PutProps(ground_.props.get(), change.props, true);
  ShowProps();
  Remember(std::move(change));
}

std::string MapCommands::Prop(const render::OverlayProp& p) const {
  const std::string& path = ground_.props->kinds[p.kind];
  float heading = std::fmod(p.heading / kDegree, 360.0f);
  if (heading < 0) heading += 360;
  return "{\"number\":" + std::to_string(p.number) + ",\"prop\":" + Quoted(path.substr(1, path.size() - 9)) + ",\"x\":" + Number(p.x) + ",\"z\":" + Number(p.z) + ",\"heading\":" + Number(heading) +
         ",\"size\":" + Number(p.size) + "}";
}

struct MapCommands::Before {
  std::vector<render::World::Figure> figures;
  render::Camera camera;
};

const std::vector<UnitKind>& MapCommands::UnitsThere() {
  if (unitKinds_.empty()) unitKinds_ = UnitKinds(*vfs_);
  return unitKinds_;
}

void MapCommands::UnitShownNoMore(bool back) {
  StopPlay();
  if (beforeUnit_ && back) picture_->world()->figures = beforeUnit_->figures, camera = beforeUnit_->camera, lift = 0, Settle(), TryLightsAgain();
  beforeUnit_.reset();
  unitShown_.clear();
}

bool MapCommands::ShowUnit(const JsonValue& v, std::string* why, std::string* json) {
  render::World& world = *picture_->world();
  const std::string id = Lower(v["unit"].text);
  if (!Plain(id, 32, true) || !vfs_->GetFileInfo(world.models.UnitBlueprintPath(id))) return *why = "there is no unit \"" + v["unit"].text + "\"; unit_list gives them", false;
  const bool ours = vfs_->Exists("/preview/" + id + "/" + id + "_lod0.scm");
  const bool alone = ours && Yes(v["original"], false);  // [viewer] the game's own in the place of ours
  const render::Model* model = world.models.Unit(id, alone);
  if (!model->ok) return *why = "the model of " + id + " cannot be read", false;
  const render::Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  const bool beside = ours && !alone && v["beside"].kind == JsonValue::Bool && v["beside"].boolean;
  const float wide = std::max(size.x, size.z), apart = beside ? wide * 0.5f + std::max(0.4f, wide * 0.15f) : 0;
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(world.models.UnitBlueprintPath(id))) render::ReadBlueprintFile(*text, &bp);
  const std::string motion = bp["Physics"]["MotionType"].StringOr("");
  const render::BpValue& stands = bp["Physics"]["BuildOnLayerCaps"];  // (a naval factory, a torpedo launcher: on water only)
  const std::string layers = stands.StringOr("");
  const bool naval = stands.IsTable() ? stands["LAYER_Water"].boolean && !stands["LAYER_Land"].boolean : layers.find("Water") != std::string::npos && layers.find("Land") == std::string::npos;
  const bool ship = motion == "RULEUMT_Water" || motion == "RULEUMT_SurfacingSub" || (motion == "RULEUMT_None" && naval);
  // the most level place, the fewest props on it, near the map's middle rather than far
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  const float room = std::max(wide * 0.75f + apart + 1, 6.0f), clear = room + 8, step = std::max(4.0f, std::max(w, h) / 128);
  const int across = static_cast<int>(w / 4) + 1, down = static_cast<int>(h / 4) + 1;
  std::vector<int> props(static_cast<size_t>(across) * static_cast<size_t>(down));
  auto count = [&](float x, float z) {
    if (x >= 0 && z >= 0 && x < w && z < h) ++props[static_cast<size_t>(z / 4) * static_cast<size_t>(across) + static_cast<size_t>(x / 4)];
  };
  for (const render::World::MapPropPlace& p : world.MapPropsIn(0, 0, w, h)) count(p.x, p.z);
  for (const render::OverlayProp& p : ground_.props->placed) count(p.x, p.z);
  float best = 1e30f;
  render::Vec3 place{w / 2, 0, h / 2};
  for (float z = clear + 8; z < h - clear - 8; z += step)
    for (float x = clear + 8; x < w - clear - 8; x += step) {
      float low = 1e9f, high = -1e9f, wrong = 0;
      for (int k = 0; k < 25; ++k) {
        const float px = x + room * static_cast<float>(k % 5 - 2) / 2, pz = z + room * static_cast<float>(k / 5 - 2) / 2;
        const float over = picture_->GroundHeight(px, pz), under = picture_->TerrainHeight(px, pz);
        low = std::min(low, over), high = std::max(high, over);
        wrong += (ship ? over - under < 1.5f : over > under) ? 1.0f : 0.0f;
      }
      int there = 0;
      for (int cz = static_cast<int>((z - clear) / 4); cz <= static_cast<int>((z + clear) / 4); ++cz)
        for (int cx = static_cast<int>((x - clear) / 4); cx <= static_cast<int>((x + clear) / 4); ++cx) there += props[static_cast<size_t>(cz) * static_cast<size_t>(across) + static_cast<size_t>(cx)];
      const float bad = wrong * 1000 + (high - low) / room * 40 + static_cast<float>(there) * 2 + (std::fabs(x - w / 2) + std::fabs(z - h / 2)) / (w + h) * 4;
      if (bad < best) best = bad, place = {x, 0, z};
    }
  if (!beforeUnit_) {
    beforeUnit_ = std::make_shared<Before>();
    beforeUnit_->figures = world.figures, beforeUnit_->camera = camera;
  }
  StopPlay();
  world.figures.clear();
  for (const bool original : {false, true}) {
    if (original ? !beside && !alone : alone) continue;
    render::World::Figure f;
    f.unit = id;
    f.original = original;
    f.position = {place.x + (original ? apart : -apart), 0, place.z};  // (alone: apart is 0)
    f.position.y = picture_->GroundHeight(f.position.x, f.position.z);
    f.heading = static_cast<float>(v["heading"].NumberOr(0)) * kDegree;
    world.figures.push_back(f);
  }
  if (unitShown_ != id || unitBeside_ != beside) {  // (turned only: the view stays)
    camera = render::Camera();
    lift = 0;
    camera.target = place;
    camera.heading = beside ? 0 : 30 * kDegree;
    camera.pitch = 30 * kDegree;
    camera.distance = std::max((wide + apart * 2) * 1.45f, size.y * 2.8f);
    Settle();
    playedLast_.clear();
  }
  unitShown_ = id, unitBeside_ = beside;
  if (const auto trial = lightTrials_.find(id); trial != lightTrials_.end()) ShowLights(id, std::string(trial->second), why);
  PoseFigures();
  *json = "{\"shown\":" + Quoted(id) + ",\"ours\":" + YesNo(ours) + ",\"beside\":" + YesNo(beside) + ",\"original\":" + YesNo(alone || !ours) + ",\"size\":{\"wide\":" + Number(size.x) + ",\"high\":" + Number(size.y) + ",\"long\":" + Number(size.z) +
          "},\"x\":" + Number(place.x) + ",\"z\":" + Number(place.z) + ",\"view\":" + View(camera) + (best >= 1000 ? std::string(",\"note\":\"the map has no ") + (ship ? "water" : "dry ground") + " with room for it\"" : "") + "}";
  return true;
}

bool MapCommands::TrialText(const std::string& unit, std::string* trial, std::string* why) const {
  const std::string file = work_ + "/lights/" + unit + "_lights.bp";
  std::ifstream in(file, std::ios::binary);
  if (!in) return *why = "there is no " + file, false;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.size() > 1 << 20) return *why = file + " is too large", false;
  *trial = text;
  return true;
}

bool MapCommands::ShowLights(const std::string& unit, const std::string& text, std::string* why) {
  if (!picture_->world()->models.ReloadLights(unit, text.empty() ? nullptr : &text, why)) return false;
  if (text.empty()) lightTrials_.erase(unit);
  else lightTrials_[unit] = text;
  return true;
}

bool MapCommands::ChangeLights(const std::string& unit, const std::string& text, bool again, std::string* why) {
  const auto trial = lightTrials_.find(unit);
  std::string was = trial == lightTrials_.end() ? std::string() : trial->second;
  if (was == text) return true;
  if (!ShowLights(unit, text, why)) return false;
  if (again && !undo_.empty() && undo_.back().command == "unit_lights" && undo_.back().unit == unit) {
    was = undo_.back().lightsBefore;
    undo_.pop_back();
  }
  Change change{"unit_lights", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, {}, {}, unit};
  change.lightsBefore = was, change.lightsAfter = text;
  Remember(std::move(change));
  return true;
}

bool MapCommands::EditLight(const JsonValue& v, const std::string& unit, LightEntry* l, std::string* why) const {
  const render::Model* model = picture_->world()->models.Unit(unit);
  auto given = [&](const char* name) { return v[name].kind == JsonValue::Number; };
  auto take = [&](const char* name, float* to) { *to = static_cast<float>(v[name].NumberOr(*to)); };
  auto three = [&](const char* name, render::Vec3* to) {
    const auto& n = v[name].items;
    if (n.size() != 3) return false;
    *to = {static_cast<float>(n[0].number), static_cast<float>(n[1].number), static_cast<float>(n[2].number)};
    return true;
  };
  auto bone = [&](const std::string& name) -> const render::ModelBone* {
    for (const render::ModelBone& b : model->bones)
      if (Lower(b.name) == Lower(name)) return &b;
    return nullptr;
  };
  auto none = [&](const std::string& name) {
    std::string names;
    for (const render::ModelBone& b : model->bones)
      if (names.size() < 900) names += (names.empty() ? "" : ", ") + b.name;
    return *why = "it has no bone \"" + name + "\"; there are: " + names, false;
  };
  three("position", &l->position);
  if (render::Vec3 by; three("move", &by)) l->position = l->position + render::Vec3{-by.x, by.y, by.z} * (1 / std::max(model->scale, 1e-6f));
  if (given("opening")) take("opening", &l->cone);
  if (v["along"].kind == JsonValue::String || given("turn") || given("tilt") || (given("opening") && l->cone > 0)) {
    float turn = 0, tilt = 0;
    if (Length(l->direction) >= 0.01f) AimOf(l->direction, &turn, &tilt);
    if (v["along"].kind == JsonValue::String) {
      const render::ModelBone* b = bone(v["along"].text);
      if (!b) return none(v["along"].text);
      AimOf(Rotate(b->rotation, render::Vec3{0, 0, 1}), &turn, &tilt);
    }
    take("turn", &turn), take("tilt", &tilt);
    l->direction = Facing(turn, tilt);
    if (l->cone <= 0 && !given("opening")) l->cone = 70;
  }
  if (l->cone <= 0) l->direction = {};
  if (given("reach")) l->radius = static_cast<float>(v["reach"].number) / std::max(model->scale, 1e-6f);
  take("strength", &l->strength);
  three("color", &l->color);
  take("glow", &l->glow);
  take("blink", &l->blink);
  if (v["bone"].kind == JsonValue::String) {
    const render::ModelBone* b = bone(v["bone"].text);
    if (!b && !v["bone"].text.empty() && Lower(v["bone"].text) != "unit") return none(v["bone"].text);
    l->bone = b ? b->name : "";
  }
  if (v["kind"].kind == JsonValue::String) {
    const std::string kind = Lower(v["kind"].text);
    if (!kind.empty() && !Plain(kind, 24, true)) return *why = "kind is one plain word", false;
    l->kind = kind == "none" ? "" : kind;
  }
  return true;
}

void MapCommands::PoseFigures() {
  render::World& world = *picture_->world();
  for (render::World::Figure& f : world.figures) f.pose = Posed(*world.models.Unit(f.unit, f.original), PoseOf(f.unit));
}

bool MapCommands::PoseUnit(const JsonValue& v, const std::string& unit, std::string* why, std::string* json) {
  render::World& world = *picture_->world();
  const render::Model* model = world.models.Unit(unit);
  std::set<std::string> turns, tilts;  // (the bones that turn, those that tilt)
  auto has = [&](const std::string& name) { return std::any_of(model->bones.begin(), model->bones.end(), [&](const render::ModelBone& b) { return Lower(b.name) == name; }); };
  if (const std::string bone = Lower(v["bone"].StringOr("")); !bone.empty()) {
    if (!has(bone)) return *why = "it has no bone \"" + bone + "\"", false;
    turns.insert(bone), tilts.insert(bone);
  } else {
    render::BpValue bp;
    const auto text = vfs_->ReadFile(world.models.UnitBlueprintPath(unit));
    if (text) render::ReadBlueprintFile(*text, &bp);
    for (const render::BpValue& w : bp["Weapon"].items) {
      const std::string yaw = Lower(w["TurretBoneYaw"].StringOr("")), pitch = Lower(w["TurretBonePitch"].StringOr(""));
      if (has(yaw)) turns.insert(yaw);
      if (has(pitch)) tilts.insert(pitch);
    }
  }
  BoneTurns pose = Yes(v["rest"], false) ? BoneTurns() : PoseOf(unit);
  const bool turned = v["turn"].kind == JsonValue::Number, tilted = v["tilt"].kind == JsonValue::Number;
  if ((turned && turns.empty()) || (tilted && tilts.empty())) return *why = "its weapons name no such turret: give a bone", false;
  if (turned)
    for (const std::string& b : turns) pose[b].first = static_cast<float>(v["turn"].number);
  if (tilted)
    for (const std::string& b : tilts) pose[b].second = static_cast<float>(v["tilt"].number);
  std::erase_if(pose, [](const auto& p) { return p.second.first == 0 && p.second.second == 0; });
  if (pose.empty()) unitPoses_.erase(unit);
  else unitPoses_[unit] = pose;
  PoseFigures();
  std::string out;
  for (const auto& [bone, p] : pose) out += (out.empty() ? "" : ",") + Quoted(bone) + ":{\"turn\":" + Number(p.first) + ",\"tilt\":" + Number(p.second) + "}";
  auto names = [](const std::set<std::string>& all) {
    std::string list;
    for (const std::string& n : all) list += (list.empty() ? "" : ",") + Quoted(n);
    return "[" + list + "]";
  };
  *json = "{\"unit\":" + Quoted(unit) + ",\"turned\":{" + out + "},\"turrets\":" + names(turns) + ",\"barrels\":" + names(tilts) + "}";
  return true;
}

const Hull* MapCommands::HullOf(size_t figure) const {
  const render::World::Figure& f = picture_->world()->figures[figure];
  render::ModelCache& models = picture_->world()->models;
  const auto surface = f.original ? nullptr : models.Surface(f.unit);
  if (!surface) return nullptr;
  std::string key = f.unit + "\n" + std::to_string(reinterpret_cast<uintptr_t>(surface.get()));
  for (const auto& [bone, p] : PoseOf(f.unit)) key += "\n" + bone + " " + Number(p.first) + " " + Number(p.second);
  const std::vector<uint32_t> gone = HiddenOf(f.unit);  // [barrels]
  for (uint32_t t : gone) key += "\n" + std::to_string(t);
  if (key == hullOf_) return hull_.get();
  render::UnitSurface left;
  if (!gone.empty()) {
    left = *surface;
    for (uint32_t t : gone) left.corners[t * 3 + 1] = left.corners[t * 3 + 2] = left.corners[t * 3];
  }
  hull_ = std::make_shared<Hull>(gone.empty() ? *surface : left, *models.Unit(f.unit), f.pose), hullOf_ = key;
  return hull_.get();
}

// (a figure turned back: from the world to its own frame)
static render::Quat Back(const render::World::Figure& f) { return {0, -std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}; }

bool MapCommands::HullUnder(const render::Ray& ray, const std::string& unit, HullPoint* hit) const {
  render::ModelCache& models = picture_->world()->models;
  float best = 1e9f;
  for (size_t i = 0; i < picture_->world()->figures.size(); ++i) {
    const render::World::Figure& f = picture_->world()->figures[i];
    if (f.original || (!unit.empty() && f.unit != unit)) continue;
    const render::Model* model = models.Unit(f.unit);
    const render::Vec3 from = Rotate(Back(f), ray.origin - f.position), along = Rotate(Back(f), Normalize(ray.direction));
    // (only a unit near the line is read)
    const float size = Length(model->boundsMax - model->boundsMin) * model->scale;
    const render::Vec3 middle = (model->boundsMax + model->boundsMin) * (model->scale * 0.5f);
    if (Length(Cross(middle - from, along)) > size) continue;
    const Hull* hull = HullOf(i);
    Hull::Hit h;
    if (!hull || !hull->Cast(from, along, best, &h)) continue;
    best = h.away;
    const render::Vec3 out = h.outside ? h.normal : h.normal * -1.0f;
    render::Vec3 at = from + along * h.away + out * (size * 0.004f), facing = out;  // (a little off the surface)
    const size_t bone = static_cast<size_t>(h.bone);
    hit->unit = f.unit;
    hit->number = h.bone;
    hit->at = ray.origin + Normalize(ray.direction) * h.away;
    hit->bone = bone < model->bones.size() ? model->bones[bone].name : "";
    if (bone < f.pose.size() && bone < model->bones.size()) {  // (back to rest)
      const render::FrameBone& b = f.pose[bone];
      const render::ModelBone& rest = model->bones[bone];
      const render::Quat undo = Conjugate(render::Quat{b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]});
      at = rest.position * model->scale + Rotate(rest.rotation, Rotate(undo, at - render::Vec3{b.position[0], b.position[1], b.position[2]}));
      facing = Rotate(rest.rotation, Rotate(undo, facing));
    }
    hit->position = at * (1 / std::max(model->scale, 1e-6f));
    hit->out = Normalize(facing), hit->on = hit->position - hit->out * (size * 0.004f / std::max(model->scale, 1e-6f));
    AimOf(facing, &hit->turn, &hit->tilt);
  }
  return best < 1e9f;
}

int MapCommands::LightUnder(const render::Camera& c, float px, float py, float width, float height, std::string* unit) const {
  render::World& world = *picture_->world();
  const render::Ray ray = c.PixelRay(px, py, width, height);
  float best = c.fovY * 14 / std::max(height, 1.0f);  // (fourteen pixels)
  int light = 0;
  for (const render::World::Figure& f : world.figures) {
    if (f.original) continue;
    const std::vector<render::World::FigureLight> all = world.FigureLights(f);
    for (size_t i = 0; i < all.size(); ++i) {
      const render::Vec3 to = all[i].at - ray.origin;
      const float away = Length(Cross(Normalize(to), Normalize(ray.direction)));
      if (Dot(to, ray.direction) > 0 && away < best) best = away, light = static_cast<int>(i) + 1, *unit = f.unit;
    }
  }
  return light;
}

std::string MapCommands::OnItself(size_t figure, size_t light, std::vector<std::string>* warnings) const {
  const render::World::Figure& f = picture_->world()->figures[figure];
  const render::World::FigureLight l = picture_->world()->FigureLights(f)[light];
  const Hull* hull = HullOf(figure);
  if (!hull) return {};
  const render::Model* model = picture_->world()->models.Unit(f.unit);
  const render::Vec3 at = Rotate(Back(f), l.at - f.position);
  if (l.cone <= 0) return {};
  const float size = Length(model->boundsMax - model->boundsMin) * model->scale;
  float nearest = 0;
  if (hull->Inside(at, &nearest)) warnings->push_back("it sits inside the hull");
  else if (nearest > size * 0.05f) warnings->push_back("it hangs in the air, away from the unit");
  const render::Vec3 along = Rotate(Back(f), l.along);
  const render::Vec3 side = Normalize(Cross(along, std::fabs(along.y) > 0.9f ? render::Vec3{1, 0, 0} : render::Vec3{0, 1, 0})), up = Cross(side, along);
  const float start = size * 0.003f;
  int hits = 0;
  std::map<int, std::pair<int, float>> bones;  // (how many rays, the nearest)
  bool middle = false;
  for (int k = 0; k < 17; ++k) {  // (its middle, and two rings inside its full light)
    const float half = l.cone * 0.5f * kDegree * (k == 0 ? 0 : k < 9 ? 0.3f : 0.6f), round = static_cast<float>(k) * 0.7853982f;
    const render::Vec3 way = along * std::cos(half) + (side * std::cos(round) + up * std::sin(round)) * std::sin(half);
    Hull::Hit h;
    if (!hull->Cast(at + way * start, way, l.reach, &h) || !h.outside) continue;
    if (k == 0 && l.lands >= 0 && h.away > l.lands) continue;
    ++hits;
    middle = middle || k == 0;
    auto& [count, nearest] = bones.try_emplace(h.bone, 0, 1e9f).first->second;
    ++count, nearest = std::min(nearest, h.away + start);
  }
  if (!hits) return {};
  const auto most = std::max_element(bones.begin(), bones.end(), [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
  const std::string bone = static_cast<size_t>(most->first) < model->bones.size() ? model->bones[static_cast<size_t>(most->first)].name : "the unit";
  const float share = static_cast<float>(hits) / 17;
  if (share > 0.25f && !(f.unit.size() > 2 && f.unit[2] == 'b')) warnings->push_back("it shines on its own unit (" + bone + ")");
  return ",\"hits_own_unit\":{\"share\":" + Number(std::round(share * 100) / 100) + ",\"bone\":" + Quoted(bone) + ",\"at\":" + Number(std::round(most->second.second * 100) / 100) +
         ",\"its_middle\":" + YesNo(middle) + "}";
}

void MapCommands::TryLightsAgain() {
  std::string why;
  for (const auto& [unit, look] : std::map(unitLooks_)) ShowUnitLook(unit, look);  // [unitlook]
  PoseFigures();
  for (const auto& [unit, text] : std::map(lightTrials_))
    for (const render::World::Figure& f : picture_->world()->figures)
      if (f.unit == unit) {
        if (!ShowLights(unit, text, &why)) std::fprintf(stderr, "moho64map: lights on trial: %s\n", why.c_str());
        break;
      }
}

std::string MapCommands::Lights(size_t figure) const {
  static const char* const colours[8] = {"red", "orange", "yellow", "green", "cyan", "blue", "violet", "white"};  // (World::DrawFigureLights)
  render::World& world = *picture_->world();
  const render::World::Figure& f = world.figures[figure];
  const render::Model* model = world.models.Unit(f.unit);
  const std::vector<render::World::FigureLight> all = world.FigureLights(f);
  const std::vector<std::string>* bones = world.models.LightBones(model);
  auto round = [](float x, double to = 100) { return Number(std::round(x * to) / to); };
  std::string out;
  for (size_t i = 0; i < all.size(); ++i) {
    const render::World::FigureLight& l = all[i];
    const render::ModelLight& m = model->lights[i];
    out += std::string(i ? "," : "") + "{\"light\":" + std::to_string(i + 1) + ",\"drawn\":\"" + colours[i % 8] + "\"";
    if (m.hull || m.head) out += std::string(",\"kind\":\"") + (m.hull ? "hull" : "head") + "\"";
    const std::string named = bones && i < bones->size() ? (*bones)[i] : std::string(), rides = m.bone >= 0 ? model->bones[static_cast<size_t>(m.bone)].name : std::string();
    out += ",\"bone\":" + (named.empty() ? std::string("null") : Quoted(named));
    if (Lower(named) != Lower(rides)) out += ",\"rides_on\":" + (rides.empty() ? std::string("\"the unit itself: there is no such bone\"") : Quoted(rides));
    out += ",\"position\":" + Triple(l.place);
    if (l.cone > 0) out += ",\"turn\":" + round(l.turn, 10) + ",\"tilt\":" + round(l.tilt, 10) + ",\"opening\":" + Number(l.cone) + ",\"direction\":[" + round(l.facing.x, 1000) + "," + round(l.facing.y, 1000) + "," + round(l.facing.z, 1000) + "]";
    else out += ",\"opening\":\"to all sides\"";
    out += ",\"reach\":" + round(l.reach) + ",\"radius\":" + Number(m.radius) + ",\"strength\":" + Number(m.strength) + ",\"color\":" + Triple(m.color);
    if (l.cone > 0) out += ",\"glow\":" + Number(m.glow);
    if (m.blink > 0) out += ",\"blink\":" + Number(m.blink);
    out += ",\"height\":" + round(l.over);
    if (l.cone > 0) {
      const bool lands = l.lands >= 0 && l.lands <= l.reach;
      out += ",\"lands\":" + (l.lands < 0 ? std::string("null") : "{\"along_the_beam\":" + round(l.lands) + ",\"over_the_ground\":" + round(l.lands * std::cos(l.tilt * kDegree)) + "}");
      if (!lands) out += l.lands < 0 ? ",\"note\":\"its middle never meets the ground\"" : ",\"note\":\"its reach ends before its middle meets the ground\"";
      if (lands) out += ",\"pool_width\":" + round(2 * l.lands * std::tan(std::min(l.cone, 170.0f) * 0.5f * kDegree));
      // (over the ground from under the lamp, ahead of it: below 0 behind it)
      const float half = l.cone * 0.5f;
      if (l.nearEdge >= 0 && l.nearEdge <= l.reach) {
        const bool ends = l.farEdge >= 0 && l.farEdge <= l.reach;
        out += ",\"pool_from\":" + round(l.nearEdge * std::cos((l.tilt - half) * kDegree)) + ",\"pool_to\":" + (ends ? round(l.farEdge * std::cos((l.tilt + half) * kDegree)) : std::string("\"the end of its reach\""));
      }
    }
    std::vector<std::string> warnings;
    out += OnItself(figure, i, &warnings);
    if (l.cone > 0 && !(l.nearEdge >= 0 && l.nearEdge <= l.reach)) warnings.push_back("none of it reaches the ground");
    for (size_t k = 0; k < i; ++k)
      if (l.cone > 0 && all[k].cone > 0 && Length(all[k].place - l.place) < Length(model->boundsMax - model->boundsMin) * 0.005f && Dot(all[k].facing, l.facing) > 0.97f)
        warnings.push_back("light " + std::to_string(k + 1) + " is at the same place and points the same way");
    std::string list;
    for (const std::string& w : warnings) list += (list.empty() ? "" : ",") + Quoted(w);
    if (!list.empty()) out += ",\"warnings\":[" + list + "]";
    out += "}";
  }
  return "{\"unit\":" + Quoted(f.unit) + ",\"from\":\"" + (lightTrials_.count(f.unit) ? "trial" : "its own file") + "\",\"lights\":[" + out + "]" +
         (all.empty() ? ",\"note\":\"it has no lights (a file made since the tool was started is seen after a restart; one on trial at once)\"" : all.size() >= 16 ? ",\"note\":\"16 are the most: any after them are left out\"" : "") + "}";
}

double MapCommands::TickFor(float seconds, double tick) {  // [deathtest]
  if (picture_->world()) picture_->world()->grass.appearSeconds = 0;  // (the plants grow in by a clock that goes on; a picture's stands still)
  if (!player_.On()) return tick;
  // (a picture being made shows one moment)
  const double shown = player_.Tick(begun_ && !queue_.empty() && queue_.front().name == "view_shot" ? 0 : seconds);
  if (player_.On()) return shown;
  StopPlay();
  return tick;
}

void MapCommands::StopPlay() {
  player_.Stop();
  if (picture_->world())
    for (render::World::Figure& f : picture_->world()->figures) f.hidden = false;
}

static std::string TryJson(const render::Particles::Try& t) {
  return std::string("{\"on\":") + YesNo(t.on) + ",\"size\":" + Number(t.size) + ",\"time\":" + Number(t.time) + ",\"strength\":" + Number(t.strength) + ",\"count\":" + Number(t.count) + ",\"throw\":" + Number(t.speed) + ",\"color\":" + (t.colored ? Triple(t.color) : "null") + "}";
}

std::string MapCommands::PlayJson(bool parts) const {
  if (!player_.On()) return "{\"playing\":null}";
  const Player::Wanted& what = player_.What();
  const bool death = what.kind == Player::Wanted::Death;
  std::string out = "{\"playing\":" + Quoted(what.kind == Player::Wanted::Effect ? what.key.substr(7) : what.unit) + ",\"kind\":\"" + (death ? "death" : what.kind == Player::Wanted::Weapon ? "weapon" : "effect") + "\"" + ",\"time\":" + Number(std::round(player_.Time() * 1000) / 1000) + ",\"seconds\":" + Number(player_.Seconds()) + (death ? ",\"dies_at\":" + Number(Player::kDiesAt) : std::string()) + ",\"paused\":" + YesNo(player_.paused) + ",\"speed\":" + Number(player_.speed) + ",\"loop\":" + YesNo(player_.loop) + ",\"beside\":" + YesNo(what.beside) +
                    (death ? ",\"overkill\":" + Number(what.overkill) : std::string());
  if (what.kind == Player::Wanted::Weapon) {
    std::string names;
    for (const auto* list : {&what.weapons, &what.orders})
      for (const std::string& w : *list) names += (names.empty() ? "" : ",") + Quoted(w);
    std::string said;  // (of the ones that play: "MainGun: has the point as its target; ...")
    for (std::string rest = player_.Said(); !rest.empty();) {
      const std::string one = rest.substr(0, rest.find("; "));
      rest.erase(0, one.size() + 2);
      if (!one.ends_with("not named") && one.find("(--fx-manual") == std::string::npos) said += (said.empty() ? "" : "; ") + one;
    }
    out += ",\"weapons\":[" + names + "],\"fires_at\":" + Number(Player::kDiesAt) + ",\"holds_at\":" + Number(what.holds) + ",\"target\":" + Quoted(what.target.empty() ? "ground" : what.target) + ",\"distance\":" +
           Number(std::round(std::hypot(what.to.x, what.to.z) * 10) / 10) + (said.empty() ? std::string() : ",\"said\":" + Quoted(said));
  }
  if (!parts) return out + "}";
  const EffectTries tries = TriesOf(player_.Key());
  auto tried = [&](const std::string& name) {
    const auto t = tries.find(name);
    return t == tries.end() ? std::string() : ",\"tried\":" + TryJson(t->second);
  };
  out += ",\"parts\":[";
  for (const auto& [name, is] : Player::Pieces())
    if (player_.Has(name)) out += (out.back() == '[' ? "" : ",") + std::string("{\"part\":") + Quoted(name) + ",\"kind\":\"piece\",\"is\":" + Quoted(is) + tried(name) + "}";
  for (const Player::Part& p : player_.Parts())
    out += ",{\"part\":" + Quoted(p.name) + ",\"kind\":" + Quoted(p.kind) + ",\"first\":" + Number(std::round(p.first * 100) / 100) + ",\"count\":" + std::to_string(p.count) + ",\"ours\":" + YesNo(p.ours) +
           (p.covered ? ",\"in_fireball\":true" : "") + tried(p.name) + "}";
  return out + "]}";
}

bool MapCommands::ChangeEffects(const std::string& unit, const EffectTries& tries, bool again, std::string* why) {
  EffectTries was = TriesOf(unit);
  if (was == tries) return true;
  if (!player_.Try(tries, why)) return StopPlay(), false;
  effectTries_[unit] = tries;
  if (again && !undo_.empty() && undo_.back().command == "unit_effects" && undo_.back().unit == unit) {
    was = undo_.back().effectsBefore;
    undo_.pop_back();
  }
  Change change{"unit_effects", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, {}, {}, unit};
  change.effectsBefore = was, change.effectsAfter = tries;
  Remember(std::move(change));
  return true;
}

std::string MapCommands::PlayFile() const {
  std::string name = player_.What().kind == Player::Wanted::Death ? player_.Key() + "_death" : player_.Key();
  for (char& c : name)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-') c = '_';
  return work_ + "/effects/" + name + ".json";
}

// [effectspage]
std::vector<MapCommands::WeaponKind> MapCommands::WeaponsOf(const std::string& unit) {
  std::vector<WeaponKind> out;
  render::BpValue bp;
  const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit));
  if (!text || !render::ReadBlueprintFile(*text, &bp)) return out;
  auto yes = [](const render::BpValue& b) { return b.kind == render::BpValue::Bool && b.boolean; };
  const std::string motion = bp["Physics"]["MotionType"].StringOr("");
  const bool ship = motion == "RULEUMT_Water" || motion == "RULEUMT_SurfacingSub";
  const render::Model* model = picture_->world()->models.Unit(unit);
  auto ahead = [&](const std::string& name) {  // (the way a bone looks at rest)
    for (const render::ModelBone& b : model->bones)
      if (Lower(b.name) == Lower(name)) return render::Rotate(b.rotation, {0, 0, 1});
    return render::Vec3{0, 0, 1};
  };
  for (const render::BpValue& w : bp["Weapon"].items) {
    WeaponKind k;
    k.label = w["Label"].StringOr("");
    if (k.label.empty() || yes(w["DummyWeapon"]) || yes(w["FireOnDeath"]) || w["WeaponCategory"].StringOr("") == "Death" || Lower(k.label).find("death") != std::string::npos) continue;
    k.name = w["DisplayName"].StringOr("");
    if (const size_t end = k.name.find('>'); k.name.starts_with("<LOC") && end != std::string::npos) k.name.erase(0, end + 1);
    if (k.name.empty()) k.name = k.label;
    const std::string shot = w["ProjectileId"].StringOr("");
    k.shoots = shot.empty() ? "beam" : shot.substr(shot.rfind('/') + 1);
    if (k.shoots.ends_with("_proj.bp")) k.shoots.resize(k.shoots.size() - 8);
    std::string caps;
    for (const char* layer : {"Land", "Water", "Air", "Sub", "Seabed"})  // (from where the unit goes)
      if ((std::string(layer) == "Air") == (motion == "RULEUMT_Air") && !(ship && std::string(layer) == "Land")) caps += w["FireTargetLayerCapsTable"][layer].StringOr("") + "|";
    if (!w["FireTargetLayerCapsTable"].IsTable()) caps = "Land|Water";
    const std::string type = w["TargetType"].StringOr("");
    if (type == "RULEWTT_Projectile") k.at = "shots", k.plays = false;
    else
      for (const auto& [cap, is] : {std::pair<const char*, const char*>{"Land", "land"}, {"Water", "water"}, {"Air", "air"}, {"Sub", "underwater"}})
        if (caps.find(cap) != std::string::npos && (!yes(w["CannotAttackGround"]) || std::string(cap) == "Air" || caps.find("Air") == std::string::npos)) k.at += (k.at.empty() ? "" : ",") + std::string(is);
    k.reach = static_cast<float>(w["MaxRadius"].NumberOr(30)), k.nearest = static_cast<float>(w["MinRadius"].NumberOr(0));
    k.order = yes(w["ManualFire"]);
    k.nuke = yes(w["NukeWeapon"]);
    k.grabs = !w["MuzzleSpecial"].StringOr("").empty();
    const std::string low = Lower(k.label);
    if (low.find("dummy") != std::string::npos || low == "guidancesystem" || low == "autoovercharge") k.plays = false;
    const bool turret = yes(w["Turreted"]);
    k.lobs = w["BallisticArc"].StringOr("") == "RULEUBA_HighArc";
    if (turret && motion == "RULEUMT_None" && w["TurretPitch"].NumberOr(0) + w["TurretPitchRange"].NumberOr(90) < 20) k.lobs = true;  // (HARMS on the sea floor: what it fires at is above it)
    // (the engine's angles go to the left. A turret that cannot turn all round: the way it looks at rest; then the arc the weapon fires in)
    if (turret && w["TurretYawRange"].NumberOr(180) < 180) {
      const render::Vec3 way = ahead(w["TurretBoneYaw"].StringOr(""));
      const float rest = -std::atan2(way.x, way.z) / kDegree;
      if (std::fabs(rest) > 45) k.turn = std::round(rest);
    }
    const double range = w["HeadingArcRange"].NumberOr(180), middle = std::remainder(w["HeadingArcCenter"].NumberOr(0), 360);
    if (range < 180 && std::fabs(std::remainder(-static_cast<double>(k.turn) - middle, 360)) > range * 0.8) k.turn = static_cast<float>(-middle);
    if (std::none_of(out.begin(), out.end(), [&](const WeaponKind& o) { return o.label == k.label; })) out.push_back(k);
  }
  return out;
}

const std::vector<MapCommands::EffectKind>& MapCommands::EffectsThere() {
  if (!effectKinds_.empty()) return effectKinds_;
  if (const auto text = vfs_->ReadFile("/lua/effecttemplates.lua")) {  // (its tables' names: each begins a line)
    for (size_t at = 0; at < text->size();) {
      const size_t end = std::min(text->find('\n', at), text->size());
      size_t n = at;
      while (n < end && (std::isalnum(static_cast<unsigned char>((*text)[n])) || (*text)[n] == '_')) ++n;
      size_t e = n;
      while (e < end && ((*text)[e] == ' ' || (*text)[e] == '\t')) ++e;
      if (n > at && e < end && (*text)[e] == '=') {
        const std::string name = text->substr(at, n - at);
        if (name != "EmtBpPath" && name != "EmitterTempEmtBpPath" && name != "TableCat" && Lower(name).find("polytrail") == std::string::npos && Lower(name).find("beam") == std::string::npos) effectKinds_.push_back({name, "group", false});
      }
      at = end + 1;
    }
  }
  for (const auto& [folder, kind] : {std::pair<const char*, const char*>{"/projectiles", "shot"}, {"/effects/entities", "entity"}})
    for (const std::string& f : vfs_->FindFiles(folder, "*_proj.bp")) {
      const std::string id = f.substr(f.rfind('/') + 1, f.size() - f.rfind('/') - 9);
      if (Lower(f) == std::string(folder) + "/" + Lower(id) + "/" + Lower(id) + "_proj.bp") effectKinds_.push_back({id, kind, false});
    }
  for (const std::string& f : vfs_->FindFiles("/effects/emitters", "*_emit.bp")) {
    const std::string name = Lower(f.substr(18, f.size() - 18 - 8));  // (as a part is named)
    if (name.find('/') != std::string::npos || name.find("beam") != std::string::npos || name.find("polytrail") != std::string::npos) continue;  // (those hang on a shot or a weapon)
    effectKinds_.push_back({name, "emitter", vfs_->Exists("/remastered/effects/emitters/" + name + "_emit.bp")});
  }
  // ([anyemitter] an emitter whose file is not named *_emit.bp: by its whole path, which a part takes as it is)
  for (const std::string& f : vfs_->FindFiles("/effects/emitters", "*.bp")) {
    const std::string low = Lower(f);
    if (low.size() >= 8 && low.compare(low.size() - 8, 8, "_emit.bp") == 0) continue;  // (listed above)
    if (low.find('/', 18) != std::string::npos || low.find("beam") != std::string::npos || low.find("polytrail") != std::string::npos) continue;
    if (auto text = vfs_->ReadFile(f); !text || text->find("TrailEmitterBlueprint") != std::string::npos) continue;  // (a trail's, not an emitter)
    effectKinds_.push_back({low, "emitter", vfs_->Exists("/remastered" + low)});
  }
  return effectKinds_;
}

bool MapCommands::StartWeapon(const JsonValue& v, std::string* why) {
  render::World& world = *picture_->world();
  std::string id;
  if (!UnitOf(v, &id, why)) return false;
  const std::vector<WeaponKind> all = WeaponsOf(id);
  const std::string wanted = Lower(v["weapon"].StringOr(""));
  std::vector<WeaponKind> chosen;
  for (const WeaponKind& k : all)
    if (k.plays && (wanted == "all" ? !k.order && k.at.find("land") != std::string::npos : wanted.empty() ? chosen.empty() : wanted == Lower(k.label))) chosen.push_back(k);
  if (chosen.empty()) return *why = wanted.empty() || wanted == "all" ? id + " has no weapon that can be played" : "it has no weapon \"" + v["weapon"].text + "\" that can be played: weapon_list gives them", false;
  Player::Wanted w;
  const std::string at = chosen[0].at;
  float reach = 1e9f, nearest = 0;
  for (const WeaponKind& k : chosen) (k.order ? w.orders : w.weapons).push_back(k.label), reach = std::min(reach, k.reach), nearest = std::max(nearest, k.nearest);
  StopPlay();
  const render::World::Figure* figure = nullptr;
  const render::World::Figure* theirs = nullptr;
  for (const render::World::Figure& f : world.figures)
    if (f.unit == id) (f.original ? theirs : figure) = &f;
  if (!figure) return *why = "no " + id + " stands there: unit_show or unit_place first", false;
  const bool ground = at.find("land") != std::string::npos, sea = at.find("water") != std::string::npos || at.find("underwater") != std::string::npos;
  w.kind = Player::Wanted::Weapon;
  w.unit = id == "xrb2308" ? "xrb2309" : id;  // (HARMS: built, its script puts this one in its place)
  w.key = id + "_" + (wanted == "all" ? "all" : Lower(chosen[0].label));
  w.color = figure->color;
  w.target = Lower(v["target"].StringOr(chosen[0].grabs ? "uel0106" : ground ? "ground" : at.find("underwater") != std::string::npos ? "urs0203" : at == "air" ? "uea0102" : "ground"));
  if (w.target == "ground") w.target.clear();
  w.seconds = static_cast<float>(v["seconds"].NumberOr(chosen[0].nuke ? 45 : chosen[0].order || chosen[0].nearest > 40 ? 16 : 10));
  w.holds = std::max(w.seconds - 2.5f, Player::kDiesAt + 0.5f);
  const render::Model* model = world.models.Unit(id);
  const render::Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  const float wide = std::max(size.x, size.z);
  w.beside = Yes(v["beside"], theirs != nullptr) && vfs_->Exists("/preview/" + id + "/" + id + "_lod0.scm");
  w.apart = theirs ? std::hypot(theirs->position.x - figure->position.x, theirs->position.z - figure->position.z) : wide * 1.3f + 1;
  w.at = figure->position;
  w.right = {std::cos(figure->heading), 0, -std::sin(figure->heading)};
  if (w.beside) w.right = {1, 0, 0}, w.at.x += w.apart * 0.5f;
  if (w.beside && v["target"].kind != JsonValue::String && !w.target.empty()) w.apart = std::max(w.apart, 4.0f);
  float far_ = static_cast<float>(v["distance"].NumberOr(std::max(std::min(reach * 0.6f, at == "air" ? std::max(12.0f, wide * 0.5f + 10) : chosen[0].nuke ? 120.0f : 14 + wide), std::min(nearest + 3, reach * 0.9f))));
  const float turn = static_cast<float>(v["turn"].NumberOr(chosen[0].turn)) * kDegree;
  if (chosen[0].lobs && v["distance"].kind != JsonValue::Number) far_ = std::max(far_, reach * 0.7f);
  const render::Vec3 ahead{-w.right.z, 0, w.right.x};  // (its right hand is -right: it looks at the one who sees right as right)
  float mapWidth = 0, mapHeight = 0;
  picture_->MapSize(&mapWidth, &mapHeight);
  for (int tried = 0; tried < 240; ++tried) {  // (a far one: where the map has room for it, then a little nearer)
    const float by = turn + static_cast<float>(tried % 8) * 45 * kDegree;
    w.to = ahead * (far_ * std::cos(by)) - w.right * (far_ * std::sin(by));
    const render::Vec3 p = w.at + w.to;
    if (far_ < 60 || (p.x > 4 && p.z > 4 && p.x < mapWidth - 4 && p.z < mapHeight - 4)) break;
    if (tried % 8 == 7 && v["distance"].kind != JsonValue::Number) far_ *= 0.92f;
  }
  auto deep = [&](render::Vec3 p) { return p.x > 1 && p.z > 1 && p.x < mapWidth - 1 && p.z < mapHeight - 1 && picture_->GroundHeight(p.x, p.z) - picture_->TerrainHeight(p.x, p.z) >= 1; };
  if (!ground && sea && unitShown_ == id && (!deep(w.at) || !deep(w.at + w.to))) {  // (one shown alone: on the nearest water with room)
    float best = 1e30f;
    const render::Vec3 from = w.at;
    for (float z = 8; z < mapHeight; z += 8)
      for (float x = 8; x < mapWidth; x += 8)
        if (const float d = std::hypot(x - from.x, z - from.z); d < best && deep({x, 0, z}) && deep(render::Vec3{x, 0, z} + w.to) && deep({x + wide, 0, z}) && deep({x - wide, 0, z}) && deep({x, 0, z + wide}) && deep({x, 0, z - wide}))
          best = d, w.at = {x, 0, z};
  }
  const render::Vec3 there = w.at + w.to;
  if (there.x < 1 || there.z < 1 || there.x > mapWidth - 1 || there.z > mapHeight - 1) return *why = "what it would fire at lies outside the map: another distance or turn, or the unit elsewhere", false;
  if (!ground && sea && picture_->GroundHeight(there.x, there.z) - picture_->TerrainHeight(there.x, there.z) < 1) return *why = "it fires at what is in the water, and there is none " + Number(std::round(far_)) + " ahead of it: unit_place it on deep water", false;
  if (!w.target.empty()) {
    render::BpValue bp;
    const auto text = Plain(w.target, 32, true) ? vfs_->ReadFile(world.models.UnitBlueprintPath(w.target)) : std::nullopt;
    if (!text || !render::ReadBlueprintFile(*text, &bp)) return *why = "there is no unit \"" + w.target + "\" to fire at; unit_list gives them", false;
    const std::string motion = bp["Physics"]["MotionType"].StringOr("");
    w.to.y = motion == "RULEUMT_SurfacingSub" ? -0.4f : motion == "RULEUMT_Air" ? static_cast<float>(bp["Physics"]["Elevation"].NumberOr(18)) : static_cast<float>(bp["SizeY"].NumberOr(1)) * 0.5f;
  }
  const std::string look = Lower(v["look"].StringOr(playedLast_ == w.key ? "stay" : "all"));
  if (look != "all" && look != "unit" && look != "hit" && look != "stay") return *why = "look is all, unit, hit or stay", false;
  float flies = 0;  // (an aircraft fires from its height; not `lift`, the camera's, which Settle keeps)
  render::BpValue own;
  if (const auto text = vfs_->ReadFile(world.models.UnitBlueprintPath(id)); text && render::ReadBlueprintFile(*text, &own) && own["Physics"]["MotionType"].StringOr("") == "RULEUMT_Air")
    flies = std::max(static_cast<float>(own["Physics"]["Elevation"].NumberOr(2)), 2.0f);
  if (!player_.Start(w, TriesOf(w.key), why)) return StopPlay(), *why = "it cannot be played: " + *why, false;
  playedLast_ = w.key;
  for (render::World::Figure& f : world.figures)
    if (&f == figure || (w.beside && &f == theirs)) f.hidden = true;
  if (look != "stay") {  // (from the side, a little from behind it)
    camera.target = w.at + w.to * (look == "all" ? 0.5f : look == "hit" ? 1.0f : 0.0f);
    const float high = look == "unit" ? flies : look == "hit" ? std::max(at == "air" ? w.to.y : 0, 0.0f) : std::max(at == "air" ? w.to.y : 0, flies);  // (an aircraft over it: from low down, the sky in the picture's upper half)
    camera.heading = std::atan2(-w.right.z, w.right.x) - (w.beside ? 60 : 115) * kDegree;  // (beside each other: ours on the left)
    camera.pitch = (high > 0 ? 8 : 28) * kDegree;
    camera.distance = ((look == "all" ? far_ + wide : look == "hit" ? 6 + wide : 2 + wide * 1.3f) + (w.beside ? w.apart : 0)) * 1.05f + high * 1.6f;
    // [airhit] (Astra's Takumi review, 12-16) a hit on an aircraft is looked at where it flies: Settle puts the target `lift` over
    // the ground, which was left as it was before (a local of that name hid it)
    lift = look == "hit" && at == "air" && std::isfinite(w.to.y) && w.to.y > 0 && w.to.y <= 200 ? w.to.y : 0.0f;
    Settle();
  }
  return true;
}

bool MapCommands::StartEffect(const JsonValue& v, std::string* why) {
  const std::string wanted = Lower(v["effect"].text);
  const EffectKind* kind = nullptr;
  for (const EffectKind& k : EffectsThere())
    if (Lower(k.name) == wanted && (!kind || v["kind"].StringOr("") == k.kind)) kind = &k;
  if (!kind) return *why = "there is no effect \"" + v["effect"].text + "\"; effect_list gives them", false;
  StopPlay();
  Player::Wanted w;
  w.kind = Player::Wanted::Effect;
  w.effect = kind->kind == "emitter" && kind->name.find('/') == std::string::npos ? "/effects/emitters/" + kind->name + "_emit.bp" : kind->name;  // ([anyemitter] a whole path as it is)
  w.shot = kind->kind == "shot", w.entity = kind->kind == "entity";
  w.key = "effect_" + Lower(kind->name);
  w.hit = Lower(v["hit"].StringOr("land"));
  w.faction = Lower(v["faction"].StringOr(""));
  if (w.hit != "land" && w.hit != "unit" && w.hit != "water" && w.hit != "underwater" && w.hit != "shield" && w.hit != "air" && w.hit != "none") return *why = "hit is land, unit, water, underwater, shield, air or none", false;
  if (!w.faction.empty() && w.faction != "uef" && w.faction != "aeon" && w.faction != "cybran" && w.faction != "seraphim") return *why = "faction is uef, aeon, cybran or seraphim", false;
  w.seconds = static_cast<float>(v["seconds"].NumberOr(w.entity ? 30 : 6));
  w.beside = Yes(v["beside"], false);
  w.apart = static_cast<float>(v["apart"].NumberOr(8));
  w.right = {std::cos(camera.heading), 0, -std::sin(camera.heading)};
  w.at = {static_cast<float>(v["x"].NumberOr(camera.target.x)), static_cast<float>(v["height"].NumberOr(w.shot ? 1.5 : 0)), static_cast<float>(v["z"].NumberOr(camera.target.z))};
  float mapWidth = 0, mapHeight = 0;
  picture_->MapSize(&mapWidth, &mapHeight);
  if (w.at.x < 0 || w.at.z < 0 || w.at.x > mapWidth || w.at.z > mapHeight) return *why = "that place lies outside the map", false;
  if (w.shot) {  // (across the picture; beside each other: away from the eye)
    const float far_ = static_cast<float>(v["distance"].NumberOr(12));
    const render::Vec3 way = w.beside ? render::Vec3{w.right.z, 0, -w.right.x} : w.right;
    w.at = w.at - way * (far_ * 0.5f);
    w.to = way * far_;
  }
  if (!player_.Start(w, TriesOf(w.key), why)) return StopPlay(), *why = "it cannot be played: " + *why, false;
  playedLast_ = w.key;
  return true;
}

bool MapCommands::DoPlay(const std::string& name, const JsonValue& v, bool* over) {
  if (name != "death_play" && name != "weapon_play" && name != "weapon_list" && !name.starts_with("effect_") && !name.starts_with("play_")) return false;
  auto done = [&](const std::string& json) { return Done(json), true; };
  auto failed = [&](const std::string& wrong) { return Failed(wrong), true; };
  auto wait = [&] { return settle_ = 2, *over = false, true; };
  std::string why;
  if (name == "play_get") return done(PlayJson(true));
  if (name == "play_stop") return StopPlay(), done(PlayJson(false));
  if (name == "weapon_list") {
    std::string id, out;
    if (!UnitOf(v, &id, &why)) return failed(why);
    for (const WeaponKind& k : WeaponsOf(id))
      out += (out.empty() ? "" : ",") + std::string("{\"weapon\":") + Quoted(k.label) + ",\"name\":" + Quoted(k.name) + ",\"shoots\":" + Quoted(k.shoots) + ",\"at\":" + Quoted(k.at) + ",\"reach\":" + Number(k.reach) + ",\"nearest\":" +
             Number(k.nearest) + ",\"by_order\":" + YesNo(k.order) + ",\"plays\":" + YesNo(k.plays) + "}";
    return done("{\"unit\":" + Quoted(id) + ",\"weapons\":[" + out + "]}");
  }
  if (name == "effect_list") {
    std::vector<std::string> words(1);
    for (const char c : Lower(v["search"].StringOr("")))
      if (c != ' ') words.back() += c;
      else if (!words.back().empty()) words.emplace_back();
    const int most = static_cast<int>(v["most"].NumberOr(200));
    std::string out;
    int n = 0;
    for (const EffectKind& k : EffectsThere()) {
      const std::string all = Lower(k.name) + " " + k.kind + (k.ours ? " ours" : "");
      if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; }) || ++n > most) continue;
      out += (out.empty() ? "" : ",") + std::string("{\"effect\":") + Quoted(k.name) + ",\"kind\":\"" + k.kind + "\",\"ours\":" + YesNo(k.ours) + "}";
    }
    return done("{\"count\":" + std::to_string(n) + ",\"effects\":[" + out + "]}");
  }
  if (name == "weapon_play" || name == "effect_play") {
    if (!(name == "weapon_play" ? StartWeapon(v, &why) : StartEffect(v, &why))) return failed(why);
    player_.paused = Yes(v["paused"], false);
    player_.speed = static_cast<float>(v["speed"].NumberOr(player_.speed));
    player_.loop = Yes(v["loop"], player_.loop);
    return done(PlayJson(false));
  }
  if (name == "death_play") {
    render::World& world = *picture_->world();
    std::string id;
    if (!UnitOf(v, &id, &why)) return failed(why);
    StopPlay();
    const render::World::Figure* figure = nullptr;
    const render::World::Figure* theirs = nullptr;
    for (const render::World::Figure& f : world.figures)
      if (f.unit == id) (f.original ? theirs : figure) = &f;
    if (!figure) return failed("no " + id + " stands there: unit_show or unit_place first");
    const render::Model* model = world.models.Unit(id);
    const render::Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
    Player::Wanted w;
    w.unit = w.key = id;
    w.heading = figure->heading;
    w.color = figure->color;
    w.overkill = static_cast<float>(v["overkill"].NumberOr(0.2));
    w.seconds = static_cast<float>(v["seconds"].NumberOr(12));
    w.beside = Yes(v["beside"], theirs != nullptr) && vfs_->Exists("/preview/" + id + "/" + id + "_lod0.scm");
    w.apart = theirs ? std::hypot(theirs->position.x - figure->position.x, theirs->position.z - figure->position.z) : std::max(size.x, size.z) * 1.3f + 1;
    w.at = figure->position;
    // (the stand's units face (-right.z, 0, right.x): as the figure does. Beside each other: along the figures' line)
    w.right = {std::cos(figure->heading), 0, -std::sin(figure->heading)};
    if (w.beside) {
      w.right = {1, 0, 0};
      w.at.x += w.apart * 0.5f;
    }
    if (!player_.Start(w, TriesOf(id), &why)) return StopPlay(), failed("its death cannot be played: " + why);
    player_.paused = Yes(v["paused"], false);
    player_.speed = static_cast<float>(v["speed"].NumberOr(player_.speed));
    player_.loop = Yes(v["loop"], player_.loop);
    for (render::World::Figure& f : world.figures)
      if (&f == figure || (w.beside && &f == theirs)) f.hidden = true;
    playedLast_ = id;
    return done(PlayJson(false));
  }
  if (!player_.On()) return failed("nothing plays: death_play, weapon_play or effect_play first");
  if (name == "play_set") {
    player_.speed = static_cast<float>(v["speed"].NumberOr(player_.speed));
    player_.loop = Yes(v["loop"], player_.loop);
    const bool go = v["time"].kind == JsonValue::Number || v["step"].kind == JsonValue::Number;
    const bool atEnd = player_.Time() >= player_.Seconds() - 1e-6;
    player_.paused = Yes(v["paused"], go || player_.paused);
    if (go) player_.Seek(v["time"].NumberOr(player_.Bound()) + v["step"].NumberOr(0));
    else if (!player_.paused && atEnd) player_.Seek(0);
    if (!player_.On()) return StopPlay(), failed("it cannot be played again");
    return go ? wait() : done(PlayJson(false));
  }
  const std::string unit = player_.Key(), file = PlayFile();
  EffectTries tries = TriesOf(unit);
  auto changed = [&](bool again) {
    for (auto t = tries.begin(); t != tries.end();) t = t->second.Plain() ? tries.erase(t) : std::next(t);
    if (!ChangeEffects(unit, tries, again, &why)) return failed("it cannot be played again: " + why);
    return player_.Seeking() ? wait() : done(PlayJson(true));
  };
  auto read = [](const JsonValue& from, render::Particles::Try* t) {
    t->on = Yes(from["on"], t->on);
    t->size = static_cast<float>(from["size"].NumberOr(t->size));
    t->time = static_cast<float>(from["time"].NumberOr(t->time));
    t->strength = static_cast<float>(from["strength"].NumberOr(t->strength));
    t->count = static_cast<float>(from["count"].NumberOr(t->count));
    t->speed = static_cast<float>(from["throw"].NumberOr(t->speed));
    if (NullGiven(from, "color")) t->colored = false, t->color = {1, 1, 1};
    const auto& c = from["color"].items;
    if (c.size() == 3) t->colored = true, t->color = {static_cast<float>(c[0].number), static_cast<float>(c[1].number), static_cast<float>(c[2].number)};
  };
  if (name == "play_save") {
    std::error_code error;
    std::filesystem::create_directories(work_ + "/effects", error);
    std::ofstream out(file + ".new", std::ios::binary);
    out << "{\n  \"" << (player_.Unit().empty() ? "effect" : "unit") << "\": " << Quoted(player_.Unit().empty() ? unit.substr(7) : player_.Unit()) << ",\n  \"parts\": {";
    for (auto t = tries.begin(); t != tries.end(); ++t) out << (t == tries.begin() ? "\n    " : ",\n    ") << Quoted(t->first) << ": " << TryJson(t->second);
    out << "\n  }\n}\n";
    out.close();
    if (out) std::filesystem::rename(file + ".new", file, error);
    if (!out || error) return failed(file + " could not be written");
    effectsSaved_[unit] = tries;
    return done("{\"saved\":" + Quoted(file) + ",\"parts\":" + std::to_string(tries.size()) + "}");
  }
  std::vector<std::string> names;
  for (const auto& p : Player::Pieces())
    if (player_.Has(p.first)) names.push_back(p.first);
  for (const Player::Part& p : player_.Parts()) names.push_back(p.name);
  if (name == "play_load") {
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    JsonValue j;
    if (!in || !render::ReadJson(text, &j, &why)) return failed(file + (in ? " cannot be read: " + why : " is not there: play_save writes it"));
    tries.clear();
    for (const auto& [part, values] : j["parts"].members)
      if (part.size() < 100 && tries.size() < 500) read(values, &tries[Lower(part)]);
    for (auto& [part, t] : tries) t.size = std::clamp(t.size, 0.05f, 10.0f), t.time = std::clamp(t.time, 0.1f, 10.0f), t.strength = std::clamp(t.strength, 0.0f, 10.0f), t.count = std::clamp(t.count, 0.0f, 10.0f), t.speed = std::clamp(t.speed, 0.0f, 10.0f);
    effectsSaved_[unit] = tries;  // (as the file has them)
    return changed(false);
  }
  // play_part
  const std::string part = Lower(v["part"].text);
  if (part != "all" && std::find(names.begin(), names.end(), part) == names.end() && !tries.count(part)) return failed("nothing that played so far is called \"" + part + "\": play_get gives the parts");
  if (v["alone"].kind == JsonValue::Bool) {
    if (part == "all") return failed("alone goes with one part");
    for (const std::string& n : names) tries[n].on = !v["alone"].boolean || n == part;
  }
  for (const std::string& n : names) {
    if (part != "all" && n != part) continue;
    render::Particles::Try& t = tries[n];
    if (Yes(v["reset"], false)) t = {};
    read(v, &t);
  }
  return changed(Yes(v["again"], false));
}

bool MapCommands::DoLights(const std::string& name, const JsonValue& v) {
  if (!name.starts_with("lights_") && name != "unit_pose") return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  render::World& world = *picture_->world();
  const std::string id = Lower(v["unit"].StringOr(""));
  std::string why, json;
  HullPoint hit;
  const bool pixel = v["pixel_x"].kind == JsonValue::Number && v["pixel_y"].kind == JsonValue::Number;
  if (pixel) {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
    const float px = static_cast<float>(v["pixel_x"].number), py = static_cast<float>(v["pixel_y"].number), across = static_cast<float>(shotWidth_), down = static_cast<float>(shotHeight_);
    const bool there = HullUnder(shots_[which].camera.PixelRay(px, py, across, down), id, &hit);
    if (name == "lights_at") {
      std::string of;
      const int light = LightUnder(shots_[which].camera, px, py, across, down, &of);
      return done("{\"light\":" + std::to_string(light) + (light ? ",\"of\":" + Quoted(of) : "") + ",\"surface\":" +
                  (there ? "{\"unit\":" + Quoted(hit.unit) + ",\"bone\":" + Quoted(hit.bone) + ",\"position\":" + Triple(hit.position) + ",\"turn\":" + Number(hit.turn) + ",\"tilt\":" + Number(hit.tilt) + "}" : "null") + "}");
    }
    if (!there) return failed("no unit's surface is under that pixel");
  }
  const render::World::Figure* figure = nullptr;
  for (const render::World::Figure& f : world.figures)
    if (!f.original && (!hit.unit.empty() ? f.unit == hit.unit : id.empty() || f.unit == id)) figure = &f;
  if (!figure && !(name == "lights_show" && id.empty())) return failed((id.empty() ? "no unit" : "no " + id) + " stands there: unit_place first");
  if (name == "lights_show") {
    const double light = v["light"].NumberOr(0);
    render::World::LightMarks m;
    m.show = v["show"].kind != JsonValue::Bool || v["show"].boolean;
    m.alone = v["alone"].kind == JsonValue::Bool && v["alone"].boolean;
    if (light != std::floor(light)) return failed("light is a whole number");
    if (m.alone && light < 1) return failed("alone needs the number of a light");
    m.unit = id;
    m.light = static_cast<int>(light) - 1;
    size_t drawn = 0;
    for (const render::World::Figure& f : world.figures) {
      const size_t has = !f.original && (id.empty() || f.unit == id) ? world.models.Unit(f.unit)->lights.size() : 0;
      drawn += m.light < 0 ? has : static_cast<size_t>(m.light) < has ? 1 : 0;
    }
    if (m.light >= 0 && !drawn) return failed("there is no light " + Number(light) + "; lights_get lists them");
    world.lightMarks = m;
    return done("{\"shown\":" + Number(m.show ? static_cast<double>(drawn) : 0) + "}");
  }
  if (name == "lights_reload") {
    std::string text;
    if (Yes(v["trial"], false) && !TrialText(figure->unit, &text, &why)) return failed(why);
    if (!text.empty()) lightsSaved_[figure->unit] = text;
    // (shown again also where the list tried is the same: its own file may have changed)
    if (!ChangeLights(figure->unit, text, false, &why) || !ShowLights(figure->unit, text, &why)) return failed(why);
  } else if (name == "unit_pose") {
    return PoseUnit(v, std::string(figure->unit), &why, &json) ? done(json) : failed(why);
  } else if (name != "lights_get") {
    const std::string unit = figure->unit;
    const render::Model* model = world.models.Unit(unit);
    auto listOf = [&](const std::string& of, std::vector<LightEntry>* list) {
      const auto trial = lightTrials_.find(of);
      return ReadLightList(trial != lightTrials_.end() ? trial->second : world.models.LightsText(of), list);
    };
    std::vector<LightEntry> list;
    if (!listOf(unit, &list)) return failed("its list of lights cannot be read");
    auto number = [&](const char* value) {
      const double n = v[value].NumberOr(0);
      return n == std::floor(n) && n >= 1 && n <= static_cast<double>(list.size()) ? static_cast<size_t>(n) : size_t{0};
    };
    const char* no = "there is no such light; lights_get lists them";
    if (name == "lights_save") {
      std::error_code error;
      std::filesystem::create_directories(work_ + "/lights", error);
      const std::string file = work_ + "/lights/" + unit + "_lights.bp", fresh = file + ".new";
      std::ofstream out(fresh, std::ios::binary);
      out << WriteLightList(unit, list);
      out.close();
      if (out) std::filesystem::rename(fresh, file, error);
      if (!out || error) return failed(file + " could not be written");
      if (const auto trial = lightTrials_.find(unit); trial != lightTrials_.end()) lightsSaved_[unit] = trial->second;
      return done("{\"saved\":" + Quoted(file) + ",\"lights\":" + std::to_string(list.size()) + "}");
    }
    if (name == "lights_copy") {
      const std::string from = Lower(v["from"].text);
      if (!Plain(from, 32, true) || !vfs_->GetFileInfo(world.models.UnitBlueprintPath(from))) return failed("there is no unit \"" + v["from"].text + "\"");
      const render::Model* other = world.models.Unit(from);
      if (!other->ok || !listOf(from, &list) || list.empty()) return failed(from + " has no lights");
      const render::Vec3 a = other->boundsMax - other->boundsMin, b = model->boundsMax - model->boundsMin;
      const render::Vec3 am = (other->boundsMax + other->boundsMin) * 0.5f, bm = (model->boundsMax + model->boundsMin) * 0.5f;
      auto place = [](float x, float middle, float size, float toMiddle, float toSize) { return toMiddle + (x - middle) * toSize / std::max(size, 1e-4f); };
      const Hull* hull = figure->pose.empty() ? HullOf(static_cast<size_t>(figure - world.figures.data())) : nullptr;
      for (LightEntry& l : list) {
        l.position = {place(l.position.x, am.x, a.x, bm.x, b.x), place(l.position.y, am.y, a.y, bm.y, b.y), place(l.position.z, am.z, a.z, bm.z, b.z)};
        l.radius *= Length(b) / std::max(Length(a), 1e-4f);
        if (std::none_of(model->bones.begin(), model->bones.end(), [&](const render::ModelBone& m) { return Lower(m.name) == Lower(l.bone); })) l.bone.clear();
        // a beam's lamp onto the hull: the first surface met straight back from ahead of it
        Hull::Hit h;
        const bool level = std::hypot(l.direction.x, l.direction.z) > 0.3f;
        const render::Vec3 way = l.Beam() ? Normalize(level ? render::Vec3{l.direction.x, 0, l.direction.z} : l.direction) : render::Vec3{0, 0, 1};
        const float most = Length(b) * model->scale, out = most * 0.5f;
        if (!hull || !l.Beam() || !hull->Cast(l.position * model->scale + way * out, way * -1.0f, most, &h) || !h.outside) continue;
        l.position = l.position + way * ((out - h.away + most * 0.004f) / std::max(model->scale, 1e-6f));
      }
    } else if (name == "lights_add") {
      if (list.size() >= 200) return failed("it has 200 already");
      const size_t like = number("like");
      if (!like && v["like"].kind == JsonValue::Number) return failed(no);
      if (!pixel && v["position"].kind != JsonValue::Array && !like) return failed("a pixel of the last view_shot, position or like is needed");
      LightEntry l;
      l.color = {1, 0.86f, 0.62f}, l.strength = 0.6f, l.cone = 70, l.direction = {0, 0, 1};
      l.radius = std::max(model->boundsMax.z - model->boundsMin.z, model->boundsMax.x - model->boundsMin.x) * 1.2f;
      if (like) l = list[like - 1];
      if (pixel) l.position = hit.position, l.direction = Facing(hit.turn, hit.tilt), l.bone = hit.bone;
      if (!EditLight(v, unit, &l, &why)) return failed(why);
      list.push_back(l);
    } else {
      const size_t light = number("light");
      if (!light) return failed(no);
      if (name == "lights_remove") list.erase(list.begin() + static_cast<ptrdiff_t>(light) - 1);
      else if (name == "lights_mirror" && std::fabs(list[light - 1].position.x) < (model->boundsMax.x - model->boundsMin.x) * 0.01f) return failed("it sits in the middle: its twin would be in the same place");
      else if (name == "lights_mirror") list.insert(list.begin() + static_cast<ptrdiff_t>(light), Twin(LightEntry(list[light - 1]), model->bones));
      else if (!EditLight(v, unit, &list[light - 1], &why)) return failed(why);
    }
    if (!ChangeLights(unit, WriteLightList(unit, list), Yes(v["again"], false), &why)) return failed(why);
  }
  return done(Lights(static_cast<size_t>(figure - world.figures.data())));
}

void MapCommands::ShowUnitLook(const std::string& unit, const render::UnitLook& look) {
  render::World& world = *picture_->world();
  if (look == render::UnitLook()) unitLooks_.erase(unit);
  else unitLooks_[unit] = look;
  if (look.Any()) world.meshes.PrepareLooks();
  world.models.SetUnitLook(unit, look);
}

bool MapCommands::UnitOf(const JsonValue& v, std::string* unit, std::string* why) {
  render::World& world = *picture_->world();
  *unit = Lower(v["unit"].StringOr(unitShown_));
  if (unit->empty() && !world.figures.empty()) *unit = Lower(world.figures.back().unit);
  if (unit->empty()) return *why = "no unit is placed or shown: unit_show or unit_place first", false;
  if (!Plain(*unit, 32, true) || !vfs_->GetFileInfo(world.models.UnitBlueprintPath(*unit))) return *why = "there is no unit \"" + *unit + "\"; unit_list gives them", false;
  return true;
}

void MapCommands::ChangeUnitLook(const std::string& unit, const render::UnitLook& look, bool again) {
  const render::UnitLook was = UnitLookOf(unit);
  if (look == was) return;
  Change change{"unit_look", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, {}, {}, unit, was, look};
  if (again && !undo_.empty() && undo_.back().command == "unit_look" && undo_.back().unit == unit) {
    change.unitBefore = undo_.back().unitBefore;
    undo_.pop_back();
  }
  Remember(std::move(change));
  ShowUnitLook(unit, look);
}

std::string MapCommands::UnitLookJson(const std::string& unit) {
  const render::UnitLook look = UnitLookOf(unit);
  std::string there;
  for (const render::UnitPart& p : picture_->world()->models.UnitParts(unit))
    there += (there.empty() ? "" : ",") + std::string("{\"part\":") + Quoted(p.name) + ",\"share\":" + Number(p.share) + "}";
  return "{\"unit\":" + Quoted(unit) + ",\"layers\":" + look.Json() + ",\"parts\":" + look.PartsJson() + ",\"parts_there\":[" + there + "]}";
}

bool MapCommands::DressUnit(const JsonValue& v, std::string* why, std::string* json) {
  render::ModelCache& models = picture_->world()->models;
  std::string unit;
  if (!UnitOf(v, &unit, why)) return false;
  render::UnitLook look = UnitLookOf(unit);
  const bool clear = Yes(v["clear"], false);
  std::string part = v["part"].StringOr(""), names;
  if (!part.empty() && Lower(part) != Lower(look.kWhole)) {
    const std::string wanted = Lower(part);
    part.clear();
    for (const render::UnitPart& p : models.UnitParts(unit)) {
      if (Lower(p.name) == wanted) part = p.name;
      names += ", " + p.name;
    }
    if (part.empty()) return *why = names.empty() ? unit + " has no part map: leave part out, the whole unit takes it" : "there is no such part; there are: " + names.substr(2), false;
  } else if (!part.empty() || !clear) {
    part = look.kWhole;
  }
  if (part == "Lamps" || part == "Glass") return *why = "lamps and glass stay as they are", false;
  if (clear) {
    if (part.empty()) look.parts.clear();
    else look.parts.erase(part);
  } else {
    render::UnitLook::Part& p = look.parts[part];
    if (v["material"].kind == JsonValue::String) {
      const std::string wanted = Lower(v["material"].text);
      const auto& all = models.UnitMaterials();
      if (wanted != "own" && std::none_of(all.begin(), all.end(), [&](const render::UnitMaterial& m) { return m.name == wanted; }))
        return *why = "there is no material \"" + v["material"].text + "\"; material_list with for unit gives the names", false;
      p.material = wanted == "own" ? "" : wanted;
    }
    auto take = [&v](const char* what, float* value) { *value = static_cast<float>(v[what].NumberOr(*value)); };
    take("size", &p.size);
    take("strength", &p.strength);
    take("roughness", &p.roughness);
    take("metal", &p.metal);
    take("relief", &p.relief);
    take("wear", &p.wear);
    take("dirt", &p.dirt);
    for (size_t i = 0; i < v["color"].items.size() && i < 3; ++i) p.color[i] = static_cast<float>(v["color"].items[i].number);
    if (NullGiven(v, "color")) std::fill(std::begin(p.color), std::end(p.color), -1.0f);
    if (p == render::UnitLook::Part()) look.parts.erase(part);
  }
  std::vector<std::string> laid;
  for (const auto& [name, p] : look.parts)
    if (!p.material.empty() && std::find(laid.begin(), laid.end(), p.material) == laid.end()) laid.push_back(p.material);
  if (laid.size() > 8) return *why = "eight materials on one unit are the most", false;
  ChangeUnitLook(unit, look, Yes(v["again"], false));
  *json = UnitLookJson(unit);
  return true;
}

bool MapCommands::SaveUnitLook(const JsonValue& v, std::string* why, std::string* json) {
  std::string unit;
  if (!UnitOf(v, &unit, why)) return false;
  const render::UnitLook look = UnitLookOf(unit);
  if (!look.Any()) return *why = unit + " wears nothing that could be kept", false;
  std::error_code error;
  std::filesystem::create_directories(work_ + "/looks", error);
  std::string id = unit;
  for (char& c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const std::string file = work_ + "/looks/" + id + ".json", fresh = file + ".new";
  {
    std::ofstream out(fresh, std::ios::binary);
    out << render::Recipe(id, look, picture_->world()->models.UnitParts(unit), picture_->world()->models.UnitMaterials());
    out.close();
    if (!out) return *why = file + " could not be written", false;
  }
  std::filesystem::rename(fresh, file, error);
  if (error) return *why = file + " could not be written", false;
  *json = "{\"saved\":" + Quoted(file) + "}";
  return true;
}

bool MapCommands::LayUnit(const JsonValue& v, std::string* why, std::string* json) {
  std::string unit;
  if (!UnitOf(v, &unit, why)) return false;
  render::UnitLook look = UnitLookOf(unit);
  const std::string layer = Lower(v["layer"].StringOr("")), where = Lower(v["where"].StringOr(""));
  const bool clear = Yes(v["clear"], false);
  if (layer.empty()) {
    for (const char* k : {"strength", "size", "where", "color"})
      if (v[k].kind != JsonValue::Null) return *why = "layer is needed: dirt, dust, snow, wet, rust or scorch", false;
    if (clear) look.layers = render::UnitLook().layers;
  } else {
    const auto kind = std::find(std::begin(look.kNames), std::end(look.kNames), layer);
    if (kind == std::end(look.kNames)) return *why = "layer is dirt, dust, snow, wet, rust or scorch", false;
    const size_t k = static_cast<size_t>(kind - std::begin(look.kNames));
    render::UnitLook::Layer& l = look.layers[k];
    if (clear) l = render::UnitLook().layers[k];
    else if (l == render::UnitLook().layers[k]) l.strength = 0.5f;
    l.strength = static_cast<float>(v["strength"].NumberOr(l.strength));
    l.size = static_cast<float>(v["size"].NumberOr(l.size));
    for (size_t i = 0; i < v["color"].items.size() && i < 3; ++i) l.color[i] = static_cast<float>(v["color"].items[i].number);
    if (NullGiven(v, "color")) std::fill(std::begin(l.color), std::end(l.color), -1.0f);
    if (!where.empty()) {
      const auto place = std::find(std::begin(look.kWheres), std::end(look.kWheres), where);
      if (place == std::end(look.kWheres)) return *why = "where is up, recesses, edges, ground or all", false;
      l.where = static_cast<int>(place - std::begin(look.kWheres));
    }
  }
  ChangeUnitLook(unit, look, Yes(v["again"], false));
  *json = UnitLookJson(unit);
  return true;
}

// [unitpaint] A stroke's values as JSON; `points`: where it lies too (the recipe's).
static const std::pair<const char*, float MetalFinish::*> kFinish[] = {{"blotches", &MetalFinish::blotches}, {"hue", &MetalFinish::hue}, {"grain", &MetalFinish::grain}, {"chips", &MetalFinish::chips}, {"width", &MetalFinish::width}, {"grime", &MetalFinish::grime},
                                                                  {"scratches", &MetalFinish::scratches}, {"shine", &MetalFinish::shine}, {"relief", &MetalFinish::relief}, {"sharpen", &MetalFinish::sharpen}, {"scale", &MetalFinish::scale}};

static std::string StrokeJson(const UnitStroke& s, const render::Model& model, bool points) {
  std::string out = "{\"id\":" + std::to_string(s.id) + ",\"layer\":" + std::to_string(s.layer) + ",\"kind\":" + Quoted(s.kind) + ",\"size\":" + Number(s.size);
  if (s.kind == "bolts" || s.kind == "vent" || (s.kind == "mark" && (s.spacing > 0 || s.count > 0))) out += ",\"spacing\":" + Number(s.spacing > 0 ? s.spacing : s.size * (s.Boxed() ? 1.5f : 3.0f)) + (s.count > 0 ? ",\"count\":" + std::to_string(s.count) : "");
  if (s.kind == "vent") out += ",\"height\":" + Number(s.height) + ",\"turn\":" + Number(s.turn) + ",\"slats\":" + std::to_string(s.slats);
  if (s.Area()) out += ",\"height\":" + Number(s.height) + ",\"turn\":" + Number(s.turn);
  if (s.kind == "contour")
    out += ",\"ends\":" + Quoted(s.ends.empty() ? "stop" : s.ends) + (points && s.ran ? ",\"ran\":" + std::to_string(s.ran) : "") + ",\"gap\":" + Number(s.size) + ",\"raise_left\":" + Number(s.raise[0]) + ",\"raise_right\":" + Number(s.raise[1]) + ",\"repeat\":" + std::to_string(s.lines) +
           (s.lines > 1 ? ",\"spacing\":" + Number(s.spacing > 0 ? s.spacing : s.size * 12) : "");
  if (s.kind == "plating")
    out += ",\"gap\":" + Number(s.gap) + ",\"raise\":" + Number(s.raise[0]) + ",\"smallest\":" + Number(s.smallest) + ",\"largest\":" + Number(s.largest) + ",\"uneven\":" + Number(s.uneven) +
           ",\"seed\":" + std::to_string(s.seed) + ",\"style\":" + Quoted(s.style);
  if (s.kind == "mark")
    out += ",\"shape\":" + Quoted(s.shape) + ",\"text\":" + Quoted(s.text) + ",\"height\":" + Number(s.height) + ",\"turn\":" + Number(s.turn) + ",\"wear\":" + Number(s.wear) + ",\"stripes\":" + std::to_string(s.stripes) +
           ",\"stencil\":" + YesNo(s.stencil) + ",\"slope_up\":" + YesNo(s.slopeUp) + ",\"color2\":" + (s.color2[0] < 0 ? std::string("null") : Triple({s.color2[0], s.color2[1], s.color2[2]})) + ",\"army\":" + Quoted(s.army < 0 ? "keep" : s.army ? "on" : "off");
  if (s.kind == "line" && s.lines > 1) out += ",\"lines\":" + std::to_string(s.lines) + ",\"spacing\":" + Number(s.spacing > 0 ? s.spacing : s.size * 3);
  if (s.Area() && s.plain > 0) out += ",\"plain\":" + Number(s.plain);
  if (s.kind == "wear" || s.kind == "heat") out += ",\"amount\":" + Number(s.amount);
  if (s.Brushed() || s.kind == "fill") out += ",\"softness\":" + Number(s.softness);
  if (s.kind == "brush" || s.Area()) out += ",\"army\":" + Quoted(s.army < 0 ? "keep" : s.army ? "on" : "off");
  if (!s.Brushed() && s.kind != "mark" && !s.Over()) out += ",\"depth\":" + Number(s.depth) + ",\"edge\":" + Number(s.edge);
  if (s.kind == "finish") {
    const MetalFinish& f = s.finish;
    out = "{\"id\":" + std::to_string(s.id) + ",\"layer\":" + std::to_string(s.layer) + ",\"kind\":\"finish\",\"on\":" + Quoted(f.on == 0 ? "unit" : f.on == 1 ? "part" : "face") + ",\"seed\":" + std::to_string(f.seed) +
          ",\"steel\":" + Triple({f.steel[0], f.steel[1], f.steel[2]}) + ",\"cast\":" + Triple({f.cast[0], f.cast[1], f.cast[2]});
    for (const auto& [name, value] : kFinish) out += ",\"" + std::string(name) + "\":" + Number(f.*value);
  }
  if (s.kind == "seams") {
    out = "{\"id\":" + std::to_string(s.id) + ",\"layer\":" + std::to_string(s.layer) + ",\"kind\":\"seams\",\"on\":" + Quoted(s.seams.on == 0 ? "unit" : s.seams.on == 1 ? "part" : "face") + "," + SeamsJson(s.seams).substr(1);
    out.pop_back();
  }
  if (!s.origin.empty()) out += ",\"origin\":" + Quoted(s.origin);  // [lines]
  if (s.set) out += ",\"set\":" + std::to_string(s.set);  // [generate]
  out += ",\"strength\":" + Number(s.strength) + ",\"color\":" + (s.color[0] < 0 ? std::string("null") : Triple({s.color[0], s.color[1], s.color[2]})) + ",\"roughness\":" + (s.roughness < 0 ? "null" : Number(s.roughness)) +
         ",\"metal\":" + (s.metal < 0 ? "null" : Number(s.metal)) + ",\"mirror\":" + YesNo(s.mirror);
  if (!points) return out + ",\"points\":" + std::to_string(s.points.size()) + (s.more.empty() ? "" : ",\"faces\":" + std::to_string(s.more.size() + 1)) + "}";
  auto list = [&model](const std::vector<PaintPoint>& points) {
  std::string at;
  for (const PaintPoint& p : points)
    at += std::string(at.empty() ? "" : ",") + "{\"bone\":" + Quoted(static_cast<size_t>(p.bone) < model.bones.size() ? model.bones[static_cast<size_t>(p.bone)].name : "") + ",\"at\":" + Triple(p.at) + ",\"normal\":" + Triple(p.normal) +
          (p.starts ? ",\"starts\":true}" : "}");
  return "[" + at + "]";
  };
  out += ",\"points\":" + list(s.points);
  for (size_t i = 0; i < s.more.size(); ++i) out += (i ? "," : ",\"more\":[") + list(s.more[i]) + (i + 1 == s.more.size() ? "]" : "");
  return out + "}";
}

static bool EditFinish(const JsonValue& v, MetalFinish* f, std::string* why) {
  const std::string preset = Lower(v["preset"].StringOr("")), on = Lower(v["on"].StringOr(""));
  if (!preset.empty() && !FinishPreset(preset, f)) return *why = "preset is uef, cybran, aeon or seraphim", false;
  if (!on.empty() && on != "unit" && on != "part" && on != "face") return *why = "on is unit, part or face", false;
  if (!on.empty()) f->on = on == "unit" ? 0 : on == "part" ? 1 : 2;
  for (const auto& [name, value] : kFinish) f->*value = static_cast<float>(v[name].NumberOr(f->*value));
  f->seed = static_cast<int>(v["seed"].NumberOr(f->seed));
  for (size_t i = 0; i < 3 && v["steel"].items.size() == 3; ++i) f->steel[i] = static_cast<float>(v["steel"].items[i].number);
  for (size_t i = 0; i < 3 && v["cast"].items.size() == 3; ++i) f->cast[i] = static_cast<float>(v["cast"].items[i].number);
  return true;
}

// The values given, into a stroke; what is not given stays.
static bool EditStroke(const JsonValue& v, UnitStroke* s, std::string* why) {
  auto take = [&v](const char* what, float* value) {
    *value = static_cast<float>(v[what].NumberOr(*value));
    if (NullGiven(v, what)) *value = -1;
  };
  if (s->kind == "finish" && !EditFinish(v, &s->finish, why)) return false;
  if (s->kind == "seams") {  // (its width, turn and the like are its own)
    s->strength = static_cast<float>(v["strength"].NumberOr(s->strength)), s->mirror = Yes(v["mirror"], s->mirror);
    return ReadSeams(v, &s->seams, why);
  }
  for (const char* what : {"size", "height", "depth", "edge", "turn", "softness", "strength"})
    if (NullGiven(v, what)) return *why = std::string(what) + " is a number", false;
  take("size", &s->size), take("height", &s->height), take("depth", &s->depth), take("edge", &s->edge), take("turn", &s->turn);
  take("softness", &s->softness), take("strength", &s->strength), take("roughness", &s->roughness), take("metal", &s->metal), take("spacing", &s->spacing);
  s->slats = static_cast<int>(v["slats"].NumberOr(s->slats)), s->lines = static_cast<int>(v["lines"].NumberOr(s->lines)), s->plain = static_cast<float>(v["plain"].NumberOr(s->plain));
  s->count = static_cast<int>(v["count"].NumberOr(v["spacing"].kind == JsonValue::Number || NullGiven(v, "count") ? 0 : s->count));
  s->mirror = Yes(v["mirror"], s->mirror);
  for (size_t i = 0; i < v["color"].items.size() && i < 3; ++i) s->color[i] = static_cast<float>(v["color"].items[i].number);
  if (NullGiven(v, "color")) std::fill(std::begin(s->color), std::end(s->color), -1.0f);
  const std::string army = Lower(v["army"].StringOr(""));
  if (!army.empty() && army != "on" && army != "off" && army != "keep") return *why = "army is on, off or keep", false;
  if (!army.empty()) s->army = army == "on" ? 1 : army == "off" ? 0 : -1;
  if (s->kind == "wear") s->amount = std::clamp(static_cast<float>(v["amount"].NumberOr(s->amount)), -1.0f, 1.0f);
  if (s->kind == "heat") s->amount = std::clamp(static_cast<float>(v["amount"].NumberOr(s->amount)), 0.0f, 1.0f);
  if (v["origin"].kind == JsonValue::String) s->origin = Lower(v["origin"].text);  // [lines]
  if (s->kind == "contour") {
    if (v["ends"].kind == JsonValue::String) s->ends = Lower(v["ends"].text) == "stop" ? "" : Lower(v["ends"].text);
    if (v["ran"].kind == JsonValue::Number) s->ran = static_cast<int>(v["ran"].number) & 3;  // (a kept one's)
    if (v["gap"].kind == JsonValue::Number) s->size = static_cast<float>(v["gap"].number);
    s->raise[0] = std::clamp(static_cast<float>(v["raise_left"].NumberOr(s->raise[0])), 0.0f, 10.0f), s->raise[1] = std::clamp(static_cast<float>(v["raise_right"].NumberOr(s->raise[1])), 0.0f, 10.0f);
    if (v["repeat"].kind == JsonValue::Number) s->lines = std::clamp(static_cast<int>(v["repeat"].number), 1, 5);
    if (s->size <= 0) return *why = "a contour's gap is above 0", false;
  }
  if (s->kind == "plating") {
    s->gap = std::clamp(static_cast<float>(v["gap"].NumberOr(s->gap)), 0.0f, 10.0f), s->raise[0] = std::clamp(static_cast<float>(v["raise"].NumberOr(s->raise[0])), 0.0f, 10.0f);
    s->smallest = static_cast<float>(v["smallest"].NumberOr(s->smallest)), s->largest = static_cast<float>(v["largest"].NumberOr(s->largest));
    s->uneven = std::clamp(static_cast<float>(v["uneven"].NumberOr(s->uneven)), 0.0f, 1.0f), s->seed = static_cast<int>(v["seed"].NumberOr(s->seed)), s->style = Lower(v["style"].StringOr(s->style));
    if (s->style != "uef" && s->style != "cybran") return *why = "style is uef or cybran", false;
    if (s->smallest <= 0) return *why = "a plating's smallest is above 0", false;
    if (s->largest < s->smallest) return *why = "a plating's largest is at least its smallest", false;
  }
  if (s->kind == "mark") {
    s->text = v["text"].StringOr(s->text), s->shape = Lower(v["shape"].StringOr(s->shape)), s->wear = std::clamp(static_cast<float>(v["wear"].NumberOr(s->wear)), 0.0f, 1.0f);
    s->stripes = std::clamp(static_cast<int>(v["stripes"].NumberOr(s->stripes)), 1, 40), s->stencil = Yes(v["stencil"], s->stencil), s->slopeUp = Yes(v["slope_up"], s->slopeUp);
    for (size_t i = 0; i < v["color2"].items.size() && i < 3; ++i) s->color2[i] = static_cast<float>(v["color2"].items[i].number);
    if (NullGiven(v, "color2")) std::fill(std::begin(s->color2), std::end(s->color2), -1.0f);
    for (char& c : s->text) c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
    if (!MarkShapeOk(s->shape)) return *why = "shape is text, stripes, chevrons, band, arrow or ring", false;
    if (s->text.size() > 32) return *why = "a mark's text has 32 letters at most", false;
    if (!MarkTextOk(s->text, why)) return false;
    if (s->shape == "text" && s->text.find_first_not_of(' ') == std::string::npos) return *why = "a text mark needs text", false;
    if (s->shape == "text") s->size = MarkTextWidth(s->text) * s->height;  // (as wide as its letters)
  }
  return true;
}

// A contour's way: along the flat face's outline from its first place to its last, the way the middle of its path goes (outline; with ends run
// all round), or on past its first and last place to the edge of the flat face there (ends).
bool MapCommands::ContourWay(const JsonValue& v, const render::Model& model, const std::shared_ptr<const render::UnitSurface>& surface, UnitStroke* s, std::string* why) const {
  const bool outline = Yes(v["outline"], false);
  const std::string ends = Lower(v["ends"].StringOr("stop"));
  if (ends != "stop" && ends != "run" && ends != "run_first" && ends != "run_last") return *why = "ends is stop, run, run_first or run_last", false;
  if (s->kind != "contour") return outline || ends != "stop" ? (*why = "outline and ends are a contour's", false) : true;
  s->ends = ends == "stop" ? "" : ends, s->ran = 0;
  if ((!outline && ends == "stop") || s->points.size() < 2) return true;
  if (faces_.first != surface) faces_ = {surface, std::make_shared<const UnitFaces>(*surface, model.scale, Length(model.boundsMax - model.boundsMin) * model.scale)};
  const UnitFaces& faces = *faces_.second;
  const float scale = model.scale;
  auto flat = [&](const UnitFace& f, render::Vec3 at) {
    const render::Vec3 q = at * scale - f.middle;
    return FlatPoint{Dot(q, f.across), Dot(q, f.up)};
  };
  auto back = [&](const UnitFace& f, FlatPoint p, bool starts) { return PaintPoint{f.bone, f.Place(p) * (1 / scale), f.normal, starts}; };
  if (outline) {
    const int on = faces.At(s->points.front());
    if (on < 0) return *why = "there is no flat face under the first place to follow", false;
    const UnitFace& f = faces.All()[static_cast<size_t>(on)];
    const float in = static_cast<float>(v["inset"].NumberOr(s->size * 4));
    const std::vector<FlatPoint> loop = DrawnIn(RoomFor(f.outline, in), in);
    if (loop.size() < 3) return *why = "that face is too narrow for inset " + Number(in), false;
    const size_t n = loop.size();
    std::vector<float> at(n + 1, 0);
    for (size_t i = 0; i < n; ++i) at[i + 1] = at[i] + std::hypot(loop[(i + 1) % n][0] - loop[i][0], loop[(i + 1) % n][1] - loop[i][1]);
    const float total = std::max(at[n], 1e-9f);
    auto where = [&](FlatPoint p) {  // (how far along the loop the place nearest to p is)
      float best = 1e30f, pos = 0;
      for (size_t i = 0; i < n; ++i) {
        const FlatPoint a = loop[i], b = loop[(i + 1) % n];
        const float ex = b[0] - a[0], ey = b[1] - a[1], t = std::clamp(((p[0] - a[0]) * ex + (p[1] - a[1]) * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f);
        if (const float d = std::hypot(a[0] + ex * t - p[0], a[1] + ey * t - p[1]); d < best) best = d, pos = at[i] + (at[i + 1] - at[i]) * t;
      }
      return pos;
    };
    auto point = [&](float pos) {
      pos = std::fmod(std::fmod(pos, total) + total, total);
      size_t i = 0;
      while (i + 1 < n && at[i + 1] <= pos) ++i;
      const float t = (pos - at[i]) / std::max(at[i + 1] - at[i], 1e-20f);
      const FlatPoint a = loop[i], b = loop[(i + 1) % n];
      return FlatPoint{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
    };
    const float from = where(flat(f, s->points.front().at)), to = where(flat(f, s->points.back().at)), middle = where(flat(f, s->points[s->points.size() / 2].at));
    const float ahead = std::fmod(to - from + total, total), mid = std::fmod(middle - from + total, total);
    const bool forward = mid <= ahead;
    const float length = ends == "run" ? total : forward ? ahead : total - ahead, sign = ends == "run" || forward ? 1.0f : -1.0f;
    std::vector<std::pair<float, size_t>> corners;  // (how far on, which)
    for (size_t k = 0; k < n; ++k)
      if (const float on2 = std::fmod((at[k] - from) * sign + total * 2, total); on2 > 1e-6f && on2 < length - 1e-6f) corners.emplace_back(on2, k);
    std::sort(corners.begin(), corners.end());
    std::vector<PaintPoint> path = {back(f, point(from), true)};
    for (const auto& [on2, k] : corners) path.push_back(back(f, loop[k], false));
    path.push_back(back(f, point(from + sign * length), false));
    s->points = std::move(path);
    return true;
  }
  auto onward = [&](const PaintPoint& end, const PaintPoint& before, PaintPoint* to) {  // (to the face's edge, the way from before to end)
    const int on = faces.At(end);
    if (on < 0) return false;
    const UnitFace& f = faces.All()[static_cast<size_t>(on)];
    const FlatPoint p = flat(f, end.at), q = flat(f, before.at);
    float dx = p[0] - q[0], dy = p[1] - q[1];
    const float len = std::hypot(dx, dy);
    if (len < 1e-9f) return false;
    dx /= len, dy /= len;
    float best = 1e30f;
    for (const auto& [a, b] : f.rims) {
      const float ex = b[0] - a[0], ey = b[1] - a[1], den = dx * ey - dy * ex;
      if (std::fabs(den) < 1e-12f) continue;
      const float t = ((a[0] - p[0]) * ey - (a[1] - p[1]) * ex) / den, u = ((a[0] - p[0]) * dy - (a[1] - p[1]) * dx) / den;
      if (t > 1e-6f && u >= 0 && u <= 1) best = std::min(best, t);
    }
    if (best > 1e29f) return false;
    *to = back(f, {p[0] + dx * best * 0.999f, p[1] + dy * best * 0.999f}, false);
    to->bone = end.bone;
    return true;
  };
  PaintPoint more;
  if ((ends == "run" || ends == "run_last") && onward(s->points.back(), s->points[s->points.size() - 2], &more)) s->points.push_back(more), s->ran |= 2;
  if ((ends == "run" || ends == "run_first") && onward(s->points.front(), s->points[1], &more)) {
    s->points.front().starts = false, more.starts = true;
    s->points.insert(s->points.begin(), more), s->ran |= 1;
  }
  return true;
}

// The path between two points of the surface filled in with the surface's own, so that they are no farther apart than `least`. Where the
// surface is nowhere near between them (`off`: in shares of their distance), the second begins a path of its own.
static void JoinPoints(const render::UnitSurface& surface, const std::string& side, float least, float off, PaintPoint to, int deep, std::vector<PaintPoint>* path) {
  const PaintPoint from = path->back();
  const float away = Length(to.at - from.at);
  if (away <= least || deep <= 0) return path->push_back(to);
  PaintPoint middle;
  if (!PlaceOn(surface, (from.at + to.at) * 0.5f, side, &middle) || Length(middle.at - (from.at + to.at) * 0.5f) > away * off) {
    to.starts = true;
    return path->push_back(to);
  }
  middle.starts = false;
  JoinPoints(surface, side, least, off, middle, deep - 1, path);
  JoinPoints(surface, side, least, off, to, deep - 1, path);
}

// [lines] The stretches of a stroke on another part than the rest of it, for its answer (`json` gets them, each with its ends) and in words.
static std::string StrayNote(const std::vector<PaintStray>& strays, const render::Model& model, std::string* json) {
  std::string list, note;
  for (const PaintStray& s : strays) {
    const std::string part = static_cast<size_t>(s.bone) < model.bones.size() ? model.bones[static_cast<size_t>(s.bone)].name : "";
    const float over = std::round(s.over * model.scale * 1e4f) / 1e4f;
    list += (list.empty() ? "" : ",") + std::string("{\"from\":") + Triple(s.from) + ",\"to\":" + Triple(s.to) + (s.over == 0 ? ",\"breaks\":true" : ",\"over\":" + Number(over)) + ",\"part\":" + Quoted(part) + "}";
    if (!note.empty()) continue;
    note = s.over == 0 ? std::string("it breaks off: the unit has no surface in between") : "a piece of it lies on another surface (" + part + "), " + Number(std::fabs(over)) + (over > 0 ? " above" : " under") + " the rest";
  }
  if (strays.empty()) return "";
  json->insert(json->size() - 1, ",\"stray\":[" + list + "]");
  return note + (strays.size() > 1 ? ", and " + std::to_string(strays.size() - 1) + " more such" : "") + "; stray gives where";
}

// Where `to` goes for the path from `from` on to turn by a multiple of so many degrees (`before`: the way it came; none yet: level and upright count, and only where it is near one).
static render::Vec3 Snapped(const PaintPoint& from, const render::Vec3* before, const PaintPoint& to, float degrees) {
  const render::Vec3 n = Normalize(from.normal + to.normal), v = to.at - from.at;
  if (Dot(from.normal, to.normal) < -0.5f || Length(v) < 1e-9f) return to.at;
  render::Vec3 one, up;
  SurfaceAxes(n, 0, &one, &up);
  if (before && Length(*before - n * Dot(*before, n)) > 1e-9f) one = Normalize(*before - n * Dot(*before, n));
  const render::Vec3 two = Cross(n, one);
  const float x = Dot(v, one), y = Dot(v, two), angle = std::atan2(y, x), step = degrees * 0.017453293f;
  float to1 = std::round(angle / step) * step;
  if (!before && std::fabs(angle - to1) > 0.14f) to1 = angle;
  return from.at + (one * std::cos(to1) + two * std::sin(to1)) * (std::hypot(x, y) * std::cos(angle - to1)) + n * Dot(v, n);
}

// A drawn path's corners only (its points at either end stay), no farther off than `least`.
static std::vector<std::pair<float, float>> CornersOf(const std::vector<std::pair<float, float>>& p, float least) {
  std::vector<bool> keep(p.size(), false);
  std::vector<std::pair<size_t, size_t>> open = {{0, p.size() - 1}};
  keep.front() = keep.back() = true;
  while (!open.empty()) {
    const auto [a, b] = open.back();
    open.pop_back();
    size_t far = a;
    float most = least;
    for (size_t i = a + 1; i < b; ++i) {
      const float ex = p[b].first - p[a].first, ey = p[b].second - p[a].second, wx = p[i].first - p[a].first, wy = p[i].second - p[a].second;
      const float t = std::clamp((wx * ex + wy * ey) / std::max(ex * ex + ey * ey, 1e-9f), 0.0f, 1.0f), d = std::hypot(wx - ex * t, wy - ey * t);
      if (d > most) most = d, far = i;
    }
    if (far != a) keep[far] = true, open.push_back({a, far}), open.push_back({far, b});
  }
  std::vector<std::pair<float, float>> out;
  for (size_t i = 0; i < p.size(); ++i)
    if (keep[i]) out.push_back(p[i]);
  return out;
}

// [unitpaint] A place of the model at rest, where it is in the world as the unit stands there.
static render::Vec3 OnFigure(const render::World::Figure& f, const render::Model& model, const PaintPoint& p) {
  render::Vec3 at = p.at * model.scale;
  const size_t bone = static_cast<size_t>(p.bone);
  if (bone >= f.pose.size() || bone >= model.bones.size()) return at;
  const render::FrameBone& b = f.pose[bone];
  const render::ModelBone& rest = model.bones[bone];
  return render::Vec3{b.position[0], b.position[1], b.position[2]} + Rotate(render::Quat{b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]}, Rotate(Conjugate(rest.rotation), at - rest.position * model.scale));
}

std::vector<std::pair<float, float>> MapCommands::SnapPixels(const render::Camera& from, const std::vector<std::pair<float, float>>& drawn, float width, float height, const std::string& unit, float degrees) const {
  if (degrees <= 0 || drawn.size() < 2) return drawn;
  const std::vector<render::World::Figure>& figures = picture_->world()->figures;
  const render::Model* model = picture_->world()->models.Unit(unit);
  const auto f = std::find_if(figures.begin(), figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == unit; });
  if (f == figures.end() || !model->ok) return drawn;
  render::Vec3 right, up, back;
  from.Axes(&right, &up, &back);
  const float t = std::tan(from.fovY * 0.5f);
  auto hit = [&](const std::pair<float, float>& at, PaintPoint* p) {
    HullPoint h;
    if (!HullUnder(from.PixelRay(at.first, at.second, width, height), unit, &h) || h.number < 0) return false;
    return *p = {h.number, h.on, h.out, false}, true;
  };
  std::vector<std::pair<float, float>> out = CornersOf(drawn, height * 0.012f);
  const bool closed = out.size() > 3 && drawn.front() == drawn.back();
  PaintPoint last, next;
  render::Vec3 way;
  if (!hit(out[0], &last)) return drawn;
  for (size_t i = 1; i < out.size() - closed; ++i) {
    if (!hit(out[i], &next)) continue;
    PaintPoint to = next;
    to.at = Snapped(last, i > 1 ? &way : nullptr, next, degrees);
    const render::Vec3 v = OnFigure(*f, *model, to) - from.Eye();
    const float deep = std::max(-Dot(v, back), 1e-6f);
    const std::pair<float, float> there = {(Dot(v, right) / deep / (t * width / height) + 1) * 0.5f * width, (1 - Dot(v, up) / deep / t) * 0.5f * height};
    if (hit(there, &to)) next = to, out[i] = there;
    way = next.at - last.at, last = next;
  }
  return out;
}

// A stroke put round, or on, the flat face it is on (`inside`), and on those like it (`alike`).
bool MapCommands::OnFaces(const JsonValue& v, const render::Model& model, const std::shared_ptr<const render::UnitSurface>& surface, UnitStroke* s, std::string* why) const {
  const bool round = v["inside"].kind == JsonValue::Number, alike = Yes(v["alike"], false);
  if (s->Boxed() && surface)  // (a box lies in the flat face's plane: with the smoothed normal of a bevelled plate it stood askew and its paint was drawn out)
    for (PaintPoint& p : s->points) p.normal = FlatNormalAt(*surface, p);
  if ((!round && !alike) || s->points.empty()) return true;
  if (faces_.first != surface) faces_ = {surface, std::make_shared<const UnitFaces>(*surface, model.scale, Length(model.boundsMax - model.boundsMin) * model.scale)};
  const UnitFaces& faces = *faces_.second;
  const int on = faces.At(s->points[0]);
  if (on < 0) return *why = "there is no flat face there", false;
  auto add = [&](int which, std::vector<PaintPoint>* points) {
    const UnitFace& f = faces.All()[static_cast<size_t>(which)];
    const float in = static_cast<float>(v["inside"].number);
    const std::vector<FlatPoint> line = DrawnIn(RoomFor(f.outline, in), in);
    points->clear();
    for (size_t i = 0; i < line.size(); ++i) {
      auto at = [&](size_t k, bool starts) { points->push_back({f.bone, f.Place(line[k % line.size()]) * (1 / model.scale), f.normal, starts}); };
      at(i, i == 0 || s->kind == "bolts");
      if (s->kind == "bolts" || (s->Lined() && i + 1 == line.size())) at(i + 1, false);
    }
    return !points->empty();
  };
  if (round && !s->Lined() && s->kind != "bolts" && !s->Area()) return *why = "inside is for a line, contour, bolts, a fill or plating", false;
  const std::vector<PaintPoint> own = s->points;
  if (round && !add(on, &s->points)) return *why = "that face is too narrow for inside " + Number(v["inside"].number), false;
  if (!alike) return true;
  const std::vector<int> all = faces.Alike(on);
  if (all.size() > 600) return *why = std::to_string(all.size()) + " faces are alike there: 600 are the most", false;
  for (size_t i = 1; i < all.size(); ++i) {
    std::vector<PaintPoint> there;
    if (round && !add(all[i], &there)) continue;
    for (size_t k = 0; !round && k < own.size(); ++k) there.push_back(faces.Moved(own[k], on, all[i]));
    s->more.push_back(std::move(there));
  }
  return true;
}

bool MapCommands::PaintPath(const render::Camera& from, const std::vector<std::pair<float, float>>& pixels, float width, float height, const std::string& unit, const std::string& kind, std::vector<PaintPoint>* path, std::string* why) const {
  render::ModelCache& models = picture_->world()->models;
  const auto surface = models.Surface(unit);
  const render::Model* model = models.Unit(unit);
  if (!surface || !model->ok) return *why = "the model of " + unit + " cannot be painted on", false;
  path->clear();
  const float scale = 1 / std::max(model->scale, 1e-6f), size = Length(model->boundsMax - model->boundsMin), step = std::max(height, 1.0f) / 180;
  auto hit = [&](float x, float y) {
    HullPoint h;
    const render::Ray ray = from.PixelRay(x, y, width, height);
    if (!HullUnder(ray, unit, &h) || h.number < 0) return *why = "no part of " + unit + " is under the pixel " + Number(x) + ", " + Number(y), false;
    const PaintPoint p{h.number, h.on, h.out, path->empty()};
    const float pixel = 2 * std::tan(from.fovY * 0.5f) * Length(h.at - ray.origin) / std::max(height, 1.0f) * scale;
    if (path->empty()) path->push_back(p);
    else if (kind == "fill" || kind == "plating") path->push_back(p);
    else JoinPoints(*surface, "", std::max(step * 3 * pixel, size * 0.002f), 0.25f, p, 5, path);
    return true;
  };
  for (size_t i = 0; i < pixels.size(); ++i) {
    if (i && kind != "fill" && kind != "plating") {
      const auto &a = pixels[i - 1], &b = pixels[i];
      const int parts = static_cast<int>(std::clamp(std::hypot(b.first - a.first, b.second - a.second) / step, 1.0f, 400.0f));
      for (int k = 1; k < parts; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(parts);
        hit(a.first + (b.first - a.first) * t, a.second + (b.second - a.second) * t);
      }
    }
    if (!hit(pixels[i].first, pixels[i].second) && kind != "brush" && kind != "wear" && kind != "heat") return false;  // (a brush may go over the unit's edge)
  }
  return !path->empty();
}

std::string MapCommands::PaintJson(const std::string& unit) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const UnitPaint paint = *PaintOf(unit);
  std::string layers = "{\"layer\":0,\"name\":\"Old paint\",\"locked\":true}";
  for (const PaintLayer& l : paint.layers) {
    std::string strokes;
    for (const UnitStroke& s : paint.strokes)
      if (s.layer == l.id) strokes += (strokes.empty() ? "" : ",") + StrokeJson(s, *model, false);
    layers += ",{\"layer\":" + std::to_string(l.id) + ",\"name\":" + Quoted(l.name) + ",\"show\":" + YesNo(l.show) + ",\"strength\":" + Number(l.strength) + ",\"strokes\":[" + strokes + "]}";
  }
  const render::Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  const auto skin = skins_.find(unit);
  const PaintSheet* sheet = skin == skins_.end() ? nullptr : skin->second->Sheet(PaintSheet::Color);
  return "{\"unit\":" + Quoted(unit) + ",\"ours\":" + YesNo(vfs_->Exists("/preview/" + unit + "/" + unit + "_lod0.scm")) + ",\"size\":{\"wide\":" + Number(size.x) + ",\"high\":" + Number(size.y) + ",\"long\":" + Number(size.z) + "}" +
         (sheet ? ",\"sheet\":{\"width\":" + std::to_string(sheet->Width()) + ",\"height\":" + std::to_string(sheet->Height()) + ",\"pixel\":" + Number(sheet->Texel() * model->scale) + "}" : "") +
         ",\"shown\":" + YesNo(!paintHidden_) + ",\"unsaved\":" + YesNo(PaintUnsaved(unit)) + (LeftOut(unit).empty() ? "" : ",\"left_out\":" + Quoted(LeftOut(unit))) +
         (paint.wipe > 0 ? ",\"wipe\":{\"strength\":" + Number(paint.wipe) + ",\"contrast\":" + Number(paint.wipeContrast) + ",\"width\":" + std::to_string(paint.wipeWidth) + ",\"near\":" + std::to_string(paint.wipeNear) + ",\"where\":" + (paint.wipeAll ? "\"all\"" : "\"under\"") + "}" : "") + (paint.sets.empty() ? "" : ",\"sets\":" + LineSetsJson(paint, *model, false)) + ",\"layers\":[" + layers + "]}";
}

std::string MapCommands::PaintFile(const std::string& unit, const char* what) const {
  std::string id = unit;
  for (char& c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return work_ + "/units/" + id + "/" + id + "_paint" + what;
}

// The recipe paint_save wrote, where there is one and the unit has no paint yet.
bool MapCommands::ReadPaint(const std::string& unit, std::string* why) {
  if (paints_.contains(unit)) return true;
  std::ifstream in(PaintFile(unit, ".json"), std::ios::binary);
  if (!in) return !FileThere(PaintFile(unit, ".json")) || (*why = HeldNow(PaintFile(unit, ".json")), false);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  JsonValue v;
  const render::Model* model = picture_->world()->models.Unit(unit);
  if (!render::ReadJson(text, &v, why)) return *why = PaintFile(unit, ".json") + " cannot be read: " + *why, false;
  const auto paint = std::make_shared<UnitPaint>();
  std::set<std::string> gone;
  int left = 0;  // (strokes that lost points, or all of them)
  auto three = [](const JsonValue& t) { return render::Vec3{static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number), static_cast<float>(t.items[2].number)}; };
  for (const JsonValue& l : v["layers"].items) {
    paint->layers.push_back({static_cast<uint32_t>(l["layer"].NumberOr(0)), l["name"].StringOr("Layer"), Yes(l["show"], true), static_cast<float>(l["strength"].NumberOr(1))});
    paint->next = std::max(paint->next, paint->layers.back().id + 1);
    for (const JsonValue& s : l["strokes"].items) {
      UnitStroke stroke;
      stroke.id = static_cast<uint32_t>(s["id"].NumberOr(0)), stroke.layer = paint->layers.back().id, stroke.kind = s["kind"].StringOr("line");
      if (!EditStroke(s, &stroke, why)) return false;
      stroke.count = std::clamp(stroke.count, 0, 2000), stroke.lines = std::clamp(stroke.lines, 1, 5), stroke.slats = std::clamp(stroke.slats, 1, 40);  // (as paint_add takes them: a file may say anything)
      stroke.set = static_cast<uint32_t>(s["set"].NumberOr(0));  // [generate]
      bool whole = true;
      auto read = [&](const JsonValue& list, std::vector<PaintPoint>* points) {
      for (const JsonValue& p : list.items) {
        if (p["at"].items.size() < 3 || p["normal"].items.size() < 3) continue;
        const std::string bone = p["bone"].StringOr("");
        const auto at = std::find_if(model->bones.begin(), model->bones.end(), [&](const render::ModelBone& b) { return b.name == bone; });
        if (at == model->bones.end()) gone.insert(bone), whole = false;
        else points->push_back({static_cast<int>(at - model->bones.begin()), three(p["at"]), three(p["normal"]), Yes(p["starts"], false)});
      }
      };
      read(s["points"], &stroke.points);
      for (const JsonValue& face : s["more"].items)
        if (read(face, &stroke.more.emplace_back()); stroke.more.back().empty()) stroke.more.pop_back();
      paint->next = std::max(paint->next, stroke.id + 1);
      left += !whole;
      if (!stroke.points.empty() || (stroke.Over() && stroke.On() == 0)) paint->strokes.push_back(std::move(stroke));
    }
  }
  if (v["wipe"].kind == JsonValue::Object) {  // [lines]
    paint->wipe = std::clamp(static_cast<float>(v["wipe"]["strength"].NumberOr(0)), 0.0f, 1.0f);
    paint->wipeContrast = static_cast<float>(v["wipe"]["contrast"].NumberOr(0.05));
    paint->wipeWidth = static_cast<int>(v["wipe"]["width"].NumberOr(0));
    paint->wipeAll = v["wipe"]["where"].StringOr("under") == "all";
    paint->wipeNear = static_cast<int>(v["wipe"]["near"].NumberOr(0));
  }
  left += ReadLineSets(v["sets"], *model, paint.get());  // [generate]
  for (const std::string& bone : gone) std::fprintf(stderr, "moho64map: paint:%s has no bone %s any more: the points on it are left out\n", unit.c_str(), bone.c_str());
  if (left) leftOut_[PaintFile(unit, ".json")] = left;
  paints_[unit] = paintSaved_[unit] = paint;
  return true;
}

std::string MapCommands::LeftOut(const std::string& unit) const {
  std::string out;
  const auto paint = leftOut_.find(PaintFile(unit, ".json")), parts = leftOut_.find(PiecesFile(unit, ".json"));
  if (paint != leftOut_.end()) out = std::to_string(paint->second) + (paint->second == 1 ? " stroke or set of lines of its paint" : " strokes or sets of lines of its paint");
  if (parts != leftOut_.end()) out += (out.empty() ? "" : " and ") + std::to_string(parts->second) + (parts->second == 1 ? " part" : " parts");
  return out;
}

bool MapCommands::KeepWhole(const std::string& file, const std::vector<std::string>& with, std::string* json, std::string* why) {
  const auto left = leftOut_.find(file);
  if (left == leftOut_.end()) return true;
  std::error_code error;
  auto there = [&](const std::string& f) { return !error && std::filesystem::exists(std::filesystem::path(f), error) && !error; };
  if (!there(file) && !error) return leftOut_.erase(left), true;  // (gone from the disk since it was read: nothing to keep)
  std::vector<std::string> files = {file};
  for (const std::string& f : with)
    if (there(f)) files.push_back(f);
  std::string aside;  // (one number for all of them)
  for (int n = 1; aside.empty() || std::any_of(files.begin(), files.end(), [&](const std::string& f) { return there(f + aside); }); ++n) aside = ".whole" + std::to_string(n);
  for (const std::string& f : files)
    if (!error) std::filesystem::copy_file(std::filesystem::path(f), std::filesystem::path(f + aside), std::filesystem::copy_options::none, error);
  if (error) return *why = file + " holds " + std::to_string(left->second) + " that were left out as it was read, and no copy of it could be put aside: " + error.message(), false;
  *json = ",\"left_out\":" + std::to_string(left->second) + ",\"the_whole_file\":" + Quoted(file + aside);
  leftOut_.erase(left);
  return true;
}

std::string MapCommands::TriesUnsaved() const {
  std::set<std::string> units;
  for (const auto& [unit, text] : lightTrials_)
    if (const auto saved = lightsSaved_.find(unit); saved == lightsSaved_.end() || saved->second != text) units.insert(unit);
  for (const auto& [unit, tries] : effectTries_)
    if (const auto saved = effectsSaved_.find(unit); !tries.empty() && (saved == effectsSaved_.end() || !(saved->second == tries))) units.insert(unit);
  std::string out;
  for (const std::string& u : units) out += (out.empty() ? "" : ", ") + u;
  return out;
}

void MapCommands::ChangePaint(const std::string& unit, UnitPaint paint, bool again) {
  std::shared_ptr<const UnitPaint> was = PaintOf(unit);
  if (paint == *was) return;
  if (again && !undo_.empty() && undo_.back().command == "unit_paint" && undo_.back().unit == unit) was = undo_.back().unitPaintBefore, undo_.pop_back();
  Change change{"unit_paint", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, {}, {}, unit};
  change.unitPaintBefore = was, change.unitPaintAfter = std::make_shared<const UnitPaint>(std::move(paint));
  paints_[unit] = change.unitPaintAfter;
  paintHidden_ = false;
  Remember(std::move(change));
}

// Within a frame: the painted units that stand there wear their paint.
void MapCommands::DrawPaint(render::gfx::Device& device) {
  render::World& world = *picture_->world();
  HideFaces(device);  // [barrels]
  static const UnitPaint none;
  for (auto at = skins_.begin(); at != skins_.end();) {
    const bool stands = std::any_of(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& f) { return !f.original && f.unit == at->first; });
    if (!stands) at->second->LetGo(device, world.models);
    at = stands ? std::next(at) : skins_.erase(at);
  }
  for (size_t i = 0; i < world.figures.size(); ++i) {
    const std::string unit = world.figures[i].unit;
    if (world.figures[i].original || (unit != paintOpen_ && PaintOf(unit)->strokes.empty() && !skins_.contains(unit))) continue;
    std::unique_ptr<UnitSkin>& skin = skins_[unit];
    if (!skin) skin = std::make_unique<UnitSkin>(unit);
    {  // [lines] the old painted lines' mask, for the paint's wipe
      const UnitPaint& p = paintHidden_ ? none : *PaintOf(unit);
      const std::shared_ptr<const OldLines> old = p.wipe > 0 ? OldLinesOf(unit, p.wipeContrast, p.wipeWidth) : nullptr;
      if (old && !old->mask.empty()) skin->SetWipe(old->mask, old->side, old->w, old->h, old->reach);
      else skin->SetWipe({}, {}, 0, 0, 2);
    }
    skin->Draw(device, world.models, world.textures, paintHidden_ ? none : *PaintOf(unit));
  }
}

bool MapCommands::SavePaint(const std::string& unit, std::string* why, std::string* json) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const UnitPaint paint = *PaintOf(unit);
  const UnitSkin& skin = *skins_[unit];
  std::string layers, files;
  for (const PaintLayer& l : paint.layers) {
    std::string strokes;
    for (const UnitStroke& s : paint.strokes)
      if (s.layer == l.id) strokes += std::string(strokes.empty() ? "\n" : ",\n") + "    " + StrokeJson(s, *model, true);
    layers += std::string(layers.empty() ? "" : ",") + "\n  {\"layer\":" + std::to_string(l.id) + ",\"name\":" + Quoted(l.name) + ",\"show\":" + YesNo(l.show) + ",\"strength\":" + Number(l.strength) + ",\"strokes\":[" + strokes + "]}";
  }
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(PaintFile(unit, "")).parent_path(), error);
  // (all of them or none, SaveSet; a picture an earlier save wrote and this one does not is put aside, or it would be taken for this paint's)
  const char* names[PaintSheet::Inks] = {"_color.png", "_relief.png", "_material.png", "_tint.png"};
  SaveSet set;
  std::set<std::string> written;
  for (int k = 0; k < PaintSheet::Inks; ++k) {
    const PaintSheet* sheet = skin.Sheet(static_cast<PaintSheet::Ink>(k));
    if (!sheet || sheet->Picture(static_cast<PaintSheet::Ink>(k)).empty()) continue;
    const std::string file = PaintFile(unit, names[k]);
    set.Added(file), written.insert(file);
    if (!WritePngAlpha(file + ".new", sheet->Picture(static_cast<PaintSheet::Ink>(k)), sheet->Width(), sheet->Height(), why)) return *why = file + " could not be written: " + *why, false;
    files += (files.empty() ? "" : ",") + Quoted(file);
  }
  std::string wipe;  // [lines] the old lines wiped: its values, and where they are (_wipe.png, the colour texture's size: white on a line)
  if (paint.wipe > 0) {
    wipe = ",\"wipe\":{\"strength\":" + Number(paint.wipe) + ",\"contrast\":" + Number(paint.wipeContrast) + ",\"width\":" + std::to_string(paint.wipeWidth) + ",\"near\":" + std::to_string(paint.wipeNear) + ",\"where\":" + (paint.wipeAll ? "\"all\"" : "\"under\"") + "}";
    const std::shared_ptr<const OldLines> old = OldLinesOf(unit, paint.wipeContrast, paint.wipeWidth);
    const std::vector<uint8_t>& shown = skin.WipeShown();
    if (old && !old->mask.empty() && shown.size() == old->mask.size()) {
      std::vector<uint8_t> rgba(shown.size() * 4, 255);
      for (size_t i = 0; i < shown.size(); ++i) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = shown[i];
      const std::string file = PaintFile(unit, "_wipe.png");
      set.Added(file), written.insert(file);
      if (!WritePngAlpha(file + ".new", rgba, old->w, old->h, why)) return *why = file + " could not be written: " + *why, false;
      files += (files.empty() ? "" : ",") + Quoted(file);
    }
  }
  const std::string recipe = "{\"unit\":" + Quoted(unit) + ",\"scale\":" + Number(model->scale) + ",\"note\":\"points in the model's own units, at rest; sizes in world units: divide by scale\"" + wipe + (paint.sets.empty() ? "" : ",\n\"sets\":" + LineSetsJson(paint, *model, true)) + ",\"layers\":[" + layers + "\n]}\n";
  const std::string to = PaintFile(unit, ".json");
  std::string left;
  if (!set.Add(to, recipe)) return *why = to + " could not be written", false;
  if (!KeepWhole(to, {PaintFile(unit, "_color.png"), PaintFile(unit, "_relief.png"), PaintFile(unit, "_material.png"), PaintFile(unit, "_tint.png"), PaintFile(unit, "_wipe.png")}, &left, why)) return false;
  if (!set.Place(why)) return *why = "the paint could not be written: " + *why, false;
  set.Keep();
  for (const char* name : {"_color.png", "_relief.png", "_material.png", "_tint.png", "_wipe.png"})
    if (const std::string file = PaintFile(unit, name); !written.contains(file) && std::filesystem::exists(std::filesystem::path(file), error)) {
      std::filesystem::rename(std::filesystem::path(file), std::filesystem::path(file + ".before"), error);
      if (error) std::fprintf(stderr, "moho64map: paint: %s is of an earlier save and could not be put aside: %s\n", file.c_str(), error.message().c_str());
    }
  paintSaved_[unit] = PaintOf(unit);
  *json = "{\"saved\":" + Quoted(to) + ",\"pictures\":[" + files + "],\"strokes\":" + std::to_string(paint.strokes.size()) + left + "}";
  return true;
}

bool MapCommands::PaintSpotOn(const render::Ray& ray, float more, PaintSpot* spot) {
  HullPoint h;
  if (!HullUnder(ray, paintOpen_, &h) || h.number < 0) return false;
  render::ModelCache& models = picture_->world()->models;
  const auto surface = models.Surface(h.unit);
  const render::Model* model = models.Unit(h.unit);
  const PaintPoint at{h.number, h.on, h.out, true};
  PaintPoint on;
  float uv[2] = {};
  if (!surface || !NearestOn(*surface, h.on, h.number, &on, uv)) return false;
  spot->unit = h.unit, spot->bone = h.bone, spot->at = h.at, spot->on = h.on;
  spot->u = uv[0] - std::floor(uv[0]), spot->v = uv[1] - std::floor(uv[1]);
  spot->stroke = paintHidden_ ? 0 : StrokeOn(*PaintOf(h.unit), *model, at, more / std::max(model->scale, 1e-6f));
  return true;
}

std::vector<std::vector<render::Vec3>> MapCommands::PaintLines(const std::string& unit, const UnitStroke& stroke) const {
  std::vector<std::vector<render::Vec3>> out;
  const render::World& world = *picture_->world();
  const render::Model* model = picture_->world()->models.Unit(unit);
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == unit; });
  if (f == world.figures.end() || !model->ok) return out;
  for (const std::vector<PaintPoint>& line : PaintOutline(stroke, *model)) {
    out.emplace_back();
    for (const PaintPoint& p : line) {
      render::Vec3 at = p.at * model->scale;
      const size_t bone = static_cast<size_t>(p.bone);
      if (bone < f->pose.size() && bone < model->bones.size()) {
        const render::FrameBone& b = f->pose[bone];
        const render::ModelBone& rest = model->bones[bone];
        at = render::Vec3{b.position[0], b.position[1], b.position[2]} +
             Rotate(render::Quat{b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]}, Rotate(Conjugate(rest.rotation), at - rest.position * model->scale));
      }
      out.back().push_back(f->position + Rotate(Conjugate(Back(*f)), at));
    }
  }
  return out;
}

std::vector<std::vector<render::Vec3>> MapCommands::PaintLinesOf(uint32_t id) const {
  const std::shared_ptr<const UnitPaint> paint = PaintOf(paintOpen_);
  const UnitStroke* s = there_ ? paint->Stroke(id) : nullptr;
  return s ? PaintLines(paintOpen_, *s) : std::vector<std::vector<render::Vec3>>();
}

// [lines] A stroke's own places where the unit stands now, in order (paint_point's `point` is the index plus 1); empty: no such stroke.
std::vector<render::Vec3> MapCommands::PaintPointsOf(uint32_t id) const {
  const std::shared_ptr<const UnitPaint> paint = PaintOf(paintOpen_);
  const UnitStroke* s = there_ ? paint->Stroke(id) : nullptr;
  if (!s || s->points.empty()) return {};
  std::vector<render::Vec3> out;
  const render::World& world = *picture_->world();
  const render::Model* model = picture_->world()->models.Unit(paintOpen_);
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == paintOpen_; });
  if (f == world.figures.end() || !model->ok) return out;
  for (const PaintPoint& p : s->points) {
    render::Vec3 at = p.at * model->scale;
    const size_t bone = static_cast<size_t>(p.bone);
    if (bone < f->pose.size() && bone < model->bones.size()) {
      const render::FrameBone& b = f->pose[bone];
      const render::ModelBone& rest = model->bones[bone];
      at = render::Vec3{b.position[0], b.position[1], b.position[2]} +
           Rotate(render::Quat{b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]}, Rotate(Conjugate(rest.rotation), at - rest.position * model->scale));
    }
    out.push_back(f->position + Rotate(Conjugate(Back(*f)), at));
  }
  return out;
}

bool MapCommands::NewStroke(const JsonValue& v, const std::string& unit, UnitStroke* s, std::string* why) const {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const render::Vec3 box = (model->boundsMax - model->boundsMin) * model->scale;
  const float size = std::max({box.x, box.y, box.z});
  s->kind = Lower(v["kind"].StringOr(""));
  if (s->kind == "line") s->size = size * 0.005f;
  else if (s->kind == "bolts") s->size = size * 0.01f;
  else if (s->kind == "vent") s->size = size * 0.07f, s->height = size * 0.045f;
  else if (s->kind == "brush") s->size = size * 0.05f;
  else if (s->kind == "wear") s->size = size * 0.05f, s->softness = 0.6f, s->depth = 0;
  else if (s->kind == "heat") s->size = size * 0.06f, s->softness = 0.7f, s->depth = 0, s->amount = 0.6f;
  else if (s->kind == "fill") s->size = size * 0.07f, s->height = size * 0.045f, s->depth = 0, s->softness = 0;
  else if (s->kind == "contour") s->size = size * 0.004f, s->raise[0] = size * 0.003f;
  else if (s->kind == "plating") {  // (by the unit's faction: its id's second letter)
    s->size = size * 0.07f, s->height = size * 0.045f, s->depth = 0.5f, s->softness = 0, s->plain = 1;
    s->smallest = size * 0.012f, s->largest = size * 0.035f, s->gap = size * 0.002f, s->raise[0] = size * 0.002f, s->style = unit.size() > 1 && (unit[1] == 'e' || unit[1] == 'E') ? "uef" : "cybran";
  }
  else if (s->kind == "mark") {  // pale worn paint, matt
    s->size = size * 0.1f, s->height = size * 0.03f, s->depth = 0, s->edge = 0, s->roughness = 0.55f, s->metal = 0.05f;
    s->color[0] = 0.78f, s->color[1] = 0.8f, s->color[2] = 0.8f;
  } else return *why = "kind is line, bolts, vent, brush, fill, mark, wear, contour, plating or heat", false;
  if (s->kind == "mark") s->slopeUp = true;
  if (!EditStroke(v, s, why)) return false;
  if (s->kind == "brush" && s->color[0] < 0 && s->army < 0 && s->roughness < 0 && s->metal < 0) return *why = "a brush needs color, army, roughness or metal", false;
  if (s->kind == "mark" && s->color[0] < 0 && s->color2[0] < 0 && s->army != 1) return *why = "a mark needs color, color2 or army on", false;
  if (s->kind == "fill" && s->color[0] < 0 && s->army < 0 && s->roughness < 0 && s->metal < 0 && s->depth == 0 && s->plain == 0) return *why = "a fill needs color, army, roughness, metal, depth or plain", false;
  return true;
}

std::vector<std::vector<render::Vec3>> MapCommands::PaintPreview(const JsonValue& values, const std::vector<std::pair<float, float>>& pixels, float width, float height) const {
  UnitStroke s;
  std::string why;
  if (!there_ || paintOpen_.empty() || pixels.empty() || !NewStroke(values, paintOpen_, &s, &why) || !PaintPath(camera, SnapPixels(camera, pixels, width, height, paintOpen_, static_cast<float>(values["snap"].NumberOr(0))), width, height, paintOpen_, s.kind, &s.points, &why) ||
      !OnFaces(values, *picture_->world()->models.Unit(paintOpen_), picture_->world()->models.Surface(paintOpen_), &s, &why) ||
      !ContourWay(values, *picture_->world()->models.Unit(paintOpen_), picture_->world()->models.Surface(paintOpen_), &s, &why))
    return {};
  SnapToLines(values, paintOpen_, SnapReach(values, camera, height, paintOpen_), &s);  // [lines]
  return PaintLines(paintOpen_, s);
}

bool MapCommands::DoPaint(const std::string& name, const JsonValue& v, bool* over) {
  if (!name.starts_with("paint_")) return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  std::string why, json;
  render::ModelCache& models = picture_->world()->models;
  if (name == "paint_open") {
    if (!ShowUnit(v, &why, &json)) return failed(why);
    paintOpen_ = unitShown_;
    if (!models.Surface(paintOpen_)) return failed("the model of " + paintOpen_ + " cannot be painted on");
    if (!ReadPaint(paintOpen_, &why)) return failed(why);
    return *over = false, true;  // (GoOn: once its textures are there)
  }
  if (name == "paint_show") {
    paintHidden_ = !Yes(v["on"], true);
    return done("{\"shown\":" + YesNo(!paintHidden_) + "}");
  }
  const std::string unit = Lower(v["unit"].StringOr(paintOpen_));
  if (unit.empty() || !Plain(unit, 32, true) || !models.Unit(unit)->ok) return failed("no unit is open: paint_open first");
  if (!ReadPaint(unit, &why)) return failed(why);
  if (name == "paint_list") return done(PaintJson(unit));
  if (name == "paint_save") {
    if (unit != paintOpen_ || !skins_.contains(unit)) return failed(unit + " is not open: paint_open first");
    paintHidden_ = false;
    return *over = false, true;
  }
  if (name == "paint_at") {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
    PaintSpot spot;
    const render::Ray ray = shots_[which].camera.PixelRay(static_cast<float>(v["pixel_x"].number), static_cast<float>(v["pixel_y"].number), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_));
    if (!PaintSpotOn(ray, 0, &spot)) return done("{\"stroke\":0,\"surface\":null}");
    return done("{\"stroke\":" + std::to_string(spot.stroke) + ",\"surface\":{\"unit\":" + Quoted(spot.unit) + ",\"bone\":" + Quoted(spot.bone) + ",\"place\":" + Triple(spot.on) + ",\"sheet\":[" + Number(spot.u) + "," + Number(spot.v) + "]}}");
  }
  const bool again = Yes(v["again"], false), last = !undo_.empty() && undo_.back().command == "unit_paint" && undo_.back().unit == unit;
  const render::Model* model = models.Unit(unit);
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0)), layer = static_cast<uint32_t>(v["layer"].NumberOr(0));
  auto layerOf = [](UnitPaint& p, uint32_t of) { return std::find_if(p.layers.begin(), p.layers.end(), [of](const PaintLayer& l) { return l.id == of; }); };
  if (name == "paint_add") {
    // (again: the stroke this one is in place of was never there)
    UnitPaint p = again && last ? *undo_.back().unitPaintBefore : *PaintOf(unit);
    UnitStroke s;
    if (!NewStroke(v, unit, &s, &why)) return failed(why);
    if (s.kind == "wear" && std::none_of(p.strokes.begin(), p.strokes.end(), [](const UnitStroke& k) { return k.kind == "finish"; })) return failed("a wear brush changes the metal finish's wear: paint_finish first");
    const auto surface = models.Surface(unit);
    const float size = Length(model->boundsMax - model->boundsMin);
    if (!surface) return failed("the model of " + unit + " cannot be painted on");
    const std::string side = Lower(v["from"].StringOr("nearest"));
    constexpr float kStray = 0.006f;  // [lines] of the unit's size: what is farther from where it should lie is said
    size_t farOff = 0, farPlace = 0;
    float farBy = 0;
    const std::vector<std::string> sides = {"nearest", "outside", "front", "back", "left", "right", "above", "below"};
    if (std::find(sides.begin(), sides.end(), side) == sides.end()) return failed("from is nearest, outside, front, back, left, right, above or below");
    if (!v["places"].items.empty()) {
      std::vector<PaintPoint> corners;
      for (const JsonValue& at : v["places"].items) {
        PaintPoint point;
        const render::Vec3 asked{static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number), static_cast<float>(at.items[2].number)};
        if (!PlaceOn(*surface, {static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number), static_cast<float>(at.items[2].number)}, side, &point))
          return failed("nothing of " + unit + " is at " + Number(at.items[0].number) + ", " + Number(at.items[1].number) + ", " + Number(at.items[2].number) + (side == "nearest" || side == "outside" ? "" : " seen from its " + side));
        if (const float off = Length(point.at - asked); (side == "nearest" || side == "outside") && off > size * kStray && ++farOff == 1) farPlace = corners.size() + 1, farBy = off;
        if (const float snap = static_cast<float>(v["snap"].NumberOr(0)); snap > 0 && !corners.empty()) {
          const render::Vec3 way = corners.size() > 1 ? corners.back().at - corners[corners.size() - 2].at : render::Vec3{};
          PaintPoint snapped;
          if (PlaceOn(*surface, Snapped(corners.back(), corners.size() > 1 ? &way : nullptr, point, snap), side, &snapped)) point = snapped;
        }
        corners.push_back(point);
        point.starts = s.points.empty();
        if (s.points.empty() || s.Area()) s.points.push_back(point);
        else JoinPoints(*surface, side, size * 0.01f, 0.6f, point, 8, &s.points);
      }
    } else {
      const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
      const JsonValue& window = v["window"];
      const bool own = window.items.size() == 3;
      std::vector<std::pair<float, float>> pixels;
      for (const JsonValue& at : v["pixels"].items) pixels.emplace_back(static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number));
      if (pixels.empty()) return failed("pixels of the last view_shot, or places on the model, are needed");
      if (!own && (which >= shots_.size() || shotMap_ != ground_.map)) return failed("there is no such picture of this map: view_shot first");
      const float across = own ? static_cast<float>(window.items[0].number) : static_cast<float>(shotWidth_), down = own ? static_cast<float>(window.items[1].number) : static_cast<float>(shotHeight_);
      pixels = SnapPixels(own ? camera : shots_[which].camera, pixels, across, down, unit, static_cast<float>(v["snap"].NumberOr(0)));
      if (!PaintPath(own ? camera : shots_[which].camera, pixels, across, down, unit, s.kind, &s.points, &why)) return failed(why);
    }
    if (!OnFaces(v, *model, surface, &s, &why)) return failed(why);
    if (!ContourWay(v, *model, surface, &s, &why)) return failed(why);
    // [lines] onto the lines there and the guide
    const bool ownView = v["window"].items.size() == 3;
    const render::Camera& view = ownView || shots_.empty() ? camera : shots_[std::min<size_t>(static_cast<size_t>(std::max(v["picture"].NumberOr(1), 1.0)) - 1, shots_.size() - 1)].camera;
    const float tall = !v["places"].items.empty() ? 0.0f : ownView ? static_cast<float>(v["window"].items[1].number) : static_cast<float>(shotHeight_);
    const float reach = SnapReach(v, view, tall, unit);
    const std::string snapped = SnapToLines(v, unit, reach, &s);
    if (s.Area() && s.points.size() > 64) return failed("a " + s.kind + " has 64 corners at most");
    if ((s.kind == "contour" || s.kind == "heat") && s.points.size() < 2) return failed("a " + s.kind + " needs two places at least" + (s.kind == "heat" ? ": the nozzle's, then where the stain ends" : ""));
    std::vector<PaintStray> strays;
    if (!s.Area() && v["inside"].kind != JsonValue::Number && !Yes(v["outline"], false)) {
      if (s.Lined() || s.Brushed()) strays = StraysOf(*surface, s.points, size * kStray);
      const float least = std::max(s.size / std::max(model->scale, 1e-6f) * 0.03f, size * 0.0002f);
      // (a contour run on to the face's edge keeps its own first and last place, so that paint_set can run it anew)
      const PaintPoint first = s.points.front(), last = s.points.back();
      const bool both = s.points.size() >= 2 + ((s.ran & 1) ? 1u : 0u) + ((s.ran & 2) ? 1u : 0u);  // (two own places at least)
      if ((s.ran & 2) && both) s.points.pop_back();
      if ((s.ran & 1) && both) s.points.erase(s.points.begin()), s.points.front().starts = true;
      if (!both) s.ran = 0;
      s.points = Simpler(s.points, least);
      if (s.ran & 2) s.points.push_back(last);
      if (s.ran & 1) s.points.front().starts = false, s.points.insert(s.points.begin(), first);
      for (std::vector<PaintPoint>& m : s.more) m = Simpler(m, least);
    }
    if (p.strokes.size() >= 5000) return failed("a unit has 5000 strokes at most");
    if (layer && layerOf(p, layer) == p.layers.end()) return failed("there is no layer " + std::to_string(layer) + " to paint on; paint_list gives them (the old paint, 0, is locked)");
    if (p.layers.empty()) p.layers.push_back({p.next++, "Layer 1"});
    s.layer = layer ? layer : p.layers.back().id;
    s.id = p.next++;
    p.strokes.push_back(s);
    ChangePaint(unit, std::move(p), again);
    std::string json = StrokeJson(s, *model, false);
    if (!snapped.empty()) json.insert(json.size() - 1, ",\"snapped\":" + Quoted(snapped));  // [lines]
    if (s.kind == "plating") json.insert(json.size() - 1, ",\"plates\":" + std::to_string(PlateCount(s, *model)));
    std::string note = StrayNote(strays, *model, &json);
    if (v["window"].items.size() == 3) note.clear();  // (drawn by hand: seen there)
    if (farOff)
      note = "place " + std::to_string(farPlace) + (farOff > 1 ? " and " + std::to_string(farOff - 1) + " more" : "") + " of those given is " + Number(std::round(farBy * model->scale * 1e4) / 1e4) + " away from the unit's surface, where it was put" + (note.empty() ? "" : "; and ") + note;
    if (s.kind != "mark" && !s.Brushed() && s.kind != "vent" && !s.Area()) {
      if (!note.empty()) json.insert(json.size() - 1, ",\"note\":" + Quoted(note));
    } else {
      bool folds = false;
      const int n = SharedPlaces(*surface, s, *model, &folds);
      if (folds) note += (note.empty() ? "" : "; and ") + std::string("the texture under it is laid twice here, mirrored (the plate's halves share it): it comes out split and reversed; move it to one side of the middle");
      const float onFace = BoxOnFace(*surface, s, *model);
      if (onFace < 0.9f) {
        json.insert(json.size() - 1, ",\"on_face\":" + Number(std::round(onFace * 100) / 100));
        note += (note.empty() ? "" : "; and ") + std::string("only ") + std::to_string(static_cast<int>(std::round(onFace * 100))) +
                " % of it lies on the face it was put on: the rest hangs over its edges and is cut; make it smaller or move it";
      }
      if (n > 0)
        note += (note.empty() ? "" : "; and ") + std::string("its piece of the texture is shared with ") + std::to_string(n) + " other place" + (n > 1 ? "s" : "") +
                " of the unit: it shows there too, maybe mirrored; a plate with texture of its own takes it alone";
      if (!note.empty())
        json.insert(json.size() - 1, (n > 0 ? ",\"shared\":" + std::to_string(n) : std::string()) + (folds ? ",\"folds\":true" : "") + ",\"note\":" + Quoted(note));
    }
    return done(json);
  }
  if (name == "paint_finish" || name == "paint_seams") {
    const std::string kind = name.substr(6);
    UnitPaint p = *PaintOf(unit);
    auto s = std::find_if(p.strokes.begin(), p.strokes.end(), [id](const UnitStroke& k) { return id && k.id == id; });
    if (id && (s == p.strokes.end() || s->kind != kind)) return failed("there is no " + kind + " " + std::to_string(id) + "; paint_list gives them");
    const bool places = !v["places"].items.empty() || !v["pixels"].items.empty();
    if (!id) {
      if (p.strokes.size() >= 5000) return failed("a unit has 5000 strokes at most");
      UnitStroke fresh;
      fresh.kind = kind, fresh.On() = places ? 2 : 0;
      const char of = unit.size() > 1 ? unit[1] : 'e';
      const std::string faction = of == 'r' ? "cybran" : of == 'a' ? "aeon" : of == 's' ? "seraphim" : "uef", own = kind == "seams" ? "Seams" : "Finish";
      if (kind == "seams") SeamsPreset(faction, &fresh.seams);
      else FinishPreset(faction, &fresh.finish);
      auto named = [&](const std::string& what) { return std::find_if(p.layers.begin(), p.layers.end(), [&](const PaintLayer& k) { return k.name == what; }); };
      auto l = named(own);
      if (l == p.layers.end()) {  // over what is only colour, under the first lines
        l = std::find_if(p.layers.begin(), p.layers.end(), [&](const PaintLayer& k) { return std::any_of(p.strokes.begin(), p.strokes.end(), [&](const UnitStroke& q) { return q.layer == k.id && q.kind != "fill" && q.kind != "brush"; }); });
        if (const auto f = named("Finish"); kind == "seams" && f != p.layers.end()) l = f + 1;  // (seams over the finish)
        if (const auto f = named("Seams"); kind == "finish" && f < l) l = f;
        l = p.layers.insert(l, {p.next++, own});
      }
      fresh.layer = l->id, fresh.id = p.next++;
      s = p.strokes.insert(p.strokes.end(), fresh);
    }
    if (!EditStroke(v, &*s, &why)) return failed(why);
    const auto surface = models.Surface(unit);
    if (!surface) return failed("the model of " + unit + " cannot be painted on");
    if (places) {
      s->points.clear(), s->more.clear();
      for (const JsonValue& at : v["places"].items) {
        PaintPoint point;
        if (PlaceOn(*surface, {static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number), static_cast<float>(at.items[2].number)}, "nearest", &point)) s->points.push_back(point);
      }
      const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
      const bool own = v["window"].items.size() == 3;
      std::vector<std::pair<float, float>> pixels;
      for (const JsonValue& at : v["pixels"].items) pixels.emplace_back(static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number));
      if (!pixels.empty() && !own && (which >= shots_.size() || shotMap_ != ground_.map)) return failed("there is no such picture of this map: view_shot first");
      const float across = own ? static_cast<float>(v["window"].items[0].number) : static_cast<float>(shotWidth_), down = own ? static_cast<float>(v["window"].items[1].number) : static_cast<float>(shotHeight_);
      if (!pixels.empty() && !PaintPath(own ? camera : shots_[which].camera, pixels, across, down, unit, "fill", &s->points, &why)) return failed(why);
      if (s->On() == 2 && !OnFaces(v, *model, surface, &*s, &why)) return failed(why);
    }
    if (s->On() && s->points.empty()) return failed("a part or a face needs a place: pixels or places");
    json = StrokeJson(*s, *model, false);
    ChangePaint(unit, std::move(p), again);
    return done(json);
  }
  UnitPaint p = *PaintOf(unit);
  if (name == "paint_set") {
    const auto s = std::find_if(p.strokes.begin(), p.strokes.end(), [id](const UnitStroke& k) { return k.id == id; });
    if (s == p.strokes.end()) return failed("there is no stroke " + std::to_string(id) + "; paint_list gives them");
    const int ran = s->ran;
    if (!EditStroke(v, &*s, &why)) return failed(why);
    s->set = 0;  // [generate] (one's own now)
    if (v["ends"].kind == JsonValue::String) {  // a contour run on anew from its own places
      if (s->kind != "contour") return failed("ends is a contour's");
      if ((ran & 2) && s->points.size() > 2) s->points.pop_back();
      if ((ran & 1) && s->points.size() > 2) s->points.erase(s->points.begin()), s->points.front().starts = true;
      if (!ContourWay(v, *model, models.Surface(unit), &*s, &why)) return failed(why);
    }
    if (layer && layerOf(p, layer) == p.layers.end()) return failed("there is no layer " + std::to_string(layer));
    if (layer) s->layer = layer;
    json = StrokeJson(*s, *model, false);
    ChangePaint(unit, std::move(p), again);
    return done(json);
  }
  if (name == "paint_remove") {
    if (!id && !layer) return failed("id, or layer for all of its strokes, is needed");
    const size_t gone = std::erase_if(p.strokes, [&](const UnitStroke& s) { return id ? s.id == id : s.layer == layer; });
    if (!gone && id) return failed("there is no stroke " + std::to_string(id) + "; paint_list gives them");
    ChangePaint(unit, std::move(p), again);
    return done("{\"removed\":" + std::to_string(gone) + "}");
  }
  // paint_layer
  const std::string title = v["name"].StringOr("");
  const bool add = Yes(v["add"], false);
  if (add && p.layers.size() >= 50) return failed("a unit has 50 layers at most");
  if (add) p.layers.push_back({p.next++, title.empty() ? "Layer " + std::to_string(p.layers.size() + 1) : title});
  auto l = add ? std::prev(p.layers.end()) : layerOf(p, layer);
  if (l == p.layers.end()) return failed(layer ? "there is no layer " + std::to_string(layer) + "; paint_list gives them" : "layer (the old paint, 0, is locked), or add, is needed");
  if (Yes(v["remove"], false)) {
    std::erase_if(p.strokes, [&](const UnitStroke& s) { return s.layer == l->id; });
    p.layers.erase(l);
  } else {
    if (!title.empty()) l->name = title;
    l->show = Yes(v["show"], l->show);
    l->strength = static_cast<float>(v["strength"].NumberOr(l->strength));
    if (v["order"].kind == JsonValue::Number) {
      const PaintLayer moved = *l;
      p.layers.erase(l);
      p.layers.insert(p.layers.begin() + static_cast<ptrdiff_t>(std::min(static_cast<size_t>(v["order"].number) - 1, p.layers.size())), moved);
    }
  }
  ChangePaint(unit, std::move(p), again);
  return done(PaintJson(unit));
}

bool MapCommands::IsMaterial(const std::string& name) {
  if (materials_.empty()) materials_ = picture_->world()->terrain.MaterialNames();
  return std::find(materials_.begin(), materials_.end(), name) != materials_.end();
}

bool MapCommands::EditTexture(const JsonValue& v, render::LayerLook* l, std::string* why) {
  auto colour = [&v](const char* name, float out[3]) {
    for (size_t k = 0; k < v[name].items.size() && k < 3; ++k) out[k] = static_cast<float>(v[name].items[k].number);
    if (NullGiven(v, name)) std::fill(out, out + 3, -1.0f);
  };
  colour("pick", l->pick);
  colour("to", l->to);
  const bool changed = v["to"].items.size() == 3 || v["reach"].kind == JsonValue::Number || v["strength"].kind == JsonValue::Number || v["brightness"].kind == JsonValue::Number;
  if (l->pick[0] < 0 && changed) return *why = "pick is needed: which colour changes (layer_colors lists them)", false;
  if (v["mix"].kind == JsonValue::String) {
    const std::string mix = Lower(v["mix"].text);
    if (mix != "none" && !IsMaterial(mix)) return *why = "there is no material \"" + v["mix"].text + "\" of ours to mix in; material_list gives the names", false;
    l->mix = mix == "none" ? "" : mix;
  }
  if (v["where"].kind == JsonValue::String) {
    const std::string where = Lower(v["where"].text);
    if (where != "patches" && where != "hollows" && where != "tops") return *why = "where is patches, hollows or tops", false;
    l->where = where == "patches" ? "" : where;
  }
  auto take = [&v](const char* name, float* value) { *value = static_cast<float>(v[name].NumberOr(*value)); };
  take("reach", &l->reach);
  take("strength", &l->toStrength);
  take("brightness", &l->toBrightness);
  take("hue", &l->hue);
  take("share", &l->share);
  take("patches", &l->patches);
  take("mix_repeat", &l->mixRepeat);
  return true;
}

std::vector<MapCommands::LayerThere> MapCommands::LayersAt(float x, float z) {
  std::vector<LayerThere> out;
  const render::World& world = *picture_->world();
  const render::MapData& m = world.map;
  render::PaintedMasks masks;
  masks.Begin(m, *ground_.paint);
  if (!masks.Open() || m.width < 1 || m.height < 1) return out;
  const int per = ground_.paint->per, sx = std::clamp(static_cast<int>(x) * per, 0, ground_.paint->width - 1), sz = std::clamp(static_cast<int>(z) * per, 0, ground_.paint->height - 1);
  if (ground_.shown == "ours") masks.Lay(*ground_.paint, {std::max(sx - 2, 0), std::max(sz - 2, 0), std::min(sx + 3, ground_.paint->width - 1), std::min(sz + 3, ground_.paint->height - 1)});
  const int px = std::clamp(static_cast<int>(x / static_cast<float>(m.width) * static_cast<float>(masks.width)), 0, masks.width - 1);
  const int pz = std::clamp(static_cast<int>(z / static_cast<float>(m.height) * static_cast<float>(masks.height)), 0, masks.height - 1);
  const size_t at = (static_cast<size_t>(pz) * static_cast<size_t>(masks.width) + static_cast<size_t>(px)) * 4;
  float share[9] = {1};
  for (size_t i = 1; i < 9; ++i) {  // (each lies over those before it)
    if (m.albedo[i].texture.empty() || (i > 4 && m.shader != "TTerrainXP")) continue;
    share[i] = std::clamp(static_cast<float>(masks.pixels[(i - 1) / 4][at + (i - 1) % 4]) / 255 * 2 - 1, 0.0f, 1.0f);
    for (size_t k = 0; k < i; ++k) share[k] *= 1 - share[i];
  }
  for (int i = 0; i < 9; ++i) {
    if (share[i] < 0.02f) continue;
    LayerThere l{i, share[i], {-1, -1, -1}};
    const float repeat = world.terrain.LayerRepeat(i);
    if (repeat > 0) textures_.At(world.terrain.LayerFile(i), [this](const std::string& path) { return vfs_->ReadFile(path).value_or(std::string()); }, x / repeat, z / repeat, l.color);
    out.push_back(l);
  }
  std::sort(out.begin(), out.end(), [](const LayerThere& a, const LayerThere& b) { return a.share > b.share; });
  return out;
}

bool MapCommands::LayerColours(const JsonValue& v, std::string* why, std::string* json) {
  const render::Terrain& terrain = picture_->world()->terrain;
  const double number = v["layer"].number;
  const std::string file = number == std::floor(number) ? terrain.LayerFile(static_cast<int>(number)) : std::string();
  if (file.empty()) return *why = "the map has no layer " + Number(number), false;
  const auto text = vfs_->ReadFile(file);
  const std::vector<TextureColour> colours = text ? MainColours(*text) : std::vector<TextureColour>();
  if (colours.empty()) return *why = "the texture of layer " + Number(number) + " cannot be read", false;
  std::string out;
  for (const TextureColour& c : colours) out += (out.empty() ? "" : ",") + std::string("{\"color\":") + Triple({c.color[0], c.color[1], c.color[2]}) + ",\"share\":" + Number(c.share) + "}";
  *json = "{\"layer\":" + Number(number) + ",\"material\":" + (terrain.LayerMaterial(static_cast<int>(number)).empty() ? std::string("null") : Quoted(terrain.LayerMaterial(static_cast<int>(number)))) + ",\"colors\":[" + out + "]}";
  return true;
}

bool MapCommands::KeepMaterial(const JsonValue& v, std::string* why, std::string* json) {
  const std::string name = v["name"].text;
  if (name.empty() || name.size() > 40 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) return *why = "name takes small letters, digits and _, at most 40", false;
  if (IsMaterial(name) || name == "own") return *why = name + " is one of ours; take another name", false;
  const std::string file = MaterialFolder() + "/" + name + ".json";
  std::error_code error;
  if (v["layer"].kind != JsonValue::Number) {  // (material_remove: put aside, not deleted)
    if (!FileThere(file)) return *why = "there is no material \"" + name + "\" of your own", false;
    std::filesystem::rename(file, file + ".removed", error);
    if (error) return *why = file + " could not be put aside", false;
    *json = "{\"removed\":" + Quoted(name) + "}";
    return true;
  }
  const double number = v["layer"].number;
  if (number != std::floor(number) || picture_->world()->map.albedo[static_cast<size_t>(number)].texture.empty()) return *why = "the map has no layer " + Number(number), false;
  render::LayerLook look = ground_.layers.layers[static_cast<size_t>(number)];
  if (look.material.empty()) look.material = picture_->world()->terrain.LayerMaterial(static_cast<int>(number));
  if (look.material.empty()) return *why = "layer " + Number(number) + " has the game's own texture; give it one of our materials first (layer_set)", false;
  std::filesystem::create_directories(MaterialFolder(), error);
  {
    std::ofstream out(file + ".new", std::ios::binary);
    out << render::WriteLayerLook(look) << "\n";
    out.close();
    if (!out) return *why = file + " could not be written", false;
  }
  std::filesystem::rename(file + ".new", file, error);
  if (error) return *why = file + " could not be written", false;
  *json = "{\"saved\":" + Quoted(name) + ",\"from\":" + Quoted(look.material) + "}";
  return true;
}

bool MapCommands::ColourProps(const JsonValue& v, std::string* why) {
  std::vector<std::string> names;
  if (v["props"].kind == JsonValue::String) names.push_back(Lower(v["props"].text));
  for (const JsonValue& n : v["props"].items) names.push_back(Lower(n.text));
  const bool own = Yes(v["own"], false);
  const bool given = v["color"].items.size() == 3 || v["strength"].kind == JsonValue::Number || v["brightness"].kind == JsonValue::Number || v["part"].kind == JsonValue::String || NullGiven(v, "color") ||
                     v["also"].items.size() == 3 || NullGiven(v, "also") || v["also_share"].kind == JsonValue::Number;
  if (names.empty() && given) return *why = "props is needed: tree, bush, rock, grass, or names of prop_list", false;
  if (!names.empty() && !given && !own) return *why = "a color, strength, brightness, also or part is needed (or own)", false;
  const std::string part = Lower(v["part"].StringOr(""));
  if (!part.empty() && part != "green" && part != "all") return *why = "part is green or all", false;
  render::PropLooks looks = ground_.propLooks;
  if (own && names.empty()) looks.by.clear();
  for (const std::string& n : names) {
    std::string key = n, kind = n;
    if (n != "tree" && n != "bush" && n != "rock" && n != "grass") {
      const PropKind* k = FindProp(PropsThere(), n);
      if (!k) return *why = "there is no prop \"" + n + "\" (or several end in that name); prop_list gives the names", false;
      key = "/" + k->name, kind = k->kind;
    }
    if (own) {
      looks.by.erase(key);
      continue;
    }
    const auto [it, fresh] = looks.by.try_emplace(key);
    render::PropLook& l = it->second;
    if (fresh) l.all = kind != "tree" && kind != "bush" && kind != "grass";
    for (size_t i = 0; i < v["color"].items.size() && i < 3; ++i) l.color[i] = static_cast<float>(v["color"].items[i].number);
    if (NullGiven(v, "color")) std::fill(std::begin(l.color), std::end(l.color), -1.0f);
    l.strength = static_cast<float>(v["strength"].NumberOr(l.strength));
    l.brightness = static_cast<float>(v["brightness"].NumberOr(l.brightness));
    if (v["also"].items.size() == 3) {  // [texedit]
      for (size_t i = 0; i < 3; ++i) l.also[i] = static_cast<float>(v["also"].items[i].number);
      if (l.alsoShare == 0) l.alsoShare = 0.3f;
    }
    if (NullGiven(v, "also")) std::fill(std::begin(l.also), std::end(l.also), -1.0f);
    l.alsoShare = static_cast<float>(v["also_share"].NumberOr(l.alsoShare));
    if (!part.empty()) l.all = part == "all";
  }
  if (looks.by.size() > 1000) return *why = "1000 coloured props are the most", false;
  if (looks == ground_.propLooks) return true;
  Change change{"prop_color", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, ground_.propLooks, looks};
  ground_.propLooks = looks;
  Remember(std::move(change));
  ShowHeights(false);
  return true;
}

// [ownmap] Maps of our own: their files are the engine's (sim/new_map.h), in <work>/maps; the one that is open is served to all that reads a
// map's file from memory, at one path, so that a new one needs no new search path.

std::vector<std::string> MapCommands::OwnMaps() const {
  std::vector<std::string> names;
  std::error_code no;
  for (auto it = std::filesystem::directory_iterator(OwnFolder(), no); !no && it != std::filesystem::directory_iterator(); it.increment(no)) {
    const std::string name = NameOf(it->path().filename());
    if (FileThere(OwnFolder() + "/" + name + "/" + name + ".scmap")) names.push_back(name);
  }
  return names;
}

void MapCommands::ServeOwn() {
  if (!ground_.own) return;
  std::string file, why;
  const bool written = ground_.own->Write(&file, &why);
  const std::unique_lock<std::shared_mutex> files(render::FilesLock());  // [landmaker]
  if (written) vfs_->SetMemoryFile(kOwnMap, std::move(file)), served_ = ground_.own;
}

bool MapCommands::ReadOwn(const std::string& name, std::string* why) {
  moho::NewMap map;
  auto file = std::make_shared<moho::ScmapFile>();
  if (!moho::ReadMap(OwnFolder(), name, &map, file.get(), why)) return false;
  ground_.map = name;
  ground_.path = kOwnMap;
  if (FileThere(OwnFolder() + "/" + name + "/takumi/props.bin")) file->props.clear();  // (they are in it, and stand as the tool's)
  ground_.stage = std::make_shared<Stage>(Stage::From(map));
  ground_.own = std::move(file);
  return true;
}

bool MapCommands::MakeMap(const JsonValue& v, std::string* why) {
  const std::string name = v["name"].text, low = Lower(name);
  if (!Plain(name, 40, true) || name.find('-') != std::string::npos) return *why = "name may hold letters, digits and _ only, 40 at most", false;
  std::vector<std::string> taken = OwnMaps();
  for (const std::string& path : maps_) taken.push_back(NameOf(path));
  for (const std::string& t : taken)
    if (Lower(t) == low) return *why = "there is a map " + name + " already: take another name", false;
  const int size = static_cast<int>(v["size"].NumberOr(512));
  if (size != 256 && size != 512 && size != 1024 && size != 2048) return *why = "size is 256, 512, 1024 or 2048", false;
  moho::ScmapFile file;
  std::vector<std::string> materials;
  if (!NewGround(Lower(v["ground"].StringOr("grass")), size, static_cast<float>(v["height"].NumberOr(20)), static_cast<float>(v["water"].NumberOr(-1)), &file, &materials)) {
    std::string kinds;
    for (const std::string& k : GroundKinds()) kinds += (kinds.empty() ? "" : ", ") + k;
    return *why = "ground is one of " + kinds, false;
  }
  Stage stage = NewStage(static_cast<int>(v["players"].NumberOr(2)), static_cast<float>(file.width), static_cast<float>(file.height));
  stage.title = v["title"].StringOr(name);
  stage.description = v["description"].StringOr("");
  std::error_code no;
  std::filesystem::create_directories(OwnFolder(), no);
  if (!moho::WriteMap(OwnFolder(), stage.Map(name), file, why)) return false;
  // our materials for its layers, where they are there (they can be changed as any)
  render::LayerLooks looks;
  bool any = false;
  JsonValue listed;  // (no world yet that could say, when this is the first map)
  std::string none;
  render::ReadJson(vfs_->ReadFile(std::string(render::kRemasteredTerrain) + "/remap.json").value_or("{}"), &listed, &none);
  for (size_t i = 0; i < materials.size(); ++i)
    if (!materials[i].empty() && listed["materials"][materials[i]].kind == JsonValue::Object) looks.layers[i].material = materials[i], any = true;
  return !any || WriteWhole(OwnFolder() + "/" + name + "/overlay/materials.json", render::WriteLayerLooks(looks, ""), why);
}

bool MapCommands::SaveOwn(std::string* why) {
  render::World& world = *picture_->world();
  moho::ScmapFile file = *ground_.own;
  file.heights = ground_.sculpture->Heights(ground_.sculpture->All(), true);
  PictureHeights(&file);
  if (!ground_.paint->Empty()) {
    render::PaintedMasks masks;
    masks.Begin(world.map, *ground_.paint);
    masks.Lay(*ground_.paint, ground_.paint->All());
    file.maskLow = masks.Dds(false), file.maskHigh = masks.Dds(true);
  }
  // the game's own props and the player's really stand there in the game; ours, and what stands outside the map, are for the eye (the overlay's)
  const std::string shown = ground_.shown;
  ground_.shown = "ours";
  ShowHeights(false);  // (they stand on our ground)
  render::OverlayProps eye = *ground_.props;
  eye.placed.clear();
  for (const render::OverlayProp& p : ground_.props->placed) {
    const std::string& blueprint = ground_.props->kinds[p.kind];
    const render::Mat4* m = world.OverlayPropPlace(p.number);
    const bool inside = p.x >= 0 && p.z >= 0 && p.x <= static_cast<float>(file.width) && p.z <= static_cast<float>(file.height);
    if (!m || !inside || !(blueprint.starts_with("/env/") || blueprint.starts_with(render::kOwnProps))) {
      eye.placed.push_back(p);
      continue;
    }
    moho::ScmapFile::Prop out;
    out.blueprint = blueprint;
    if (blueprint.starts_with(render::kOwnProps)) out.blueprint = "/maps/" + ground_.map + "/env/takumi_props/" + blueprint.substr(sizeof render::kOwnProps - 1);  // [rocks] (the map's copy)
    for (int k = 0; k < 3; ++k) {
      const float length = std::max(1e-6f, std::sqrt(m->m[0][k] * m->m[0][k] + m->m[1][k] * m->m[1][k] + m->m[2][k] * m->m[2][k]));
      for (int row = 0; row < 3; ++row) out.axes[static_cast<size_t>(k * 3 + row)] = m->m[row][k] / length;
      out.scale[static_cast<size_t>(k)] = p.size;
      out.position[static_cast<size_t>(k)] = m->m[k][3];
    }
    file.props.push_back(std::move(out));
  }
  ground_.shown = shown;
  ShowHeights(false);
  // [wholesave] The copies of one's own props and the overlay's files are written beside the old ones and put in their places once all are
  // there; then the map's own (moho::WriteMap: also each beside its old one first). Where that fails, ours go back as `files` goes.
  std::vector<std::pair<std::string, std::string>> ours;
  if (!OwnPropFiles(OwnFolder() + "/" + ground_.map + "/env/takumi_props", &ours, why)) return false;
  std::string more = ground_.planet == render::PlanetLight() ? "" : ",\n  \"planet\": " + render::WritePlanetLight(ground_.planet);
  if (!ground_.propLooks.by.empty()) more += ",\n  \"props\": " + render::WritePropLooks(ground_.propLooks);
  ours.emplace_back(OverlayFile(), render::WriteLayerLooks(ground_.layers, more));
  ours.emplace_back(OverlayFile("props.bin"), eye.Write(file.width, file.height));
  ours.emplace_back(OwnFolder() + "/" + ground_.map + "/takumi/props.bin", ground_.props->Write(file.width, file.height));
  SaveSet files;
  for (const auto& [to, bytes] : ours)
    if (!files.Add(to, bytes)) return *why = to + " could not be written", false;
  if (!files.Place(why)) return *why = "the map could not be written: " + *why, false;
  if (!moho::WriteMap(OwnFolder(), ground_.stage->Map(ground_.map), file, why)) return files.Undo(why), false;
  files.Keep();
  return true;
}

const UnitSeat& MapCommands::SeatOf(const std::string& unit) {
  const auto at = seats_.find(unit);
  return at != seats_.end() ? at->second : seats_[unit] = ReadSeat(*vfs_, picture_->world()->models.UnitBlueprintPath(unit));
}

void MapCommands::Seat(const Stage& s, const std::string& unit, float* x, float* z) {
  const UnitSeat& seat = SeatOf(unit);
  if (!seat.structure) return;
  if (seat.extractor || seat.hydrocarbon) {
    const Stage::Point* best = nullptr;
    float away = 4;
    for (const Stage::Point& p : s.points)
      if (p.kind == (seat.extractor ? "mass" : "hydrocarbon") && std::hypot(p.x - *x, p.z - *z) < away) away = std::hypot(p.x - *x, p.z - *z), best = &p;
    if (best) return void((*x = best->x, *z = best->z));
  }
  auto grid = [](float at, float size) { return static_cast<int>(size) % 2 ? std::floor(at) + 0.5f : std::round(at); };
  *x = grid(*x, seat.sizeX), *z = grid(*z, seat.sizeZ);
}

void MapCommands::ShowStage() {
  render::World& world = *picture_->world();
  world.standing.clear();
  if (!ground_.stage) return;
  // (one colour a player, then the two civilian armies')
  static const uint32_t players[16] = {0x436eee, 0xe80a0a, 0xfafa00, 0x2e8b57, 0xff873e, 0x9161ff, 0xffffff, 0xff88ff, 0x616d7e, 0x131cd3, 0x5f01a7, 0xff32ff, 0xffbf80, 0xb76518, 0x901427, 0x40bf40};
  for (const Stage::Unit& u : ground_.stage->units) {
    render::World::Figure f;
    f.unit = u.is.blueprint;
    f.wreck = u.is.wreck;
    f.heading = u.is.turn;
    const UnitSeat& seat = SeatOf(f.unit);
    const float ground = picture_->TerrainHeight(u.is.at.x, u.is.at.z);
    f.position = {u.is.at.x, seat.seabed || f.wreck ? ground : std::max(ground, picture_->GroundHeight(u.is.at.x, u.is.at.z) - seat.under), u.is.at.z};
    const uint32_t c = u.is.army > 0 ? players[(u.is.army - 1) % 16] : u.is.army == moho::NewMap::kHostile ? 0xa01010 : 0xb0b0a0;
    f.color = {static_cast<float>(c >> 16 & 255) / 255, static_cast<float>(c >> 8 & 255) / 255, static_cast<float>(c & 255) / 255};
    world.standing.push_back(std::move(f));
  }
}

void MapCommands::MarkPoints(bool show) {
  render::World& world = *picture_->world();
  world.photoLines.clear();
  world.photoDecals.clear();
  if (!show || !ground_.stage) return;
  auto over = [&](float x, float z) { return render::Vec3{x, picture_->GroundHeight(x, z) + 0.3f, z}; };
  auto line = [&](float ax, float az, float bx, float bz, uint32_t color, float width) {  // (along the ground)
    const int pieces = std::clamp(static_cast<int>(std::hypot(bx - ax, bz - az) / 4), 1, 400);
    render::Vec3 before = over(ax, az);
    for (int i = 1; i <= pieces; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(pieces);
      const render::Vec3 now = over(ax + (bx - ax) * t, az + (bz - az) * t);
      world.photoLines.push_back({before, now, color, width});
      before = now;
    }
  };
  for (const Stage::Point& p : ground_.stage->points) {
    const bool mass = p.kind == "mass", hydro = p.kind == "hydrocarbon", start = p.kind == "start";
    uint32_t color = mass ? 0xff50ff50u : hydro ? 0xffffb030u : 0xffffffffu;
    if (mass) world.photoDecals.push_back({"/env/common/splats/mass_marker.dds", p.x, p.z, 2, 2});
    if (hydro) world.photoDecals.push_back({"/env/common/splats/hydrocarbon_marker.dds", p.x, p.z, 6, 6});
    for (const moho::AiMarkerType& t : moho::AiMarkerTypes())
      if (p.kind == t.type) color = static_cast<uint32_t>(std::strtoul(t.color, nullptr, 16));
    const float radius = start ? 8.0f : mass ? 1.5f : hydro ? 4.0f : IsPath(p.kind) ? 2.0f : 5.0f;
    const int sides = start || mass || hydro ? 24 : 4;  // (AI markers: diamonds)
    for (int i = 0; i < sides; ++i) {
      const float a = static_cast<float>(i) * 6.2831853f / static_cast<float>(sides), b = static_cast<float>(i + 1) * 6.2831853f / static_cast<float>(sides);
      line(p.x + std::sin(a) * radius, p.z + std::cos(a) * radius, p.x + std::sin(b) * radius, p.z + std::cos(b) * radius, color, start ? 4.0f : 3.0f);
    }
  }
  for (const auto& link : ground_.stage->links) {
    const Stage::Point *a = ground_.stage->FindPoint(link.first), *b = ground_.stage->FindPoint(link.second);
    const bool bad = check_ && std::find(check_->badLinks.begin(), check_->badLinks.end(), link) != check_->badLinks.end();
    if (a && b) line(a->x, a->z, b->x, b->z, bad ? 0xffff3020u : 0xffc0e0ffu, 2);
  }
  for (const moho::NewMap::Area& a : ground_.stage->areas) {  // [areas]
    const float x[5] = {a.x0, a.x1, a.x1, a.x0, a.x0}, z[5] = {a.z0, a.z0, a.z1, a.z1, a.z0};
    for (int i = 0; i < 4; ++i) line(x[i], z[i], x[i + 1], z[i + 1], 0xff40d8ffu, 3);
  }
  for (const moho::NewMap::Place& p : ground_.stage->places) {
    line(p.at.x - 3, p.at.z - 3, p.at.x + 3, p.at.z + 3, 0xffff70d0u, 4);
    line(p.at.x - 3, p.at.z + 3, p.at.x + 3, p.at.z - 3, 0xffff70d0u, 4);
  }
}

uint32_t MapCommands::StandUnder(const render::Ray& ray) {
  render::World& world = *picture_->world();
  if (world.standing.empty() || world.standingHidden || !ground_.stage) return 0;
  render::Vec3 at;
  float far = 20000;
  Under(ray, true, &at, &far);
  const int which = world.StandingAt(ray, far);
  return which < 0 ? 0 : ground_.stage->units[static_cast<size_t>(which)].number;
}

bool MapCommands::StandBox(uint32_t number, render::Vec3 corners[8]) {
  if (!there_ || !ground_.stage) return false;
  const Stage::Unit* u = ground_.stage->FindUnit(number);
  return u && picture_->world()->StandingBox(static_cast<size_t>(u - ground_.stage->units.data()), corners);
}

bool MapCommands::TakeCheck() {
  if (!checking_.valid()) return false;
  if (checking_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return true;
  auto made = std::make_shared<Checked>();
  made->found = checking_.get();
  for (const int i : made->found.badLinks)
    if (i >= 0 && static_cast<size_t>(i) < checkLinks_.size()) made->badLinks.push_back(checkLinks_[static_cast<size_t>(i)]);
  made->number = checkOf_;
  if (checkMap_ == ground_.map) check_ = std::move(made);
  return false;
}

// What is checked is the ground the game walks on: on a map of ours with what was sculpted, on another its file's.
std::shared_ptr<const MapCommands::Checked> MapCommands::CheckNow() {
  if (check_ && checkMap_ != ground_.map) check_ = nullptr;  // (another map's)
  if (!there_ || TakeCheck() || checkOf_ == changed_) return check_;
  if (begun_ && queue_.front().name != "map_check" && queue_.front().name != "point_fill") return check_;
  checkOf_ = changed_;
  checkMap_ = ground_.map;
  checkLinks_ = ground_.stage->links;
  std::string data;
  std::vector<uint16_t> heights;
  if (ground_.own) heights = ground_.sculpture->Heights(ground_.sculpture->All(), true);
  else data = vfs_->ReadFile(ground_.path).value_or("");
  checking_ = std::async(std::launch::async, [own = ground_.own, heights = std::move(heights), data = std::move(data), stage = ground_.stage]() mutable {
    std::string why;
    if (own) {
      moho::ScmapFile file = *own;
      file.heights = std::move(heights);
      if (!file.Write(&data, &why)) return moho::MapCheck();
    }
    moho::TerrainMap ground;
    if (!ground.Load(data, &why)) return moho::MapCheck();
    bool blocking[256] = {};
    blocking[9] = blocking[230] = true;
    return moho::CheckMap(ground, blocking, stage->Map(""));
  });
  return check_;
}

std::string MapCommands::StandJson(const Stage::Unit& u) const {
  return "{\"number\":" + std::to_string(u.number) + ",\"unit\":" + Quoted(u.is.blueprint) + ",\"x\":" + Number(u.is.at.x) + ",\"z\":" + Number(u.is.at.z) + ",\"heading\":" +
         Number(std::round(std::remainder(u.is.turn / kDegree, 360.0f) * 10) / 10) + ",\"army\":" + Quoted(u.is.army > 0 ? std::to_string(u.is.army) : u.is.army ? "hostile" : "neutral") + ",\"wreck\":" + YesNo(u.is.wreck) + "}";
}
static std::string PointJson(const Stage& s, const Stage::Point& p) {
  std::string more, links;
  if (p.kind == "start") {
    int player = 1;
    for (const Stage::Point& q : s.points) {
      if (&q == &p) break;
      player += q.kind == "start";
    }
    more = ",\"player\":" + std::to_string(player);
  }
  for (const auto& [a, b] : s.links)
    if (a == p.number || b == p.number) links += (links.empty() ? "" : ",") + std::to_string(a == p.number ? b : a);
  return "{\"number\":" + std::to_string(p.number) + ",\"kind\":" + Quoted(p.kind) + ",\"x\":" + Number(p.x) + ",\"z\":" + Number(p.z) + more + (links.empty() ? "" : ",\"links\":[" + links + "]") + "}";
}

bool MapCommands::Places(const JsonValue& v, std::vector<Spot>* places, std::string* why) const {
  std::vector<std::pair<float, float>> points;
  if (v["points"].items.empty() && v["pixels"].items.empty()) {
    if (v["x"].kind != JsonValue::Number || v["z"].kind != JsonValue::Number) return *why = "points, pixels, or x and z are needed", false;
    points.emplace_back(static_cast<float>(v["x"].number), static_cast<float>(v["z"].number));
  } else if (!PathFrom(v, &points, why)) {
    return false;
  }
  for (const auto& [x, z] : points) places->push_back({x, z, static_cast<float>(v["heading"].NumberOr(0)) * kDegree});
  return true;
}

void MapCommands::ChangeStage(const std::string& command, Stage stage, uint32_t of, bool again) {
  const std::string& by = queue_.front().by;
  Change change{command, ground_.layers, ground_.layers, {}, {}, {}, {}};
  change.stageBefore = ground_.stage;
  if (again && !undo_.empty() && undo_.back().command == command && undo_.back().stageOf == of && undo_.back().by == by) {
    change.stageBefore = undo_.back().stageBefore;
    DropLast();
  }
  ground_.stage = std::make_shared<Stage>(std::move(stage));
  change.stageAfter = ground_.stage;
  change.stageOf = of;
  change.by = by;
  Remember(std::move(change));
  ++changed_;
  ShowStage();
}

// [areas] A name the map's files can hold beside those it gives its own markers.
static bool ScriptName(const std::string& name, bool spot, std::string* why) {
  if (name.find('-') != std::string::npos || !Plain(name, 40, true)) return *why = "a name is 1 to 40 letters, digits and _", false;
  const std::string low = Lower(name);
  for (const char* device : {"con", "prn", "aux", "nul"})
    if (low == device) return *why = "\"" + name + "\" is a name Windows keeps for itself", false;
  if (low.size() == 4 && (low.starts_with("com") || low.starts_with("lpt"))) return *why = "\"" + name + "\" is a name Windows keeps for itself", false;
  if (!spot) return true;
  const std::string letters = low.substr(0, low.find_last_not_of("0123456789") + 1);
  bool ours = low.starts_with("army_");
  for (const moho::AiMarkerType& t : moho::AiMarkerTypes()) ours |= letters.size() < low.size() && letters == Lower(t.name);
  return !ours || (*why = "\"" + name + "\" is one of the names the start places and AI markers get", false);
}

bool MapCommands::DoAreas(const std::string& name, const JsonValue& v) {
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  auto areaJson = [](const moho::NewMap::Area& a) {
    return "{\"name\":" + Quoted(a.name) + ",\"from\":[" + Number(a.x0) + "," + Number(a.z0) + "],\"to\":[" + Number(a.x1) + "," + Number(a.z1) + "]}";
  };
  auto spotJson = [](const moho::NewMap::Place& p) { return "{\"name\":" + Quoted(p.name) + ",\"x\":" + Number(p.at.x) + ",\"z\":" + Number(p.at.z) + "}"; };
  if (!ground_.own) return failed("only a map of our own (map_new) has areas and spots here");
  Stage s = *ground_.stage;
  std::string why, areas, spots;
  if (name == "area_list") {
    for (const moho::NewMap::Area& a : s.areas) areas += (areas.empty() ? "" : ",") + areaJson(a);
    for (const moho::NewMap::Place& p : s.places) spots += (spots.empty() ? "" : ",") + spotJson(p);
    return done("{\"areas\":[" + areas + "],\"spots\":[" + spots + "]}");
  }
  const bool spot = name.starts_with("spot_");
  const std::string called = v["name"].text, newName = v["rename"].StringOr(called);
  const auto area = std::find_if(s.areas.begin(), s.areas.end(), [&](const auto& a) { return a.name == called; });
  const auto place = std::find_if(s.places.begin(), s.places.end(), [&](const auto& p) { return p.name == called; });
  const bool there = spot ? place != s.places.end() : area != s.areas.end();
  if (name.ends_with("_remove")) {
    if (!there) return failed(std::string("there is no ") + (spot ? "spot" : "area") + " \"" + called + "\"; area_list gives them");
    if (spot) s.places.erase(place);
    else s.areas.erase(area);
    ChangeStage(name, std::move(s));
    return done("{\"removed\":1}");
  }
  // (a name there already may stay as it is)
  if ((!there || newName != called) && !ScriptName(newName, spot, &why)) return failed(why);
  const bool taken = spot ? std::any_of(s.places.begin(), s.places.end(), [&](const auto& p) { return p.name == newName; })
                          : std::any_of(s.areas.begin(), s.areas.end(), [&](const auto& a) { return a.name == newName; });
  if (newName != called && taken) return failed("\"" + newName + "\" is there already");
  if ((spot ? s.places.size() : s.areas.size()) >= 500 && !there) return failed("a map has 500 of them at most here");
  const bool given = !v["points"].items.empty() || !v["pixels"].items.empty() || v["x"].kind == JsonValue::Number || v["z"].kind == JsonValue::Number;
  std::vector<Spot> at;
  if ((given || !there) && !Places(v, &at, &why)) return failed(there || spot ? why : "a new area needs points (or pixels): two opposite corners");
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  for (const Spot& p : at)
    if (p.x < 0 || p.z < 0 || p.x > w || p.z > h) return failed("a place lies off the map, which is " + Number(w) + " x " + Number(h));
  const uint32_t of = static_cast<uint32_t>(std::hash<std::string>()(newName)) | 1;  // (its number in undo)
  std::string out;
  if (spot) {
    if (at.size() > 1) return failed("a spot is one place");
    moho::NewMap::Place& p = there ? *place : s.places.emplace_back();
    p.name = newName;
    if (!at.empty()) p.at = {at[0].x, at[0].z};
    out = spotJson(p);
  } else {
    moho::NewMap::Area& a = there ? *area : s.areas.emplace_back();
    a.name = newName;
    if (!at.empty()) {
      const auto [x0, x1] = std::minmax_element(at.begin(), at.end(), [](const Spot& p, const Spot& q) { return p.x < q.x; });
      const auto [z0, z1] = std::minmax_element(at.begin(), at.end(), [](const Spot& p, const Spot& q) { return p.z < q.z; });
      a.x0 = std::round(x0->x), a.z0 = std::round(z0->z), a.x1 = std::round(x1->x), a.z1 = std::round(z1->z);  // (whole cells)
      if (a.x1 - a.x0 < 1 || a.z1 - a.z0 < 1) return failed("the area is empty: two opposite corners are needed");
    }
    out = areaJson(a);
  }
  ChangeStage(name, std::move(s), of, Yes(v["again"], false));
  return done(out);
}

bool MapCommands::DoStage(const std::string& name, const JsonValue& v) {
  const bool point = name.starts_with("point_"), stand = name.starts_with("stand_");
  if (!point && !stand && name != "map_set") return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  std::string why, out;
  const std::shared_ptr<const Stage> was = ground_.stage;
  const Stage& now = *was;
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  const uint32_t number = static_cast<uint32_t>(v["number"].NumberOr(0));
  if (name == "point_list") {
    const std::string wanted = Lower(v["kind"].StringOr(""));
    for (const Stage::Point& p : now.points)
      if (wanted.empty() || Lower(p.kind) == wanted) out += (out.empty() ? "" : ",") + PointJson(now, p);
    std::string kinds = "\"start\",\"mass\",\"hydrocarbon\"";
    for (const moho::AiMarkerType& t : moho::AiMarkerTypes()) kinds += "," + Quoted(t.type);
    return done("{\"locked\":" + std::string(YesNo(now.locked)) + ",\"points\":[" + out + "],\"kinds\":[" + kinds + "]}");
  }
  if (name == "stand_list") {
    const std::string wanted = Lower(v["search"].StringOr(""));
    int n = 0;
    for (const Stage::Unit& u : now.units)
      if (const std::string json = StandJson(u); json.find(wanted) != std::string::npos) out += (n++ ? "," : "") + json;
    return done("{\"count\":" + std::to_string(n) + ",\"units\":[" + out + "]}");
  }
  if (name == "stand_at") {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
    const Stage::Unit* u = now.FindUnit(StandUnder(shots_[which].camera.PixelRay(static_cast<float>(v["pixel_x"].number), static_cast<float>(v["pixel_y"].number), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_))));
    return done(u ? StandJson(*u) : "{\"number\":0}");
  }
  if (!ground_.own) return failed("only on a map of our own (map_new): the game's maps keep what stands on them");
  Stage s = now;
  const bool again = Yes(v["again"], false);
  auto army = [&](int* to) {
    const std::string text = Lower(v["army"].StringOr(""));
    const int player = std::atoi(text.c_str());
    if (text.empty()) return true;
    if (text == "neutral") return *to = moho::NewMap::kNeutral, true;
    if (text == "hostile") return *to = moho::NewMap::kHostile, true;
    if (text == std::to_string(player) && player >= 1 && player <= s.Players()) return *to = player, true;
    return why = "army is neutral, hostile or a player's number, 1 to " + std::to_string(s.Players()), false;
  };
  // (start places and resources stand in the middle of a cell)
  auto onGrid = [&](const std::string& kind, float* x, float* z) {
    if (kind == "start" || kind == "mass" || kind == "hydrocarbon") *x = std::min(std::floor(*x), w - 1) + 0.5f, *z = std::min(std::floor(*z), h - 1) + 0.5f;
  };

  if (name == "point_fill") return Lower(v["what"].text) == "mass" || Lower(v["what"].text) == "markers" ? false : failed("what is mass or markers");  // (GoOn, once the ground is looked over)
  if (name == "map_set") {
    s.title = v["title"].StringOr(s.title);
    s.description = v["description"].StringOr(s.description);
    out = "{\"title\":" + Quoted(s.title) + ",\"description\":" + Quoted(s.description) + "}";
    if (s.title != now.title || s.description != now.description) ChangeStage(name, std::move(s));
    if (v["water"].kind == JsonValue::Number) {
      const float water = v["water"].number > 0 ? static_cast<float>(v["water"].number) : -1;
      auto file = std::make_shared<moho::ScmapFile>(*ground_.own);
      if (file->hasWater == (water > 0) && (water < 0 || file->waterElevation == water)) return done(Info());
      SetWater(file.get(), water);
      PictureHeights(file.get());
      Change change{name, ground_.layers, ground_.layers, {}, {}, {}, {}};
      change.ownBefore = ground_.own, change.ownAfter = file;
      before_ = ground_;
      ground_.own = file;
      ground_.shown = "ours";
      bool opening = false;
      if (!ShowGround(&opening)) {
        ground_ = before_;
        ServeOwn();
        return failed("the map could not be opened again");
      }
      Remember(std::move(change));
      ++changed_;
      return false;
    }
    return done(out);
  }
  if (name == "point_add" || name == "stand_add") {
    std::vector<Spot> places;
    if (!Places(v, &places, &why)) return failed(why);
    const std::string mirror = Lower(v["mirror"].StringOr("none"));
    const std::string kind = point ? PointKind(v["kind"].text) : "", id = stand ? Lower(v["unit"].text) : "";
    if (point && kind.empty()) return failed("there is no kind \"" + v["kind"].text + "\"; point_list gives them");
    if (stand && (!Plain(id, 32, true) || !vfs_->GetFileInfo(picture_->world()->models.UnitBlueprintPath(id)))) return failed("there is no unit \"" + v["unit"].text + "\"; unit_list gives them");
    const bool joined = point && Yes(v["link"], false);
    const uint32_t fromNumber = point ? static_cast<uint32_t>(v["from"].NumberOr(0)) : 0;
    if ((joined || fromNumber) && !IsPath(kind)) return failed("only path nodes are linked");
    const Stage::Point* from = now.FindPoint(fromNumber);
    if (fromNumber && (!from || from->kind != kind)) return failed("from is no " + kind);
    moho::NewMap::Unit unit;
    unit.blueprint = id;
    unit.wreck = Yes(v["wreck"], false);
    if (stand && !army(&unit.army)) return failed(why);
    if (unit.wreck) unit.army = moho::NewMap::kNeutral;
    // whose a twin is: the player's who starts nearest to where its own player's twin would
    auto twinArmy = [&](const std::string& way) {
      if (unit.army <= 0) return unit.army;
      std::vector<const Stage::Point*> starts;
      for (const Stage::Point& p : s.points)
        if (p.kind == "start") starts.push_back(&p);
      const Stage::Point& own = *starts[static_cast<size_t>(unit.army - 1)];
      std::vector<Spot> at;
      Twins(way, w, h, {own.x, own.z, 0}, &at);
      if (at.empty()) return unit.army;
      auto away = [&](const Stage::Point* p) { return std::hypot(p->x - at[0].x, p->z - at[0].z); };
      return static_cast<int>(std::min_element(starts.begin(), starts.end(), [&](const auto* a, const auto* b) { return away(a) < away(b); }) - starts.begin()) + 1;
    };
    std::vector<std::string> ways = {""};
    if (mirror == "four") ways = {"", "left_right", "top_bottom", "turn"};
    else if (mirror != "none") ways.push_back(mirror);
    std::vector<Spot> seen;  // (a twin on the middle line is the place itself)
    for (const std::string& way : ways) {
      uint32_t last = 0;
      bool first = true;
      for (const Spot& place : places) {
        std::vector<Spot> twins = {place};
        if (!way.empty() && !Twins(way, w, h, place, &twins)) return failed("mirror is none, turn, left_right, top_bottom or four");
        if (twins.empty()) continue;
        Spot t = twins[0];
        if (t.x < 0 || t.z < 0 || t.x > w || t.z > h) return failed("a place lies off the map, which is " + Number(w) + " x " + Number(h));
        if (!way.empty() && std::any_of(seen.begin(), seen.end(), [&](const Spot& k) { return std::hypot(k.x - t.x, k.z - t.z) < 1; })) continue;
        seen.push_back(t);
        if (point) {
          onGrid(kind, &t.x, &t.z);
          s.points.push_back({s.next, kind, t.x, t.z});
          if (joined && last) s.links.emplace_back(last, s.next);
          if (from && first) {
            std::vector<Spot> at = {{from->x, from->z, 0}};
            if (!way.empty()) Twins(way, w, h, {from->x, from->z, 0}, &at);
            for (const Stage::Point& p : now.points)
              if (p.kind == kind && !at.empty() && std::hypot(p.x - at[0].x, p.z - at[0].z) < 1 && (!way.empty() || p.number == fromNumber)) {
                s.links.emplace_back(p.number, s.next);
                break;
              }
          }
          first = false;
          last = s.next;
        } else {
          Seat(s, id, &t.x, &t.z);
          moho::NewMap::Unit one = unit;
          one.at = {std::clamp(t.x, 0.0f, w), std::clamp(t.z, 0.0f, h)};
          one.turn = t.heading;
          if (!way.empty()) one.army = twinArmy(way);
          s.units.push_back({s.next, one});
        }
        out += (out.empty() ? "" : ",") + std::to_string(s.next++);
      }
    }
    if (s.Players() > 16) return failed("a map has 16 start places at most");
    if (s.units.size() > 5000) return failed("a map has 5000 units at most");
    if (s.points.size() > 5000) return failed("a map has 5000 points at most");
    ChangeStage(name, std::move(s));
    return done("{\"numbers\":[" + out + "]}");
  }
  if (name == "point_link") {
    const uint32_t a = static_cast<uint32_t>(v["from"].number), b = static_cast<uint32_t>(v["to"].number);
    const Stage::Point *p = now.FindPoint(a), *q = now.FindPoint(b);
    if (!p || !q || p == q || p->kind != q->kind || !IsPath(p->kind)) return failed("a link joins two path nodes of one kind");
    const bool off = Yes(v["off"], false);
    auto same = [&](const std::pair<uint32_t, uint32_t>& l) { return (l.first == a && l.second == b) || (l.first == b && l.second == a); };
    const bool there = std::any_of(s.links.begin(), s.links.end(), same);
    if (off) std::erase_if(s.links, same);
    else if (!there) s.links.emplace_back(a, b);
    if (there == off) ChangeStage(name, std::move(s));
    return done("{\"linked\":" + std::string(YesNo(!off)) + "}");
  }
  if (name == "point_set") {
    auto p = std::find_if(s.points.begin(), s.points.end(), [&](const Stage::Point& q) { return q.number == number; });
    if (p == s.points.end()) return failed("there is no point " + std::to_string(number));
    p->x = std::min(static_cast<float>(v["x"].NumberOr(p->x)), w), p->z = std::min(static_cast<float>(v["z"].NumberOr(p->z)), h);
    onGrid(p->kind, &p->x, &p->z);
    out = PointJson(s, *p);
    ChangeStage(name, std::move(s), number, again);
    return done(out);
  }
  if (name == "stand_set") {
    auto u = std::find_if(s.units.begin(), s.units.end(), [&](const Stage::Unit& q) { return q.number == number; });
    if (u == s.units.end()) return failed("there is no unit " + std::to_string(number));
    if (v["x"].kind == JsonValue::Number || v["z"].kind == JsonValue::Number) {
      float x = std::min(static_cast<float>(v["x"].NumberOr(u->is.at.x)), w), z = std::min(static_cast<float>(v["z"].NumberOr(u->is.at.z)), h);
      Seat(s, u->is.blueprint, &x, &z);
      u->is.at = {std::clamp(x, 0.0f, w), std::clamp(z, 0.0f, h)};
    }
    if (v["heading"].kind == JsonValue::Number) u->is.turn = static_cast<float>(v["heading"].number) * kDegree;
    u->is.wreck = Yes(v["wreck"], u->is.wreck);
    if (!army(&u->is.army)) return failed(why);
    if (u->is.wreck) u->is.army = moho::NewMap::kNeutral;
    out = StandJson(*u);
    ChangeStage(name, std::move(s), number, again);
    return done(out);
  }
  // point_remove, stand_remove: one by its number, or all within a radius
  const bool round = v["x"].kind == JsonValue::Number && v["z"].kind == JsonValue::Number && v["radius"].kind == JsonValue::Number;
  if (!number && !round) return failed("number, or x, z and radius, are needed");
  auto hit = [&](uint32_t n, float x, float z) { return number ? n == number : std::hypot(x - v["x"].number, z - v["z"].number) <= v["radius"].number; };
  size_t gone = 0, left = 0;
  if (stand) {
    gone = std::erase_if(s.units, [&](const Stage::Unit& u) { return hit(u.number, u.is.at.x, u.is.at.z); });
  } else {
    // (a start place's units go with it; the players after it move up by one)
    int player = 0;
    for (size_t i = 0; i < s.points.size();) {
      const Stage::Point p = s.points[i];
      const bool start = p.kind == "start";
      player += start;
      if (!hit(p.number, p.x, p.z)) {
        ++i;
        continue;
      }
      if (start && s.Players() == 1) return failed("a map needs one start place");
      std::erase_if(s.links, [&](const auto& l) { return l.first == p.number || l.second == p.number; });
      s.points.erase(s.points.begin() + static_cast<ptrdiff_t>(i));
      ++gone;
      if (!start) continue;
      left += std::erase_if(s.units, [&](const Stage::Unit& u) { return u.is.army == player; });
      for (Stage::Unit& u : s.units) u.is.army -= u.is.army > player;
      --player;
    }
  }
  if (!gone) return number ? failed("there is no such number: " + std::to_string(number)) : done("{\"removed\":0}");
  ChangeStage(name, std::move(s));
  return done("{\"removed\":" + std::to_string(gone) + (left ? ",\"units_gone_with_their_player\":" + std::to_string(left) : "") + "}");
}

bool MapCommands::DoProps(const std::string& name, const JsonValue& v) {
  if (!name.starts_with("prop_")) return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  render::World& world = *picture_->world();
  if (name == "prop_list") {
    const std::string search = Lower(v["search"].StringOr(""));
    std::string out;
    int n = 0;
    for (const PropKind& k : PropsThere()) {
      if (k.name.find(search) == std::string::npos && k.kind != search) continue;
      out += (n++ ? "," : "") + std::string("{\"name\":") + Quoted(k.name) + ",\"kind\":" + Quoted(k.kind) + ",\"from\":" + Quoted(k.from) + ",\"size\":" + Number(k.height) + ",\"here\":" + YesNo(k.here) + "}";
    }
    return done("{\"count\":" + Number(n) + ",\"props\":[" + out + "]}");
  }
  if (ground_.shown != "ours") return failed("the map is shown without the changes: overlay_show ours first");
  std::string why;
  if (name == "prop_color") return ColourProps(v, &why) ? done("{\"colors\":" + render::WritePropLooks(ground_.propLooks) + "}") : failed(why);
  auto take = [&v](const char* what, float fallback) { return static_cast<float>(v[what].NumberOr(fallback)); };
  auto find = [&](const std::string& wanted) {
    const PropKind* kind = FindProp(PropsThere(), Lower(wanted));
    if (!kind) why = "there is no prop \"" + wanted + "\" (or several end in that name); prop_list gives the names";
    return kind;
  };
  std::vector<const PropKind*> kinds;
  std::vector<std::string> names;
  if (v["props"].kind == JsonValue::String) names.push_back(v["props"].text);
  for (const JsonValue& n : v["props"].items) names.push_back(n.text);
  for (const std::string& n : names) {
    kinds.push_back(find(n));
    if (!kinds.back()) return failed(why);
  }
  Change change{name, ground_.layers, ground_.layers, {}, {}, {}, {}, {}};
  const std::string off = "there is no land there: off the map, and no land outside it";

  if (name == "prop_scatter" || name == "prop_erase") {
    const bool scatter = name == "prop_scatter", all = Lower(v["which"].StringOr("ours")) == "all";
    const std::string keep = Lower(v["keep"].StringOr(""));
    if (!keep.empty() && keep != "walked" && keep != "places" && keep != "nothing") return failed("keep is walked, places or nothing");
    if (!all && Lower(v["which"].StringOr("ours")) != "ours") return failed("which is ours or all");
    Scatter s;
    if (!PathFrom(v, &s.points, &why, true) || !MayReplace(v, &why)) return failed(why);
    s.radius = take("radius", scatter ? 20.0f : 10.0f);
    const bool replace = Yes(v["again"], false) && stroke_.changed;
    PropPatch old;
    if (replace) {
      old = undo_.back().props;
      PutProps(ground_.props.get(), old, false);
      world.SetOverlayProps(*ground_.props);  // (the map's own that come back: they count below)
    }
    float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
    for (const auto& [x, z] : s.points) x0 = std::min(x0, x - s.radius), z0 = std::min(z0, z - s.radius), x1 = std::max(x1, x + s.radius), z1 = std::max(z1, z + s.radius);
    auto wanted = [&](const std::string& blueprint) { return kinds.empty() || std::any_of(kinds.begin(), kinds.end(), [&](const PropKind* k) { return k->blueprint == blueprint; }); };
    if (scatter) {
      s.kinds = kinds;
      s.hardness = take("hardness", s.hardness);
      s.spacing = take("spacing", s.spacing);
      s.sizeFrom = take("size_from", std::min(s.sizeFrom, take("size_to", 1)));
      s.sizeTo = std::max(take("size_to", std::max(s.sizeTo, s.sizeFrom)), s.sizeFrom);
      s.clumps = take("clumps", 0);
      s.seed = static_cast<int>(v["seed"].NumberOr(1));
      for (const render::World::MapPropPlace& p : world.MapPropsIn(x0, z0, x1, z1)) s.taken.push_back({p.x, p.z, wanted(moho::Vfs::Normalize(*p.blueprint))});
      for (const render::OverlayProp& p : ground_.props->placed)
        if (p.x >= x0 && p.z >= z0 && p.x <= x1 && p.z <= z1) s.taken.push_back({p.x, p.z, wanted(ground_.props->kinds[p.kind])});
      const float steepest = std::tan(std::min(take("steep", 40), 89.9f) * kDegree);
      s.may = [&, inWater = Yes(v["water"], false)](const PropKind& kind, float x, float z) {
        if (!world.LandThere(x, z)) return false;
        const bool wet = world.map.water.present && world.LandHeight(x, z) < world.map.water.elevation;
        if (wet && !inWater) return false;
        const std::string kept = !keep.empty() ? keep : kind.kind == "bush" ? "places" : "walked";
        if (ground_.own) {  // [ownmap] (trees really stand there: only the points and what is built stay free)
          auto close = [&](float px, float pz, float r) { return std::hypot(px - x, pz - z) < r; };
          if (kept != "nothing" && (std::any_of(ground_.stage->points.begin(), ground_.stage->points.end(), [&](const Stage::Point& p) { return close(p.x, p.z, p.kind == "start" ? 18.0f : p.kind == "mass" ? 4.0f : p.kind == "hydrocarbon" ? 6.0f : 0.0f); }) ||
                                    std::any_of(ground_.stage->units.begin(), ground_.stage->units.end(), [&](const Stage::Unit& u) { return close(u.is.at.x, u.is.at.z, 5); })))
            return false;
        } else if (ground_.sculpture->Keeps(wet && kept == "walked" ? "places" : kept, x, z)) {
          return false;
        }
        return std::hypot(world.LandHeight(x + 1, z) - world.LandHeight(x - 1, z), world.LandHeight(x, z + 1) - world.LandHeight(x, z - 1)) / 2 <= steepest;
      };
      if (!ScatterProps(s, ground_.props.get(), &change.props)) {
        if (replace) PutProps(ground_.props.get(), old, true);
        ShowProps();
        return failed("far too many props: a larger spacing or a smaller radius");
      }
    } else {
      for (const render::OverlayProp& p : ground_.props->placed)
        if (AwayFrom(s.points, p.x, p.z) <= s.radius && wanted(ground_.props->kinds[p.kind])) change.props.removed.push_back(p);
      if (all)
        for (const render::World::MapPropPlace& p : world.MapPropsIn(x0, z0, x1, z1)) {
          const std::string blueprint = moho::Vfs::Normalize(*p.blueprint);
          if (AwayFrom(s.points, p.x, p.z) <= s.radius && wanted(blueprint) && blueprint.ends_with("_prop.bp")) change.props.gone.push_back({ground_.props->Kind(blueprint), p.x, p.z});
        }
    }
    if (replace) DropLast();
    const size_t ours = scatter ? change.props.added.size() : change.props.removed.size(), maps = change.props.gone.size();
    stroke_ = {true, !change.props.Empty(), queue_.front().by, name, 0};
    if (!change.props.Empty()) ChangeProps(std::move(change));
    else if (replace) ShowProps();  // (the map is as it was before the stroke again)
    if (!scatter) return done("{\"removed\":" + Number(static_cast<double>(ours)) + ",\"map_props_hidden\":" + Number(static_cast<double>(maps)) + "}");
    return done("{\"placed\":" + Number(static_cast<double>(ours)) +
                (ours ? "" : ",\"note\":\"none could stand there: walked ground (keep), water, too steep, or other props in the way\"") + "}");
  }
  if (name == "prop_place") {
    const PropKind* kind = find(v["prop"].text);
    if (!kind) return failed(why);
    if (ground_.props->placed.size() >= render::OverlayProps::kMost) return failed("there are as many props as can be kept");
    render::OverlayProp p = Standing(*kind);
    p.number = ground_.props->NextNumber();
    p.kind = ground_.props->Kind(kind->blueprint);
    p.x = take("x", 0), p.z = take("z", 0);
    p.heading = take("heading", 0) * kDegree;
    p.size = take("size", 1);
    if (!world.LandThere(p.x, p.z)) return failed(off);
    change.props.added.push_back(p);
    ChangeProps(std::move(change));
    return done(Prop(p));
  }
  if (name == "prop_at") {
    uint32_t number = 0;
    if (v["pixel_x"].kind == JsonValue::Number && v["pixel_y"].kind == JsonValue::Number) {
      const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
      if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
      const render::Ray ray = shots_[which].camera.PixelRay(take("pixel_x", 0), take("pixel_y", 0), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_));
      render::Vec3 at;
      float far = 20000;
      Under(ray, true, &at, &far);
      number = world.OverlayPropAt(ray, far);
    } else if (v["x"].kind == JsonValue::Number && v["z"].kind == JsonValue::Number) {
      float best = 1e9f;
      for (const render::OverlayProp& p : ground_.props->placed) {  // (the nearest whose box reaches there, or within one world unit)
        const float away = std::hypot(p.x - take("x", 0), p.z - take("z", 0));
        render::Vec3 box[8];
        if (away >= best || away > 100) continue;
        const bool stands = world.OverlayPropBox(p.number, box);
        if (away > std::max(1.0f, stands ? std::hypot(box[5].x - box[0].x, box[5].z - box[0].z) / 2.8f : 0.0f)) continue;
        best = away;
        number = p.number;
      }
    } else {
      return failed("x and z, or pixel_x and pixel_y, are needed");
    }
    const render::OverlayProp* there = ground_.props->Find(number);  // ([rocks] null: the one being made)
    return done(there ? Prop(*there) : "{\"number\":0}");
  }
  // prop_change, prop_remove
  const render::OverlayProp* one = ground_.props->Find(static_cast<uint32_t>(v["number"].number));
  if (!one) return failed("there is no prop " + Number(v["number"].number));
  const render::OverlayProp was = *one;
  change.props.removed.push_back(was);
  if (name == "prop_remove") {
    ChangeProps(std::move(change));
    return done("{\"removed\":1}");
  }
  render::OverlayProp p = was;
  p.x = take("x", p.x), p.z = take("z", p.z);
  if (v["heading"].kind == JsonValue::Number) p.heading = take("heading", 0) * kDegree;
  p.size = take("size", p.size);
  if (!world.LandThere(p.x, p.z)) return failed(off);
  change.props.added.push_back(p);
  if (!(p == was)) ChangeProps(std::move(change));
  return done(Prop(p));
}

bool MapCommands::MayReplace(const JsonValue& v, std::string* why) const {
  const Job& job = queue_.front();
  if (!Yes(v["again"], false) || (stroke_.there && stroke_.by == job.by && stroke_.command == job.name)) return true;
  return *why = "there is no such stroke of yours to take back: something else was changed since", false;
}

std::string MapCommands::Protection() const {
  return "{\"keep\":" + Quoted(ground_.sculpture->Kept()) + ",\"protected_percent\":" + Number(std::round(1000 * ground_.sculpture->KeptShare()) / 10) + ",\"show\":" + YesNo(showProtected_) + "}";
}

void MapCommands::Remember(Change change) {
  redo_.clear();
  // A change of another kind in the middle of a stroke (a rock kept with a place: rock_save is quiet and does not end it) ends the
  // stroke: its next piece would otherwise take that change's place in undo, and the map's state with it.
  if (stroke_.there && change.command != stroke_.command) stroke_ = {};
  // [savemark] (a unit's change and a rock's values are nothing of the map's: its state stays)
  change.markBefore = change.markAfter = ground_.now;
  if (!change.command.starts_with("unit_") && change.command != "rock_set") change.markAfter = ground_.now = ++marks_;
  undo_.push_back(std::move(change));
  size_t bytes = 0;
  for (const Change& c : undo_) bytes += c.Bytes();
  while (undo_.size() > 1000 || (bytes > (256u << 20) && undo_.size() > 1)) {
    bytes -= undo_.front().Bytes();
    ++undoGone_;
    undo_.pop_front();  // (the state before it can no longer be reached: where that one was saved, the mark stays on)
  }
}

void MapCommands::DropLast() {
  ground_.now = undo_.back().markBefore;
  undo_.pop_back();
}

std::string MapCommands::Layers() const {
  std::string out;
  for (size_t i = 0; i < ground_.layers.layers.size(); ++i) {
    const render::LayerLook& l = ground_.layers.layers[i];
    const render::LayerLook plain;
    if (picture_->world()->map.albedo[i].texture.empty()) continue;
    out += std::string(out.empty() ? "" : ",") + "{\"layer\":" + std::to_string(i) + ",\"changed\":" + YesNo(!(l == plain)) + ",\"material\":" + Quoted(l.material.empty() ? "own" : l.material) +
           ",\"tint\":" + Triple({l.tint[0], l.tint[1], l.tint[2]}) + ",\"brightness\":" + Number(l.brightness) + ",\"contrast\":" + Number(l.contrast) +
           ",\"saturation\":" + Number(l.saturation) + ",\"repeat\":" + Number(l.repeat) + ",\"repeat_drawn\":" + Number(picture_->world()->terrain.LayerRepeat(static_cast<int>(i))) +
           ",\"relief\":" + Number(l.relief) + ",\"roughness\":" + Number(l.roughness) +
           // [texedit]
           ",\"from\":" + (picture_->world()->terrain.LayerMaterial(static_cast<int>(i)).empty() ? std::string("null") : Quoted(picture_->world()->terrain.LayerMaterial(static_cast<int>(i)))) +
           ",\"edit\":{\"pick\":" + (l.pick[0] < 0 ? std::string("null") : Triple({l.pick[0], l.pick[1], l.pick[2]})) + ",\"reach\":" + Number(l.reach) + ",\"to\":" + (l.to[0] < 0 ? std::string("null") : Triple({l.to[0], l.to[1], l.to[2]})) +
           ",\"strength\":" + Number(l.toStrength) + ",\"brightness\":" + Number(l.toBrightness) + ",\"hue\":" + Number(l.hue) + ",\"mix\":" + Quoted(l.mix.empty() ? "none" : l.mix) + ",\"share\":" + Number(l.share) +
           ",\"where\":" + Quoted(l.where.empty() ? "patches" : l.where) + ",\"patches\":" + Number(l.patches) + ",\"mix_repeat\":" + Number(l.mixRepeat) + "}}";
  }
  return "{\"shown\":" + Quoted(ground_.shown) + ",\"decals\":" + Quoted(ground_.decals.empty() ? "own" : ground_.decals == "normals" ? "relief" : ground_.decals == "albedo" ? "painted" : ground_.decals) + ",\"unsaved\":" + YesNo(ground_.Unsaved()) + ",\"blend\":" + Quoted(ground_.layers.blend.empty() ? "own" : ground_.layers.blend) + ",\"layers\":[" + out + "]}";
}

bool MapCommands::Begin(double tick) {
  const JsonValue& v = queue_.front().values;
  const std::string& name = queue_.front().name;
  auto done = [this](const std::string& json) {
    Done(json);
    return true;
  };
  auto failed = [this](const std::string& why) {
    Failed(why);
    return true;
  };
  std::string why;

  if (name == "help") return done(List());
  if (const OutsideCommand* outside = Outside(name)) {
    std::string json;
    if (!outside->run(v, &json, &why)) return failed(why);
    queue_.front().answer(true, json.empty() ? "{}" : json);  // (not by Done: nothing of the map changed)
    return true;
  }
  // What is not saved would be lost: a guest is told so ([viewer]: it has no panel that would ask), and so is a chat in the owner's
  // window (by the channel), where the panels would ask the owner; the owner's own clicks and keys keep the panels' question. With
  // `discard` the command says expressly that it may go.
  if ((viewer || queue_.front().by == "channel") && (name == "quit" || name == "map_open" || name == "map_new") && !Yes(v["discard"], false)) {
    if (HaveMap() && ground_.Unsaved()) return failed("this map has changes that are not saved, and they would be lost: overlay_save first, or overlay_load to drop them");
    if (HaveMap() && rock_) return failed("a rock is still open and would be lost: rock_save keeps it, then rock_close");
    if (name == "quit") {  // (a unit's paint and parts stay while another map is opened: only the tool's end loses them)
      std::set<std::string> units;
      for (const auto& [unit, paint] : paints_)
        if (PaintUnsaved(unit)) units.insert(unit);
      for (const auto& [unit, parts] : parts_)
        if (PartsUnsaved(unit)) units.insert(unit);
      std::string list;
      for (const std::string& u : units) list += (list.empty() ? "" : ", ") + u;
      if (!list.empty()) return failed("the paint or parts of " + list + " are not saved, and they would be lost: paint_save and part_save first");
      if (const std::string tries = TriesUnsaved(); !tries.empty()) return failed("the lights or effects tried on " + tries + " are not saved, and they would be lost: lights_save and play_save first, or quit with discard");
    }
  }
  if (name == "quit") {
    quit_ = true;
    return done("{\"closing\":true}");
  }
  if (name == "status") {
    std::string ids;
    for (const std::string& id : trial) ids += (ids.empty() ? "" : ",") + Quoted(id);
    return done("{" + (viewer ? std::string("\"guest\":") + (shaping ? "\"shaping\"" : "\"looking\"") + ",\"models_on_trial\":[" + ids + "],\"unsaved\":" + YesNo(HaveMap() && ground_.Unsaved()) + "," : std::string()) + "\"map\":" + (HaveMap() ? Quoted(ground_.map) : std::string("null")) + ",\"view\":" + View(camera) + "," + Looks() + ",\"units_placed\":" +
                Number(HaveMap() ? static_cast<double>(picture_->world()->figures.size()) : 0) + ",\"card_ms\":" + Number(picture_->LastStats().gpuMs) + ",\"shots_folder\":" + Quoted(work_ + "/shots") + "}");
  }
  if (name == "map_list") {
    const std::string search = Lower(v["search"].StringOr(""));
    std::string out;
    int n = 0;
    for (const std::string& path : maps_) {
      if (Lower(NameOf(path)).find(search) == std::string::npos) continue;
      out += (n++ ? "," : "") + Quoted(NameOf(path));
    }
    std::string own;  // [ownmap]
    for (const std::string& o : OwnMaps())
      if (Lower(o).find(search) != std::string::npos) own += (own.empty() ? "" : ",") + Quoted(o);
    return done("{\"count\":" + Number(n) + ",\"maps\":[" + out + "],\"own\":[" + own + "]}");
  }
  if (name == "unit_list") {
    std::vector<std::string> words(1);
    for (const char c : Lower(v["search"].StringOr("")))
      if (c != ' ') words.back() += c;
      else if (!words.back().empty()) words.emplace_back();
    std::string out;
    int n = 0;
    for (const UnitKind& u : UnitsThere()) {
      const std::string all = u.id + " " + Lower(u.name) + " " + Lower(u.what) + " " + u.faction + " " + u.kind + (u.tech ? " t" + std::to_string(u.tech) : "") + (u.ours ? " ours" : "") + (u.mod ? " mod" : "");
      if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; })) continue;
      out += (n++ ? "," : "") + std::string("{\"id\":") + Quoted(u.id) + ",\"name\":" + Quoted(u.name) + ",\"what\":" + Quoted(u.what) + ",\"faction\":" + Quoted(u.faction) + ",\"kind\":" + Quoted(u.kind) +
             ",\"tech\":" + std::to_string(u.tech) + ",\"ours\":" + YesNo(u.ours) + ",\"mod\":" + YesNo(u.mod) + "}";
    }
    return done("{\"count\":" + Number(n) + ",\"units\":[" + out + "]}");
  }
  if (name == "map_new" && !MakeMap(v, &why)) return failed(why);  // [ownmap]
  if (name == "map_open" || name == "map_new") {
    const std::string wanted = Lower(v[name == "map_new" ? "name" : "map"].text);
    const std::vector<std::string> own = OwnMaps();
    if (const auto ours = std::find_if(own.begin(), own.end(), [&](const std::string& n) { return Lower(n) == wanted; }); ours != own.end()) {
      before_ = ground_;
      const bool read = ReadOwn(*ours, &why) && ReadOverlay("nothing", &why);
      ground_.shown = "ours";
      ground_.decals.clear();
      again_ = false;
      if (read && OpenMap(ground_.path)) return false;
      ground_ = before_;
      ServeOwn();
      return failed(read ? "the map could not be begun" : why);
    }
    const auto found = std::find_if(maps_.begin(), maps_.end(), [&](const std::string& path) { return Lower(NameOf(path)) == wanted; });
    if (found == maps_.end()) return failed("there is no map \"" + v["map"].text + "\"; map_list gives the names");
    before_ = ground_;
    ground_.map = NameOf(*found);
    ground_.path = *found;
    ground_.own = nullptr;  // [ownmap]
    ground_.shown = "ours";
    again_ = false;
    const bool read = ReadOverlay("walked", &why);
    if (!read || !OpenMap(*found)) {
      ground_ = before_;
      return failed(read ? "the map could not be begun" : why);
    }
    return false;
  }

  if (!HaveMap()) return failed("no map is open: map_open first");
  if (name == "map_info") return done(Info());
  if (name == "map_check") return false;  // [ownmap] (GoOn)
  if (name.starts_with("area_") || name.starts_with("spot_")) return DoAreas(name, v);  // [areas]
  if (name == "map_set" || name.starts_with("point_") || name.starts_with("stand_")) return DoStage(name, v);
  if (name == "view_get") return done(View(camera));
  if (name == "view_whole") {
    WholeMap();
    return done(View(camera));
  }
  if (name == "view_set") {
    float mapWide = 0, mapLong = 0;
    picture_->MapSize(&mapWide, &mapLong);
    render::Camera c = camera;
    if (!CameraFrom(v, windowShape, &c, &why)) return failed(why);
    camera = c;
    // [surroundcam] A view of a place keeps the height asked for, not the one the camera got: Settle places the camera again
    // every frame, and a raise to clear the ground kept in `lift` would be added once more each time. A unit's frame keeps
    // its height over the map's ground, as before.
    if (v["frame"].kind == JsonValue::String) lift = std::max(c.target.y - picture_->GroundHeight(std::clamp(c.target.x, 0.0f, mapWide), std::clamp(c.target.z, 0.0f, mapLong)), 0.0f);
    else lift = std::max(AskedUp(v, lift), 0.0f);
    return done(View(camera));
  }
  if (name == "view_shot") {
    const std::string label = v["name"].StringOr("shot");
    if (!Plain(label, 60, true)) return failed("name may hold letters, digits, - and _ only (at most 60)");
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d_%H%M%S", std::localtime(&now));
    const std::string kind = Yes(v["png"], false) ? ".png" : ".jpg";
    shots_.clear();
    shot_ = 0;
    shotSeconds_ = v["seconds"].NumberOr(0);
    shotWidth_ = static_cast<int>(v["width"].NumberOr(1280));
    shotHeight_ = static_cast<int>(v["height"].NumberOr(720));
    shotMap_ = ground_.map;
    shotPoints_ = Yes(v["points"], false);  // [ownmap]
    std::vector<JsonValue> views = v["views"].items;
    const bool whole = Yes(v["whole"], false);
    if (whole && !views.empty()) return failed("either whole or views");
    if (views.empty()) views.emplace_back();
    for (size_t i = 0; i < views.size(); ++i) {
      Shot s{camera, ""};
      if (!CameraFrom(views[i], static_cast<float>(shotWidth_) / static_cast<float>(shotHeight_), &s.camera, &why)) return failed("view " + std::to_string(i + 1) + ": " + why);
      if (whole) {
        float w = 0, h = 0;
        picture_->MapSize(&w, &h);
        const float side = static_cast<float>(std::min(shotWidth_, 4320));
        shotWidth_ = static_cast<int>(std::lround(side * std::min(1.0f, w / h)));
        shotHeight_ = static_cast<int>(std::lround(side * std::min(1.0f, h / w)));
        s.camera = render::Camera();
        s.camera.target = {w * 0.5f, picture_->GroundHeight(w * 0.5f, h * 0.5f), h * 0.5f};
        s.camera.pitch = 90 * kDegree;
        s.camera.distance = 0.5f * h / std::tan(0.5f * s.camera.fovY);
        s.camera.lodScale = 0.1f;  // (decals and props drawn as from near by)
      }
      const std::string base = work_ + "/shots/" + label + "_" + when + (views.size() > 1 ? "_" + std::to_string(i + 1) : "");
      s.file = base + kind;
      for (int n = 2; FileThere(s.file); ++n) s.file = base + "_again" + std::to_string(n) + kind;  // (two in one second)
      shots_.push_back(s);
    }
    if (!NextShot(tick)) return failed("the picture could not be begun");
    return false;
  }
  if (name == "light_set") {
    const bool given = v["hour"].kind != JsonValue::Null || v["weather"].kind != JsonValue::Null || v["strength"].kind != JsonValue::Null || v["after_rain"].kind != JsonValue::Null;
    if (!given || Yes(v["own"], false)) {
      ownLight_ = true;
      picture_->ClearPhotoMoment();
      return done("{" + Looks() + "}");
    }
    if (v["weather"].kind == JsonValue::String) {
      const auto kinds = render::WorldPicture::WeatherKinds();
      const auto at = std::find(kinds.begin(), kinds.end(), Lower(v["weather"].text));
      if (at == kinds.end()) return failed("weather is one of clear, fair, cloudy, overcast, rain, storm, fog, snow");
      weather_ = static_cast<int>(at - kinds.begin());
    }
    hour_ = static_cast<float>(v["hour"].NumberOr(hour_));
    strength_ = static_cast<float>(v["strength"].NumberOr(strength_));
    ownLight_ = false;
    afterRain_ = Yes(v["after_rain"], false);
    picture_->SetPhotoMoment(hour_, weather_, strength_, afterRain_ ? 1.0f : -1.0f);
    return done("{" + Looks() + "}");
  }
  if (name == "looks_set") {
    atmosphere_ = Yes(v["atmosphere"], atmosphere_);
    softShadows_ = Yes(v["soft_shadows"], softShadows_);
    rayTracing_ = Yes(v["ray_tracing"], rayTracing_);
    weatherEffects_ = Yes(v["weather_effects"], weatherEffects_);
    groundDetail_ = Yes(v["ground_detail"], groundDetail_);
    fineMetal_ = static_cast<float>(v["fine_metal"].NumberOr(fineMetal_));
    ApplyLooks();
    return done("{" + Looks() + "}");
  }
  if (name == "layer_get") return done(Layers());
  if (name == "material_list") {
    if (materials_.empty()) materials_ = picture_->world()->terrain.MaterialNames();
    const std::string search = Lower(v["search"].StringOr("")), use = Lower(v["for"].StringOr("ground"));
    std::string out;
    if (use != "ground" && use != "unit" && use != "rock") return failed("for is ground, unit or rock");
    if (use == "unit") {
      for (const render::UnitMaterial& m : picture_->world()->models.UnitMaterials())
        if (m.name.find(search) != std::string::npos)
          out += (out.empty() ? "" : ",") + std::string("{\"name\":") + Quoted(m.name) + ",\"what\":" + Quoted(m.what) + ",\"size\":" + Number(m.size) + "}";
      return done("{\"materials\":[" + out + "]}");
    }
    for (const std::string& m : materials_)
      if (m.find(search) != std::string::npos && (use != "rock" || IsRockMaterial(m))) out += (out.empty() ? "" : ",") + Quoted(m);
    std::string mine;  // [texedit]
    for (const auto& [own, look] : ReadMaterials(MaterialFolder()))
      if (use == "ground" && own.find(search) != std::string::npos) mine += (mine.empty() ? "" : ",") + std::string("{\"name\":") + Quoted(own) + ",\"from\":" + Quoted(look.material) + "}";
    return done("{\"materials\":[" + out + "],\"mine\":[" + mine + "]}");
  }
  if (name == "overlay_save" && ground_.own) {  // [ownmap]
    if (!SaveOwn(&why)) return failed(why);
    ground_.saved = ground_.now;
    return done("{\"file\":" + Quoted(OwnFolder() + "/" + ground_.map + "/" + ground_.map + ".scmap") + PropsAside() + "}");
  }
  if (name == "overlay_save") {
    // [wholesave] All its files or none: each is written beside its old one first, and only once all are there put in its place.
    propsAside_.clear();
    SaveSet files;
    const std::string file = OverlayFile(), heights = OverlayFile("heights.bin"), painted = OverlayFile("paint.bin"), props = OverlayFile("props.bin");
    std::string more = ground_.planet == render::PlanetLight() ? "" : ",\n  \"planet\": " + render::WritePlanetLight(ground_.planet);
    if (!ground_.propLooks.by.empty()) more += ",\n  \"props\": " + render::WritePropLooks(ground_.propLooks);
    if (!files.Add(file, render::WriteLayerLooks(ground_.layers, more))) return failed("the overlay could not be written");
    const bool sculpted = !ground_.sculpture->overlay.empty();
    if (sculpted || FileThere(heights)) {
      files.Added(heights);  // (WriteHeights writes beside the name it is given, then puts it there: that name is beside ours)
      if (!ground_.sculpture->overlay.WriteHeights(heights + ".new", &why)) {
        std::error_code no;
        std::filesystem::remove(std::filesystem::path(heights + ".new.new"), no);
        return failed("the heights could not be written: " + why);
      }
    }
    if ((!ground_.paint->Empty() || FileThere(painted)) && !files.Add(painted, ground_.paint->Write())) return failed("the paint could not be written");
    if (!ground_.props->Empty() || FileThere(props)) {
      if (!files.Add(props, ground_.props->Write(ground_.sculpture->overlay.width(), ground_.sculpture->overlay.height()))) return failed("the props could not be written");
      std::vector<std::pair<std::string, std::string>> own;  // [rocks]
      if (!OwnPropFiles(OverlayFile("takumi_props"), &own, &why)) return failed(why);
      for (const auto& [to, bytes] : own)
        if (!files.Add(to, bytes)) return failed(to + " could not be written");
    }
    if (!files.Place(&why))
      return failed(why.find("could not be put back") == std::string::npos ? "the overlay could not be written, and the files saved before are as they were: " + why : "the overlay could not be written: " + why);
    files.Keep();
    ground_.saved = ground_.now;
    return done("{\"file\":" + Quoted(file) + (sculpted ? ",\"heights\":" + Quoted(heights) : std::string()) + PropsAside() + "}");
  }
  if (name == "planet_set") {
    render::PlanetLight p = Yes(v["own"], false) ? render::PlanetLight() : ground_.planet;
    auto colour = [&v](const char* what, float* to) {
      for (size_t k = 0; k < v[what].items.size(); ++k) to[k] = static_cast<float>(v[what].items[k].number);
    };
    colour("sun", p.sun);
    colour("dusk", p.dusk);
    colour("sky", p.sky);
    colour("night", p.night);
    colour("clouds", p.clouds);
    colour("water", p.water);
    if (!v["climate"].text.empty()) {
      const std::string to = Lower(v["climate"].text);
      if (to != "temperate" && to != "cold" && to != "dry" && to != "none") return failed("climate is temperate, cold, dry or none");
      p.climate = to == "none" ? "" : to;
    }
    p.brightness = static_cast<float>(v["brightness"].NumberOr(p.brightness));
    p.nightBrightness = static_cast<float>(v["night_brightness"].NumberOr(p.nightBrightness));
    p.cloudyBrightness = static_cast<float>(v["cloudy_brightness"].NumberOr(p.cloudyBrightness));
    p.glare = static_cast<float>(v["glare"].NumberOr(p.glare));
    p.duskPale = static_cast<float>(v["dusk_pale"].NumberOr(p.duskPale));
    p.sunHeight = static_cast<float>(v["sun_height"].NumberOr(p.sunHeight));
    p.opens = static_cast<float>(v["opens"].NumberOr(p.opens));
    p.ash = static_cast<float>(v["ash"].NumberOr(p.ash));
    p.crystalDust = static_cast<float>(v["crystal_dust"].NumberOr(p.crystalDust));
    p.aurora = static_cast<float>(v["aurora"].NumberOr(p.aurora));
    p.mist = static_cast<float>(v["mist"].NumberOr(p.mist));
    p.steam = static_cast<float>(v["steam"].NumberOr(p.steam));
    p.dryLightning = static_cast<float>(v["dry_lightning"].NumberOr(p.dryLightning));
    p.smoke = static_cast<float>(v["smoke"].NumberOr(p.smoke));
    if (!(p == ground_.planet)) {
      Change change{name, ground_.layers, ground_.layers, {}, ground_.planet, p, {}};
      ground_.planet = p;
      Remember(std::move(change));
      ShowHeights(false);
    }
    return done("{\"planet\":" + render::WritePlanetLight(p) + (ownLight_ ? ",\"note\":\"the map's own light is shown: light_set with an hour shows this\"" : "") + "}");
  }
  if (name == "protect_set") {
    const std::string keep = Lower(v["keep"].StringOr(ground_.sculpture->Kept()));
    if (keep != "walked" && keep != "places" && keep != "water" && keep != "nothing") return failed("keep is walked, places, water or nothing");
    if (keep != ground_.sculpture->Kept()) ground_.sculpture->Protect(keep);
    showProtected_ = Yes(v["show"], showProtected_);
    ShowHeights(false);
    return done(Protection());
  }
  if (name == "sculpt") {
    if (ground_.shown != "ours") return failed("the map is shown without the changes: overlay_show ours first");
    Sculpture::Stroke s;
    s.tool = Lower(v["tool"].text);
    if (std::find(Sculpture::Tools().begin(), Sculpture::Tools().end(), s.tool) == Sculpture::Tools().end()) return failed("tool is raise, lower, smooth, flatten, noise, ridges or restore");
    if (!PathFrom(v, &s.points, &why) || !MayReplace(v, &why)) return failed(why);
    float w = 0, h = 0;
    picture_->MapSize(&w, &h);
    auto take = [&v](const char* what, float fallback) { return static_cast<float>(v[what].NumberOr(fallback)); };
    s.radius = take("radius", s.radius);
    s.hardness = take("hardness", s.hardness);
    s.amount = take("amount", s.amount);
    s.share = take("share", s.tool == "restore" ? 1.0f : 0.5f);
    s.grain = take("grain", std::max(s.radius / 2, 1.0f));
    s.edge = take("edge", s.edge);
    s.seed = static_cast<int>(v["seed"].NumberOr(1));
    const bool again = Yes(v["again"], false);
    const std::string& by = queue_.front().by;
    s.height = take("height", again ? stroke_.height : picture_->TerrainHeight(std::clamp(s.points[0].first, 0.0f, w), std::clamp(s.points[0].second, 0.0f, h)));
    Sculpture::Patch old;  // (the stroke taken back: shown together with the one in its place)
    if (again && stroke_.changed) {
      old = std::move(undo_.back().patch);
      DropLast();
      ground_.sculpture->Put(old, false);
    }
    Change change{name, ground_.layers, ground_.layers, ground_.sculpture->Apply(s), {}, {}, {}};
    const Sculpture::Patch& did = change.patch;
    const std::string out = "{\"vertices_changed\":" + Number(did.changed) + ",\"vertices_protected\":" + Number(did.refused) + ",\"most_up\":" + Number(did.up) + ",\"most_down\":" + Number(did.down) +
                            (did.changed == 0 ? ",\"note\":\"nothing changed: the ground there is protected (protect_set show), or the stroke does nothing there\"" : "") + "}";
    stroke_ = {true, did.changed > 0, by, name, s.height};
    if (did.changed || !old.rect.Empty()) {
      Sculpture::Patch both;
      both.rect = did.changed ? did.rect : old.rect;
      if (did.changed && !old.rect.Empty()) {
        both.rect = {std::min(did.rect.x0, old.rect.x0), std::min(did.rect.z0, old.rect.z0), std::max(did.rect.x1, old.rect.x1), std::max(did.rect.z1, old.rect.z1)};
      }
      ShowPatch(both);
    }
    if (did.changed) Remember(std::move(change));
    return done(out);
  }
  if (name == "paint") {
    if (ground_.shown != "ours") return failed("the map is shown without the changes: overlay_show ours first");
    const render::MapData& map = picture_->world()->map;
    PaintStroke s;
    s.restore = Yes(v["restore"], false);
    for (size_t i = 0; i < 9; ++i) s.there.push_back(!map.albedo[i].texture.empty() && (i < 5 || map.shader == "TTerrainXP"));
    const double layer = v["layer"].NumberOr(-1);
    if (layer < 0 && !s.restore) return failed("layer is needed; layer_get lists them");
    if (layer >= 0 && (layer != std::floor(layer) || !s.there[static_cast<size_t>(layer)])) return failed("the map has no layer " + Number(layer));
    s.layer = static_cast<int>(layer);
    if (!PathFrom(v, &s.points, &why) || !MayReplace(v, &why)) return failed(why);
    auto take = [&v](const char* what, float fallback) { return static_cast<float>(v[what].NumberOr(fallback)); };
    s.radius = take("radius", s.radius);
    s.hardness = take("hardness", s.hardness);
    s.share = take("share", s.share);
    s.ragged = take("ragged", s.ragged);
    s.grain = take("grain", std::max(s.radius / 3, 0.5f));
    s.seed = static_cast<int>(v["seed"].NumberOr(1));
    if (Yes(v["steep_only"], false)) {
      const float from = take("steep", 30) - 5;
      s.where = [&map, from](float x, float z) {
        const float w = static_cast<float>(map.width), h = static_cast<float>(map.height);
        auto at = [&](float px, float pz) { return map.Height(std::clamp(px, 0.0f, w), std::clamp(pz, 0.0f, h)); };
        const float degrees = std::atan(std::hypot(at(x + 1, z) - at(x - 1, z), at(x, z + 1) - at(x, z - 1)) / 2) / kDegree;
        const float t = std::clamp((degrees - from) / 10, 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
      };
    }
    const std::string& by = queue_.front().by;
    render::PaintRect shown;
    if (Yes(v["again"], false) && stroke_.changed) {
      PutPaint(ground_.paint.get(), undo_.back().paint, false);
      shown = undo_.back().paint.rect;
      DropLast();
    }
    Change change{name, ground_.layers, ground_.layers, {}, {}, {}, Paint(ground_.paint.get(), s)};
    const size_t changed = change.paint.changed;
    stroke_ = {true, changed > 0, by, name, 0};
    if (changed) shown.Take(change.paint.rect);
    ShowPaint(shown);
    if (changed) Remember(std::move(change));
    const double area = static_cast<double>(changed) / (ground_.paint->per * ground_.paint->per);
    return done("{\"area_changed\":" + Number(area) + (changed ? "" : ",\"note\":\"nothing changed there\"") + "}");
  }
  if (DoRocks(name, v)) return rockWork_ == nullptr;  // [rocks] (one that is still being made: GoOnRock)
  if (DoProps(name, v) || DoLights(name, v) || DoParts(name, v) || DoOutline(name, v) || DoLines(name, v) || DoGenerate(name, v)) return true;
  if (bool over = true; DoPaint(name, v, &over)) return over;
  if (bool over = true; DoPlay(name, v, &over)) return over;
  if (name == "layer_colors" || name == "material_save" || name == "material_remove") {  // [texedit]
    std::string json;
    return (name == "layer_colors" ? LayerColours(v, &why, &json) : KeepMaterial(v, &why, &json)) ? done(json) : failed(why);
  }
  if (name == "layer_set" || name == "layer_edit" || name == "layer_reset" || name == "layer_blend" || name == "overlay_load" || name == "overlay_show" || name == "decals_set" || name == "undo" || name == "redo") {
    render::LayerLooks looks = ground_.layers;
    before_ = ground_;
    std::shared_ptr<const RockValues> rockTo;  // [rocks]
    const std::string show = Lower(v["show"].StringOr(""));
    if (name == "overlay_show" && show != "ours" && show != "map" && show != "game") return failed("show is ours, map or game");
    if (name == "decals_set") {
      static const std::vector<std::pair<std::string, std::string>> kinds = {{"all", "all"}, {"relief", "normals"}, {"painted", "albedo"}, {"off", "off"}, {"own", ""}};
      const auto kind = std::find_if(kinds.begin(), kinds.end(), [&](const auto& k) { return k.first == show; });
      if (kind == kinds.end()) return failed("show is all, relief, painted, off or own");
      ground_.decals = kind->second;
    }
    if (name == "layer_edit") {  // [texedit]
      const double number = v["layer"].number;
      if (number != std::floor(number) || picture_->world()->map.albedo[static_cast<size_t>(number)].texture.empty()) return failed("the map has no layer " + Number(number));
      if (!EditTexture(v, &looks.layers[static_cast<size_t>(number)], &why)) return failed(why);
    } else if (name == "layer_set") {
      const double number = v["layer"].number;
      if (number != std::floor(number) || picture_->world()->map.albedo[static_cast<size_t>(number)].texture.empty()) return failed("the map has no layer " + Number(number));
      render::LayerLook& l = looks.layers[static_cast<size_t>(number)];
      if (v["material"].kind == JsonValue::String) {
        const std::string wanted = Lower(v["material"].text);
        const auto mine = ReadMaterials(MaterialFolder());
        if (const auto it = mine.find(wanted); it != mine.end() && !IsMaterial(wanted)) {  // [texedit] (one of their own: all its changes)
          l = it->second;
          if (!IsMaterial(l.material)) return failed(wanted + " is made from " + l.material + ", which is not there");
        } else if (wanted != "own" && !IsMaterial(wanted)) return failed("there is no material \"" + v["material"].text + "\"; material_list gives the names");
        else if (const std::string before = std::exchange(l.material, wanted == "own" ? "" : wanted); before != l.material) l.Unedit();
      }
      for (size_t k = 0; k < v["tint"].items.size(); ++k) l.tint[k] = static_cast<float>(v["tint"].items[k].number);
      auto take = [&v](const char* what, float* value) { *value = static_cast<float>(v[what].NumberOr(*value)); };
      take("brightness", &l.brightness);
      take("contrast", &l.contrast);
      take("saturation", &l.saturation);
      take("repeat", &l.repeat);
      take("relief", &l.relief);
      take("roughness", &l.roughness);
    } else if (name == "layer_reset") {
      const double number = v["layer"].NumberOr(0);
      if (number != std::floor(number)) return failed("layer must be a whole number");
      if (v["layer"].kind == JsonValue::Number) looks.layers[static_cast<size_t>(number)] = render::LayerLook();
      else looks = render::LayerLooks();
    } else if (name == "layer_blend") {
      const std::string wanted = Lower(v["blend"].text);
      if (wanted != "soft" && wanted != "height" && wanted != "own") return failed("blend is soft, height or own");
      looks.blend = wanted == "own" ? "" : wanted;
    }
    if (name == "overlay_load" && ground_.own) {  // [ownmap] (opened again, with the view as it is)
      const bool read = ReadOwn(ground_.map, &why) && ReadOverlay("nothing", &why);
      if (read && OpenMap(ground_.path)) {
        undo_.clear();
        redo_.clear();
        again_ = true;
        return false;
      }
      ground_ = before_;
      ServeOwn();
      return failed(read ? "the map could not be opened again" : why);
    }
    if (name == "overlay_load") {
      const std::string shown = ground_.shown;
      ground_.shown = "map";
      ShowHeights(false);  // (the old changes' heights off the map before the sculpture is another)
      ground_.shown = shown;
      if (!ReadOverlay(ground_.sculpture->Kept(), &why)) {
        ground_ = before_;
        ShowHeights(false);
        return failed(why);
      }
      undo_.clear();
      redo_.clear();
    } else if (name == "undo" || name == "redo") {
      std::deque<Change>&from = name == "undo" ? undo_ : redo_, &to = name == "undo" ? redo_ : undo_;
      if (from.empty()) return failed("there is nothing to " + name);
      const size_t steps = std::min(from.size(), static_cast<size_t>(std::max(0.0, v["steps"].NumberOr(1))));
      const bool rocks = ground_.shown == "ours" && std::all_of(from.end() - static_cast<std::ptrdiff_t>(steps), from.end(), [](const Change& c) { return c.command == "rock_set"; });  // [rocks]
      for (int n = static_cast<int>(v["steps"].NumberOr(1)); n > 0 && !from.empty(); --n) {
        Change c = std::move(from.back());
        from.pop_back();
        if (c.command == "sculpt") {
          ground_.sculpture->Put(c.patch, name == "redo");
          ShowPatch(c.patch);
        } else if (c.command == "paint") {
          PutPaint(ground_.paint.get(), c.paint, name == "redo");
          ShowPaint(c.paint.rect);
        } else if (c.command == "prop_color") {
          ground_.propLooks = name == "undo" ? c.looksBefore : c.looksAfter;
        } else if (c.ownAfter) {  // [ownmap]
          ground_.own = name == "undo" ? c.ownBefore : c.ownAfter;
          ++changed_;
        } else if (c.stageAfter) {
          ground_.stage = name == "undo" ? c.stageBefore : c.stageAfter;
          ++changed_;
        } else if (c.command == "unit_paint") {  // [unitpaint]
          paints_[c.unit] = name == "undo" ? c.unitPaintBefore : c.unitPaintAfter;
          paintHidden_ = false;
        } else if (c.command == "unit_parts") {  // [unitparts]
          PutParts(c.unit, name == "undo" ? c.unitPartsBefore : c.unitPartsAfter);
          partsHidden_ = false;
        } else if (c.command == "unit_look") {
          ShowUnitLook(c.unit, name == "undo" ? c.unitBefore : c.unitAfter);
        } else if (c.command == "unit_effects") {
          const EffectTries& tries = name == "undo" ? c.effectsBefore : c.effectsAfter;
          effectTries_[c.unit] = tries;
          std::string wrong;
          if (player_.Key() == c.unit && !player_.Try(tries, &wrong)) std::fprintf(stderr, "moho64map: play: %s\n", wrong.c_str()), StopPlay();
        } else if (c.command == "unit_lights") {
          std::string wrong;
          if (!ShowLights(c.unit, name == "undo" ? c.lightsBefore : c.lightsAfter, &wrong)) std::fprintf(stderr, "moho64map: lights: %s\n", wrong.c_str());
        } else if (c.command == "rock_set") {  // [rocks]
          rockTo = name == "undo" ? c.rockBefore : c.rockAfter;
          if (!rocks) UndoRock(rockTo), rockTo = nullptr;  // (at once: the map may have to be opened anew)
        } else if (c.command.starts_with("prop_")) {
          PutProps(ground_.props.get(), c.props, name == "redo");
          if (propsOurs_) ShowProps();
        } else if (c.command == "planet_set") {
          ground_.planet = name == "undo" ? c.planetBefore : c.planetAfter;
        } else {
          ground_.layers = name == "undo" ? c.before : c.after;
        }
        if (c.markBefore != c.markAfter) ground_.now = name == "undo" ? c.markBefore : c.markAfter;  // [savemark] (the map's state as it is now)
        to.push_back(std::move(c));
      }
    } else if (name != "overlay_show" && name != "decals_set" && !(looks == ground_.layers)) {
      Remember({name, ground_.layers, looks, {}, {}, {}, {}});
      ground_.layers = looks;
    }
    if (name != "decals_set") ground_.shown = name == "overlay_show" ? show : "ours";
    bool again = false;
    if (!ShowGround(&again)) {
      ground_ = before_;
      ShowHeights(false);
      return failed("the map could not be opened again");
    }
    if (!again) ShowHeights(false);
    if (!again && rock_ && (name == "undo" || name == "redo")) {  // [rocks] (the sliders' values after it)
      const std::string layers = Layers(), most = layers.substr(0, layers.size() - 1);
      if (rockTo) return BeginUndoneRock(*rockTo, most) && rockWork_ == nullptr;
      return done(most + "," + RockJson().substr(1) + "}");
    }
    return again ? false : done(Layers());
  }
  if (name == "unit_show") {
    std::string json;
    if (v["unit"].kind != JsonValue::String) {
      UnitShownNoMore(true);
      return done("{\"shown\":null,\"view\":" + View(camera) + "}");
    }
    return ShowUnit(v, &why, &json) ? done(json) : failed(why);
  }
  if (name == "unit_layer_set" || name == "unit_look_get" || name == "unit_material_set" || name == "unit_look_save") {
    std::string json;
    const bool fine = name == "unit_material_set" ? DressUnit(v, &why, &json) : name == "unit_look_save" ? SaveUnitLook(v, &why, &json) : LayUnit(v, &why, &json);
    return fine ? done(json) : failed(why);
  }
  if (name == "unit_clear") {
    UnitShownNoMore(false);
    picture_->world()->figures.clear();
    return done("{\"units_placed\":0}");
  }

  // at a place of the map: ground_at, unit_place
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  float x = static_cast<float>(v["x"].number), z = static_cast<float>(v["z"].number);
  if (v["pixel_x"].kind == JsonValue::Number && v["pixel_y"].kind == JsonValue::Number) {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
    render::Vec3 at;
    const float px = static_cast<float>(v["pixel_x"].number), py = static_cast<float>(v["pixel_y"].number);
    if (px > static_cast<float>(shotWidth_) || py > static_cast<float>(shotHeight_)) return failed("that picture is " + Number(shotWidth_) + " x " + Number(shotHeight_));
    if (!Under(shots_[which].camera.PixelRay(px, py, static_cast<float>(shotWidth_), static_cast<float>(shotHeight_)), false, &at)) return failed("there is no ground of the map under that pixel");
    x = at.x, z = at.z;
  } else if (v["x"].kind != JsonValue::Number || v["z"].kind != JsonValue::Number) {
    return failed("x and z, or pixel_x and pixel_y, are needed");
  }
  if (x > w || z > h) return failed("that place is off the map, which is " + Number(w) + " x " + Number(h));
  if (name == "unit_place") {
    const std::string id = Lower(v["unit"].text);
    if (!Plain(id, 32, true) || !vfs_->GetFileInfo(picture_->world()->models.UnitBlueprintPath(id))) return failed("there is no unit \"" + v["unit"].text + "\"");
    if (picture_->world()->figures.size() >= 200) return failed("200 units stand there already: unit_clear first");
    render::World::Figure f;
    f.unit = id;
    f.position = {x, picture_->GroundHeight(x, z) + static_cast<float>(v["lift"].NumberOr(0)), z};
    f.heading = static_cast<float>(v["heading"].NumberOr(0)) * kDegree;
    picture_->world()->figures.push_back(f);
    if (const auto trial = lightTrials_.find(id); trial != lightTrials_.end()) ShowLights(id, std::string(trial->second), &why);
    PoseFigures();
    return done("{\"units_placed\":" + Number(static_cast<double>(picture_->world()->figures.size())) + "}");
  }
  const render::MapData& m = picture_->world()->map;
  auto at = [&](float px, float pz) { return picture_->TerrainHeight(std::clamp(px, 0.0f, w), std::clamp(pz, 0.0f, h)); };
  const float ground = at(x, z), dx = (at(x + 1, z) - at(x - 1, z)) * 0.5f, dz = (at(x, z + 1) - at(x, z - 1)) * 0.5f;
  std::string layers;  // [texedit]
  for (const LayerThere& l : LayersAt(x, z))
    layers += (layers.empty() ? "" : ",") + std::string("{\"layer\":") + Number(l.layer) + ",\"share\":" + Number(l.share) + ",\"color\":" + (l.color[0] < 0 ? std::string("null") : Triple({l.color[0], l.color[1], l.color[2]})) + "}";
  return done("{\"layers\":[" + layers + "],\"x\":" + Number(x) + ",\"z\":" + Number(z) + ",\"height\":" + Number(ground) + ",\"water_depth\":" + Number(m.water.present ? std::max(0.0f, m.water.elevation - ground) : 0) +
              ",\"slope_degrees\":" + Number(std::atan(std::hypot(dx, dz)) / kDegree) + "}");
}

bool MapCommands::NextShot(double tick) {
  // (drawn at the size asked: the scene has its samples a pixel; 16 frames for the light to settle by that camera)
  // (at the second asked, not at the window's: two pictures of one moment differ only in what the water and clouds kept of the frames before)
  (void)tick;
  MarkPoints(shotPoints_);  // [ownmap]
  LayOutline(shots_[shot_].camera);  // [outline]
  return picture_->StartPhoto(shots_[shot_].camera, shotWidth_, shotHeight_, player_.On() ? player_.TickNow() : 1 + shotSeconds_ * 10, 1, 16);
}

bool MapCommands::GoOn(double tick) {
  std::string why;
  if (rockWork_) return GoOnRock();  // [rocks]
  if (queue_.front().name.starts_with("play_")) {  // (wound to its moment, and that drawn)
    if (player_.Seeking() || --settle_ > 0) return false;
    settle_ = 0;
    Done(PlayJson(queue_.front().name != "play_set"));
    return true;
  }
  if (queue_.front().name == "paint_open" || queue_.front().name == "paint_save") {  // [unitpaint]
    const auto skin = skins_.find(paintOpen_);
    if ((skin == skins_.end() || !skin->second->Shows(paintHidden_ ? UnitPaint() : *PaintOf(paintOpen_))) && ++paintWait_ < 300) return false;
    if (paintWait_ >= 300) return paintWait_ = 0, Failed(paintOpen_ + " could not be made ready to paint on"), true;
    paintWait_ = 0;
    std::string json;
    if (queue_.front().name == "paint_open") return Done(PaintJson(paintOpen_)), true;
    return SavePaint(paintOpen_, &why, &json) ? (Done(json), true) : (Failed(why), true);
  }
  if (queue_.front().name == "map_check") {  // [ownmap]
    const std::shared_ptr<const Checked> c = CheckNow();
    if (checking_.valid()) return false;
    if (!c || c->found.ways.empty()) return Failed("the map could not be checked"), true;
    std::string found, bad;
    for (const auto& f : c->found.findings)
      found += (found.empty() ? "" : ",") + std::string("{\"fault\":") + YesNo(f.fault) + ",\"text\":" + Quoted(f.text) + ",\"x\":" + Number(f.x) + ",\"z\":" + Number(f.z) + "}";
    for (const auto& [a, b] : c->badLinks) bad += (bad.empty() ? "" : ",") + std::string("[") + std::to_string(a) + "," + std::to_string(b) + "]";
    size_t can[4] = {};
    for (const uint8_t way : c->found.ways)
      for (size_t k = 0; k < 4; ++k) can[k] += way >> k & 1;
    auto percent = [&](size_t k) { return Number(std::round(1000.0 * static_cast<double>(can[k]) / static_cast<double>(c->found.ways.size())) / 10); };
    Done("{\"found\":[" + found + "],\"links_with_no_way\":[" + bad + "],\"percent_of_the_map\":{\"tanks\":" + percent(0) + ",\"walkers\":" + percent(1) + ",\"hover\":" + percent(2) + ",\"ships\":" + percent(3) + "}}");
    return true;
  }
  if (queue_.front().name == "point_fill") {  // [ownmap]
    const std::shared_ptr<const Checked> c = CheckNow();
    if (checking_.valid()) return false;
    if (!c || c->found.ways.empty()) return Failed("the map could not be looked over"), true;
    const JsonValue& v = queue_.front().values;
    Stage s = *ground_.stage;
    std::string mirror = Lower(v["mirror"].StringOr("")), json;
    std::vector<Spot> none;
    if (!Twins(mirror, 1, 1, {}, &none)) return Failed("mirror is none, turn, left_right, top_bottom or four"), true;
    bool any = false;
    if (Lower(v["what"].text) == "mass") {
      if (mirror.empty()) mirror = FairMirror(s, c->found);
      const int added = FillMass(&s, c->found, ground_.sculpture->Heights(ground_.sculpture->All(), true), ground_.own->heightScale, static_cast<int>(v["count"].NumberOr(6)) * s.Players(), mirror);
      any = added > 0;
      json = "{\"mass_added\":" + std::to_string(added) + ",\"mirror\":" + Quoted(mirror) + "}";
    } else {
      for (const std::string& kind : FillMarkers(&s, c->found)) {
        const size_t n = static_cast<size_t>(std::count_if(s.points.begin(), s.points.end(), [&](const Stage::Point& p) { return p.kind == kind; }));
        json += (any ? "," : "") + Quoted(kind) + ":" + std::to_string(n), any = true;
      }
      json = "{\"added\":{" + json + "}}";
    }
    if (s.points.size() > 5000) return Failed("a map has 5000 points at most"), true;
    if (any) ChangeStage("point_fill", std::move(s));
    Done(json);
    return true;
  }
  if (queue_.front().name != "view_shot") {  // map_open, or the map opened again for a layer's material
    if (settle_ > 0) {
      if (--settle_ > 0) return false;
      Done(again_ && queue_.front().name != "map_set" ? Layers() : Info());
      again_ = false;
      return true;
    }
    if (picture_->MapFailed(&why)) {
      picture_->CancelMap();
      opening_ = false;
      ground_ = before_;
      ServeOwn();  // [ownmap]
      again_ = false;
      Failed("the map did not open: " + why);
      return true;
    }
    if (!picture_->MapReady()) return false;
    StopPlay();
    std::vector<render::World::Figure> figures = again_ ? picture_->world()->figures : std::vector<render::World::Figure>();
    for (render::World::Figure& f : figures) f.position.y -= picture_->GroundHeight(f.position.x, f.position.z);
    const render::World::LightMarks marks = again_ ? picture_->world()->lightMarks : render::World::LightMarks();
    if (!picture_->SwapMap()) return false;
    opening_ = false;
    ShowHeights(true);
    for (render::World::Figure& f : figures) f.position.y += picture_->GroundHeight(f.position.x, f.position.z);
    if (!ownLight_) picture_->SetPhotoMoment(hour_, weather_, strength_, afterRain_ ? 1.0f : -1.0f);
    if (!again_) UnitShownNoMore(false);
    if (again_) picture_->world()->figures = figures, picture_->world()->lightMarks = marks, TryLightsAgain();  // (the same map: the view and the units stay)
    else rock_.reset(), rockFrom_.reset(), WholeMap(), undo_.clear(), redo_.clear();
    there_ = true;
    settle_ = 60;
    return false;
  }
  // view_shot
  std::vector<uint32_t> pixels;
  int w = 0, h = 0;
  if (!picture_->TakeDonePhoto(&pixels, &w, &h)) {
    if (picture_->PhotoAtWork()) return false;
    MarkPoints(false);  // [ownmap]
    Failed("the card had no room for the picture: a smaller size may do");
    return true;
  }
  MarkPoints(false);  // [ownmap]
  if (!WritePicture(shots_[shot_].file, pixels, w, h, &why)) {
    Failed("the picture could not be written: " + why);
    return true;
  }
  if (++shot_ < shots_.size()) {
    if (NextShot(tick)) return false;
    Failed("picture " + std::to_string(shot_ + 1) + " could not be begun");
    return true;
  }
  std::string out = "{\"map\":" + Quoted(ground_.map) + "," + Looks() + ",\"width\":" + Number(w) + ",\"height\":" + Number(h) + ",\"pictures\":[";
  for (size_t i = 0; i < shots_.size(); ++i) out += std::string(i ? "," : "") + "{\"file\":" + Quoted(shots_[i].file) + ",\"view\":" + View(shots_[i].camera) + "}";
  Done(out + "]}");
  return true;
}

}  // namespace maptool
