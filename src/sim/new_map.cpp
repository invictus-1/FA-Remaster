#include "sim/new_map.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string_view>
#include <utility>

#include "core/hostfs.h"
#include "sim/map_overlay.h"

namespace moho {
namespace {

constexpr std::string_view kOurs = "-- Made with Takumi (FA Remastered)\n";
constexpr const char *kHostileArmy = "ARMY_17", *kNeutralArmy = "NEUTRAL_CIVILIAN";  // (the names the game's scripts look for)

void Put32(std::string* s, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) (*s)[at + i] = static_cast<char>(v >> (8 * i));
}

// A .dds file's 128 bytes of head, as the game's maps have them.
std::string DdsHead(int width, int height, bool dxt5) {
  std::string s(128, '\0');
  std::memcpy(s.data(), "DDS ", 4);
  Put32(&s, 4, 124);
  Put32(&s, 8, 0x1007);  // caps, height, width, format
  Put32(&s, 12, static_cast<uint32_t>(height));
  Put32(&s, 16, static_cast<uint32_t>(width));
  Put32(&s, 76, 32);
  Put32(&s, 80, dxt5 ? 4 : 0x41);
  if (dxt5) {
    std::memcpy(s.data() + 84, "DXT5", 4);
  } else {
    Put32(&s, 88, 32);
    Put32(&s, 92, 0xff0000);
    Put32(&s, 96, 0xff00);
    Put32(&s, 100, 0xff);
    Put32(&s, 104, 0xff000000);
  }
  Put32(&s, 108, dxt5 ? 0x1000 : 0x1002);
  return s;
}

// A Lua string, quotes included: whatever the text holds, it stays one text.
std::string Quoted(std::string_view text) {
  std::string s = "\"";
  for (char c : text) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') s += '\\', s += c;
    else if (c == '\n') s += "\\n";
    else if (u >= 32 && u != 127) s += c;
  }
  return s + "\"";
}

// The text Quoted made, after `key`.
std::string Unquoted(const std::string& lua, const char* key) {
  std::string s;
  size_t at = lua.find(key);
  if (at == lua.npos) return s;
  for (at += std::strlen(key); at < lua.size() && lua[at] != '"'; ++at) {
    if (lua[at] != '\\' || ++at == lua.size()) s += lua[std::min(at, lua.size() - 1)];
    else s += lua[at] == 'n' ? '\n' : lua[at];
  }
  return s;
}

bool IsOurs(const std::optional<std::string>& scenario) { return scenario && scenario->compare(0, kOurs.size(), kOurs) == 0; }

std::string Number(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.6g", static_cast<double>(v));
  return b;
}

bool GoodName(const std::string& name) {
  if (name.empty() || name.size() > 40) return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
  const std::string low = hostfs::ToLower(name);
  for (const char* device : {"con", "prn", "aux", "nul"})
    if (low == device) return false;
  return !(low.size() == 4 && low[3] >= '0' && low[3] <= '9' && (low.compare(0, 3, "com") == 0 || low.compare(0, 3, "lpt") == 0));
}

const AiMarkerType* TypeOf(std::string_view type) {
  for (const AiMarkerType& t : AiMarkerTypes())
    if (type == t.type) return &t;
  return nullptr;
}
std::string AiMarkerName(const NewMap& n, size_t i) { return TypeOf(n.aiMarkers[i].type)->name + std::to_string(i + 1); }

// The ground between the four vertices around a point, in world units.
float HeightAt(const ScmapFile& m, NewMap::Point p) {
  const int x = std::clamp(static_cast<int>(p.x), 0, m.width - 1), z = std::clamp(static_cast<int>(p.z), 0, m.height - 1);
  auto at = [&](int i, int k) { return m.heights[static_cast<size_t>(z + k) * (m.width + 1) + x + i] * m.heightScale; };
  const float u = p.x - static_cast<float>(x), v = p.z - static_cast<float>(z);
  return (at(0, 0) * (1 - u) + at(1, 0) * u) * (1 - v) + (at(0, 1) * (1 - u) + at(1, 1) * u) * v;
}

