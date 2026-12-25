// stock_pictures_test.cpp - the effects' pictures made on the player's PC (ui/app/stock_pictures.cpp, effect_cards.cpp), on small
// pictures of our own making: every step, what is kept and made anew, and that damaged files and wrong recipes only cost their
// own picture. (ours)
//   stock_pictures_test <an empty folder to work in>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#include "app/effect_cards.h"
#include "app/stock_pictures.h"
#include "core/hostfs.h"
#include "core/vfs.h"
#include "core/zip.h"
#include "render/dds.h"

using namespace moho;
namespace cards = moho::ui::cards;
namespace fs = std::filesystem;

static int g_bad = 0;
static void Check(const std::string& what, bool ok) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  g_bad += !ok;
}

static cards::Picture Blob(int w, int h) {  // a soft light with a hard bar across
  cards::Picture p(w, h);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float dx = (x + 0.5f) / w - 0.5f, dy = (y + 0.5f) / h - 0.5f, f = std::max(0.0f, 1 - 4 * (dx * dx + dy * dy));
      float* q = p.At(x, y);
      q[0] = f, q[1] = f * 0.6f, q[2] = y % 8 < 2 ? 0.9f * f : 0.2f, q[3] = f;
    }
  return p;
}
static std::string Dds(const cards::Picture& p, const char* format, int mips) {
  std::string out;
  cards::ToDds(p, format, mips, 1, &out);
  return out;
}
static std::string Slurp(const fs::path& f) {
  std::ifstream in(f, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
static bool Decodes(const fs::path& f, int w, int h, int mips, double* light = nullptr) {
  const std::string b = Slurp(f);
  render::DdsImage im;
  std::string why;
  std::vector<uint8_t> px;
  if (!render::ParseDds(b, &im, &why) || im.width != w || im.height != h || im.mips != mips) return false;
  if (light) *light = -1;  // (BC7 and BC5 are not unpacked here)
  if (im.format == render::gfx::Format::BC7 || im.format == render::gfx::Format::BC5) return true;
  if (!render::DecodeRgba(im, 0, &px)) return false;
  if (light) *light = cards::Light(cards::FromBytes(px.data(), w, h));
  return true;
}

// A packed file with these files in it, stored as they are; `crcs` false: its list names other numbers than the bytes give.
static std::string Packed(const std::vector<std::pair<std::string, std::string>>& files, bool crcs) {
  std::string out, list;
  const auto put = [](std::string* to, uint32_t v, int bytes) { while (bytes--) to->push_back(static_cast<char>(v)), v >>= 8; };
  for (const auto& [name, bytes] : files) {
    const uint32_t at = static_cast<uint32_t>(out.size()), crc = ZipArchive::Crc32(bytes) ^ (crcs ? 0 : 1), size = static_cast<uint32_t>(bytes.size());
    const auto common = [&](std::string* to) {
      put(to, 20, 2), put(to, 0, 2), put(to, 0, 2), put(to, 0, 4), put(to, crc, 4), put(to, size, 4), put(to, size, 4), put(to, static_cast<uint32_t>(name.size()), 2), put(to, 0, 2);
    };
    put(&out, 0x04034b50, 4), common(&out), out += name + bytes;
    put(&list, 0x02014b50, 4), put(&list, 20, 2), common(&list), put(&list, 0, 2), put(&list, 0, 2), put(&list, 0, 2), put(&list, 0, 4), put(&list, at, 4), list += name;
  }
  const uint32_t at = static_cast<uint32_t>(out.size()), n = static_cast<uint32_t>(files.size());
  out += list;
  put(&out, 0x06054b50, 4), put(&out, 0, 4), put(&out, n, 2), put(&out, n, 2), put(&out, static_cast<uint32_t>(list.size()), 4), put(&out, at, 4), put(&out, 0, 2);
  return out;
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const std::string work = argv[1];
  const cards::Picture blob = Blob(64, 64);
  const double bright = cards::Light(blob);
  const std::string own = Dds(blob, "rgba8", 7);
  struct Step { const char *name, *steps, *format; int w, h, mips; bool sameLight; };
  static const Step kSteps[] = {
      {"enlarge", R"([["enlarge",0],["detail",0.16],["match"]])", "bc7", 256, 256, 9, true},
      {"flow", R"([["enlarge",0],["smaller",256],["flow",0.1,0.045,0.55,0.42,0]])", "bc7", 1024, 1024, 11, false},
      {"radial", R"([["radial",256],["match"]])", "rgba8", 256, 256, 9, true},
      {"redraw", R"([["times",2],["blur",0.9],["sharpen",2.2,0.9,0],["strands",0.4,0.18,0.04,0.25,0,20,-30],["matchcolour"]])", "bc3", 128, 128, 8, true},
      {"flowlines", R"([["size",256,256],["blur",1.2],["flowlines",0.5,0.18,0.04,0.25,0.5,24,8],["matchcolour"]])", "bc3", 256, 256, 9, true},
      {"tint", R"([["tint",0.43,0.65,0.85,0.8,0.3]])", "bc3", 64, 64, 7, false},
      {"hue", R"([["hue",0.43,0.65,0.85,0.8,0.61,0.4,0.03,1]])", "bc3", 64, 64, 7, false},
      {"contrail", R"([["contrail",128]])", "bc3", 128, 128, 8, false},
      {"beam", R"([["beam"]])", "bc3", 128, 128, 8, false},
      {"trail", R"([["trail"]])", "bc7", 256, 256, 9, true},
      {"alpha", R"([["alpha",0.5]])", "rgba8", 64, 64, 7, false},
      {"merge", R"([["merge","maker/field.dds","own.r","max","curve","game.a"]])", "bc3", 64, 64, 7, false},
      {"relief", R"([["relief",0.22,"maker/field.dds","maker/field.dds"]])", "bc3", 64, 64, 7, false},
      {"scorch", R"([["scorch","maker/field.dds","maker/field.dds",13,288,1,0]])", "bc7srgb", 2048, 2048, 12, false},
      {"scorchrelief", R"([["scorchrelief","maker/field.dds","maker/field.dds",13,288,1,0]])", "bc5", 2048, 2048, 12, false},
  };
  const auto listOf = [&](const std::string& more, const char* held = "0.7") {
    std::string s = "{\"pictures\":{";
    for (const Step& k : kSteps)
      s += std::string("\"textures/") + k.name + ".dds\":{\"from\":\"/game/own.dds\",\"format\":\"" + k.format + "\",\"mips\":" + std::to_string(k.mips) + ",\"sizes\":[\"held\"," + held + "],\"steps\":" + k.steps + "},";
    return s + more + "\"textures/only_faf.dds\":{\"from\":\"/game/own.dds\",\"faf\":true,\"format\":\"rgba8\",\"mips\":1,\"steps\":[[\"ramp\"]]}}}";
  };
  constexpr int kAll = static_cast<int>(std::size(kSteps));
  const auto game = [&](Vfs* v, const std::string& list) {
    v->MountMemoryFile("/game/own.dds", own);
    v->MountMemoryFile("/remastered/maker/field.dds", Dds(blob, "rgba8", 1));
    v->MountMemoryFile("/remastered/stock_pictures.json", list);
  };
  int told = 0;
  const auto progress = [&](int, int, bool) { ++told; };

  {  // every step, and the second start
    Vfs v;
    game(&v, listOf(""));
    const auto a = ui::MakeStockPictures(v, work + "/a", false, progress);
    Check("every step makes its picture, FAF's own is left out without FAF", a.made == kAll && a.without == 1 && a.failed == 0 && told > 0);
    for (const Step& k : kSteps) {
      double light = 0;
      const bool ok = Decodes(fs::path(work) / "a/plain/textures" / (std::string(k.name) + ".dds"), k.w, k.h, k.mips, &light);
      Check(std::string(k.name) + ": its size and number of sizes", ok);
      if (ok && k.sameLight && light >= 0) Check(std::string(k.name) + ": as bright as the game's (" + std::to_string(light / bright) + ")", light > bright * 0.93 && light < bright * 1.07);
    }
    const auto b = ui::MakeStockPictures(v, work + "/a", false, nullptr);
    Check("the second start keeps them all", b.made == 0 && b.kept == kAll && b.failed == 0);
    const auto c = ui::MakeStockPictures(v, work + "/a", true, nullptr);
    std::error_code ec;
    Check("with FAF: the same ones linked, FAF's own made", c.made == kAll + 1 && fs::hard_link_count(fs::path(work) / "a/faf/textures/beam.dds", ec) == 2);
    const std::string first = Slurp(fs::path(work) / "a/plain/textures/flow.dds");
    ui::MakeStockPictures(v, work + "/b", false, nullptr);
    Check("made again elsewhere: the same bytes", !first.empty() && first == Slurp(fs::path(work) / "b/plain/textures/flow.dds"));
  }
  {  // another recipe, a picture no recipe names any more, one of the player's own beside them, one cut short
    Vfs v;
    game(&v, listOf("", "0.8"));
    const auto a = ui::MakeStockPictures(v, work + "/b", false, nullptr);
    Check("a changed recipe is made anew", a.made == kAll && a.kept == 0);
    fs::copy_file(fs::path(work) / "b/plain/textures/beam.dds", fs::path(work) / "b/plain/textures/old.dds");
    std::ofstream(fs::path(work) / "b/plain/textures/mine.dds", std::ios::binary) << "DDS mine";
    fs::resize_file(fs::path(work) / "b/plain/textures/tint.dds", 40);
    const fs::path half = fs::path(work) / "b/plain/textures/hue.dds";  // (cut behind its head)
    if (fs::exists(half)) fs::resize_file(half, fs::file_size(half) / 2);
    const auto b = ui::MakeStockPictures(v, work + "/b", false, nullptr);
    Check("two cut short are made again, the rest kept", b.made == 2 && b.kept == kAll - 2);
    Check("an old one of ours goes, a file that is not ours stays", !fs::exists(fs::path(work) / "b/plain/textures/old.dds") && fs::exists(fs::path(work) / "b/plain/textures/mine.dds"));
  }
  {  // recipes and files that are wrong: only their own picture is missing
    Vfs v;
    const auto bad = [](const char* name, const char* from, const char* steps) { return std::string("\"textures/") + name + ".dds\":{\"from\":\"" + from + "\",\"format\":\"bc7\",\"mips\":3,\"steps\":" + steps + "},"; };
    game(&v, listOf(bad("bad1", "/game/own.dds", R"([["paint"]])") + bad("bad2", "/game/cut.dds", R"([["match"]])") + bad("bad3", "/game/text.dds", R"([["match"]])") +
                    bad("bad4", "/game/own.dds", "[]") + bad("bad5", "/game/own.dds", R"([["merge","maker/none.dds","own.r","own.g","own.b","own.a"]])") +
                    bad("bad6", "/game/own.dds", R"([["merge","","own.r","own.g","own.b","own.a"]])") + bad("bad7", "/game/own.dds", R"([["times",4],["times",4],["times",4]])") +
                    bad("bad8", "/game/own.dds", R"([["scorch"]])") + bad("bad9", "/game/own.dds", R"([[],3,"x"])") +
                    bad("none", "/game/not_there.dds", R"([["match"]])") + bad("../../out", "/game/own.dds", R"([["match"]])")));
    v.MountMemoryFile("/game/cut.dds", own.substr(0, own.size() / 3));
    v.MountMemoryFile("/game/text.dds", "this is no picture");
    const auto a = ui::MakeStockPictures(v, work + "/c/d", false, nullptr);
    std::printf("     made %d, without %d, failed %d\n", a.made, a.without, a.failed);
    Check("nine wrong ones and nothing else fail; one the game does not have is left out", a.failed == 9 && a.without == 2 && a.made >= kAll);
    bool outside = false;
    for (const auto& e : fs::recursive_directory_iterator(fs::path(work) / "c"))
      if (e.is_regular_file() && e.path().generic_string().find("/c/d/plain/") == std::string::npos) outside = true;
    Check("a name with .. does not leave the folder", !outside && !fs::exists(fs::path(work) / "out.dds"));
    Vfs broken;
    game(&broken, "{ \"pictures\": ");
    const auto b = ui::MakeStockPictures(broken, work + "/e", false, nullptr);
    Check("a list cut short: one failure, nothing made", b.failed == 1 && b.made == 0);
    Vfs none;
    const auto c = ui::MakeStockPictures(none, work + "/e", false, nullptr);
    Check("no list: nothing happens", c.failed == 0 && c.made == 0 && c.folder.empty());
  }
  {  // the game's packed file broken inside: it is named; a file that is whole and only no picture, or a mod's, is not
    const auto run = [&](const char* folder, const char* mount, bool crcs, const std::string& at) {
      const fs::path in = fs::path(work) / "z" / folder;
      fs::create_directories(in);
      std::ofstream(in / "Textures.scd", std::ios::binary) << Packed({{"Game2/One.dds", "zeros"}, {"Game2/Two.dds", "zeros"}}, crcs);
      Vfs v;
      const auto of = [&](const char* name, const char* file) { return std::string("\"textures/") + name + ".dds\":{\"from\":\"" + at + "/game2/" + file + ".dds\",\"format\":\"bc7\",\"mips\":3,\"steps\":[[\"match\"]]},"; };
      game(&v, listOf(of("z1", "one") + of("z2", "two")));
      const bool mounted = v.Mount((in / "Textures.scd").generic_string(), mount);
      const auto a = ui::MakeStockPictures(v, work + "/zo", false, nullptr);
      std::printf("     %s: mounted %d, failed %d, damaged \"%s\" %d\n", folder, mounted, a.failed, a.damaged.c_str(), a.broken);
      return a.failed == 2 ? hostfs::ToLower(a.damaged) + " " + std::to_string(a.broken) : "not two";
    };
    Check("two broken pictures in the game's packed file: it is named", run("game/gamedata", "/", false, "") == "textures.scd 2");
    Check("the next start says it again, nothing of it is kept", run("game/gamedata", "/", false, "") == "textures.scd 2");
    {  // a picture that still reads as one, its bytes not those of the list: not made, and named
      const fs::path in = fs::path(work) / "z/game4/gamedata";
      fs::create_directories(in);
      std::ofstream(in / "Textures.scd", std::ios::binary) << Packed({{"Game2/One.dds", own}}, false);
      Vfs v;
      game(&v, listOf("\"textures/z1.dds\":{\"from\":\"/game2/one.dds\",\"format\":\"bc7\",\"mips\":3,\"steps\":[[\"match\"]]},"));
      v.Mount((in / "Textures.scd").generic_string(), "/");
      const auto a = ui::MakeStockPictures(v, work + "/zo", false, nullptr);
      Check("a damaged picture that can still be drawn: not made, named", a.failed == 1 && hostfs::ToLower(a.damaged) == "textures.scd" && a.broken == 1);
    }
    Check("whole but no pictures: nothing is said of damage", run("game3/gamedata", "/", true, "") == " 0");
    Check("a mod's packed file: not the game's", run("mods/x", "/mods/x", false, "/mods/x") == " 0");
  }
  {  // a folder that cannot be written (a file stands in its way)
    Vfs v;
    game(&v, listOf(""));
    std::ofstream(fs::path(work) / "wall") << "x";
    const auto a = ui::MakeStockPictures(v, work + "/wall", false, nullptr);
    bool whole = a.unsaved.size() == static_cast<size_t>(kAll);
    for (const auto& [path, bytes] : a.unsaved) {
      render::DdsImage im;
      std::string why;
      whole = whole && path.rfind("/remastered/textures/", 0) == 0 && render::ParseDds(bytes, &im, &why);
    }
    Check("nowhere to write: all made and handed over in memory", a.made == kAll && a.failed == 0 && a.folder.empty() && whole);
  }
  {  // every step on pictures of odd sizes: made or refused, never more than that
    static const int kSizes[][2] = {{1, 1}, {1, 64}, {64, 1}, {2, 2}, {4, 1}, {3, 5}, {7, 7}, {8, 8}, {9, 33}, {33, 9}, {512, 4}, {100, 60}};
    Vfs v;
    std::string list = "{\"pictures\":{";
    for (const auto& s : kSizes) {
      const std::string size = std::to_string(s[0]) + "x" + std::to_string(s[1]);
      cards::Picture p = Blob(s[0], s[1]);
      if (s[0] == 9) std::fill(p.v.begin(), p.v.end(), 0.0f);  // (black and empty)
      v.MountMemoryFile("/game/" + size + ".dds", Dds(p, "rgba8", 20));
      for (const Step& k : kSteps)
        if (std::string(k.name).rfind("scorch", 0) != 0 || s[0] == 7 || s[0] == 9)
          for (const char* sizes : {"[]", "[\"weighed\"]", "[\"held\",0.7]", "[\"game\",1.18,4]"})
            list += std::string("\"textures/") + size + k.name + std::to_string(static_cast<int>(sizes[2])) + std::to_string(std::string(sizes).size()) + ".dds\":{\"from\":\"/game/" + size + ".dds\",\"format\":\"" + k.format +
                    "\",\"mips\":12,\"sizes\":" + sizes + ",\"steps\":" + k.steps + "},";
    }
    list.back() = '}';
    v.MountMemoryFile("/remastered/maker/field.dds", Dds(blob, "rgba8", 1));
    v.MountMemoryFile("/remastered/stock_pictures.json", list + "}");
    const auto a = ui::MakeStockPictures(v, work + "/odd", false, nullptr);
    std::printf("     odd sizes: made %d, refused %d\n", a.made, a.failed);
    Check("odd sizes: some made, the others refused, none left out", a.made > 200 && a.failed > 50 && a.without == 0);
  }
  {  // what a start ended in the middle leaves
    Vfs v;
    game(&v, listOf("", "0.8"));
    const fs::path old = fs::path(work) / "b/plain/textures/beam.dds.123.new", fresh = fs::path(work) / "b/plain/textures/beam.dds.124.new";
    std::ofstream(old) << "DDS";
    std::ofstream(fresh) << "DDS";
    fs::last_write_time(old, fs::file_time_type::clock::now() - std::chrono::hours(3));
    ui::MakeStockPictures(v, work + "/b", false, nullptr);
    Check("an old half written file goes, one just begun stays", !fs::exists(old) && fs::exists(fresh));
  }
  Check("room on the disk: for one more, not for two thousand million; a folder that is not there yet: its disk is asked",
        ui::RoomForPictures(work, 1) && !ui::RoomForPictures(work, 2000000000) && ui::RoomForPictures(work + "/not/there", 1) && !ui::RoomForPictures(work + "/not/there", 2000000000));
  std::printf("stock_pictures_test: %d failed\n", g_bad);
  return g_bad != 0;
}
