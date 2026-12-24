// The blueprints a map leaves to the player's PC (ui/app/stock_builds.h), without the interface: hard cases of the text's
// changing, then every one a map's STOCK_BUILDS.json names, made from the game's files and compared with the lab's own
// copy: both run by the game's Lua, every key and every value (numbers by their bits), and both read by the renderer's
// reader (render/bp_reader.h). Built and run by _scratch/ui/suite/stock_builds.sh of the lab:
//   stock_builds_test <env.nx2> <a folder of maps> [<folder the made blueprints are written to>]
// With MOHO64_FX_BUILDS=<stock_builds.json of a pack> and MOHO64_FX_LAB=<visuals/work/_effects/export/moho64> the remastered
// effects too (<env.nx2> is then followed by the folder's effects.nx2, FAF's: against those the files must equal the lab's).
// Prints "ok ..." / "FAIL ..." lines and ends with "stock_builds_test: <n> failed".
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#include "app/stock_builds.h"
#include "render/bp_reader.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

using namespace moho;

namespace {

int failed = 0;
void Check(const std::string& what, bool ok) {
  if (!ok) ++failed;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

// The table a blueprint's text gives, left on L's stack; false: nothing.
bool Run(lua_State* L, const std::string& text) {
  lua_pushnil(L), lua_setglobal(L, "got");
  if (luaL_loadbuffer(L, text.data(), text.size(), "=bp") || lua_pcall(L, 0, 0, 0)) {
    std::printf("     %s\n", lua_tostring(L, -1));
    lua_pop(L, 1);
    return false;
  }
  lua_getglobal(L, "got");
  return lua_istable(L, -1);
}

// Two values at a and b: the same, to the last bit. `count` grows by each value that is no table.
bool Same(lua_State* L, int a, int b, const std::string& at, int* count) {
  const int t = lua_type(L, a);
  auto no = [&](const char* why) { return std::printf("     %s: %s\n", at.c_str(), why), false; };
  if (t != lua_type(L, b)) return no("another kind of value");
  if (t != LUA_TTABLE) {
    ++*count;
    if (t == LUA_TNUMBER) {
      const lua_Number x = lua_tonumber(L, a), y = lua_tonumber(L, b);
      return std::memcmp(&x, &y, sizeof x) == 0 || no((std::to_string(x) + " against " + std::to_string(y)).c_str());
    }
    return lua_rawequal(L, a, b) || no("another value");
  }
  bool ok = true;
  int n = 0, m = 0;
  for (lua_pushnil(L); lua_next(L, a); lua_pop(L, 1), ++n) {
    const int value = lua_gettop(L);
    lua_pushvalue(L, value - 1);
    const std::string key = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "#" + std::to_string(static_cast<int>(lua_tonumber(L, -1)));
    lua_rawget(L, b);
    ok = Same(L, value, value + 1, at + "." + key, count) && ok;
    lua_pop(L, 1);
  }
  for (lua_pushnil(L); lua_next(L, b); lua_pop(L, 1)) ++m;
  return (n == m || no("another number of fields")) && ok;
}

bool SameTables(lua_State* L, const std::string& x, const std::string& y, int* count) {
  const int top = lua_gettop(L);
  const bool ok = Run(L, x) && Run(L, y) && Same(L, top + 1, top + 2, "bp", count);
  lua_settop(L, top);
  return ok;
}

bool SameRead(const render::BpValue& a, const render::BpValue& b, const std::string& at) {
  bool ok = a.kind == b.kind && a.number == b.number && a.string == b.string && a.boolean == b.boolean && a.items.size() == b.items.size() &&
            a.fields.size() == b.fields.size();
  for (size_t i = 0; ok && i < a.items.size(); ++i) ok = SameRead(a.items[i], b.items[i], at + "#");
  for (size_t i = 0; ok && i < a.fields.size(); ++i) ok = SameRead(a.fields[i].second, b[a.fields[i].first], at + "." + a.fields[i].first);
  if (!ok) std::printf("     the renderer's reader: %s differs\n", at.c_str());
  return ok;
}

std::string ReadHost(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 3) return std::printf("stock_builds_test <env.nx2> <maps> [<out>]\n"), 2;
  lua_State* L = lua_open();
  luaopen_base(L), luaopen_string(L);
  lua_settop(L, 0);
  const std::string own = "function PropBlueprint(t) got = t end function Sound(t) t.sound = true return t end EmitterBlueprint, TrailEmitterBlueprint, BeamBlueprint = PropBlueprint, PropBlueprint, PropBlueprint";
  luaL_loadbuffer(L, own.data(), own.size(), "=pre");
  Check("the test's own functions", lua_pcall(L, 0, 0, 0) == 0);

  // Hard cases: (what, the game's text, the recipe, what must come out; "": it must be refused)
  struct Case { const char *what, *base, *recipe, *want; };
  const Case cases[] = {
      {"a number replaced, the rest word for word", "PropBlueprint{ A = 1, B = 2 }", R"({"set":{"A":1.50}})", "PropBlueprint{ A = 1.50, B = 2 }"},
      {"a field added after one without a comma and a comment", "PropBlueprint {\n A = 1 -- one, }\n}", R"({"set":{"B":"x"}})", "PropBlueprint { A = 1, B = 'x' }"},
      {"the game's # comment holding braces and quotes", "# it's {\nPropBlueprint {\n # don't } \n A = 1,\n}", R"({"set":{"A":2}})", "PropBlueprint { A = 2 }"},
      {"a long comment in front", "--[[ PropBlueprint { A = 9 } ]] PropBlueprint { A = 1 }", R"({"set":{"A":2}})", "PropBlueprint { A = 2 }"},
      {"texts with braces, commas and escaped quotes", R"(PropBlueprint { T = 'a}\',{', U = "}", V = [[ } ]], A = 1 })", R"({"set":{"A":2}})",
       R"(PropBlueprint { T = 'a}\',{', U = "}", V = [[ } ]], A = 2 })"},
      {"a key in brackets", "PropBlueprint { ['A'] = 1, [\"B\"] = 2, [3] = 4 }", R"({"set":{"A":5},"unset":["B"]})", "PropBlueprint { A = 5, [3] = 4 }"},
      {"tables that are not there yet", "PropBlueprint { }", R"({"set":{"A.B.C":1,"A.B.D":2}})", "PropBlueprint { A = { B = { C = 1, D = 2 } } }"},
      {"a name of another table is not touched", "PropBlueprint { X = { A = 1 }, A = 2 }", R"({"set":{"A":3}})", "PropBlueprint { X = { A = 1 }, A = 3 }"},
      {"a name given twice", "PropBlueprint { A = 1, A = 2 }", R"({"set":{"A":3}})", "PropBlueprint { A = 3 }"},
      {"a name given twice, taken out", "PropBlueprint { A = 1, B = 4, A = 2 }", R"({"set":{},"unset":["A"]})", "PropBlueprint { B = 4 }"},
      {"nothing to take out", "PropBlueprint { A = 1 }", R"({"set":{},"unset":["B","C.D"]})", "PropBlueprint { A = 1 }"},
      {"a sum as the old value", "PropBlueprint { A = 1 + (2 * 3), B = 1 }", R"({"set":{"A":3}})", "PropBlueprint { A = 3, B = 1 }"},
      {"semicolons", "PropBlueprint { A = 1; B = 2; }", R"({"set":{"B":3,"C":4}})", "PropBlueprint { A = 1; B = 3; C = 4 }"},
      {"lists, tables, truth values and letters beyond ASCII", "PropBlueprint { A = 1 }", R"({"set":{"A":[{"x":true,"end":"a\"\\é"},[1e2,-0.5]]}})",
       "PropBlueprint { A = { { x = true, ['end'] = 'a\"\\\\\xC3\xA9' }, { 100, -0.5 } } }"},
      {"code behind the blueprint stays", "PropBlueprint { A = 1 }\nlocal x = { A = 5 }", R"({"set":{"A":2}})", "PropBlueprint { A = 2 }"},
      {"long texts within each other", "PropBlueprint { T = [[ [[ } ]] , A = 7 ]], A = 1 }", R"({"set":{"A":2}})", "PropBlueprint { T = [[ [[ } ]] , A = 7 ]], A = 2 }"},
      {"a comparison as a value", "PropBlueprint { T = 1 == 2, U = 1 ~= 2, A = 1 }", R"({"set":{"A":2}})", "PropBlueprint { T = false, U = true, A = 2 }"},
      {"refused: a table on the way given twice", "PropBlueprint { E = { M = 1 }, E = { M = 2 } }", R"({"set":{"E.M":9}})", ""},
      {"refused: a comma missing before the next field", "PropBlueprint { A = 1\n B = 2, }", R"({"set":{"A":9}})", ""},
      {"refused: a function's code in it", "PropBlueprint { F = function() local a, A = 1, 2 return A end, A = 3 }", R"({"set":{"A":9}})", ""},
      {"refused: a field below a call", "PropBlueprint { A = Sound { B = 1 } }", R"({"set":{"A.B":2}})", ""},
      {"refused: a field below a number", "PropBlueprint { A = 1 }", R"({"set":{"A.B":2}})", ""},
      {"refused: no blueprint", "local bp = { A = 1 }\nPropBlueprint(bp)", R"({"set":{"A":2}})", ""},
      {"refused: cut short", "PropBlueprint { A = 1, B = { ", R"({"set":{"A":2}})", ""},
      {"refused: an open text", "PropBlueprint { A = 'x }", R"({"set":{"A":2}})", ""},
      {"refused: code for a name", "PropBlueprint { A = 1 }", R"({"set":{"A = 1 } os.exit() x":2}})", ""},
      {"refused: a null", "PropBlueprint { A = 1 }", R"({"set":{"A":null}})", ""},
      {"refused: a recipe cut short", "PropBlueprint { A = 1 }", R"({"set":{"A":2})", ""},
      {"refused: an empty file", "", R"({"set":{"A":2}})", ""},
  };
  for (const Case& c : cases) {
    std::string out, why;
    const bool made = ui::BuildStockBlueprint(c.base, c.recipe, &out, &why);
    int count = 0;
    Check(c.what, *c.want ? made && SameTables(L, out, c.want, &count) : !made);
    // (the renderer's reader too, but for what it does not read: sums, comparisons, long texts within each other; and a
    // name given twice stays so there, both with the new value)
    render::BpValue x, y;
    if (*c.want && !std::strstr(c.base, "+ (") && !std::strstr(c.base, "==") && !std::strstr(c.base, "[[ [[") && !std::strstr(c.base, "A = 1, A = 2"))
      Check(std::string(c.what) + " (the renderer's reader)", render::ReadBlueprintFile(out, &x) && render::ReadBlueprintFile(c.want, &y) && SameRead(x, y, "bp"));
    if (made && !*c.want) std::printf("     gave %s\n", out.c_str());
    if (!made && *c.want) std::printf("     refused: %s\n", why.c_str());
  }

  // The maps' own
  Vfs vfs;
  Check("the game's files are there", vfs.Mount(argv[1], "/"));
  Check("the maps are there", vfs.Mount(argv[2], "/maps"));
  int bad = 0, values = 0;
  const auto all = ui::MakeStockBuilds(vfs, true, &bad);
  Check(std::to_string(all.size()) + " blueprints made, " + std::to_string(bad) + " could not be", !all.empty() && bad == 0);
  Check("none is made again where the file is there", ui::MakeStockBuilds(vfs, false, &bad).empty() && bad == 0);
  int same = 0;
  for (const auto& b : all) {
    const auto lab = vfs.ReadFile(b.path);
    render::BpValue x, y;
    const bool ok = lab && SameTables(L, b.text, *lab, &values) && render::ReadBlueprintFile(b.text, &x) && render::ReadBlueprintFile(*lab, &y) && SameRead(x, y, "bp");
    if (ok) ++same;
    else std::printf("     %s differs from the lab's\n", b.path.c_str());
    if (argc > 3) {
      const std::filesystem::path to = std::filesystem::u8path(argv[3]) / std::filesystem::u8path(b.path.substr(1));
      std::filesystem::create_directories(to.parent_path());
      std::ofstream(to, std::ios::binary) << b.text;
      Check("written whole: " + b.path, ReadHost(to) == b.text);
    }
  }
  Check(std::to_string(same) + " of " + std::to_string(all.size()) + " equal the lab's, " + std::to_string(values) + " values", same == static_cast<int>(all.size()));

  // Without the lab's copies, as a player has the map: every one found by listing and by reading
  Vfs player;
  player.Mount(argv[1], "/");
  size_t lists = 0, listed = 0, read = 0;
  for (const std::string& list : vfs.FindFiles("/maps", "stock_builds.json")) lists += player.MountMemoryFile(list, *vfs.ReadFile(list));
  const auto made = ui::MakeStockBuilds(player, false, &bad);
  ui::MountStockBuilds(made, &player);
  const auto found = player.FindFiles("/maps", "*.bp");
  for (const auto& b : all) {
    listed += std::count(found.begin(), found.end(), b.path) == 1;
    read += player.ReadFile(b.path) == b.text && player.IsFolder(b.path.substr(0, b.path.rfind('/')));
  }
  Check("a player's maps: " + std::to_string(made.size()) + " made, all listed and read (" + std::to_string(lists) + " lists)",
        bad == 0 && made.size() == all.size() && listed == all.size() && read == all.size() && found.size() == all.size());
  // The remastered effects, made from FAF's files: each equal to the visuals track's own; from the original's: all made but FAF's alone
  {  // a number in a list, a field that does not fit, one for FAF alone, a base that is cut off
    Vfs v;
    v.MountMemoryFile("/effects/a.bp", "EmitterBlueprint {\n  Size = 1,\n  C = { XRange = 5, Keys = { { x = 0, y = 1, z = 0 }, { x = 5, y = 2, z = 0 } } },\n}\n");
    v.MountMemoryFile("/effects/cut.bp", "EmitterBlueprint {\n  Size = 1,\n  C = { XRange = 5, Keys = { { x = 0, y = 1");
    v.MountMemoryFile("/remastered/stock_builds.json",
                      R"({"files": {"one.bp": {"base": "/effects/a.bp", "set": {"C.Keys.2.y": 2.5, "Size": 3}},
                          "two.bp": {"base": "/effects/a.bp", "set": {"C.Keys.1.y": 9, "C.Keys.3.y": 9, "Size": 3}},
                          "three.bp": {"base": "/effects/a.bp", "set": {"Size": 3}, "faf": true},
                          "four.bp": {"base": "/effects/cut.bp", "set": {}}, "five.bp": {"base": "/effects/none.bp", "set": {}}}})");
    int wrong = 0;
    const auto faf = ui::MakeStockBuilds(v, false, &wrong, ui::StockKind::EffectsFaf);
    const auto text = [&](const char* path) {
      for (const auto& b : faf)
        if (b.path == std::string("/remastered/") + path) return b.text;
      return std::string();
    };
    const auto is = [&](const char* path, const char* want) {
      int count = 0;
      return SameTables(L, text(path), std::string("got = ") + want, &count) || SameTables(L, text(path), std::string("EmitterBlueprint ") + want, &count);
    };
    Check("a number in a curve's list", is("one.bp", "{ Size = 3, C = { XRange = 5, Keys = { { x = 0, y = 1, z = 0 }, { x = 5, y = 2.5, z = 0 } } } }"));
    Check("a curve that does not fit stays the game's, whole; the rest is ours", is("two.bp", "{ Size = 3, C = { XRange = 5, Keys = { { x = 0, y = 1, z = 0 }, { x = 5, y = 2, z = 0 } } } }"));
    Check("a file that is cut off gives none, and is said", text("four.bp").empty() && wrong == 1);
    Check("one of a base that is not there: none, and no error", text("five.bp").empty() && faf.size() == 3);
    Check("the one for FAF alone: not without FAF", ui::MakeStockBuilds(v, false, &wrong, ui::StockKind::EffectsPlain).size() == 2);
  }
  const char* fx = std::getenv("MOHO64_FX_BUILDS");
  const char* fxLab = std::getenv("MOHO64_FX_LAB");
  const char* scd = std::getenv("MOHO64_FX_SCD");
  if (fx && fxLab) {
    const std::string list = ReadHost(std::filesystem::u8path(fx));
    const std::string faf = std::filesystem::u8path(argv[1]).parent_path().generic_string() + "/effects.nx2";
    Vfs game, lab;
    Check("FAF's effects are there", game.Mount(faf, "/") && game.MountMemoryFile("/remastered/stock_builds.json", list));
    Check("the lab's effects are there", lab.Mount(fxLab, "/remastered"));
    const auto effects = ui::MakeStockBuilds(game, false, &bad, ui::StockKind::EffectsFaf);
    int equal = 0;
    values = 0;
    for (const auto& b : effects) {
      const auto own = lab.ReadFile(b.path);
      render::BpValue x, y;
      if (own && SameTables(L, b.text, *own, &values) && render::ReadBlueprintFile(b.text, &x) && render::ReadBlueprintFile(*own, &y) && SameRead(x, y, "bp")) ++equal;
      else std::printf("     %s differs from the lab's\n", b.path.c_str());
    }
    Check(std::to_string(equal) + " of " + std::to_string(effects.size()) + " effects equal the lab's, " + std::to_string(values) + " values; " +
              std::to_string(bad) + " could not be made",
          bad == 0 && effects.size() > 2000 && equal == static_cast<int>(effects.size()));
    ui::MountStockBuilds(effects, &game);
    size_t there = 0;
    for (const auto& b : effects) there += game.ReadFile(b.path) == b.text;
    Check("all are read in their place", there == effects.size());
    if (scd) {
      Vfs plain;
      Check("the original's effects are there", plain.Mount(scd, "/") && plain.MountMemoryFile("/remastered/stock_builds.json", list));
      const auto old = ui::MakeStockBuilds(plain, false, &bad, ui::StockKind::EffectsPlain);
      int whole = 0;
      for (const auto& b : old) {
        render::BpValue x;
        whole += Run(L, b.text) && render::ReadBlueprintFile(b.text, &x) && x.fields.size() > 3;
        lua_settop(L, 0);
      }
      Check(std::to_string(whole) + " of " + std::to_string(old.size()) + " made from the original's files are whole; " + std::to_string(bad) + " could not be made",
            bad == 0 && old.size() > 2000 && whole == static_cast<int>(old.size()));
    }
  }
  lua_close(L);
  std::printf("stock_builds_test: %d failed\n", failed);
  return failed ? 1 : 0;
}