std::string ScenarioLua(const NewMap& n, const ScmapFile& m) {
  const std::string path = "/maps/" + n.name + "/" + n.name;
  std::string s(kOurs), armies;
  s += "version = 3\nScenarioInfo = {\n    name = " + Quoted(n.title) + ",\n    description = " + Quoted(n.description) +
       ",\n    type = 'skirmish',\n    starts = true,\n    preview = '',\n    size = {" + std::to_string(m.width) + ", " +
       std::to_string(m.height) + "},\n    map = '" + path + ".scmap',\n    save = '" + path + "_save.lua',\n    script = '" + path +
       "_script.lua',\n    norushradius = 70,\n";
  for (size_t i = 1; i <= n.starts.size(); ++i) {
    const std::string army = "ARMY_" + std::to_string(i);
    s += "    norushoffsetX_" + army + " = 0,\n    norushoffsetY_" + army + " = 0,\n";
    armies += "'" + army + "',";
  }
  return s + "    Configurations = {\n        ['standard'] = {\n            teams = {\n                { name = 'FFA', armies = {" + armies +
         "} },\n            },\n            customprops = {\n" +
         (n.units.empty() ? "" : "                ['ExtraArmies'] = STRING( '" + std::string(kHostileArmy) + " " + kNeutralArmy + "' ),\n") +
         "            },\n        },\n    }\n}\n";
}

// An army's entry: its groups by name, each with the units it takes
std::string ArmyLua(const NewMap& n, const ScmapFile& m, const std::string& army, int number, int* units) {
  std::string s = "        ['" + army +
                  "'] = {\n            personality = '',\n            plans = '',\n            color = 0,\n            faction = 0,\n"
                  "            Economy = {\n                mass = 0,\n                energy = 0,\n            },\n            Alliances = {\n            },\n"
                  "            ['Units'] = GROUP {\n                orders = '',\n                platoon = '',\n                Units = {\n";
  // (a player's INITIAL group stays empty: with a unit in it the game makes no commander)
  const bool player = number > 0;
  for (const char* group : {"INITIAL", "START", "WRECKAGE"}) {
    const bool wrecks = group[0] == 'W';
    std::string list;
    for (const NewMap::Unit& u : n.units) {
      if (u.wreck != wrecks || (wrecks ? number != NewMap::kNeutral : u.army != number || (group[0] == 'S') != player)) continue;
      float y = HeightAt(m, u.at);
      if (m.hasWater) y = std::max(y, m.waterElevation);
      list += "                            ['UNIT_" + std::to_string(++*units) + "'] = {\n                                type = '" + hostfs::ToLower(u.blueprint) +
              "',\n                                orders = '',\n                                platoon = '',\n                                Position = { " +
              Number(u.at.x) + ", " + Number(y) + ", " + Number(u.at.z) + " },\n                                Orientation = { 0, " + Number(u.turn) +
              ", 0 },\n                            },\n";
    }
    if (group[0] == 'I' || !list.empty())
      s += std::string("                    ['") + group + "'] = GROUP {\n                        orders = '',\n                        platoon = '',\n" +
           "                        Units = {\n" + list + "                        },\n                    },\n";
  }
  return s + "                },\n            },\n            PlatoonBuilders = {\n                next_platoon_builder_id = '0',\n                Builders = {\n"
             "                },\n            },\n        },\n";
}

