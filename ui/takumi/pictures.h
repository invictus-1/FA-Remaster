// Small pictures of ground textures for the panels: a .dds is read on a thread of its own, its levels of 256 pixels and less are
// given to the card.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../../render/dds.h"
#include "../../render/gfx.h"
#include "core/vfs.h"
#include "imgui_gfx.h"

namespace takumi {

class Pictures {
 public:
  explicit Pictures(const moho::Vfs* vfs);
  ~Pictures();
  // The picture of that file, or 0 while it is not there (asked for now). The frames' thread.
  ImTextureID Of(const std::string& vpath);
  void Make(render::gfx::Device& device);  // within the window's pass, before the panels are drawn

  void LetGo() { there_.clear(); }  // the device goes, and its pictures with it

 private:
  struct Done {
    std::string path;
    std::vector<uint8_t> data;
    render::gfx::TextureDesc desc;
  };
  void Read();
  const moho::Vfs* vfs_;
  std::map<std::string, ImTextureID> there_;  // (0: asked for, or it cannot be read)
  std::mutex lock_;
  std::condition_variable wake_;
  std::deque<std::string> wanted_;
  std::vector<Done> done_;
  bool end_ = false;
  std::thread thread_;
};

}  // namespace takumi
