// [unitparts] The kits (unit_parts.h): kUnitLibrary/parts/<faction>/kit.json and the meshes beside it.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "../json.h"
#include "../remasters.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

static bool Same(const std::string& a, const std::string& b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}
static float Read(const JsonValue& v, double fallback) { return static_cast<float>(v.NumberOr(fallback)); }

const KitPiece* Kit::Piece(const std::string& of) const {
  for (const KitPiece& p : pieces)
    if (Same(p.name, of)) return &p;
  return nullptr;
}
int Kit::Role(const std::string& of) const {
  for (size_t i = 0; i < roles.size(); ++i)
    if (Same(roles[i].name, of)) return static_cast<int>(i);
  return -1;
}

static bool ReadMesh(const moho::Vfs& vfs, const std::string& path, const Kit& kit, KitMesh* mesh, std::string* why) {
  const auto text = vfs.ReadFile(path);
  JsonValue v;
  if (!text) return *why = "there is no " + path.substr(path.rfind('/') + 1), false;
  if (!render::ReadJson(*text, &v, why)) return false;
  for (const JsonValue& p : v["points"].items) {
    if (p.items.size() < 3) return *why = "a point is three numbers", false;
    mesh->points.push_back({Read(p.items[0], 0), Read(p.items[1], 0), Read(p.items[2], 0)});
  }
  const auto &faces = v["faces"].items, &roles = v["roles"].items;
  if (mesh->points.size() < 3 || faces.empty() || faces.size() > 20000 || mesh->points.size() > 40000) return *why = "it needs points and faces (20000 at most)", false;
  for (size_t f = 0; f < faces.size(); ++f) {
    const auto& c = faces[f].items;
    const std::string name = f < roles.size() ? roles[f].StringOr("") : "";
    const int role = name.empty() ? 0 : kit.Role(name);
    if (role < 0) return *why = "the kit has no role \"" + name + "\"", false;
    if (c.size() < 3 || c.size() > 4) return *why = "a face has 3 or 4 corners", false;
    uint32_t k[4] = {};
    for (size_t i = 0; i < c.size(); ++i) {
      const double n = c[i].NumberOr(-1);
      if (n < 0 || n >= static_cast<double>(mesh->points.size())) return *why = "a face names a point that is not there", false;
      k[i] = static_cast<uint32_t>(n);
    }
    mesh->triangles.push_back({k[0], k[1], k[2]}), mesh->roles.push_back(role);
    if (c.size() == 4) mesh->triangles.push_back({k[0], k[2], k[3]}), mesh->roles.push_back(role);
  }
  return true;
}

static std::string ReadPlate(const JsonValue& p, KitPiece* k) {
  for (const JsonValue& c : p["outline"].items)
    if (c.items.size() >= 2) k->outline.push_back({Read(c.items[0], 0), Read(c.items[1], 0)});
  for (const JsonValue& c : p["edge"].items)
    if (c.items.size() >= 2) k->edge.push_back({std::max(Read(c.items[0], 0), 0.0f), std::max(Read(c.items[1], 0), 0.0f)});
  if (k->outline.size() < 3 || k->outline.size() > 200 || k->edge.size() > 32) return "its outline has 3 to 200 points, its edge 32 at most";
  std::array<float, 2> low = k->outline[0], high = low;
  float area = 0;
  for (size_t i = 0; i < k->outline.size(); ++i) {
    const auto a = k->outline[i], b = k->outline[(i + 1) % k->outline.size()];
    area += a[0] * b[1] - a[1] * b[0];
    low = {std::min(low[0], a[0]), std::min(low[1], a[1])}, high = {std::max(high[0], a[0]), std::max(high[1], a[1])};
  }
  if (area < 0) std::reverse(k->outline.begin(), k->outline.end());
  for (auto& c : k->outline) c = {c[0] - (low[0] + high[0]) * 0.5f, c[1] - (low[1] + high[1]) * 0.5f};
  k->size[0] = high[0] - low[0], k->size[1] = high[1] - low[1];
  if (k->edge.size() < 2) k->edge = {{0, 0}, {0, std::min(k->size[0], k->size[1]) * 0.08f}};
  for (const auto& e : k->edge) k->size[2] = std::max(k->size[2], e[1]);
  return "";
}