std::string SaveLua(const NewMap& n, const ScmapFile& m) {
  std::string s(kOurs);
  s += "Scenario = {\n    next_area_id = '1',\n    Props = {\n    },\n    Areas = {\n";
  for (const NewMap::Area& a : n.areas)
    s += "        ['" + a.name + "'] = {\n            ['rectangle'] = RECTANGLE( " + Number(a.x0) + ", " + Number(a.z0) + ", " + Number(a.x1) + ", " + Number(a.z1) +
         " ),\n        },\n";
  s += "    },\n    MasterChain = {\n        ['_MASTERCHAIN_'] = {\n            Markers = {\n";
  auto marker = [&](const std::string& name, NewMap::Point p, const char* type, const char* color, const char* prop, const std::string& resource) {
    s += "                ['" + name + "'] = {\n" + resource + "                    ['color'] = STRING( '" + color +
         "' ),\n                    ['type'] = STRING( '" + type + "' ),\n                    ['prop'] = STRING( '/env/common/props/markers/" + prop +
         "' ),\n                    ['orientation'] = VECTOR3( 0, 0, 0 ),\n                    ['position'] = VECTOR3( " + Number(p.x) + ", " +
         Number(HeightAt(m, p)) + ", " + Number(p.z) + " ),\n                },\n";
  };
  for (size_t i = 0; i < n.starts.size(); ++i) marker("ARMY_" + std::to_string(i + 1), n.starts[i], "Blank Marker", "ff800080", "M_Blank_prop.bp", "");
  for (size_t i = 0; i < n.mass.size(); ++i)
    marker("Mass " + std::to_string(i + 1), n.mass[i], "Mass", "ff808080", "M_Mass_prop.bp",
           "                    ['size'] = FLOAT( 1 ),\n                    ['resource'] = BOOLEAN( true ),\n                    ['amount'] = FLOAT( 100 ),\n"
           "                    ['editorIcon'] = STRING( '/textures/editor/marker_mass.bmp' ),\n");
  for (size_t i = 0; i < n.hydrocarbon.size(); ++i)
    marker("Hydrocarbon " + std::to_string(i + 1), n.hydrocarbon[i], "Hydrocarbon", "ff008000", "M_Hydrocarbon_prop.bp",
           "                    ['size'] = FLOAT( 3 ),\n                    ['resource'] = BOOLEAN( true ),\n                    ['amount'] = FLOAT( 100 ),\n");
  for (size_t i = 0; i < n.aiMarkers.size(); ++i) {
    const AiMarkerType& t = *TypeOf(n.aiMarkers[i].type);
    std::string more = t.hint ? "                    ['hint'] = BOOLEAN( true ),\n" : "";
    if (t.graph) {
      std::vector<int> others;  // (by number, whatever order the links are in: ReadMap compares)
      for (const auto& [a, b] : n.links)
        if (a == static_cast<int>(i) || b == static_cast<int>(i)) others.push_back(a == static_cast<int>(i) ? b : a);
      std::sort(others.begin(), others.end());
      std::string next;
      for (int o : others) next += (next.empty() ? "" : " ") + AiMarkerName(n, static_cast<size_t>(o));
      more += std::string("                    ['graph'] = STRING( '") + t.graph + "' ),\n                    ['adjacentTo'] = STRING( '" + next + "' ),\n";
    }
    marker(AiMarkerName(n, i), n.aiMarkers[i].at, t.type, t.color, t.prop, more);
  }
  for (const NewMap::Place& p : n.places) marker(p.name, p.at, "Blank Marker", "ff800080", "M_Blank_prop.bp", "");
  int units = 0;
  std::string armies;
  for (size_t i = 1; i <= n.starts.size(); ++i) armies += ArmyLua(n, m, "ARMY_" + std::to_string(i), static_cast<int>(i), &units);
  if (!n.units.empty()) armies += ArmyLua(n, m, kHostileArmy, NewMap::kHostile, &units) + ArmyLua(n, m, kNeutralArmy, NewMap::kNeutral, &units);
  s += "            },\n        },\n    },\n    Chains = {\n    },\n    next_queue_id = '1',\n    Orders = {\n    },\n"
       "    next_platoon_id = '1',\n    Platoons = {\n    },\n    next_army_id = '" + std::to_string(n.starts.size() + 1) +
       "',\n    next_group_id = '1',\n    next_unit_id = '" + std::to_string(units + 1) + "',\n    Armies = {\n" + armies;
  return s + "    },\n}\n";
}

