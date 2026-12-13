// MapPreview: a map's small picture, from a texture file or from the picture a map file carries.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/hostfs.h"
#include "core/log.h"
#include "core/vfs.h"
#include "maui/control.h"
#include "script/script_state.h"
#include "user/bindings.h"

namespace moho::ui {
namespace {

class MapPreview : public Control {
 public:
  const char* ClassName() const override { return "mappreview"; }
  void Describe(std::string& out) const override {
    out += source.empty() ? "no picture" : source + " " + std::to_string(image.width) + "x" + std::to_string(image.height);
  }
  // READ (0x850b10): the whole picture as large as fits in the control's rectangle with its own shape kept, in the middle.
  // (The original draws it at full strength whatever the control's alpha; ours follows the alpha.)
  void Draw(lua_State*, DrawTarget& target) override {
    if (!image.valid()) return;
    Rect dst;
    GetRect(&dst.x0, &dst.y0, &dst.x1, &dst.y1);
    const float wide = dst.x1 - dst.x0, high = dst.y1 - dst.y0, across = wide / static_cast<float>(image.width), down = high / static_cast<float>(image.height);
    if (down > across) {
      const float bare = (high - static_cast<float>(image.height) * across) * 0.5f;
      dst.y0 += bare, dst.y1 -= bare;
    } else {
      const float bare = (wide - static_cast<float>(image.width) * down) * 0.5f;
      dst.x0 += bare, dst.x1 -= bare;
    }
    target.DrawImage(image, Rect{0, 0, static_cast<float>(image.width), static_cast<float>(image.height)}, dst,
                     WithAlpha(0xffffffffu, alpha));
  }

  void Set(Image img, const std::string& from) {
    image = std::move(img);
    for (uint32_t& p : image.pixels) p |= 0xff000000u;  // a preview's alpha channel is not coverage
    source = from;
  }