static std::string ReadPiece(const JsonValue& p, const moho::Vfs& vfs, const std::string& folder, const Kit& kit, KitPiece* k) {
  const std::string mesh = p["mesh"].StringOr("");
  std::string why;
  if (mesh.empty() || mesh.find_first_of("/\\:") != std::string::npos) return "mesh is a file beside kit.json";
  if (!ReadMesh(vfs, folder + mesh, kit, &k->mesh, &why)) return why;
  Vec3 low = k->mesh.points[0], high = low;
  for (Vec3 q : k->mesh.points) {
    low = {std::min(low.x, q.x), std::min(low.y, q.y), std::min(low.z, q.z)};
    high = {std::max(high.x, q.x), std::max(high.y, q.y), std::max(high.z, q.z)};
  }
  // (`tone` changes what it is mostly made of, where the role named is on none of its faces)
  std::vector<size_t> faces(kit.roles.size(), 0);
  for (int role : k->mesh.roles) ++faces[static_cast<size_t>(role)];
  if (!faces[static_cast<size_t>(k->role)]) k->role = static_cast<int>(std::max_element(faces.begin(), faces.end()) - faces.begin());
  for (size_t i = 0; i < 3 && i < p["keep"].items.size(); ++i) k->keep[i] = std::max(Read(p["keep"].items[i], 0), 0.0f);
  k->mouth = Read(p["mouth"], high.z), k->pitch = Read(p["pitch"], high.y - low.y), k->socket = p["socket"].StringOr("");
  k->stiff = std::clamp(Read(p["stiff"], 0.3), 0.0f, 1.0f), k->sag = std::clamp(Read(p["sag"], 0), 0.0f, 1.0f);
  const bool wire = k->kind != "piece";
  k->armor = p["armor"].StringOr(""), k->fits = std::max(Read(p["fits"], 0), 0.0f);
  if (k->kind == "armor" && k->fits <= 0) return "fits says how thick a wire it is made for";
  k->size[0] = std::max(high.x, -low.x) * 2, k->size[1] = wire ? k->pitch : std::max(high.y, -low.y) * 2, k->size[2] = wire ? std::max(high.z, -low.z) * 2 : high.z;
  return "";
}

static std::string ReadBarrel(const JsonValue& p, KitPiece* k) {  // [barrels]
  std::string why;
  if (!ReadSections(p["sections"], &k->sections, &why)) return why;
  if (k->sections.empty()) return "it needs sections";
  const float thick = std::max(Read(p["thickness"], 0.1), 1e-4f);
  k->bore = std::clamp(Read(p["bore"], 0.55), 0.0f, 0.95f), k->boreTone = p["bore_tone"].StringOr("");
  k->size[0] = k->size[2] = thick, k->size[1] = LengthOf(k->sections) * thick;
  return "";
}

static std::string ReadTurretPiece(const JsonValue& p, KitPiece* k) {  // [turrets]
  std::string why;
  if (!ReadTurret(p["shape"], &k->turret, &why)) return why;
  k->size[0] = k->size[1] = k->size[2] = 1;
  return "";
}

static std::string ReadRollingPiece(const JsonValue& p, KitPiece* k) {  // [treads]
  std::string why;
  if (!(k->kind == "tread" ? ReadTread(p["shape"], &k->tread, &why) : ReadWheel(p["shape"], &k->wheel, &why))) return why;
  k->size[0] = k->size[1] = k->size[2] = 1;
  return "";
}

static std::string ReadWingPiece(const JsonValue& p, KitPiece* k) {  // [wings]
  std::string why;
  if (!ReadWing(p["shape"], &k->wing, &why)) return why;
  if (k->wing.plan.empty()) return "its shape has no plan";
  k->size[0] = k->size[1] = k->size[2] = 1;
  return "";
}

static std::string ReadThrusterPiece(const JsonValue& p, KitPiece* k) {  // [thrusters]
  std::string why;
  if (!ReadThruster(p["shape"], &k->thruster, &why)) return why;
  if (k->thruster.sections.empty()) return "it has no sections";
  k->size[0] = k->size[1] = k->size[2] = 1;
  return "";
}

static std::string ReadLightPiece(const JsonValue& p, KitPiece* k) {  // [smalllights]
  std::string why;
  if (!ReadLight(p["shape"], &k->light, &why)) return why;
  k->size[0] = k->size[1] = k->size[2] = 1;
  return "";
}

