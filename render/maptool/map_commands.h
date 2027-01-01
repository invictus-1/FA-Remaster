// The map tool's commands: the one list that everything goes through - a program or a language model over the channel
// (map_channel.h), the window's keys, and later the panels. A command is a name and values in, a JSON object out.
//
// A command may take several frames (a map opening, pictures being made): commands are done one after another, in the order
// they came, and each answers when it is done. Nothing here takes a path: maps, units and pictures are named.
#pragma once
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../camera.h"
#include "../json.h"
#include "../layer_looks.h"
#include "../map_water.h"  // [mapwater]
#include "../planet_light.h"
#include "../world_picture.h"
#include "core/vfs.h"
#include "map_lights.h"
#include "map_own.h"
#include "map_play.h"
#include "map_paint.h"
#include "../prop_looks.h"
#include "../unit_look.h"
#include "map_props.h"
#include "rock_maker.h"
#include "map_units.h"
#include "unit_faces.h"
#include "unit_paint.h"
#include "unit_parts.h"
#include "map_sculpt.h"
#include "map_textures.h"
#include "sim/map_check.h"

namespace maptool {

class SaveSet;  // (save_set.h)

using Answer = std::function<void(bool ok, const std::string& json)>;  // json: the result's object, or the error as a JSON string

// One of a command's values.
struct Value {
  const char* name;
  const char* type;  // number, text, yesno, views (a list of cameras), colour (three numbers), points (a list of pairs), sections (a list of objects), names (a name or a list of names)
  bool needed;
  double low, high;  // a number's
  const char* what;
};
// [outside] A command that another part of the tool adds (the interface's sounds): listed and its values checked as the others'.
// run: at once, on the window's thread; `json` the result's object, or false and `why`. It is in no undo of the map's.
struct OutsideCommand {
  const char* name;
  const char* what;
  std::vector<Value> values;
  std::function<bool(const render::JsonValue& values, std::string* json, std::string* why)> run;
};

std::string Quoted(const std::string& text);  // as a JSON string

class MapCommands {
 public:
  // `work`: the tool's own folder; pictures are written to its "shots". Without a `vfs` it is good for List alone.
  MapCommands(render::WorldPicture* picture, moho::Vfs* vfs, const std::string& work);

  // The list as JSON (each command's name, what it does, its values): what `help` answers, and --commands prints.
  std::string List() const;
  // [viewer] Only looking (--viewer): every other command is not there, neither in the list nor when it is called. Set before the first command.
  bool viewer = false;
  bool shaping = false;  // (with viewer) and shaping maps, kept in the work folder (--shape-maps); no unit's parts, paint or lights
  std::vector<std::string> trial;  // [viewer] the units whose model on trial is shown (status)
  // [outside] Adds commands; one whose name is taken is left out. --commands adds them too, with no game files and no work folder:
  // adding must open and read nothing.
  void Add(std::vector<OutsideCommand> commands);
  // [landmaker] (land_runs.h) Whether there is a map of this name; a map whose files were mounted since the start put in the list (its
  // virtual path; false: no such file, or one of its name is there).
  bool HasMap(const std::string& name) const;
  bool TakeMap(const std::string& path);
  // [plantmaker] (plant_runs.h) A prop put into the player's own (PropFolder) since the start: found and listed from now on. False: it is not there.
  bool TakeProp(const std::string& name);
  std::string Texconv() const;  // [plantmaker] (map_rocks.cpp) the texconv.exe there is: `texconv`, or the one beside the program; "": none

  // Puts a command in the queue. Its values are checked first: a wrong one is answered at once. `by`: who asks for it, "window"
  // (a key, a panel) or "channel" (another program).
  void Run(const std::string& name, const render::JsonValue& values, Answer answer, const char* by = "window");
  // Once a frame, after the window's picture: goes on with the command at work and begins the next ones.
  void Step(double tick);
  bool Busy() const { return !queue_.empty(); }
  bool Quit() const { return quit_; }

  // The window's camera (the mouse and the keys change it too); held on the map by Settle.
  render::Camera camera;
  void Settle();
  std::string texconv;  // [rocks] Microsoft's texconv.exe, for the textures of what is saved ("": the one beside the program, if any)
  float lift = 0;  // [unitpaint] how far above the ground the place it looks at is, world units
  float windowShape = 16.0f / 9.0f;  // the window's width by its height, for a unit put in its frame
  // The map shown; empty while there is none.
  std::string MapName() const { return there_ ? ground_.map : std::string(); }
  // The graphics device was lost (WorldPicture::DeviceLost), or it is back and the map did not open again with it: until Recover says
  // true there is no world, and neither Step nor Settle may be called. Each call tries on; `why` empty: the map is opening (it needs
  // the window's frames).
  bool Gone() const { return picture_->DeviceLost() || (there_ && !picture_->world()); }
  bool Recover(std::string* why);
  // In place of Step meanwhile: what is asked for is answered with why it cannot be done; quit with discard is done.
  void StepAway();
  bool RockOpen() const { return rock_ != nullptr; }

