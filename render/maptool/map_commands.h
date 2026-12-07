// The map tool's commands: the one list that everything goes through - a program or a language model over the channel
// (map_channel.h), the window's keys, and later the panels. A command is a name and values in, a JSON object out.
//
// A command may take several frames (a map opening, pictures being made): commands are done one after another, in the order
// they came, and each answers when it is done. Nothing here takes a path: maps, units and pictures are named.
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "../camera.h"
#include "../json.h"
#include "../world_picture.h"
#include "core/vfs.h"

namespace maptool {

using Answer = std::function<void(bool ok, const std::string& json)>;  // json: the result's object, or the error as a JSON string

// The list as JSON (each command's name, what it does, its values): what `help` answers, and --commands prints.
std::string CommandList();

std::string Quoted(const std::string& text);  // as a JSON string

class MapCommands {
 public:
  // `work`: the tool's own folder; pictures are written to its "shots".
  MapCommands(render::WorldPicture* picture, const moho::Vfs* vfs, const std::string& work);

  // Puts a command in the queue. Its values are checked first: a wrong one is answered at once.
  void Run(const std::string& name, const render::JsonValue& values, Answer answer);
  // Once a frame, after the window's picture: goes on with the command at work and begins the next ones.
  void Step(double tick);
  bool Busy() const { return !queue_.empty(); }
  bool Quit() const { return quit_; }

  // The window's camera (the mouse and the keys change it too); held on the map by Settle.
  render::Camera camera;
  void Settle();
  const std::string& MapName() const { return map_; }

 private:
  struct Job {
    std::string name;
    render::JsonValue values;
    Answer answer;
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
  bool HaveMap() const { return !map_.empty(); }
  bool CameraFrom(const render::JsonValue& v, render::Camera* c, std::string* why) const;
  bool NextShot(double tick);
  void WholeMap();
  std::string View(const render::Camera& c) const;
  std::string Info() const;
  std::string Looks() const;
  void ApplyLooks();

  render::WorldPicture* picture_;
  const moho::Vfs* vfs_;
  std::string work_;
  std::deque<Job> queue_;
  bool begun_ = false, quit_ = false;
  std::string map_, opening_;      // the map shown (its name); the one being opened (its virtual path)
  std::vector<std::string> maps_;  // every .scmap there is, virtual paths
  std::vector<Shot> shots_;        // of the view_shot at work
  size_t shot_ = 0;
  int shotWidth_ = 0, shotHeight_ = 0;
  bool ownLight_ = true;
  float hour_ = 12, strength_ = 0.5f;
  int weather_ = 1;
  bool atmosphere_ = true, softShadows_ = true, rayTracing_ = true, weatherEffects_ = true, groundDetail_ = true;
};

}  // namespace maptool
