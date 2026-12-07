// (pictures.h)
#include "pictures.h"

#include <algorithm>

namespace takumi {

using namespace render;

Pictures::Pictures(const moho::Vfs* vfs) : vfs_(vfs), thread_([this] { Read(); }) {}

Pictures::~Pictures() {
  {
    std::lock_guard<std::mutex> hold(lock_);
    end_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

ImTextureID Pictures::Of(const std::string& vpath) {
  const auto [at, fresh] = there_.try_emplace(vpath, ImTextureID{0});
  if (fresh && !vpath.empty()) {
    std::lock_guard<std::mutex> hold(lock_);
    wanted_.push_back(vpath);
    wake_.notify_all();
  }
  return at->second;
}

void Pictures::Read() {
  std::unique_lock<std::mutex> hold(lock_);
  for (;;) {
    wake_.wait(hold, [this] { return end_ || !wanted_.empty(); });
    if (end_) return;
    const std::string path = wanted_.front();
    wanted_.pop_front();
    hold.unlock();
    Done d;
    d.path = path;
    DdsImage image;
    std::string error;
    const auto file = vfs_->ReadFile(path);
    bool good = file && ParseDds(*file, &image, &error) && image.layers == 1;
    if (good) {
      // the levels too large for a tile left out
      size_t at = 0;
      const size_t each = static_cast<size_t>(gfx::BytesPerPixelOrBlock(image.format));
      const bool blocks = gfx::IsBlockCompressed(image.format);
      while (image.mips > 1 && std::max(image.width, image.height) > 256) {
        const size_t w = static_cast<size_t>(blocks ? (image.width + 3) / 4 : image.width), h = static_cast<size_t>(blocks ? (image.height + 3) / 4 : image.height);
        at += w * h * each;
        image.width = std::max(1, image.width / 2);
        image.height = std::max(1, image.height / 2);
        --image.mips;
      }
      good = at < image.dataSize;
      if (good) {
        d.data.assign(image.data + at, image.data + image.dataSize);
        d.desc = image.Desc();
      }
    }
    hold.lock();
    if (good) done_.push_back(std::move(d));
  }
}

void Pictures::Make(gfx::Device& device) {
  std::vector<Done> done;
  {
    std::lock_guard<std::mutex> hold(lock_);
    done.swap(done_);
  }
  for (Done& d : done) {
    d.desc.data = d.data.data();
    d.desc.dataSize = d.data.size();
    if (const gfx::Texture t = device.CreateTexture(d.desc)) there_[d.path] = kNoAlpha | t.id;
  }
}

}  // namespace takumi
