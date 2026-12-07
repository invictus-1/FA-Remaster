// The map tool's commands: the one list that everything goes through - a program or a language model over the channel
// (map_channel.h), the window's keys, and later the panels. A command is a name and values in, a JSON object out.
//
// A command may take several frames (a map opening, pictures being made): commands are done one after another, in the order
// they came, and each answers when it is done. Nothing here takes a path: maps, units and pictures are named.
#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../camera.h"
#include "../json.h"
#include "../layer_looks.h"
#include "../planet_light.h"
#include "../world_picture.h"
#include "core/vfs.h"
#include "map_paint.h"
#include "map_sculpt.h"

namespace maptool {

using Answer = std::function<void(bool ok, const std::string& json)>;  // json: the result's object, or the error as a JSON string

// The list as JSON (each command's name, what it does, its values): what `help` answers, and --commands prints.
std::string CommandList();

std::string Quoted(const std::string& text);  // as a JSON string

class MapCommands {
 public:
  // `work`: the tool's own folder; pictures are written to its "shots".
  MapCommands(render::WorldPicture* picture, const moho::Vfs* vfs, const std::string& work);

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
  // The map shown; empty while there is none.
  std::string MapName() const { return there_ ? ground_.map : std::string(); }
  // The graphics device was lost (WorldPicture::DeviceLost): made again, with the map as it was shown.
  bool Recover(std::string* why);

  // What the panels show, without asking by a command (all of it as of the last Step).
  int UndoSteps() const { return static_cast<int>(undo_.size()); }
  int RedoSteps() const { return static_cast<int>(redo_.size()); }
  bool Unsaved() const { return ground_.unsaved; }
  // The last command that changed something (also the light, what is shown, another map); number: how many did so far.
  struct Last {
    std::string command, by;
    unsigned number = 0;
  };
  const Last& LastChange() const { return last_; }
  const render::LayerLooks& LayerValues() const { return ground_.layers; }  // ("" as a material or blend: the map's own)
  const render::PlanetLight& Planet() const { return ground_.planet; }
  const std::string& ShownAs() const { return ground_.shown; }              // ours, map, game
  struct Light {
    bool own = true;                // the map's own light: the rest is what was last asked for
    float hour = 12, strength = 0.5f;
    int weather = 1;                // of WorldPicture::WeatherKinds
    bool afterRain = false;
  };
  Light LightNow() const { return {ownLight_, hour_, strength_, weather_, afterRain_}; }

 private:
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
  bool CameraFrom(const render::JsonValue& v, render::Camera* c, std::string* why) const;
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
  bool OpenMap(const std::string& path);
  // The heights as ground_ says, and the protected ground's colour: on the map shown now (`fresh`: just opened, with the file's).
  void ShowHeights(bool fresh);
  bool ShowPatch(const Sculpture::Patch& patch);
  void ShowPaint(const render::PaintRect& samples);
  // A stroke's path: its points, or the ground under its pixels.
  bool PathFrom(const render::JsonValue& v, std::vector<std::pair<float, float>>* points, std::string* why) const;
  // False: `again` is asked for, and the last change was no such stroke of the one who asks now.
  bool MayReplace(const render::JsonValue& v, std::string* why) const;
  std::string Protection() const;
  // The ground under a pixel of a picture: where the line of sight meets it.
  bool Under(const Shot& shot, float px, float py, render::Vec3* at) const;
  void ApplyLooks();

  render::WorldPicture* picture_;
  const moho::Vfs* vfs_;
  std::string work_;
  std::deque<Job> queue_;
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
    bool unsaved = false;
    std::shared_ptr<Sculpture> sculpture;  // its heights' changes
    std::shared_ptr<render::GroundPaint> paint;  // what is painted over its layers
  };
  // What undo takes back: a stroke (of heights or of paint), the layers' values, or the planet's.
  struct Change {
    std::string command;
    render::LayerLooks before, after;
    Sculpture::Patch patch;
    render::PlanetLight planetBefore, planetAfter;
    PaintPatch paint;
    size_t Bytes() const { return patch.Bytes() + paint.Bytes(); }
  };
  void Remember(Change change);
  std::deque<Change> undo_, redo_;
  // The last stroke, while nothing else was changed since: what `again` takes back.
  struct LastStroke {
    bool there = false, changed = false;  // changed: undo_'s last is it (a stroke that did nothing is not in undo_)
    std::string by, command;              // sculpt, paint
    float height = 0;                     // what flatten went to
  } stroke_;
  Last last_;
  bool paintOurs_ = false;                            // the map shown has our paint
  bool heightsOurs_ = false, showProtected_ = false;  // the map shown has our heights; the protected ground is red
  Ground ground_, before_;          // as it is or is being opened; as it was, for when that fails
  int settle_ = 0;                  // frames still to draw before a map just opened counts as shown (its light settles)
  bool again_ = false;              // the map being opened is the one shown: the view and the units stay
  std::vector<std::string> materials_;
  int shotWidth_ = 0, shotHeight_ = 0;
  double shotSeconds_ = 0;
  bool afterRain_ = false;
  std::string shotMap_;             // the map the shots are of
  bool ownLight_ = true;
  float hour_ = 12, strength_ = 0.5f;
  int weather_ = 1;
  bool atmosphere_ = true, softShadows_ = true, rayTracing_ = true, weatherEffects_ = true, groundDetail_ = true;
};

}  // namespace maptool
