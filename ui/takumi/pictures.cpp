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
    maptool::PropPicture prop;
    const bool isProp = path.size() > 3 && path.compare(path.size() - 3, 3, ".bp") == 0;
    const bool good = isProp ? maptool::DrawProp(*vfs_, path, &prop) : ReadPicture(path, &d);
    hold.lock();
    if (good && isProp) propsDone_[path] = std::move(prop);
    else if (good) done_.push_back(std::move(d));
  }
}

bool Pictures::ReadPicture(const std::string& path, Done* d) const {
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
      d->data.assign(image.data + at, image.data + image.dataSize);
      d->desc = image.Desc();
    }
  }
  return good;
}

void Pictures::DrawProp(ImDrawList* list, const std::string& blueprint, ImVec2 at, float size) {
  const auto found = props_.find(blueprint);
  if (found == props_.end()) {
    Of(blueprint);
    return;
  }
  const auto& part = found->second.part;
  ImTextureID texture = Of(part.texture);
  if (!texture || part.corners.empty()) return;
  if (part.alpha) texture &= ~kNoAlpha;
  list->PushTexture(texture);
  const int n = static_cast<int>(part.corners.size() / 3 * 3);
  // (leaves this small are mostly holes: laid over themselves they can be seen)
  for (int pass = 0; pass < (part.alpha ? 3 : 1); ++pass) {
    list->PrimReserve(n, n);
    for (int i = 0; i < n; ++i) {
      const auto& c = part.corners[static_cast<size_t>(i)];
      const int light = static_cast<int>(std::clamp(c.light * 1.3f, 0.0f, 1.0f) * 255);
      list->PrimVtx(ImVec2(at.x + c.x * size, at.y + c.y * size), ImVec2(c.u, c.v), IM_COL32(light, light, light, 255));
    }
  }
  list->PopTexture();
}

void Pictures::Make(gfx::Device& device) {
  std::vector<Done> done;
  {
    std::lock_guard<std::mutex> hold(lock_);
    done.swap(done_);
    props_.merge(propsDone_);
  }
  for (Done& d : done) {
    d.desc.data = d.data.data();
    d.desc.dataSize = d.data.size();
    if (const gfx::Texture t = device.CreateTexture(d.desc)) there_[d.path] = kNoAlpha | t.id;
  }
}

}  // namespace takumi
