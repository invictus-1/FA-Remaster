// A map's sum (ui/app/map_sum.h), on a small map of our own making: what changes it, what does not, and that a map that is
// missing, cut short or damaged gives none and ends nothing. (ours)
#include "app/map_sum.h"

#include <cstdint>
#include <cstdio>
#include <string>

#include "core/vfs.h"

using moho::Vfs;
using moho::ui::IsMapSum;
using moho::ui::MapSum;

static int failed = 0;
static void Check(bool ok, const char* what, const std::string& got) {
  std::printf("%s %s (%s)\n", ok ? "ok  " : "FAIL", what, got.c_str());
  if (!ok) ++failed;
}

struct Made {
  int w = 8, h = 8;
  uint16_t height = 1000;          // of one place
  float water = 12.5f, propX = 3;
  char type = 1;                   // the ground's type at one place
  std::string preview = "picture", texture = "/a.dds";
  uint32_t props = 1;              // (the number the file claims)

  std::string File() const {
    std::string f;
    auto raw = [&](const void* p, size_t n) { f.append(static_cast<const char*>(p), n); };
    auto I = [&](int32_t v) { raw(&v, 4); };
    auto F = [&](float v) { raw(&v, 4); };
    auto Fs = [&](int n) { for (int i = 0; i < n; ++i) F(0); };
    auto S = [&](const std::string& s) { f += s, f += '\0'; };
    auto blob = [&](const std::string& s) { I(static_cast<int32_t>(s.size())), f += s; };
    f += "Map\x1a", Fs(5), f.append(6, '\0');
    blob(preview), I(56), I(w), I(h), F(1.0f / 128);
    for (int i = 0; i < (w + 1) * (h + 1); ++i) {
      const uint16_t v = i == 20 ? height : 900;
      raw(&v, 2);
    }
    f += '\0', S("shader"), S(""), S(""), I(0), Fs(23);
    f += '\1', F(water), F(10), F(5), Fs(20), S(""), S(""), Fs(4);
    for (int i = 0; i < 4; ++i) Fs(2), S("");
    I(0), Fs(6);
    for (int i = 0; i < 19; ++i) S(texture), F(4);
    Fs(2), I(0), I(0), Fs(2), I(0), blob(""), blob(""), I(0);
    f.append(static_cast<size_t>(w / 2 * (h / 2) * 3), '\0');
    for (int i = 0; i < w * h; ++i) f += i == 9 ? type : '\1';
    I(static_cast<int32_t>(props)), S("/env/tree_prop.bp"), F(propX), Fs(11), Fs(3);
    return f;
  }
};

static std::string SumOf(const std::string& file, const std::string& save = "save", const std::string& script = "script") {
  Vfs vfs;
  vfs.MountMemoryFile("/maps/m/m.scmap", file, true);
  vfs.MountMemoryFile("/maps/m/m_save.lua", save, true);
  vfs.MountMemoryFile("/maps/m/m_script.lua", script, true);
  return MapSum(vfs, "/maps/m/m.scmap", "/maps/m/m_save.lua", "/maps/m/m_script.lua");
}

int main() {
  const Made made;
  const std::string file = made.File(), sum = SumOf(file);
  Check(IsMapSum(sum), "a whole map has a sum", sum);
  Check(SumOf(file) == sum, "the same map, the same sum", SumOf(file));
  auto changed = [&](const char* what, auto change, bool other) {
    Made m;
    change(m);
    const std::string got = SumOf(m.File());
    Check(IsMapSum(got) && (got != sum) == other, what, got);
  };
  changed("a height changed: another sum", [](Made& m) { m.height = 1001; }, true);
  changed("the water changed: another sum", [](Made& m) { m.water = 13; }, true);
  changed("the ground's type changed: another sum", [](Made& m) { m.type = 2; }, true);
  changed("a prop moved: another sum", [](Made& m) { m.propX = 4; }, true);
  changed("only its looks changed: the same sum", [](Made& m) { m.preview = "another one", m.texture = "/b.dds"; }, false);
  Check(SumOf(file, "other") != sum, "its save file changed: another sum", SumOf(file, "other"));
  Check(SumOf(file, "save", "other") != sum, "its script changed: another sum", SumOf(file, "save", "other"));

  Vfs none;
  Check(MapSum(none, "/maps/m/m.scmap", "", "").empty(), "a map that is missing: none", "");
  int given = 0;
  for (size_t n = 0; n < file.size(); ++n) given += !SumOf(file.substr(0, n)).empty();
  Check(given == 0, "cut short anywhere: none", std::to_string(given) + " of " + std::to_string(file.size()));
  // (every four bytes in turn made a senseless number: a sum or none, but it ends)
  for (const uint32_t v : {0xffffffffu, 0x7fffffffu, 0x80000000u, 0x10000000u})
    for (size_t at = 0; at + 4 <= file.size(); ++at) {
      std::string bad = file;
      for (int i = 0; i < 4; ++i) bad[at + static_cast<size_t>(i)] = static_cast<char>(v >> (8 * i));
      const std::string got = SumOf(bad);
      given += !got.empty() && !IsMapSum(got);
    }
  Check(given == 0, "senseless numbers anywhere: a sum or none", std::to_string(given));
  Made many;
  many.props = 0x7fffffff;
  Check(SumOf(many.File()).empty(), "more props claimed than there are: none", "");
  std::printf("%d failed\n", failed);
  return failed != 0;
}