  // What the panels show, without asking by a command (all of it as of the last Step).
  int UndoSteps() const { return static_cast<int>(undo_.size()); }
  // Where the sitting stands in all its changes: as UndoSteps, but it goes on past the thousand steps that are kept.
  int UndoPlace() const { return undoGone_ + static_cast<int>(undo_.size()); }
  int RedoSteps() const { return static_cast<int>(redo_.size()); }
  bool Unsaved() const { return ground_.Unsaved(); }
  // [surroundcam] How high a camera's target stands over the ground it is measured from (as View says it, and as `lift` is kept): past the
  // map's edge the surround's ground where it is drawn, else the map's.
  float HeightOver(const render::Camera& c) const;
  // The last command that changed something (also the light, what is shown, another map); number: how many did so far.
  struct Last {
    std::string command, by;
    unsigned number = 0;
  };
  const Last& LastChange() const { return last_; }
  const render::LayerLooks& LayerValues() const { return ground_.layers; }  // ("" as a material or blend: the map's own)
  const render::PlanetLight& Planet() const { return ground_.planet; }
  // [texedit] The ground layers at a place of the map, the one seen most first: how much of it is seen (the wide tint over all left out),
  // and its texture's own colour there (the first below 0: not known), for layer_edit's pick.
  struct LayerThere {
    int layer;
    float share;
    float color[3];
  };
  std::vector<LayerThere> LayersAt(float x, float z);
  const render::PropLooks& PropColours() const { return ground_.propLooks; }  // [proplooks]
  const std::string& ShownAs() const { return ground_.shown; }              // ours, map, game
  struct Light {
    bool own = true;                // the map's own light: the rest is what was last asked for
    float hour = 12, strength = 0.5f;
    int weather = 1;                // of WorldPicture::WeatherKinds
    bool afterRain = false;
  };
  // [unitpage] Every unit there is (what unit_list lists; read once, when first asked for); and the one unit_show shows ("": none).
  const std::vector<UnitKind>& UnitsThere();
  // [unitlook] What is tried on a unit (its id in lower case).
  render::UnitLook UnitLookOf(const std::string& unit) const {
    const auto at = unitLooks_.find(unit);
    return at == unitLooks_.end() ? render::UnitLook() : at->second;
  }
  const std::string& UnitShown() const { return unitShown_; }
  // [unitlights] Under a pixel of a picture of the window's camera: where that is on a unit that stands there (`position`, `bone`, `turn` and `tilt`
  // are what lights_add takes; a light there faces away from the surface); and the number of a light drawn there (0: none).
  struct HullPoint {
    std::string unit, bone;
    render::Vec3 position, at;  // in the list's terms; in the world
    float turn = 0, tilt = 0;
    render::Vec3 on, out;  // [unitpaint] on the model at rest, model units: the place, and outward there
    int number = -1;       // the bone's, of Model::bones
  };
  bool HullAt(float px, float py, float width, float height, HullPoint* hit) const { return there_ && HullUnder(camera.PixelRay(px, py, width, height), "", hit); }
  int LightAt(float px, float py, float width, float height, std::string* unit) const { return there_ ? LightUnder(camera, px, py, width, height, unit) : 0; }
  // [unitpaint] The unit paint_open opened ("": none); a unit's paint (never null; every change puts a new one in its place: keep the pointer);
  // whether it is shown, and has changes paint_save has not kept.
  const std::string& PaintOpen() const { return paintOpen_; }
  std::shared_ptr<const UnitPaint> PaintOf(const std::string& unit) const {
    static const std::shared_ptr<const UnitPaint> none = std::make_shared<UnitPaint>();
    const auto at = paints_.find(unit);
    return at == paints_.end() ? none : at->second;
  }
  bool PaintShown() const { return !paintHidden_; }
  // The units (and effects by themselves) whose lights or effects were tried and not written by lights_save or play_save: "" for none.
  std::string TriesUnsaved() const;
  // What of a unit's saved paint and parts has no place on its model any more and was left out when they were read: "" for nothing.
  std::string LeftOut(const std::string& unit) const;
  bool PaintUnsaved(const std::string& unit) const {
    const auto at = paintSaved_.find(unit);
    return at == paintSaved_.end() ? !PaintOf(unit)->layers.empty() : !(*at->second == *PaintOf(unit));
  }
  // Under a pixel of a picture of the window's camera: the open unit's surface, its place on its texture (0..1), and the stroke there
  // (`more`: that many world units round a stroke count as it; 0: none).
  struct PaintSpot {
    std::string unit, bone;
    render::Vec3 at, on;  // in the world; on the model
    float u = 0, v = 0;
    uint32_t stroke = 0;
  };
  bool PaintAt(float px, float py, float width, float height, float more, PaintSpot* spot) { return there_ && !paintOpen_.empty() && PaintSpotOn(camera.PixelRay(px, py, width, height), more, spot); }
  // Outlines in the world, lines to draw: of a stroke there is, and of one paint_add would make (`values`: paint_add's; `pixels`: of the
  // window's view). Nothing is painted.
  std::vector<std::vector<render::Vec3>> PaintLinesOf(uint32_t id) const;
  struct Trace;  // [lines] (map_lines.cpp) the guide of lines_trace
  std::vector<render::Vec3> PaintPointsOf(uint32_t id) const;  // [lines] a stroke's own places, where the unit stands (dots to drag: paint_point)
  std::vector<std::vector<render::Vec3>> PaintPreview(const render::JsonValue& values, const std::vector<std::pair<float, float>>& pixels, float width, float height) const;
  // The open unit's texture as it is worn now, to draw as a picture (none: not there yet); `what`: PaintSheet::Color, Relief or Material.
  render::gfx::Texture PaintedSheet(PaintSheet::Ink what = PaintSheet::Color) const {
    const auto at = skins_.find(paintOpen_);
    return at == skins_.end() ? render::gfx::Texture() : at->second->Worn(what);
  }
  // [unitparts] The kits there are (read once); a unit's parts (never null; every change puts a new one in its place: keep the pointer), one as
  // it was made (null: none), whether they are shown, and have changes part_save has not kept (part_list first reads what it kept).
  const std::vector<Kit>& Kits();
  std::shared_ptr<const UnitParts> PartsOf(const std::string& unit) const {
    static const std::shared_ptr<const UnitParts> none = std::make_shared<UnitParts>();
    const auto at = parts_.find(unit);
    return at == parts_.end() ? none : at->second;
  }
  // Styles: parts' values kept under a name (part_style), for part_add's `style`; their points are empty.
  const std::map<std::string, UnitPart>& PartStyles();
  std::shared_ptr<const MadePart> MadeOf(const std::string& unit, uint32_t id) const;
  bool PartsShown() const { return !partsHidden_; }
  bool PartsUnsaved(const std::string& unit) const {
    const auto at = partsSaved_.find(unit);
    return at == partsSaved_.end() ? !PartsOf(unit)->parts.empty() : !(at->second->parts == PartsOf(unit)->parts);
  }
  // The part under a pixel of a picture of the window's camera (0: none, or the unit itself is nearer). In the world, as the unit is posed: a
  // part's outlines, lines to draw (a wire's: its middle); its places (`point` of part_set, from 1), for dots to drag; and the outlines of one
  // part_add would make (`values`: part_add's; `pixels`: of the window's view; a wire's first place alone: its socket). Nothing is changed.
  uint32_t PartAt(const std::string& unit, float px, float py, float width, float height) const { return there_ ? PartUnder(camera.PixelRay(px, py, width, height), unit) : 0; }
  std::vector<std::vector<render::Vec3>> PartLinesOf(const std::string& unit, uint32_t id) const;
  std::vector<render::Vec3> PartHandles(const std::string& unit, uint32_t id) const;
  // [oldparts] The old parts at a place of the model (its own units; part_old's), in the world as the unit is posed: the place, the way out of
  // the unit there (one long; for a camera that looks at it), and their edges, lines to draw: what part_replace would change. Kept: can be asked each frame.
  struct OldSeen {
    bool there = false;
    render::Vec3 at, outward;
    std::vector<std::vector<render::Vec3>> lines;
  };
  OldSeen OldPartSeen(const std::string& unit, render::Vec3 place, bool alike, bool mirror, bool with = true);
  // [turrets] What of a turret can be taken hold of, where it is now; and what its value becomes as the mouse drags it from a pixel to another (for part_turret, with again).
  std::vector<TurretGrip> PartGrips(const std::string& unit, uint32_t id) const;
  float GripValue(const std::string& unit, uint32_t id, const std::string& grip, float startValue, std::pair<float, float> from, std::pair<float, float> to, float width, float height) const { return GripValue(camera, unit, id, grip, startValue, from, to, width, height); }
  float GripValue(const render::Camera& seen, const std::string& unit, uint32_t id, const std::string& grip, float startValue, std::pair<float, float> from, std::pair<float, float> to, float width, float height) const;
  std::vector<std::vector<render::Vec3>> PartPreview(const std::string& unit, const render::JsonValue& values, const std::vector<std::pair<float, float>>& pixels, float width, float height);
  // How a unit's bones are turned (unit_pose), by bone in lower case.
  BoneTurns PoseOf(const std::string& unit) const {
    const auto at = unitPoses_.find(unit);
    return at == unitPoses_.end() ? BoneTurns() : at->second;
  }
  // [props] What can be placed on the map shown (what prop_list lists); all that we placed; the number of the one of ours under a pixel of a
  // picture of the window's camera (0: none); its box's corners (bit 0 of a corner's number: its far x, bit 1: y, bit 2: z); and where the land
  // is under that pixel, outside the map too.
  const std::vector<PropKind>& PropsThere();
  const render::OverlayProps& Props() const { return *ground_.props; }
  uint32_t PropAt(float px, float py, float width, float height) const;
  bool PropBox(uint32_t number, render::Vec3 corners[8]) const;
  bool LandAt(float px, float py, float width, float height, render::Vec3* at) const;
  // [effectspage] What weapon_list and effect_list list: a unit's weapons (but the ones it dies with), and the effects that can be played alone.
  struct WeaponKind {
    std::string label, name, shoots, at;  // shoots: its shot's id, or beam; at: land, water, air, underwater, shots (what it can hit, commas between)
    float reach = 0, nearest = 0, turn = 0;  // turn: degrees to the unit's right where its middle points (a ship's rear turret 180)
    bool order = false;                   // fired by an order (overcharge, a nuke)
    bool nuke = false, lobs = false;      // lobs: up a high arc, or it can hardly look up (too near, its barrel cannot rise that far)
    bool grabs = false;                   // (a tractor arm: it takes a unit)
    bool plays = true;                    // (one that shoots down shots has nothing to fire at; helpers of the scripts fire nothing)
  };
  std::vector<WeaponKind> WeaponsOf(const std::string& unit);
  struct EffectKind {
    std::string name, kind;  // kind: group (the game's name for effects that go together), emitter, shot, entity (a nuke's and its like)
    bool ours = false;
  };
  const std::vector<EffectKind>& EffectsThere();
  // [ownmap] What stands on the map shown: of a map of our own all of it (Own), of another its points, locked. Never null while a map is shown.
  // Every change puts a new one in its place: keep the pointer, not what it points to.
  std::shared_ptr<const Stage> OnStage() const { return ground_.stage; }
  bool Own() const { return ground_.own != nullptr; }
  std::vector<std::string> OwnMaps() const;  // their names
  // The standing unit under a pixel of a picture of the window's camera (0: none); its box's corners as PropBox's.
  uint32_t StandAt(float px, float py, float width, float height) { return there_ ? StandUnder(camera.PixelRay(px, py, width, height)) : 0; }
  bool StandBox(uint32_t number, render::Vec3 corners[8]);
  // The engine's check of the map as it is now (sim/map_check.h), made on a thread: asked for every frame while it is shown, it follows
  // the changes. Null until the first one of this map is done.
  struct Checked {
    moho::MapCheck found;
    std::vector<std::pair<uint32_t, uint32_t>> badLinks;  // no way between the two points, by their numbers
    unsigned number = 0;                                  // (another check: another number)
  };
  std::shared_ptr<const Checked> CheckNow();
  // [deathtest] What plays (On: whether anything does), and what is tried on it (by part; of Player::Key: a death's the unit's id).
  const Player& Play() const { return player_; }
  EffectTries TriesOf(const std::string& unit) const {
    const auto at = effectTries_.find(unit);
    return at == effectTries_.end() ? EffectTries() : at->second;
  }
  // The tick to draw: `tick`, or while something plays that play's, which goes on by `seconds`.
  double TickFor(float seconds, double tick);
  Light LightNow() const { return {ownLight_, hour_, strength_, weather_, afterRain_}; }