constexpr std::string_view kOldScriptLua =  // (before a map could have units; written over)
    "local ScenarioUtils = import('/lua/sim/ScenarioUtilities.lua')\n\n"
    "function OnPopulate()\n    ScenarioUtils.InitializeArmies()\nend\n\nfunction OnStart(self)\nend\n";
constexpr std::string_view kScriptLua =
    "local ScenarioUtils = import('/lua/sim/ScenarioUtilities.lua')\n\n"
    "-- Units of a mod that is not switched on are left out.\n"
    "local function KeepKnown(group)\n    for name, unit in group.Units do\n        if unit.type == 'GROUP' then\n            KeepKnown(unit)\n"
    "        elseif not __blueprints[unit.type] then\n            group.Units[name] = nil\n        end\n    end\nend\n\n"
    "function OnPopulate()\n    for _, army in Scenario.Armies do\n        KeepKnown(army.Units)\n    end\n    ScenarioUtils.InitializeArmies()\n"
    "    -- what stands beside each player's commander\n    for _, name in ListArmies() do\n        local army = Scenario.Armies[name]\n"
    "        if army and ScenarioUtils.FindUnitGroup('START', army.Units) then\n            ScenarioUtils.CreateArmyGroup(name, 'START')\n        end\n    end\nend\n\n"
    "function OnStart(self)\nend\n";

}  // namespace

const std::vector<AiMarkerType>& AiMarkerTypes() {
  static const std::vector<AiMarkerType> types = {
      {"Expansion Area", "Expansion_", "ff008080", "M_Expansion_prop.bp", nullptr, true},
      {"Large Expansion Area", "LargeExpansion_", "ffff0080", "M_Expansion_prop.bp", nullptr, true},
      {"Naval Area", "NavalArea_", "ff0000FF", "M_Expansion_prop.bp", nullptr, true},
      {"Protected Experimental Construction", "Experimental_", "ff0000AA", "M_Expansion_prop.bp", nullptr, true},
      {"Defensive Point", "Defensive_", "ff008000", "M_Defensive_prop.bp", nullptr, true},
      {"Naval Defensive Point", "NavalDefensive_", "ff0080FF", "M_Defensive_prop.bp", nullptr, true},
      {"Rally Point", "Rally_", "FF808000", "M_Defensive_prop.bp", nullptr, true},
      {"Naval Rally Point", "NavalRally_", "ff00FFFF", "M_Defensive_prop.bp", nullptr, true},
      {"Combat Zone", "CombatZone_", "ff800000", "M_CombatZone_prop.bp", nullptr, true},
      {"Island", "Island_", "ff0000AA", "M_CombatZone_prop.bp", nullptr, true},
      {"Transport Marker", "Transport_", "ff80A088", "M_Blank_prop.bp", nullptr, false},
      {"Naval Link", "NavalLink_", "ffff0000", "M_Blank_prop.bp", nullptr, false},
      {"Land Path Node", "LandPN", "ff00ff00", "M_Path_prop.bp", "DefaultLand", true},
      {"Amphibious Path Node", "AmphPN", "ff00ffff", "M_Path_prop.bp", "DefaultAmphibious", true},
      {"Water Path Node", "WaterPN", "ff0000ff", "M_Path_prop.bp", "DefaultWater", true},
      {"Air Path Node", "AirPN", "ffffffff", "M_Path_prop.bp", "DefaultAir", true},
  };
  return types;
}

std::string PlainDds(int width, int height, uint32_t argb) {
  std::string s = DdsHead(width, height, false);
  const size_t n = static_cast<size_t>(width) * height;
  s.resize(128 + n * 4);
  for (size_t i = 0; i < n; ++i) Put32(&s, 128 + i * 4, argb);
  return s;
}