  Image image;
  std::string source;
};

int l_InternalCreateMapPreview(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  Control* parent = CheckParent(L);
  MapPreview* c = new MapPreview;
  c->Create(L, 1, parent);
  c->RunInit(L);
  return 0;
}

// bool MapPreview:SetTexture(texture_name): false when there is no such picture (the lobby then
// asks for the map file's own picture).
int l_SetTexture(lua_State* L) {
  MapPreview* c = CheckControl<MapPreview>(L, 1);
  bool ok = false;
  if (lua_type(L, 2) == LUA_TSTRING && *lua_tostring(L, 2)) {
    const Vfs* vfs = ScriptState::From(L)->vfs();
    std::string name = lua_tostring(L, 2);
    if (vfs->Exists(name)) {
      const Image& img = LoadTexture(vfs, name);
      if (img.valid()) {
        c->Set(img, name);
        ok = true;
      }
    }
  }
  lua_pushboolean(L, ok);
  return 1;
}

// The pictures taken from map files so far, by the file as it was (its size and time), the newest first: the lobby
// asks for the same map's picture again and again (the map and its background, each time the lobby is opened), and
// each time the whole map file was read for it, 10-12 ms. This program's own, only about time.
struct KeptPreview {
  std::string name;
  uint64_t size = 0;
  int64_t time = 0;
  Image image;
};
std::mutex g_keptPreviewsLock;
std::vector<KeptPreview>& KeptPreviews() {
  static std::vector<KeptPreview> kept;
  return kept;
}
constexpr size_t kKeptPreviews = 8;

constexpr size_t kPictureLengthAt = 4 + 20 + 6;  // (where the picture's length stands in a .scmap)

// The start of a map's file, up to the end of its picture: a map may be 150 MB, and reading all of it held the frame
// the lobby opens in for 50 ms and more. Nothing when the file is not one on the disk (in an archive, in memory),
// is not the one `info` tells of, or is cut short: the caller then reads it whole. This program's own, only about time.
std::optional<std::string> ReadMapHead(const Vfs& vfs, const std::string& name, const Vfs::FileInfo& info) {
#ifdef _WIN32
  // (an archive's names may be in an old code page, which a path of the disk cannot hold: not even asked for)
  if (info.isFolder || info.isReadOnly) return std::nullopt;
  const std::string shown = vfs.ChunkName(name);
  if (shown.size() < 2 || shown[1] == '/') return std::nullopt;  // ("@/maps/...": held in memory, no path of the disk)
  const std::string host = hostfs::Resolve(shown.substr(1));
  if (host.empty()) return std::nullopt;
  std::ifstream in(std::filesystem::u8path(host), std::ios::binary | std::ios::ate);
  if (!in || static_cast<uint64_t>(in.tellg()) != info.size) return std::nullopt;
  std::string head(kPictureLengthAt + 4, '\0');
  if (info.size < head.size() || !in.seekg(0) || !in.read(head.data(), static_cast<std::streamsize>(head.size()))) return std::nullopt;
  if (head.compare(0, 4, "Map\x1a") != 0) return std::nullopt;
  uint32_t len;
  std::memcpy(&len, head.data() + kPictureLengthAt, 4);
  if (len > info.size - head.size()) return std::nullopt;
  const size_t before = head.size();
  head.resize(before + len);
  if (len > 0 && !in.read(head.data() + before, len)) return std::nullopt;
  return head;
#else  // (the name shown is in lower case, and a disk here may hold two files that differ only in that)
  (void)vfs, (void)name, (void)info;
  return std::nullopt;
#endif
}

// bool MapPreview:SetTextureFromMap(map_name): the picture stored at the start of a .scmap file:
// "Map\x1a", five 4-byte values, six more bytes, then the picture's length and the picture (a .dds).
int l_SetTextureFromMap(lua_State* L) {
  MapPreview* c = CheckControl<MapPreview>(L, 1);
  bool ok = false;
  if (lua_type(L, 2) == LUA_TSTRING) {
    std::string name = lua_tostring(L, 2);
    const Vfs* vfs = ScriptState::From(L)->vfs();
    const auto info = vfs->GetFileInfo(name);
    {
      std::lock_guard<std::mutex> lock(g_keptPreviewsLock);
      for (const KeptPreview& k : KeptPreviews())
        if (info && k.name == name && k.size == info->size && k.time == info->writeTime) {
          c->Set(k.image, name);
          ok = true;
          break;
        }
    }
    std::optional<std::string> data;
    if (!ok && info) data = ReadMapHead(*vfs, name, *info);
    static const bool check = std::getenv("MOHO64UI_MAPHEAD_CHECK") != nullptr;
    if (check && !ok) {
      const std::optional<std::string> whole = vfs->ReadFile(name);
      // (the same: what the whole file begins with, and exactly as far as its picture goes)
      uint32_t len = 0;
      if (whole && whole->size() >= kPictureLengthAt + 4) std::memcpy(&len, whole->data() + kPictureLengthAt, 4);
      const bool same = data && whole && data->size() == kPictureLengthAt + 4 + len && whole->compare(0, data->size(), *data) == 0;
      Logf(LogLevel::Info, "moho64ui: MAPHEAD %s: %s (%zu of %zu bytes)", name.c_str(), !data ? "read whole" : same ? "the same" : "DIFFERS",
           data ? data->size() : 0, whole ? whole->size() : 0);
    }
    if (!ok && !data) data = vfs->ReadFile(name);
    const size_t at = kPictureLengthAt;
    if (data && data->size() > at + 4 && data->compare(0, 4, "Map\x1a") == 0) {
      uint32_t len;
      std::memcpy(&len, data->data() + at, 4);
      Image img;
      if (len > 0 && at + 4 + len <= data->size() && DecodeImage(data->substr(at + 4, len), img)) {
        if (info) {
          std::lock_guard<std::mutex> lock(g_keptPreviewsLock);
          std::vector<KeptPreview>& kept = KeptPreviews();
          kept.insert(kept.begin(), KeptPreview{name, info->size, info->writeTime, img});
          if (kept.size() > kKeptPreviews) kept.pop_back();
        }
        c->Set(std::move(img), name);
        ok = true;
      }
    }
    if (!ok) Logf(LogLevel::Debug, "moho64ui: no preview picture in %s", name.c_str());
  }
  lua_pushboolean(L, ok);
  return 1;
}

int l_ClearTexture(lua_State* L) {
  MapPreview* c = CheckControl<MapPreview>(L, 1);
  c->image = Image{};
  c->source.clear();
  return 0;
}

}  // namespace

void RegisterMapPreviewBindings(lua_State* L) {
  SetGlobal(L, "InternalCreateMapPreview", l_InternalCreateMapPreview);
  SetMethod(L, "CUIMapPreview", "SetTexture", l_SetTexture);
  SetMethod(L, "CUIMapPreview", "SetTextureFromMap", l_SetTextureFromMap);
  SetMethod(L, "CUIMapPreview", "ClearTexture", l_ClearTexture);
}

}  // namespace moho::ui