 private:
  struct Change;
  struct Job {
    std::string name;
    render::JsonValue values;
    Answer answer;
    std::string by;
  };
  struct Shot {
    render::Camera camera;
    std::string file;
  };
  // True: the command at the queue's front is done (and answered).
  bool Begin(double tick);
  bool GoOn(double tick);
  void Done(const std::string& json);
  void Failed(const std::string& why);
  bool HaveMap() const { return there_; }
  bool CameraFrom(const render::JsonValue& v, float shape, render::Camera* c, std::string* why) const;
  bool FrameUnit(const render::JsonValue& v, float shape, render::Camera* c, std::string* why) const;
  bool NextShot(double tick);
  void WholeMap();
  std::string View(const render::Camera& c) const;
  std::string Info() const;
  std::string Looks() const;
  std::string Layers() const;
  std::string OverlayFile(const char* name = "materials.json") const;  // of the open map, in the tool's "overlays"
  // The changes saved for ground_'s map; its sculpture is made anew (`keep`: what is protected).
  bool ReadOverlay(const std::string& keep, std::string* why);
  // The ground as ground_ says: at once, or (`*again`) by opening the map again, where another material, the
  // game's own ground or other decals are asked for. False: that failed.
  bool ShowGround(bool* again);
  render::LayerLooks Shown() const { return ground_.shown == "ours" ? ground_.layers : render::LayerLooks(); }
  render::WaterColours ShownWater() const { return ground_.shown == "ours" ? ground_.water : render::WaterColours(); }  // [mapwater]
  bool OpenMap(const std::string& path);
  // The heights as ground_ says, and the protected ground's colour: on the map shown now (`fresh`: just opened, with the file's).
  void ShowHeights(bool fresh);
  bool ShowPatch(const Sculpture::Patch& patch);
  void ShowPaint(const render::PaintRect& samples);
  // A stroke's path: its points, or the ground under its pixels.
  // `beyond`: the land outside the map counts too.
  bool PathFrom(const render::JsonValue& v, std::vector<std::pair<float, float>>* points, std::string* why, bool beyond = false) const;
  // False: `again` is asked for, and the last change was no such stroke of the one who asks now.
  bool MayReplace(const render::JsonValue& v, std::string* why) const;
  std::string Protection() const;
  // Where a line of sight meets the ground (`far`: how far along it); false: nowhere, or (not `beyond`) outside the map.
  bool Under(const render::Ray& ray, bool beyond, render::Vec3* at, float* far = nullptr) const;
  bool DoProps(const std::string& name, const render::JsonValue& v);  // (true: it was one of the prop commands, and is done)
  void ChangeProps(Change change);
  bool LayUnit(const render::JsonValue& v, std::string* why, std::string* json);  // [unitlook] (unit_layer_set, unit_look_get)
  bool DressUnit(const render::JsonValue& v, std::string* why, std::string* json);  // [unitmaterials] (unit_material_set)
  bool SaveUnitLook(const render::JsonValue& v, std::string* why, std::string* json);  // (unit_look_save)
  bool UnitOf(const render::JsonValue& v, std::string* unit, std::string* why);
  void ChangeUnitLook(const std::string& unit, const render::UnitLook& look, bool again);
  std::string UnitLookJson(const std::string& unit);
  void ShowUnitLook(const std::string& unit, const render::UnitLook& look);
  bool ColourProps(const render::JsonValue& v, std::string* why);  // [proplooks] (prop_color)
  // [texedit] layer_edit's values into a layer's; layer_colors; material_save and material_remove. MaterialFolder: one's own materials.
  TextureColours textures_;
  bool EditTexture(const render::JsonValue& v, render::LayerLook* l, std::string* why);
  bool LayerColours(const render::JsonValue& v, std::string* why, std::string* json);
  bool KeepMaterial(const render::JsonValue& v, std::string* why, std::string* json);
  bool IsMaterial(const std::string& name);
  std::string MaterialFolder() const { return work_ + "/materials"; }
  void ShowProps();
  // [rocks] (map_rocks.cpp) The rock being made (null: none) stands as one more prop that is in no list; a player's own props.
  struct RockTry;
  std::shared_ptr<RockTry> rock_;
  std::shared_ptr<const RockSurface> rockSurface_, rockGround_;  // (the last materials read: its stone, what lies at its foot)
  std::shared_ptr<const RockValues> rockFrom_;      // its values before the drafts of the slider that moves now
  bool DoRocks(const std::string& name, const render::JsonValue& v);  // (true: it was one of them, and is done)
  bool MakeTried(const RockValues& values, bool draft, std::string* why);
  // The whole one takes up to a second: rock_open, rock_set, undo and redo have it made beside the pictures, rock_save and rock_more
  // also written and packed there, and answer once it is there.
  struct RockWork;
  std::shared_ptr<RockWork> rockWork_;  // (null: none is being made)
  struct RockBytes;  // (a material's two files as they are, to be unpacked beside the pictures)
  bool RockBytesOf(const std::string& material, const std::shared_ptr<const RockSurface>& kept, RockBytes* out, std::string* why);
  bool BeginRock(const RockValues& values, const std::shared_ptr<RockWork>& work, std::string* why);
  bool BeginUndoneRock(const RockValues& values, const std::string& answer);  // (true: begun, or answered that it cannot be)
  bool GoOnRock();  // false: not done yet
  void ShowTried(const RockValues& values, RockFiles made, bool whole);
  void RocksKept(RockWork* work, bool made);
  std::string RockOpened(const std::shared_ptr<RockTry>& fresh);  // (its answer)
  std::string RockWasSet(const RockValues& values);
  void AddTried(render::OverlayProps* props);
  void CloseRock(bool back);  // (`back`: the view as it was before)
  void UndoRock(const std::shared_ptr<const RockValues>& values);
  std::string RockJson() const;  // (without its last bracket)
  bool RockSurfaceOf(const std::string& material, std::shared_ptr<const RockSurface>* kept, std::string* why);
  bool IsRockMaterial(const std::string& name);
  static bool OfOwnProp(const std::string& path, const std::string& name);  // [plantmaker]
  std::string PropFolder() const { return work_ + "/props"; }
  static std::string OwnPropPath(const std::string& name);
  std::vector<std::string> OwnProps() const;  // (their names)
  void ServeProp(const std::string& name);
  // The files of the player's own props that stand on the open map, for a copy in `folder` (one folder each): their paths and bytes.
  // A copy of the map's that is another prop of the same name (made on another computer, or before one's own was made anew) is put aside first.
  bool OwnPropFiles(const std::string& folder, std::vector<std::pair<std::string, std::string>>* files, std::string* why);
  void FetchOwnProps(const std::string& folder);
  bool OtherProp(const std::string& theirs, const std::string& name) const;  // whether the files of the map's copy differ from one's own of that name
  std::string PropsAside() const;                                            // (for a save's answer)
  std::vector<std::string> propsAside_;                                      // the folders the last save put aside
  std::string Prop(const render::OverlayProp& p) const;
  bool ShowUnit(const render::JsonValue& v, std::string* why, std::string* json);  // [unitpage] (unit_show)
  void UnitShownNoMore(bool back);  // (`back`: the units and the view as they were before)
  // [unitlights] lights_reload, lights_show, lights_get (true: it was one of them, and is done); a unit's lights as they are, as the answer;
  // the lights on trial of every unit that stands there put on again (a map just opened has the units' own).
  bool DoLights(const std::string& name, const render::JsonValue& v);
  std::string Lights(size_t figure) const;  // (its number in World::figures)
  bool TrialText(const std::string& unit, std::string* text, std::string* why) const;
  bool ShowLights(const std::string& unit, const std::string& text, std::string* why);  // ("": the unit's own file)
  bool ChangeLights(const std::string& unit, const std::string& text, bool again, std::string* why);
  bool EditLight(const render::JsonValue& v, const std::string& unit, LightEntry* light, std::string* why) const;
  bool PoseUnit(const render::JsonValue& v, const std::string& unit, std::string* why, std::string* json);  // (unit_pose)
  void PoseFigures();
  const Hull* HullOf(size_t figure) const;  // (null: its mesh cannot be read)
  bool HullUnder(const render::Ray& ray, const std::string& unit, HullPoint* hit) const;
  int LightUnder(const render::Camera& c, float px, float py, float width, float height, std::string* unit) const;
  // What of a light falls on the unit itself (a part of lights_get's answer), and what is wrong with its place.
  std::string OnItself(size_t figure, size_t light, std::vector<std::string>* warnings) const;
  void TryLightsAgain();
  // [deathtest] death_play and the play_ commands (*over false: it is done once the play is wound to its moment).
  bool DoPlay(const std::string& name, const render::JsonValue& v, bool* over);
  bool StartWeapon(const render::JsonValue& v, std::string* why);  // [effectspage]
  bool StartEffect(const render::JsonValue& v, std::string* why);
  std::string PlayFile() const;
  // [ownmap] map_new, map_set and the point_ and stand_ commands (true: it was one of them, and is done).
  bool DoStage(const std::string& name, const render::JsonValue& v);
  bool DoAreas(const std::string& name, const render::JsonValue& v);  // [areas]
  bool MakeMap(const render::JsonValue& v, std::string* why);  // (map_new: written, not opened)
  bool ReadOwn(const std::string& name, std::string* why);     // into ground_
  bool SaveOwn(std::string* why);
  void ServeOwn();  // the open map's file, for all that reads one
  std::string OwnFolder() const { return work_ + "/maps"; }
  std::string StandJson(const Stage::Unit& u) const;
  bool Places(const render::JsonValue& v, std::vector<Spot>* places, std::string* why) const;  // points, pixels, or x and z; and their twins
  void ChangeStage(const std::string& command, Stage stage, uint32_t of = 0, bool again = false);
  void ShowStage();
  void MarkPoints(bool show);  // the points and links drawn, for a picture
  const UnitSeat& SeatOf(const std::string& unit);
  void Seat(const Stage& s, const std::string& unit, float* x, float* z);  // onto the game's grid, or onto a resource
  uint32_t StandUnder(const render::Ray& ray);
  // [unitpaint] the paint_ commands (*over false: GoOn answers).
  bool DoPaint(const std::string& name, const render::JsonValue& v, bool* over);
  bool PaintPath(const render::Camera& from, const std::vector<std::pair<float, float>>& pixels, float width, float height, const std::string& unit, const std::string& kind, std::vector<PaintPoint>* path, std::string* why) const;
  std::vector<std::pair<float, float>> SnapPixels(const render::Camera& from, const std::vector<std::pair<float, float>>& drawn, float width, float height, const std::string& unit, float degrees) const;
  bool OnFaces(const render::JsonValue& v, const render::Model& model, const std::shared_ptr<const render::UnitSurface>& surface, UnitStroke* s, std::string* why) const;
  bool ContourWay(const render::JsonValue& v, const render::Model& model, const std::shared_ptr<const render::UnitSurface>& surface, UnitStroke* s, std::string* why) const;
  mutable std::pair<std::shared_ptr<const render::UnitSurface>, std::shared_ptr<const UnitFaces>> faces_;
  bool NewStroke(const render::JsonValue& v, const std::string& unit, UnitStroke* stroke, std::string* why) const;  // (its points left out)
  bool PaintSpotOn(const render::Ray& ray, float more, PaintSpot* spot);
  std::vector<std::vector<render::Vec3>> PaintLines(const std::string& unit, const UnitStroke& stroke) const;
  std::string PaintJson(const std::string& unit);
  std::string PaintFile(const std::string& unit, const char* what) const;
  bool ReadPaint(const std::string& unit, std::string* why);
  bool SavePaint(const std::string& unit, std::string* why, std::string* json);
  void ChangePaint(const std::string& unit, UnitPaint paint, bool again);
  void DrawPaint(render::gfx::Device& device);
  std::map<std::string, std::shared_ptr<const UnitPaint>> paints_, paintSaved_;
  // By the file a unit's paint or parts were read from: how many strokes or parts of it were left out. A save would write the file
  // without them: before the first one, KeepWhole puts a copy of the file aside, and of those written with it (`with`).
  std::map<std::string, int> leftOut_;
  bool KeepWhole(const std::string& file, const std::vector<std::string>& with, std::string* json, std::string* why);
  std::map<std::string, std::unique_ptr<UnitSkin>> skins_;  // of those that stand there
  std::string paintOpen_;
  bool paintHidden_ = false;
  int paintWait_ = 0;  // frames waited for its textures
  // [outline] (map_outline.cpp) unit_outline: the original's outline over the unit shown.
  struct Outline;
  std::shared_ptr<Outline> outline_;
  bool DoOutline(const std::string& name, const render::JsonValue& v);
  void LayOutline(const render::Camera& from);  // all the tool's own lines
  void LayOriginal(const render::Camera& from);
  // [lines] (map_lines.cpp) Armour lines by hand: the original's own painted lines as a guide over the unit (lines_trace), what is drawn
  // snapped to it and to the lines already there, lines changed point by point (paint_point, paint_join), a layout of plates made lines
  // (lines_import).
  std::shared_ptr<const Trace> trace_;
  bool traceShown_ = false;
  bool DoLines(const std::string& name, const render::JsonValue& v);
  // [generate] (map_generate.cpp) Armour lines made by a faction's rules on a plate, a section of one or the whole unit (line_maker.h), kept as
  // a set with its values and made again with others; what is there already is built round.
  bool DoGenerate(const std::string& name, const render::JsonValue& v);
  static std::string LineSetsJson(const UnitPaint& paint, const render::Model& model, bool points);  // (a list)
  static int ReadLineSets(const render::JsonValue& list, const render::Model& model, UnitPaint* paint);  // (how many lost places)
  std::pair<std::shared_ptr<const render::UnitSurface>, std::map<float, std::shared_ptr<const UnitFaces>>> plates_;  // by bend
  // [lines] The original's own painted lines in its colour texture (a byte a pixel, 255 on a line), as the paint's wipe finds them; kept by unit.
  struct OldLines {
    float contrast = 0;
    int width = -1, w = 0, h = 0, reach = 2;
    std::vector<uint8_t> marks;             // [generate] 1: a painted mark, a vent or a lamp: a made line stops there
    std::vector<uint8_t> field;            // [generate] an Aeon unit's painted colour fields: 2 the army's colour, 1 light plates, 0 dark works
    std::vector<uint8_t> mask, side;       // (128: in a vent or a tread, or a speck: wiped only under what is drawn); 255 where the army's colour lies
    std::string why;
  };
  std::map<std::string, std::shared_ptr<const OldLines>> oldLines_;
  std::shared_ptr<const OldLines> OldLinesOf(const std::string& unit, float contrast, int width);
  void LayTrace(const render::Camera& from);
  // A drawn line's or contour's points moved onto the lines there within `reach` (model units): its ends onto another line's end or side, the
  // rest onto the guide; a path whose ends lie on one guide line follows it between them. Answers what it did ("": nothing).
  std::string SnapToLines(const render::JsonValue& v, const std::string& unit, float reach, UnitStroke* s) const;
  float SnapReach(const render::JsonValue& v, const render::Camera& from, float height, const std::string& unit) const;
  // [unitparts] (map_parts.cpp) The part_ commands.
  bool DoParts(const std::string& name, const render::JsonValue& v);
  struct PartBench;
  bool KeepStyle(const std::string& name, const UnitPart* part, std::string* why);  // (null: that one away)
  PartBench* BenchOf(const std::string& unit);  // (null: its mesh cannot be read)
  const Kit* KitOf(const std::string& name);
  std::string FactionOf(const std::string& unit) const;
  std::vector<Turret> TurretsOf(const std::string& unit) const;
  std::shared_ptr<const MadePart> MakePart(const std::string& unit, const UnitPart& part, bool rough, std::string* why);
  bool NewPart(const render::JsonValue& v, const std::string& unit, UnitPart* part, bool* wire, std::string* why);  // (its points left out)
  bool PartPlaces(const render::JsonValue& v, const std::string& unit, bool wire, std::vector<PaintPoint>* points, std::string* why) const;
  bool ChangeParts(const std::string& unit, UnitParts parts, bool again, std::string* why);
  void PutParts(const std::string& unit, const std::shared_ptr<const UnitParts>& parts);
  void ShowParts();
  struct WeaponBarrels {  // [barrels]
    int number = 0;  // of the blueprint's weapons, from 1
    std::string name;
    std::vector<OldBarrel> barrels;
    std::vector<std::string> muzzles;
  };
  std::vector<WeaponBarrels> BarrelsOf(const std::string& unit);
  struct OldTurret {  // [turrets]
    std::string yaw, pitch;
    std::vector<int> weapons;
    std::string name;
    std::vector<PaintPoint> place;  // (UnitPart::points)
    float thick = 0, reach = 0, pitchFrom = 0, pitchTo = 0;
    bool down = false, steep = false, air = false, missiles = false;
    float share = 0;  // of the unit's surface
    render::Vec3 low, high;
    bool Like(const OldTurret& o) const;
  };
  std::vector<OldTurret> OldTurretsOf(const std::string& unit);
  const PartMaker& PartMakerOf(const std::string& unit);
  std::string TurretPreset(const std::string& unit, const Kit& kit, const OldTurret& turret) const;
  bool DoTurret(const std::string& name, const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);
  // [treads] The strip of links the parts of a unit have on their belts, as it is drawn; and how far the unit has driven here, world units (each side: +x first).
  struct Belt {
    UnitPart of;
    std::vector<KitRole> tones;
    int links = 1;
    float linkLength = 1;
    std::shared_ptr<const render::FigureSheet> sheet;
  };
  std::map<std::string, Belt> belts_;
  double driven_[2] = {0, 0}, drivenAlong_ = 0, driveSeen_ = 0;
  float driveSpeed_ = 0, driveTurn_ = 0, driveApart_ = 1;  // world units a second; degrees a second; its treads' middles apart
  std::shared_ptr<const render::FigureSheet> BeltSheet(const std::string& unit, const UnitPart& part);
  bool SaveStrip(const std::string& unit, const UnitPart& part, SaveSet* files, std::string* json, std::string* why);
  void DriveOn();
  bool TreadsRun(const std::string& unit) const;
  std::string TreadPreset(const std::string& unit, const Kit& kit, const char* kind) const;
  bool DoTread(const std::string& name, const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);
  double lightsAt_ = -1;  // [smalllights] (0 and on: they stand still at that second)
  bool EditPart(const render::JsonValue& v, const std::string& unit, UnitPart* p, std::string* why) const;
  bool DoLight(const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);
  // [thrusters]
  struct Exhaust {
    int bone = 0;
    std::string from;  // beam: its blueprint hangs an exhaust beam on it; name: its name says so
  };
  std::vector<Exhaust> ExhaustsOf(const std::string& unit);
  std::string exhaustsShown_;  // the unit whose exhaust bones are drawn
  render::Vec3 exhaustLow_, exhaustHigh_;  // its surface at rest, world units
  void LayExhausts();
  bool DoThruster(const std::string& name, const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);
  bool DoWing(const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);  // [wings]
  // [flames]
  std::string flamesShown_;  // the unit whose engines' flames are drawn
  float flamePower_ = 1;     // 0 at rest (idle) to 1 full
  std::string FlameOf(const std::string& unit, const UnitPart& engine, FlameLook* look);  // its flame with every value said; the preset's name it came from
  void LayFlames();
  bool DoFlame(const render::JsonValue& v, const std::string& unit, std::string* json, std::string* why);
  struct HiddenFaces;
  void HideFaces(render::gfx::Device& device);
  std::vector<uint32_t> HiddenOf(const std::string& unit) const;
  struct ShownFace {  // [oldparts]
    OldFace face;
    float share = 0;       // of what is sharp enough
    bool painted = false;  // in a colour of ours
  };
  std::vector<ShownFace> OldFacesOf(const std::string& unit);
  std::string OldJson(const std::string& unit, size_t most);
  struct OldKept {  // (OldPartSeen's last)
    std::shared_ptr<const render::UnitSurface> of;
    UnitPart part;
    render::Vec3 place;
    std::vector<std::vector<PaintPoint>> lines;
  } oldKept_;
  std::string oldShown_;  // the unit shown so
  float oldEnough_ = 400;
  std::map<std::string, std::shared_ptr<HiddenFaces>> hiddenFaces_;
  bool ReadParts(const std::string& unit, std::string* why);
  bool SaveParts(const std::string& unit, std::string* why, std::string* json);
  uint32_t PartUnder(const render::Ray& ray, const std::string& unit) const;
  std::string PartJson(const std::string& unit, const UnitPart& part, bool points);
  std::string PartsJson(const std::string& unit);
  std::string PiecesFile(const std::string& unit, const char* what) const;
  std::shared_ptr<const std::vector<Kit>> kits_;
  std::vector<std::string> kitsWrong_;
  std::shared_ptr<std::map<std::string, UnitPart>> partStyles_;
  std::map<std::string, std::shared_ptr<const UnitParts>> parts_, partsSaved_;
  std::map<std::string, std::shared_ptr<PartBench>> benches_;
  bool partsHidden_ = false;
  std::map<std::string, UnitSeat> seats_;
  bool TakeCheck();   // (false: none is being made, and none is needed)
  std::string checkMap_;
  std::shared_ptr<const moho::ScmapFile> served_;  // the file ground_.path gives now
  unsigned changed_ = 1, checkOf_ = 0;  // counts what the check depends on; which count the last check is of
  std::vector<std::pair<uint32_t, uint32_t>> checkLinks_;
  std::future<moho::MapCheck> checking_;
  std::shared_ptr<const Checked> check_;
  std::vector<EffectKind> effectKinds_;
  std::string playedLast_;
  void StopPlay();
  std::string PlayJson(bool parts) const;
  bool ChangeEffects(const std::string& unit, const EffectTries& tries, bool again, std::string* why);
  void ApplyLooks();

