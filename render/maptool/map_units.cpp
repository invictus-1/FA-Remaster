// (map_units.h)
#include "map_units.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

#include "../bp_reader.h"

namespace maptool {

namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// "<LOC uel0201_name>MA12 Striker": the words after the tag.
std::string Words(const std::string& s) {
  const size_t end = s.rfind("<LOC", 0) == 0 ? s.find('>') : std::string::npos;
  return end == std::string::npos ? s : s.substr(end + 1);
}

}  // namespace

std::vector<UnitKind> UnitKinds(const moho::Vfs& vfs) {
  std::vector<UnitKind> all;
  std::unordered_set<std::string> seen;
  for (const char* from : {"/units", "/mods"})
    for (const std::string& path : vfs.FindFiles(from, "*_unit.bp")) {
      UnitKind u;
      u.id = Lower(path.substr(path.rfind('/') + 1));
      u.id.resize(u.id.size() - 8);
      u.mod = from[1] == 'm';
      if (u.id.empty() || !seen.insert(u.id).second) continue;  // (the game's own first, as ModelCache::UnitBlueprintPath)
      const auto text = vfs.ReadFile(path);
      render::BpValue bp;
      if (!text || !render::ReadBlueprintFile(*text, &bp)) continue;
      std::unordered_set<std::string> categories;
      for (const render::BpValue& c : bp["Categories"].items) categories.insert(c.StringOr(""));
      if (bp["Display"].kind == render::BpValue::Nil) continue;  // (a mod's changes of a unit that is there already)
      u.name = Words(bp["General"]["UnitName"].StringOr(""));
      u.what = Words(bp["Description"].StringOr(""));
      u.faction = Lower(bp["General"]["FactionName"].StringOr(""));
      auto is = [&](const char* c) { return categories.count(c) > 0; };
      u.kind = is("COMMAND") || is("SUBCOMMANDER") ? "commander" : is("EXPERIMENTAL") ? "experimental" : is("STRUCTURE") ? "structure" : is("AIR") ? "air" : is("NAVAL") ? "naval" : is("LAND") ? "land" : "other";
      u.tech = is("TECH1") ? 1 : is("TECH2") ? 2 : is("TECH3") ? 3 : 0;
      u.ours = vfs.Exists("/preview/" + u.id + "/" + u.id + "_lod0.scm");
      all.push_back(std::move(u));
    }
  std::sort(all.begin(), all.end(), [](const UnitKind& a, const UnitKind& b) { return a.id < b.id; });
  return all;
}

}  // namespace maptool