std::string PlainDxt5(int width, int height, uint16_t color565, uint8_t alpha) {
  std::string s = DdsHead(width, height, true);
  std::string block(16, '\0');
  block[0] = block[1] = static_cast<char>(alpha);
  Put32(&block, 8, color565 * 0x10001u);
  for (size_t n = static_cast<size_t>((width + 3) / 4) * ((height + 3) / 4); n; --n) s += block;
  return s;
}

ScmapFile EmptyMap(int cells, float height, float water) {
  int n = 256;
  while (n < 2048 && n * 2 <= cells) n *= 2;
  ScmapFile m;
  m.head = {2, static_cast<int32_t>(0xbeeffeed), 2};
  m.size = {static_cast<float>(n), static_cast<float>(n)};
  m.preview = PlainDds(256, 256, 0xff405030);
  m.version = 56;
  m.width = m.height = n;
  m.heights.assign(static_cast<size_t>(n + 1) * (n + 1), static_cast<uint16_t>(std::clamp(height / m.heightScale, 0.0f, 65535.0f)));
  m.shader = "TTerrain";
  m.background = "/textures/environment/blackbackground.dds";
  m.skyCubemap = "/textures/environment/skycube_evergreen01a.dds";
  m.environments = {{"<default>", "/textures/environment/envcube_evergreen01a.dds"}};
  m.lightingMultiplier = 1.5f;
  m.sunDirection = {0.616f, 0.559f, 0.555f};
  m.sunColor = {1.38f, 1.29f, 1.14f};
  m.shadowFill = {0.54f, 0.54f, 0.7f};
  m.specular = {0.31f, 0, 0, 0};
  m.bloom = 0.03f;
  m.fogColor = {0.37f, 0.49f, 0.45f};
  m.fogEnd = 750;
  m.hasWater = water >= 0;
  m.waterElevation = water >= 0 ? water : -10000;
  m.waterDeep = water >= 0 ? std::max(0.0f, water - 2.5f) : -10000;
  m.waterAbyss = water >= 0 ? std::max(0.0f, water - 15) : -10000;
  m.waterColor = {0, 0.7f, 1.5f};
  m.waterColorLerp = {0.064f, 0.119f};
  m.refraction = 0.375f;
  m.fresnelBias = 0.15f;
  m.fresnelPower = 1.5f;
  m.unitReflection = 0.5f;
  m.skyReflection = 1.5f;
  m.sunShininess = 50;
  m.sunStrength = 10;
  m.waterSunDirection = {0.0995f, -0.9626f, 0.2519f};
  m.waterSunColor = {0.81f, 0.47f, 0.33f};
  m.sunReflection = 5;
  m.sunGlow = 0.1f;
  m.waterCubemap = m.skyCubemap;
  m.waterRamp = "/textures/engine/waterramp.dds";
  m.waveRepeat = {0.0009f, 0.009f, 0.05f, 0.5f};
  for (ScmapFile::Wave& w : m.waves) w = {{0.005f, 0.005f}, "/textures/engine/waves.dds"};
  m.minimap = {24, static_cast<int32_t>(0xff2b5a8c), static_cast<int32_t>(0xff707070), static_cast<int32_t>(0xff8ca3b3),
               static_cast<int32_t>(0xff3a5c2a), static_cast<int32_t>(0xffbfb58c)};
  m.albedo[0] = {"/env/evergreen2/layers/evgrass005_albedo.dds", 4};
  m.albedo[9] = {"/env/evergreen/layers/macrotexture000_albedo.dds", 128};
  m.normal[0] = {"/env/evergreen2/layers/evtrans01_normals.dds", 4};
  m.normalMapSize = {n, n};
  m.normalMaps = {PlainDxt5(n, n, 0x8410, 128)};
  m.maskLow = m.maskHigh = PlainDds(n / 2, n / 2, 0);
  m.waterMaps = {PlainDxt5(n / 2, n / 2, 0, 0)};
  m.foam = m.depthBias = std::vector<uint8_t>(static_cast<size_t>(n / 2) * (n / 2), 0);
  m.flatness = std::vector<uint8_t>(static_cast<size_t>(n / 2) * (n / 2), 255);
  m.terrainTypes.assign(static_cast<size_t>(n) * n, 1);
  return m;
}