std::vector<Kit> ReadKits(const moho::Vfs& vfs, std::vector<std::string>* wrong) {
  std::vector<Kit> kits;
  const std::string root = std::string(render::kUnitLibrary) + "/parts/";
  for (const std::string& file : vfs.FindFiles(root, "kit.json")) {
    const std::string folder = file.substr(0, file.rfind('/') + 1);
    if (folder.size() <= root.size()) continue;
    Kit kit;
    kit.name = folder.substr(root.size(), folder.size() - root.size() - 1);
    if (kit.name.find('/') != std::string::npos) continue;
    JsonValue v;
    std::string why;
    if (!render::ReadJson(vfs.ReadFile(file).value_or(""), &v, &why)) {
      wrong->push_back(kit.name + ": " + why);
      continue;
    }
    kit.title = v["title"].StringOr(kit.name);
    for (const auto& [name, r] : v["roles"].members) {
      KitRole k;
      k.name = name;
      for (size_t i = 0; i < 3 && i < r["color"].items.size(); ++i) k.color[i] = std::clamp(Read(r["color"].items[i], 0.5), 0.0f, 1.0f);
      k.roughness = std::clamp(Read(r["roughness"], 0.5), 0.0f, 1.0f), k.metal = std::clamp(Read(r["metal"], 0.5), 0.0f, 1.0f), k.glow = std::clamp(Read(r["glow"], 0), 0.0f, 1.0f);
      k.army = r["army"].kind == JsonValue::Bool && r["army"].boolean;
      kit.roles.push_back(k);
    }
    if (kit.roles.empty()) kit.roles.emplace_back().name = "armor";
    for (const JsonValue& p : v["pieces"].items) {
      KitPiece k;
      const std::string role = p["role"].StringOr("");
      k.name = p["name"].StringOr(""), k.title = p["title"].StringOr(k.name), k.kind = p["kind"].StringOr("plate");
      k.role = role.empty() ? 0 : kit.Role(role), k.gap = std::max(Read(p["gap"], 0), k.kind == "armor" ? -1e3f : 0.0f);
      why = k.name.empty() || kit.Piece(k.name) ? "a name of its own is needed" : k.role < 0 ? "the kit has no role \"" + role + "\"" : k.kind == "plate" ? ReadPlate(p, &k)
          : k.kind == "piece" || k.kind == "wire" || k.kind == "armor" ? ReadPiece(p, vfs, folder, kit, &k) : k.kind == "barrel" ? ReadBarrel(p, &k) : k.kind == "turret" ? ReadTurretPiece(p, &k)
          : k.kind == "tread" || k.kind == "wheel" ? ReadRollingPiece(p, &k) : k.kind == "light" ? ReadLightPiece(p, &k) : k.kind == "thruster" ? ReadThrusterPiece(p, &k) : k.kind == "wing" ? ReadWingPiece(p, &k) : "kind is plate, piece, wire, armor, barrel, turret, tread, wheel, light, thruster or wing";
      if (why.empty() && (k.size[0] < 1e-4f || k.size[1] < 1e-4f || k.size[2] < 1e-5f)) why = "it has no size";
      if (why.empty()) kit.pieces.push_back(std::move(k));
      else wrong->push_back(kit.name + "/" + k.name + ": " + why);
    }
    for (WingPreset& own : OwnWings(kit.name)) {  // [wings] the same for wings
      if (kit.Piece(own.name)) continue;
      KitPiece k;
      k.name = own.name, k.title = own.title, k.kind = "wing", k.role = std::max(kit.Role("armor"), 0), k.wing = std::move(own.shape);
      k.size[0] = k.size[1] = k.size[2] = 1;
      kit.pieces.push_back(std::move(k));
    }
    for (ThrusterPreset& own : OwnThrusters(kit.name)) {  // [thrusters] the engines every kit has, where it has none of that name
      if (kit.Piece(own.name)) continue;
      KitPiece k;
      k.name = own.name, k.title = own.title, k.kind = "thruster", k.role = std::max(kit.Role("armor"), 0), k.thruster = std::move(own.shape);
      k.size[0] = k.size[1] = k.size[2] = 1;
      kit.pieces.push_back(std::move(k));
    }
    for (KitPiece& p : kit.pieces)
      if (!p.socket.empty() && (!kit.Piece(p.socket) || kit.Piece(p.socket)->kind != "piece")) {
        wrong->push_back(kit.name + "/" + p.name + ": there is no socket \"" + p.socket + "\"");
        p.socket.clear();
      }
    for (KitPiece& p : kit.pieces)
      if (!p.armor.empty() && (!kit.Piece(p.armor) || kit.Piece(p.armor)->kind != "armor")) {
        wrong->push_back(kit.name + "/" + p.name + ": there is no armor \"" + p.armor + "\"");
        p.armor.clear();
      }
    for (const KitPiece& p : kit.pieces) {
      if (p.kind == "tread")
        for (const std::string* w : {&p.tread.drive, &p.tread.idler, &p.tread.road, &p.tread.roller})
          if (const KitPiece* on = kit.Piece(*w); !w->empty() && (!on || on->kind != "wheel")) wrong->push_back(kit.name + "/" + p.name + ": there is no wheel \"" + *w + "\"");
      if (p.kind != "turret") continue;
      if (const KitPiece* b = kit.Piece(p.turret.barrel); !p.turret.barrel.empty() && p.turret.barrel != "old" && (!b || b->kind != "barrel")) wrong->push_back(kit.name + "/" + p.name + ": there is no barrel \"" + p.turret.barrel + "\"");
      for (const TurretFitting& f : p.turret.fittings)
        if (const KitPiece* on = kit.Piece(f.piece); !on || on->kind != "piece") wrong->push_back(kit.name + "/" + p.name + ": there is no fitting \"" + f.piece + "\"");
    }
    kits.push_back(std::move(kit));
  }
  return kits;
}

}  // namespace maptool
