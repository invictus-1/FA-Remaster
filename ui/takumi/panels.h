// Takumi's window: the panels over the map (the map tool's program, render/maptool). Everything they do goes through the tool's
// commands, the same ones a language model uses; the same undo takes it back.
//
//   takumi::Panels panels(window->Handle(), &picture, &commands, &vfs, work);   after the commands are made
//   panels.Frame(seconds);                                                      once a frame, before the camera's steering
//
// The panels listen to the window's messages and keep from it what is theirs: a click on a panel, typing in a field, Ctrl with a
// key. The left button on the map is the brush's. Closing the window with changes not saved asks first.
#pragma once
#include <memory>
#include <string>

namespace moho {
class Vfs;
}
namespace render {
class WorldPicture;
}
namespace maptool {
class MapCommands;
}

namespace takumi {

class Panels {
 public:
  // `work`: the tool's own folder; the panels' settings are kept in its takumi.json.
  Panels(void* window, render::WorldPicture* picture, maptool::MapCommands* commands, const moho::Vfs* vfs, const std::string& work);
  ~Panels();
  void Frame(float seconds);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace takumi
