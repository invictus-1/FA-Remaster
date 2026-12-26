// (ground_props.h)
#include "ground_props.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace render {

namespace {
// props.bin, little-endian: the magic; uint32 map width, map height, kinds, placed, gone; each kind (uint16 length, its letters); each
// placed (uint32 number, kind; float x, z, heading, size, tilt, sink); each gone (uint32 kind; float x, z).
constexpr char kMagic[8] = {'M', 'P', 'R', 'O', 'P', 'S', '1', 0};

template <class T>
void Put(std::string* out, T v) {
  char bytes[sizeof v];
  std::memcpy(bytes, &v, sizeof v);
  out->append(bytes, sizeof v);
}
}  // namespace

bool OwnPropPlace(std::string_view kind) {
  if (!kind.starts_with(kOwnProps)) return true;
  kind.remove_prefix(sizeof kOwnProps - 1);
  const size_t slash = kind.find('/');
  if (slash == std::string_view::npos || kind.find('/', slash + 1) != std::string_view::npos || kind.find_first_of("\\:") != std::string_view::npos) return false;
  return kind.substr(0, slash).find_first_not_of(". ") != std::string_view::npos;  // (a name of dots alone is another folder's)
}

uint32_t OverlayProps::Kind(const std::string& blueprint) {
  const auto found = std::find(kinds.begin(), kinds.end(), blueprint);
  if (found == kinds.end()) return kinds.push_back(blueprint), static_cast<uint32_t>(kinds.size() - 1);
  return static_cast<uint32_t>(found - kinds.begin());
}

const OverlayProp* OverlayProps::Find(uint32_t number) const {
  const auto at = std::lower_bound(placed.begin(), placed.end(), number, [](const OverlayProp& p, uint32_t n) { return p.number < n; });
  return at != placed.end() && at->number == number ? &*at : nullptr;
}

std::string OverlayProps::Write(int mapWidth, int mapHeight) const {
  std::string out(kMagic, sizeof kMagic);
  for (const size_t n : {static_cast<size_t>(mapWidth), static_cast<size_t>(mapHeight), kinds.size(), placed.size(), gone.size()}) Put(&out, static_cast<uint32_t>(n));
  for (const std::string& k : kinds) {
    Put(&out, static_cast<uint16_t>(k.size()));
    out += k;
  }
  for (const OverlayProp& p : placed) {
    Put(&out, p.number);
    Put(&out, p.kind);
    for (const float f : {p.x, p.z, p.heading, p.size, p.tilt, p.sink}) Put(&out, f);
  }
  for (const Gone& g : gone) {
    Put(&out, g.kind);
    Put(&out, g.x);
    Put(&out, g.z);
  }
  return out;
}

bool OverlayProps::Read(std::string_view file, int mapWidth, int mapHeight, std::string* why) {
  size_t at = sizeof kMagic;
  bool ok = file.size() >= at && std::memcmp(file.data(), kMagic, sizeof kMagic) == 0;
  if (!ok) return *why = "not a map's props", false;
  auto take = [&](auto* v) {
    ok = ok && file.size() - at >= sizeof *v;
    if (!ok) return;
    std::memcpy(v, file.data() + at, sizeof *v);
    at += sizeof *v;
  };
  uint32_t head[5] = {};
  for (uint32_t& n : head) take(&n);
  if (!ok) return *why = "damaged", false;
  if (head[0] != static_cast<uint32_t>(mapWidth) || head[1] != static_cast<uint32_t>(mapHeight)) return *why = "made for a map of another size", false;
  if (head[2] > 10000 || head[3] > kMost || head[4] > kMost) return *why = "damaged", false;
  OverlayProps read;
  for (uint32_t i = 0; i < head[2] && ok; ++i) {
    uint16_t length = 0;
    take(&length);
    ok = ok && file.size() - at >= length;
    if (!ok) break;
    read.kinds.emplace_back(file.substr(at, length));
    ok = read.kinds.back().size() > 9 && read.kinds.back().front() == '/' && read.kinds.back().ends_with("_prop.bp");
    at += length;
  }
  auto sound = [](float v, float most) { return std::isfinite(v) && std::abs(v) <= most; };
  uint32_t last = 0;
  for (uint32_t i = 0; i < head[3] && ok; ++i) {
    OverlayProp p;
    take(&p.number);
    take(&p.kind);
    for (float* f : {&p.x, &p.z, &p.heading, &p.size, &p.tilt, &p.sink}) take(f);
    ok = ok && p.number > last && p.kind < head[2] && sound(p.x, 20000) && sound(p.z, 20000) && sound(p.heading, 1000) && sound(p.size, 100) && p.size > 0 && sound(p.tilt, 1) && sound(p.sink, 1);
    if (ok && !OwnPropPlace(read.kinds[p.kind])) return *why = "it places " + read.kinds[p.kind] + ", which is not in a folder of your own props", false;
    last = p.number;
    read.placed.push_back(p);
  }
  for (uint32_t i = 0; i < head[4] && ok; ++i) {
    Gone g;
    take(&g.kind);
    take(&g.x);
    take(&g.z);
    ok = ok && g.kind < head[2] && sound(g.x, 20000) && sound(g.z, 20000);
    read.gone.push_back(g);
  }
  if (!ok || at != file.size()) return *why = "damaged", false;
  *this = std::move(read);
  return true;
}

}  // namespace render