// What a map must be to be written, and to be taken from a file (the same rules both ways: what ReadMap gives, SaveLua
// and the Check view index and measure without asking again).
static bool SoundMap(const NewMap& n, const ScmapFile& m, std::string* why) {
  if (!GoodName(n.name)) return *why = "the map's name may hold letters, digits and _ only, 40 at most", false;
  if (n.starts.empty() || n.starts.size() > 16) return *why = "a map has 1 to 16 start places", false;
  std::vector<NewMap::Point> ai;
  for (const NewMap::AiMarker& a : n.aiMarkers) {
    if (!TypeOf(a.type)) return *why = "an AI marker of no known kind", false;
    ai.push_back(a.at);
  }
  std::vector<std::pair<int, int>> seen;
  const int markers = static_cast<int>(n.aiMarkers.size());
  for (auto [a, b] : n.links) {
    if (a < 0 || b < 0 || a >= markers || b >= markers || a == b || n.aiMarkers[a].type != n.aiMarkers[b].type || !TypeOf(n.aiMarkers[a].type)->graph)
      return *why = "a link joins what are not two path nodes of one kind", false;
    if (a > b) std::swap(a, b);
    if (std::find(seen.begin(), seen.end(), std::pair(a, b)) != seen.end()) return *why = "a link is there twice", false;
    seen.emplace_back(a, b);
  }
  for (const std::vector<NewMap::Point>* points : {&n.starts, &n.mass, &n.hydrocarbon, static_cast<const std::vector<NewMap::Point>*>(&ai)})
    for (NewMap::Point p : *points)
      if (!(p.x >= 0 && p.z >= 0 && p.x <= static_cast<float>(m.width) && p.z <= static_cast<float>(m.height)))
        return *why = "a start place, a resource or an AI marker lies outside the map", false;
  auto inside = [&m](float x, float z) { return x >= 0 && z >= 0 && x <= static_cast<float>(m.width) && z <= static_cast<float>(m.height); };
  if (n.units.size() > 5000) return *why = "a map has 5000 units at most", false;
  for (const NewMap::Unit& u : n.units) {
    if (!GoodName(u.blueprint)) return *why = "a unit's blueprint has no good name", false;
    if (!inside(u.at.x, u.at.z) || !std::isfinite(u.turn)) return *why = "a unit stands outside the map", false;
    if (!u.wreck && (u.army < NewMap::kHostile || u.army > static_cast<int>(n.starts.size()))) return *why = "a unit's army has no start place", false;
  }
  std::vector<std::string> names;
  for (size_t i = 0; i < n.aiMarkers.size(); ++i) names.push_back(AiMarkerName(n, i));
  for (const NewMap::Place& p : n.places) {
    if (!GoodName(p.name) || p.name.compare(0, 5, "ARMY_") == 0 || std::find(names.begin(), names.end(), p.name) != names.end())
      return *why = "a place's name is taken, or holds more than letters, digits and _", false;
    if (!inside(p.at.x, p.at.z)) return *why = "a place lies outside the map", false;
    names.push_back(p.name);
  }
  names.clear();
  for (const NewMap::Area& a : n.areas) {
    if (!GoodName(a.name) || std::find(names.begin(), names.end(), a.name) != names.end())
      return *why = "an area's name is taken, or holds more than letters, digits and _", false;
    if (!inside(a.x0, a.z0) || !inside(a.x1, a.z1) || !(a.x0 < a.x1 && a.z0 < a.z1)) return *why = "an area is empty or lies outside the map", false;
    names.push_back(a.name);
  }
  return true;
}