  render::WorldPicture* picture_;
  moho::Vfs* vfs_;
  std::string work_;
  std::vector<UnitKind> unitKinds_;
  std::string unitShown_;      // [unitpage] and, while one is shown, the units that stood there before, and the view
  bool unitBeside_ = false;
  struct Before;
  std::shared_ptr<Before> beforeUnit_;
  std::map<std::string, std::string> lightTrials_;  // [unitlights] the lists tried in place of units' own
  std::map<std::string, BoneTurns> unitPoses_;
  Player player_;  // [deathtest]
  std::map<std::string, EffectTries> effectTries_;  // (by unit, until the tool closes)
  std::map<std::string, std::string> lightsSaved_;  // (the lists tried as they were last written or read: TriesUnsaved)
  std::map<std::string, EffectTries> effectsSaved_;
  // (Recover: what stood and shone on the map, kept until a device is there again)
  struct Away;
  std::shared_ptr<Away> away_;
  bool opening_ = false, reopening_ = false;  // (a map is being opened for a command; Recover opens the one that was shown)
  int undoGone_ = 0;  // (UndoPlace: the steps let go of at the front)
  mutable std::string hullOf_;  // (the last one made: its unit and pose)
  mutable std::shared_ptr<const Hull> hull_;
  std::deque<Job> queue_;
  std::vector<OutsideCommand> outside_;  // [outside]
  const OutsideCommand* Outside(const std::string& name) const;
  bool begun_ = false, quit_ = false;
  std::vector<std::string> maps_;  // every .scmap there is, virtual paths
  std::vector<Shot> shots_;        // of the view_shot at work
  size_t shot_ = 0;
  bool there_ = false;              // a map is shown
  struct Ground {
    std::string map, path;          // its name, its virtual path
    render::LayerLooks layers;      // the map's layers as the tool has them
    std::string shown = "ours";     // ours: the map with the changes; map: without them; game: the game's own ground
    std::string decals;             // which of the map's own decals (World::Options::mapDecals; empty: as listed for the map)
    render::PlanetLight planet;     // under our day's light
    render::WaterColours water;     // [mapwater] the overlay's own water colours: shown and saved as they were read
    render::PropLooks propLooks;    // the props' changed colours
    // [savemark] Whether something is not saved. Each state of the map has a number of its own (`now`); `saved` is the one last saved or
    // read. A change of the map's gives it a new number, and undo and redo bring back the number before or after a change, so the mark
    // goes off again wherever the map is as it was saved. kOutdated: what was saved no longer fits any state undo can reach (a rock the
    // map uses was made anew), until the next save.
    static constexpr uint64_t kOutdated = ~uint64_t{0};
    uint64_t now = 0, saved = 0;
    bool Unsaved() const { return now != saved; }
    std::shared_ptr<Sculpture> sculpture;  // its heights' changes
    std::shared_ptr<render::GroundPaint> paint;  // what is painted over its layers
    std::shared_ptr<render::OverlayProps> props;  // what we placed on it
    std::shared_ptr<const moho::ScmapFile> own;    // [ownmap] a map of our own: its file as it was opened, its props in `props`
    std::shared_ptr<const Stage> stage;
  };
  // What undo takes back: a stroke (of heights, paint or props), the layers' values, or the planet's.
  struct Change {
    std::string command;
    render::LayerLooks before, after;
    Sculpture::Patch patch;
    render::PlanetLight planetBefore, planetAfter;
    PaintPatch paint;
    PropPatch props = {};
    render::PropLooks looksBefore = {}, looksAfter = {};
    std::string unit = {};  // [unitlook]
    render::UnitLook unitBefore = {}, unitAfter = {};
    EffectTries effectsBefore = {}, effectsAfter = {};  // [deathtest] (unit_effects)
    std::string lightsBefore = {}, lightsAfter = {};  // [unitlights] (unit_lights; "": its own file's)
    std::shared_ptr<const Stage> stageBefore = {}, stageAfter = {};  // [ownmap]
    std::shared_ptr<const moho::ScmapFile> ownBefore = {}, ownAfter = {};  // (map_set's water)
    std::shared_ptr<const UnitPaint> unitPaintBefore = {}, unitPaintAfter = {};  // [unitpaint]
    std::shared_ptr<const UnitParts> unitPartsBefore = {}, unitPartsAfter = {};  // [unitparts]
    std::shared_ptr<const RockValues> rockBefore = {}, rockAfter = {};  // [rocks]
    uint32_t stageOf = 0;                                            // (the unit or point it moved)
    std::string by = {};
    uint64_t markBefore = 0, markAfter = 0;  // [savemark] the map's state before and after it (the same: nothing of the map's changed)
    size_t Bytes() const { return patch.Bytes() + paint.Bytes() + props.Bytes() + (stageAfter ? stageAfter->Bytes() : 0) + (unitPaintAfter ? unitPaintAfter->Bytes() : 0) + (ownAfter ? size_t{32} << 20 : 0); }  // (a map's file: about that at most)
  };
  void Remember(Change change);
  // The last change taken back, for a stroke's next piece to take its place: the map's state is the one before it again.
  void DropLast();
  std::deque<Change> undo_, redo_;
  uint64_t marks_ = 0;  // [savemark] the last number a state of the map was given
  // The last stroke, while nothing else was changed since: what `again` takes back.
  struct LastStroke {
    bool there = false, changed = false;  // changed: undo_'s last is it (a stroke that did nothing is not in undo_)
    std::string by, command;              // sculpt, paint, prop_scatter, prop_erase
    float height = 0;                     // what flatten went to
  } stroke_;
  Last last_;
  std::map<std::string, render::UnitLook> unitLooks_;  // [unitlook] (by unit, until the tool closes; never saved)
  std::vector<PropKind> propKinds_;                   // of the map propsOf_
  std::string propsOf_;
  bool propsOurs_ = false;                            // the map shown has our props
  bool paintOurs_ = false;                            // the map shown has our paint
  int ridgesOld_ = 0;       // [ridges] 1: the shown ground was just sculpted, 2: since ridgesFrom_ (tenths of a second); 0: counted
  double ridgesFrom_ = 0;
  bool heightsOurs_ = false, showProtected_ = false;  // the map shown has our heights; the protected ground is red
  Ground ground_, before_;          // as it is or is being opened; as it was, for when that fails
  int settle_ = 0;                  // frames still to draw before a map just opened counts as shown (its light settles)
  bool again_ = false;              // the map being opened is the one shown: the view and the units stay
  std::vector<std::string> materials_;
  int shotWidth_ = 0, shotHeight_ = 0;
  bool shotPoints_ = false;         // [ownmap]
  double shotSeconds_ = 0;
  bool afterRain_ = false;
  std::string shotMap_;             // the map the shots are of
  bool ownLight_ = true;
  float hour_ = 12, strength_ = 0.5f;
  int weather_ = 1;
  bool atmosphere_ = true, softShadows_ = true, rayTracing_ = true, weatherEffects_ = true, groundDetail_ = true;
  float fineMetal_ = 1;  // [finemetal] (World::unitFineMetal; on, as the game's default)
};

}  // namespace maptool