static std::filesystem::path HostPath(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

bool WriteMap(const std::string& mapsFolder, const NewMap& n, const ScmapFile& m, std::string* why) {
  if (!SoundMap(n, m, why)) return false;
  std::string scmap;
  if (!m.Write(&scmap, why)) return false;
  if (!hostfs::IsDirectory(mapsFolder)) return *why = "there is no such maps folder", false;

  const std::string folder = mapsFolder + "/" + n.name, base = folder + "/" + n.name;
  const bool made = !hostfs::Stat(folder);
  std::error_code ec;
  if (!made) {
    if (!IsOurs(hostfs::ReadFile(base + "_scenario.lua"))) return *why = "another map has this name", false;
  } else {
    std::filesystem::create_directory(HostPath(folder), ec);
    if (ec) return *why = "the map's folder cannot be made", false;
  }
  // All of them or none: each is written beside its old file, the old ones are copied, then all go in their places (the
  // scenario first: a half-written folder is still ours). Where one fails, the copies go back. A copy that lies there
  // already is from a save that could not be undone, perhaps the only one of that file: it is never written over.
  struct File {
    std::string at, text, copy;  // copy: the old file's, "" without one
    bool written = false, placed = false;
  };
  std::vector<File> files;
  files.push_back({base + "_scenario.lua", ScenarioLua(n, m), {}});
  files.push_back({base + "_save.lua", SaveLua(n, m), {}});
  files.push_back({base + ".scmap", std::move(scmap), {}});
  const std::optional<std::string> script = hostfs::ReadFile(base + "_script.lua");
  if (script ? *script == kOldScriptLua : !hostfs::Stat(base + "_script.lua")) files.push_back({base + "_script.lua", std::string(kScriptLua), {}});
  bool ok = true;
  for (File& f : files) {
    if (!ok) break;
    f.written = true;
    ok = hostfs::WriteFile(f.at + ".new", f.text, true);
    if (!ok || !hostfs::Stat(f.at)) continue;
    const std::optional<std::string> old = hostfs::ReadFile(f.at);
    if (!old) { ok = false; continue; }
    f.copy = f.at + ".before";
    for (int k = 1; hostfs::Stat(f.copy); ++k) f.copy = f.at + ".before" + std::to_string(k);
    ok = hostfs::WriteFile(f.copy, *old, true);  // (hostfs's, which sees a full disk)
  }
  for (File& f : files) f.placed = ok = ok && hostfs::RenameOver(f.at + ".new", f.at);
  bool back = true;
  for (File& f : files) {
    if (!ok && f.placed) {
      if (f.copy.empty()) {
        std::filesystem::remove(HostPath(f.at), ec);
      } else {
        if (!hostfs::RenameOver(f.copy, f.at)) back = false;  // (the old file keeps its copy)
        f.copy.clear();
      }
    }
    if (f.written && !f.placed) std::filesystem::remove(HostPath(f.at + ".new"), ec);
    if (!f.copy.empty()) std::filesystem::remove(HostPath(f.copy), ec);
  }
  if (!ok && made) std::filesystem::remove(HostPath(folder), ec);  // (only when empty)
  if (!ok) *why = !back ? "the map cannot be written; what it was lies beside it, in files named .before" : made ? "the map cannot be written" : "the map cannot be written; it is as it was";
  return ok;
}

bool ReadMap(const std::string& mapsFolder, const std::string& name, NewMap* map, ScmapFile* file, std::string* why) {
  if (!GoodName(name)) return *why = "there is no such map", false;
  const std::string base = mapsFolder + "/" + name + "/" + name;
  const std::optional<std::string> scenario = hostfs::ReadFile(base + "_scenario.lua"), save = hostfs::ReadFile(base + "_save.lua"),
                                   scmap = hostfs::ReadFile(base + ".scmap");
  if (!scenario || !save || !scmap) return *why = "there is no such map", false;
  if (!IsOurs(scenario)) return *why = "this map was not made here", false;
  NewMap n;
  n.name = name;
  n.title = Unquoted(*scenario, "    name = \"");
  n.description = Unquoted(*scenario, "    description = \"");
  for (const MapPlace& p : MapPlaces(*save)) {
    std::vector<NewMap::Point>* to = p.unit                      ? nullptr
                                     : p.type == "Blank Marker" && p.name.compare(0, 5, "ARMY_") == 0 ? &n.starts
                                     : p.type == "Mass"         ? &n.mass
                                     : p.type == "Hydrocarbon"  ? &n.hydrocarbon
                                                                : nullptr;
    if (to) to->push_back({p.x, p.z});
    else if (!p.unit && p.type == "Blank Marker") n.places.push_back({p.name, {p.x, p.z}});
    else if (!p.unit && TypeOf(p.type)) n.aiMarkers.push_back({p.type, {p.x, p.z}});
  }
  for (size_t at = 0; (at = save->find("['rectangle'] = RECTANGLE( ", at)) != save->npos; ++at) {
    NewMap::Area a{};
    const size_t end = save->rfind("'] = {", at), begin = end == save->npos || end == 0 ? save->npos : save->rfind('\'', end - 1);
    if (begin == save->npos || std::sscanf(save->c_str() + at, "['rectangle'] = RECTANGLE( %f, %f, %f, %f", &a.x0, &a.z0, &a.x1, &a.z1) != 4) break;
    a.name = save->substr(begin + 1, end - begin - 1);
    n.areas.push_back(std::move(a));
  }
  // the units, by the army and the group they stand under (as ArmyLua writes them)
  int army = 0;
  bool wrecks = false;
  for (size_t at = std::min(save->find("\n    Armies = {\n"), save->size()); at < save->size(); at = std::min(save->find('\n', at + 1), save->size())) {
    const char* line = save->c_str() + at + 1;
    char text[64];
    NewMap::Unit u;
    if (std::strncmp(line, "        ['", 10) == 0) {
      const std::string name(line + 10, std::strcspn(line + 10, "'"));
      army = name == kNeutralArmy ? NewMap::kNeutral : name == kHostileArmy ? NewMap::kHostile : std::atoi(name.c_str() + std::min<size_t>(5, name.size()));
    } else if (std::strncmp(line, "                    ['", 22) == 0) {
      wrecks = line[22] == 'W';
    } else if (std::sscanf(line, "                                type = '%60[A-Za-z0-9_]', orders = '', platoon = '', Position = { %f, %*f, %f }, Orientation = { 0, %f", text, &u.at.x,
                           &u.at.z, &u.turn) == 4) {
      u.blueprint = text;
      u.army = army;
      u.wreck = wrecks;
      n.units.push_back(std::move(u));
    }
  }
  // the links, from the names after each node's adjacentTo, each once
  for (size_t at = 0, node = 0; (at = save->find("['adjacentTo'] = STRING( '", at)) != save->npos; ++node) {
    while (node < n.aiMarkers.size() && !TypeOf(n.aiMarkers[node].type)->graph) ++node;
    if (node >= n.aiMarkers.size()) break;
    at += 26;
    const std::string names = save->substr(at, save->find('\'', at) - at);
    for (size_t from = 0; from < names.size();) {
      const size_t to = std::min(names.find(' ', from), names.size()), digits = names.find_first_of("0123456789", from);
      const int other = digits < to ? std::atoi(names.c_str() + digits) - 1 : -1;
      // (a name of no marker there is: no link, and the compare below refuses the file. Until 2026-12-09 SaveLua read
      // past the markers for it.)
      if (other > static_cast<int>(node) && static_cast<size_t>(other) < n.aiMarkers.size()) n.links.emplace_back(static_cast<int>(node), other);
      from = to + 1;
    }
  }
  ScmapFile m;
  if (!m.Read(*scmap, why)) return false;
  if (!SoundMap(n, m, why)) return false;  // (a file made or changed elsewhere: WriteMap's rules, before anything is indexed by it)
  if (SaveLua(n, m) != *save) return *why = "its _save.lua was changed by hand, and saving would lose that", false;
  *map = std::move(n);
  *file = std::move(m);
  return true;
}

}  // namespace moho
