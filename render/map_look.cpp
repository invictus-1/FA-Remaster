// [m1look] A map's look file and the shader text it switches on (map_look.h). The road's and the shore foam's HLSL are a
// private study of Mission 1's, kept as it wrote them (its numbers), and put into the shaders' sources at text anchors
// only when the map's look file asks for them, so that elsewhere every source is the same text as before (the shader
// cache and the shipped compiled shaders stay valid).
#include "map_look.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <locale>
#include <sstream>

#include "core/vfs.h"
#include "json.h"
#include "prop_looks.h"  // [m1finish] (PropKindOf)

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// [m1road] (decals.cpp's kShaderTail, before the plain picture's fade is taken) A street (its glow -road: Decals::Show) laid
// with ash and grit over it by the noise of its place, its paint marks (where red and green stand over blue) kept clear;
// 3 and up less of it worn away. Then, at 4, the two drifts of ash.
const char kRoadHead[] = R"hlsl(
  // [m1road] (a street of the map's look file: its glow -2 to -4, Decals::Show) worn with ash and grit, its paint kept
  [branch] if(i.options.w < -1.5 && i.options.z < .5){
    float radius=max(length(ddx(world.xz)),length(ddy(world.xz)));
    float grain=CloudNoise(float3(world.xz*31,8.3))-.5;
    float ash=CloudNoise(float3(world.xz*.72,6.1));
    float wear=CloudNoise(float3(world.xz*4.6,1.7))-.5;
    float closeFade=1-smoothstep(.018,.074,radius);
    float grit=grain*closeFade*.14+wear*.056*(1-smoothstep(.1,.36,radius));
    float luma=dot(c.rgb,float3(.24,.66,.1));
    float aggregate=smoothstep(.28,.72,ash+grit);
    float paintMark=smoothstep(.018,.13,min(c.r,c.g)-c.b);
    float patches=CloudNoise(float3(world.xz*.19,4.19));
    float ashShare=lerp(.08,.44,saturate(aggregate*.68+patches*.46-.12));
    float3 ashDust=float3(.34,.332,.32)+.047*(ash-.5);
    float3 bed=c.rgb*float3(1.08,1.045,.96);
    float3 laid=lerp(bed,ashDust,ashShare*(1-.87*paintMark));
    float worn=i.options.w < -2.5 ? .91 : .74;
    float weathering=saturate(.55*wear+.58*aggregate);
    laid+=grit*(1.25-.52*paintMark)+paintMark*float3(.062,.046,.007)*(1-weathering);
    c.rgb=saturate(laid);
    c.a*=lerp(worn,.99,paintMark)*(1-.21*weathering);
)hlsl";
// (with road 4: two local drifts of ash within the street's own alpha, no new road surface; @@LOT@@ and @@GAP@@ the look's
// yard and gap)
const char kRoadDrifts[] = R"hlsl(
    // Two local ash drifts within existing road alpha. No new road surface.
    if(i.options.w < -3.5){
      float scatter=(ash-.5)*.54+wear*.36+grain*.14;
      float2 yard=world.xz-float2(@@LOT@@);
      if(max(abs(yard.x),abs(yard.y))<2.54){
        float edge=smoothstep(.01,.35,1-max(abs(local.x),abs(local.y))+scatter*.34);
        float inLot=smoothstep(-1.35,-.17,yard.x+scatter);
        c.a*=edge*lerp(.74,.065,inLot);
      }
      float2 gap=world.xz-float2(@@GAP@@);
      float nearEnd=1-smoothstep(1.18,2.48,abs(gap.y));
      float erosion=1-smoothstep(.48,2.18,abs(gap.x)+scatter);
      c.a*=1-nearEnd*erosion*.99;
    }
)hlsl";
const char kRoadTail[] = R"hlsl(
  }
)hlsl";

// [m1foam] (water.cpp's kModernShader, after the surf's white water and before winter's) The foam along the map's own
// shores in shallow water, away from what floats and within 175 of the eye, given over to a thin rim that drifts and
// flecks (1), the same thinner (2), or (3) a band that breathes in and out along the coast.
const char kShoreFoam[] = R"hlsl(
  // [m1foam] (the map's look file's shore foam, groundInfo.z: 1, 2, 3)
  if(groundInfo.z>.5 && deep<1.2 && openHull<.01){
    float drift=CloudNoise(float3(xz*1.35,time*.28));
    float fleck=CloudNoise(float3(xz*8.2+N.xz*.32,time*.59));
    float roll=saturate(.55*drift+.3*lace+.15*fleck);
    float rim=1-smoothstep(.018,.14+.31*roll,max(deep,0));
    float washArea=(1-smoothstep(.31,.85,deep))*(1-smoothstep(75,175,distance));
    float thin=rim*(.09+.5*smoothstep(.23,.81,roll))*(.68+.46*fleck);
    float softened=foam*(.27+.26*roll)+thin;
    if(groundInfo.z>1.5)softened=foam*.23+thin*.76;
    if(groundInfo.z>2.5){
      float surge=CloudNoise(float3(xz*.65+time*.09,time*.37));
      float wobble=CloudNoise(float3(xz*4.4,time*.83));
      float breath=smoothstep(.26,.74,.64*surge+.36*drift);
      float froth=smoothstep(.22,.77,.5*fleck+.26*wobble+.24*lace);
      float width=.055+.245*breath+.085*wobble;
      float coast=1-smoothstep(0,width,max(0,deep+.07*(.5-fleck)));
      softened=foam*.16+coast*(.072+.34*breath)*(.39+froth);
    }
    foam=lerp(foam,saturate(softened),washArea);
  }
)hlsl";

// An edit: `what` put before the one `anchor`.
struct Edit {
  const char* anchor;
  std::string what;
};

// The edits made to a copy, the source replaced only if every anchor is there once; else one line and the source left alone.
bool Splice(std::string* source, const Edit* edits, int count, const char* which) {
  std::string s = *source;
  for (int k = 0; k < count; ++k) {
    const std::string anchor = edits[k].anchor;
    const size_t at = s.find(anchor);
    if (at == std::string::npos || s.find(anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the map's look file: %s shader's source is not as expected (edit %d of %d): left as it is\n", which, k + 1, count);
      return false;
    }
    s.insert(at, edits[k].what.c_str() + 1);  // (+ 1: the raw string's first line break)
  }
  *source = s;
  return true;
}

// Every `token` in `s` given `value`.
void Replace(std::string* s, const std::string& token, const std::string& value) {
  for (size_t at = s->find(token); at != std::string::npos; at = s->find(token, at + value.size())) s->replace(at, token.size(), value);
}

// Two numbers as an HLSL float2's insides ("501.82, 533.16"), whatever the program's locale.
std::string Pair(const double v[2]) {
  std::ostringstream o;
  o.imbue(std::locale::classic());
  o.precision(9);
  o << v[0] << ", " << v[1];
  return o.str();
}

// A JSON number that is finite, as a double; false otherwise.
bool Finite(const JsonValue& v, double* out) {
  if (v.kind != JsonValue::Number || !std::isfinite(v.number)) return false;
  *out = v.number;
  return true;
}

// A JSON whole number from `lo` to `hi`; `fallback` otherwise.
int Whole(const JsonValue& v, int lo, int hi, int fallback) {
  double d = 0;
  if (!Finite(v, &d) || d != std::floor(d) || d < lo || d > hi) return fallback;
  return static_cast<int>(d);
}

// A JSON array of two finite numbers.
bool Two(const JsonValue& v, double out[2]) {
  return v.kind == JsonValue::Array && v.items.size() == 2 && Finite(v.items[0], &out[0]) && Finite(v.items[1], &out[1]);
}

}  // namespace

bool MapLook::Read(const std::string& text, std::string* why) {
  *this = MapLook{};
  JsonValue j;
  std::string error;
  if (!ReadJson(text, &j, &error)) {
    *why = error;
    return false;
  }
  if (j.kind != JsonValue::Object) {
    *why = "not a JSON object";
    return false;
  }
  for (const JsonValue& s : j["streets"].items)  // [m1streets]
    if (s.kind == JsonValue::String && !s.text.empty()) streets.push_back(moho::Vfs::Normalize(s.text));
  road.level = Whole(j["road"], 0, 4, 0);  // [m1road]
  const bool yard = Two(j["yard"], road.yard), gap = Two(j["gap"], road.gap);
  if (!yard) road.yard[0] = road.yard[1] = 0;
  if (!gap) road.gap[0] = road.gap[1] = 0;
  // (the drifts' places as HLSL literals: within a map's reach, else no drifts)
  auto near = [](const double p[2]) { return std::fabs(p[0]) <= 1.0e5 && std::fabs(p[1]) <= 1.0e5; };
  road.drifts = road.level >= 4 && yard && gap && near(road.yard) && near(road.gap);
  for (const JsonValue& b : j["birds"].items) {  // [m1roost] (x, z, how many, how far: each that is not so left out)
    double v[4];
    if (b.kind != JsonValue::Array || b.items.size() != 4 || !Finite(b.items[0], &v[0]) || !Finite(b.items[1], &v[1]) ||
        !Finite(b.items[2], &v[2]) || !Finite(b.items[3], &v[3]) || v[2] < 1 || v[3] <= 0)
      continue;
    // (clamped as doubles before they are made float / int: a place within a map's reach, 1 to 32 birds, at most 512 out)
    birds.push_back({static_cast<float>(std::clamp(v[0], -1.0e5, 1.0e5)), static_cast<float>(std::clamp(v[1], -1.0e5, 1.0e5)),
                     static_cast<int>(std::clamp(v[2], 1.0, 32.0)), static_cast<float>(std::min(v[3], 512.0))});
  }
  foam = Whole(j["foam"], 0, 3, 0);  // [m1foam]
  {  // [m1ground] (every number within a map's reach, being put into the shader as a literal)
    auto one = [](const JsonValue& v, double* out) { return Finite(v, out) && std::fabs(*out) <= 1.0e5; };
    auto two = [&](const JsonValue& v, double out[2]) { return Two(v, out) && std::fabs(out[0]) <= 1.0e5 && std::fabs(out[1]) <= 1.0e5; };
    ground.level = Whole(j["ground"], 0, 8, 0);
    if (ground.level >= 1 && !one(j["water"], &ground.water)) ground.level = 0;
    if (ground.level >= 7 && !(two(j["wall"], ground.wall) && two(j["strike"], ground.strike) && std::hypot(ground.strike[0], ground.strike[1]) >= 1e-3 &&
                               one(j["tile"], &ground.tile) && ground.tile >= 1e-3))  // (smaller: 0 as an HLSL float)
      ground.level = 6;
    if (ground.level >= 8 && !one(j["gain"], &ground.gain)) ground.level = 7;
    // (what its level does not use: none)
    if (ground.level < 1) ground.water = 0;
    if (ground.level < 7) ground.wall[0] = ground.wall[1] = ground.strike[0] = ground.strike[1] = ground.tile = 0;
    if (ground.level < 8) ground.gain = 0;
    if (ground.level < 1)  // [siderock]
      for (const JsonValue& n : j["rock_from_the_side"].items)
        if (const int layer = Whole(n, 0, 8, -1); layer >= 0) ground.side |= 1u << layer;
  }
  if (double times = 0; Finite(j["scenery_lod"], &times) && times > 0) sceneryLod = static_cast<float>(std::clamp(times, 0.25, 8.0));  // [scenlod]
  return true;
}

bool MapLook::Street(const std::string& texture) const {
  if (streets.empty()) return false;
  const std::string name = moho::Vfs::Normalize(texture);
  for (const std::string& s : streets)
    if (s == name) return true;
  return false;
}

std::string MapLook::Describe() const {
  std::ostringstream o;
  o.imbue(std::locale::classic());
  o << streets.size() << " street textures, road " << road.level << (road.drifts ? " with drifts" : "") << ", " << birds.size()
    << " gull roosts, shore foam " << foam << ", ground " << ground.level;  // [m1ground]
  if (ground.side) {  // [siderock]
    o << ", rock from the side: layers";
    for (int n = 0; n < 9; ++n)
      if (ground.side >> n & 1) o << " " << n;
  }
  if (sceneryLod > 0) o << ", scenery's levels as if " << sceneryLod << " times as far";  // [scenlod]
  return o.str();
}

bool ApplyRoadLook(std::string* source, const MapLook::Road& road) {
  if (road.level < 2) return true;
  std::string block = std::string(kRoadHead) + (road.drifts ? kRoadDrifts + 1 : "") + (kRoadTail + 1);
  Replace(&block, "@@LOT@@", Pair(road.yard));
  Replace(&block, "@@GAP@@", Pair(road.gap));
  const Edit edits[] = {
      {"  i.options.x *= steepFade * holeFade;  // [steep]", block},
  };
  return Splice(source, edits, static_cast<int>(sizeof edits / sizeof edits[0]), "a decals'");
}

bool ApplyShoreFoam(std::string* source, int foam) {
  if (foam < 1 || foam > 3) return true;
  const Edit edits[] = {
      {"#if WINTER\n  // (winter water: the foam greyer, none on the ice and slush, which lie over the water)\n", kShoreFoam},
  };
  return Splice(source, edits, static_cast<int>(sizeof edits / sizeof edits[0]), "the water's");
}

// [m1crest] (map_look.h)
namespace {

// A place's coordinate as the study matched it: in hundredths, rounded (from the float a prop's place is).
long long Hundredths(float v) { return static_cast<long long>(std::floor(static_cast<double>(v) * 100 + .5)); }

}  // namespace

bool MapLook::ReadCrests(const std::string& aliases, const std::string& places, std::string* why) {
  crests.clear();
  slopes.clear();
  JsonValue a, p;
  std::string error;
  if (!ReadJson(aliases, &a, &error) || a.kind != JsonValue::Object) {
    *why = "aliases.json: " + (error.empty() ? std::string("not a JSON object") : error);
    return false;
  }
  if (!places.empty() && (!ReadJson(places, &p, &error) || p.kind != JsonValue::Array)) {
    *why = "slopes.json: " + (error.empty() ? std::string("not a JSON array") : error);
    return false;
  }
  for (const auto& [from, to] : a.members) {
    CrestPair c;
    if (to.kind == JsonValue::String) {
      c.model = to.text;
    } else if (to.kind == JsonValue::Array && to.items.size() == 2 && to.items[0].kind == JsonValue::String && to.items[1].kind == JsonValue::String) {
      c.model = to.items[0].text, c.slope = to.items[1].text;
    }
    if (from.empty() || c.model.empty()) continue;  // (an entry not as expected: left out)
    c.model = moho::Vfs::Normalize(c.model);
    if (!c.slope.empty()) c.slope = moho::Vfs::Normalize(c.slope);
    else if (c.model.size() > 8 && c.model.compare(c.model.size() - 8, 8, "_prop.bp") == 0) c.slope = c.model.substr(0, c.model.size() - 8) + "_slope_prop.bp";
    crests[moho::Vfs::Normalize(from)] = c;
  }
  for (const JsonValue& at : p.items) {  // (x, z: each that is not two finite numbers within a map's reach left out)
    double v[2];
    if (Two(at, v) && std::fabs(v[0]) <= 1.0e5 && std::fabs(v[1]) <= 1.0e5) slopes.insert({Hundredths(static_cast<float>(v[0])), Hundredths(static_cast<float>(v[1]))});
  }
  if (crests.empty()) slopes.clear();
  return true;
}

const std::string* MapLook::Crest(const std::string& blueprint, float x, float z) const {
  if (crests.empty()) return nullptr;
  const auto it = crests.find(moho::Vfs::Normalize(blueprint));
  if (it == crests.end()) return nullptr;
  if (!it->second.slope.empty() && slopes.count({Hundredths(x), Hundredths(z)})) return &it->second.slope;
  return &it->second.model;
}

const std::string* MapLook::CrestOfSlope(const std::string& model) const {
  for (const auto& [blueprint, c] : crests)
    if (!c.slope.empty() && c.slope == model) return &c.model;
  return nullptr;
}

// [m1finish] (map_look.h) Her blocks for the models' shader (mesh_renderer.cpp's kShader), as she wrote them; what told them
// apart in her study (a prop look's brightness, kind4.y, with its strength, kind13.z) is the finish's code in kind6.y here.
namespace {

// (DepthPS's and Shade's, before a leaf's cut: an ash_bush's 512-px leaf pictures cut a little more at a middle distance)
const char kFinishCut[] = R"hlsl(
    // [m1finish] (the overlay's ash_bush, kind6.y -2 or -3: a 512-px leaf picture cut a little more at a middle distance)
    if(kind6.y < -1.5 && kind6.y > -3.5){
      uint leafW,leafH;
      albedoMap.GetDimensions(leafW,leafH);
      float mipSize=max(length(ddx(i.uv.xy)),length(ddy(i.uv.xy)))*leafW;
      float plantCut=kind.x;
      if(leafW==512)plantCut+=.077*smoothstep(1,3,mipSize)*(1-smoothstep(28,64,mipSize));
      cover=saturate((albedo.a-plantCut)/max(fwidth(albedo.a),1e-4)+.5);
    }
)hlsl";
// (Shade's, before the modern light: the surface of each finish)
const char kFinishSurface[] = R"hlsl(
    // [m1finish] the overlay's prop finishes (kind6.y: -(2 * finish + variant), MeshRenderer::finishes)
    [branch] if(kind6.y < -1.5){
      uint propFinish=uint(-kind6.y+.5);
      float finishTone=frac(-kind6.y);  // [finishtone] (the entry's finish_tone / 8.5; 0: as it was)
      [branch] if(propFinish<=3 && kind2.y>.5){  // ash_bush (a bush's leaves)
        float a=CloudNoise(i.world*2.4);
        float luma=dot(base,float3(.28,.63,.09));
        base=lerp(base,luma*float3(1.0,.94,.69),.22)*(.79+.19*a);
        metallic=0;roughness=.89;
        emission*=.19;
        uint leafWidth,leafHeight;
        albedoMap.GetDimensions(leafWidth,leafHeight);
        if(leafWidth==512){
          float bud=CloudNoise(i.world*11.5);
          float side=saturate(.55+.45*vertexNormal.y);
          float washLeaf=.38+.38*side+.24*bud;
          base=lerp(base, float3(.143,.16,.072)*washLeaf,.52);
          base*=1+.34*(a-.5)+.21*(bud-.5);
          occlusion=lerp(occlusion,1,.55);
          roughness=.86;
        }
      }
      [branch] if(propFinish==4 || propFinish==5){  // dust_strip (her 0.64 and 0.48 alike)
        float dust=CloudNoise(i.world*2.7);
        base=lerp(base, dot(base,float3(.27,.63,.1))*float3(.91,.92,.91),.48);
        base=min(base,float3(.21,.20,.18))*(.78+.32*dust);
        float strip=smoothstep(.08,.21,max(base.r,max(base.g,base.b)));
        emission=strip*float3(.038,.034,.026)*(.86+.22*dust);roughness=.82;metallic=.08;
      }
      [branch] if(propFinish>=6){  // fractures: 6 her first (1.08), 7 her second (1.16)
        float px=max(length(ddx(i.world)),length(ddy(i.world)));
        float detail=1-smoothstep(.014,.095,px);
        float fracture=CloudNoise(i.world*float3(5,11,5)+1.3);
        float grit=CloudNoise(i.world*42.0)-.5;
        float ledge=CloudNoise(i.world*2.7+float3(0,2,0));
        float top=smoothstep(.18,.92,vertexNormal.y+.27*(fracture-.5));
        float mask=smoothstep(.21,.83,ledge+.34*(fracture-.5));
        float k=propFinish==7?.62:.50;
        float3 rock=lerp(float3(.033,.032,.029),float3(.069,.066,.059),mask);
        rock*=.76+.41*fracture+detail*.24*grit;
        rock+=top*float3(.014,.014,.013)*(.55+ledge);
        if(finishTone>.005)rock*=finishTone*8.5;
        base=lerp(base,rock,k);
        N=normalize(lerp(N,vertexNormal,k*.83));
        roughness=.89;
        if(propFinish==6){
          float3 p=i.world*float3(6,14,6);
          float v=CloudNoise(p+ledge*1.65);
          float fissure=1-smoothstep(.012,.077,abs(v-.43));
          float sand=CloudNoise(i.world*69);
          float wear=smoothstep(.27,.84,ledge+.2*grit);
          base=lerp(base,rock,.24);
          base*=1+detail*(.32*(v-.5)+.24*(sand-.5)-.29*fissure*wear);
          roughness=.88+.08*(v-.5);
        }
      }
    }
)hlsl";
// (Shade's, before it returns the modern light: an ash_bush's 512-px leaves' own light under the sun, and every such bush's
// light kept from glaring)
const char kFinishLight[] = R"hlsl(
    // [m1finish] (the overlay's ash_bush: its light)
    [branch] if(kind6.y < -1.5 && kind6.y > -3.5 && kind2.y>.5){
      uint picWide,picHigh;
      albedoMap.GetDimensions(picWide,picHigh);
      if(picWide==512){
        float sunUp=saturate(3*sunDirection.y);
        float moss=CloudNoise(i.world*4.83);
        lit+=base*(.055+.125*moss)*sunUp*saturate(vertexNormal.y+.47);
      }
      float peak=max(lit.r,max(lit.g,lit.b));
      lit*=1/(1+peak*2.45);
    }
)hlsl";

// An overlay entry's name as prop_looks.cpp's PropLooks::Of takes a blueprint: its path without "_prop.bp" (or "_mesh.bp"),
// normalised; "" where it is none of a map's props.
std::string PropName(const std::string& blueprint) {
  const std::string path = moho::Vfs::Normalize(blueprint);
  size_t end = path.find("_prop.bp");
  if (end == std::string::npos) end = path.find("_mesh.bp");
  if (end == std::string::npos || (path.find("/env/") == std::string::npos && path.find("/takumi_props/") == std::string::npos)) return {};
  return path.substr(0, end);
}

}  // namespace

bool PropFinishes::Any() const {
  for (const auto& [name, code] : by)
    if (code < 0) return true;
  return false;
}

float PropFinishes::Of(const std::string& drawn, const std::string& given) const {
  if (by.empty()) return 0;
  const std::string own = PropName(drawn);
  if (own.empty()) return 0;
  auto it = by.find(own);
  if (it == by.end()) {
    const std::string map = PropName(given);
    if (!map.empty()) it = by.find(map);
  }
  if (it == by.end()) it = by.find(PropKindOf(own));
  return it == by.end() ? 0 : it->second;
}

std::string PropFinishes::Describe() const {
  static const char* const kNames[] = {"", "ash_bush", "dust_strip", "fractures"};
  std::ostringstream o;
  o.imbue(std::locale::classic());
  for (const auto& [name, code] : by)
    if (code < 0) {
      const int c = static_cast<int>(-code + .5f);
      o << (o.tellp() > 0 ? ", " : "") << name << " " << kNames[c / 2] << " " << c % 2;
      if (const float t = -code - static_cast<float>(c); t > 0.001f) o << " tone " << t * 8.5f;
    }
  return o.str();
}

PropFinishes ReadPropFinishes(const JsonValue& props) {
  PropFinishes f;
  for (const auto& [name, v] : props.members) {
    // (named as ReadPropLooks takes them: a path, or a kind's name; letters, digits and / _ - . only)
    if (f.by.size() >= 1000 || name.empty() || name.size() > 200 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_/-. ") != std::string::npos) continue;
    if (name[0] != '/' && name != "tree" && name != "bush" && name != "rock") continue;
    const std::string finish = v["finish"].StringOr("");
    const int which = finish == "ash_bush" ? 1 : finish == "dust_strip" ? 2 : finish == "fractures" ? 3 : 0;
    const int variant = Whole(v["finish_variant"], 0, 1, 0);
    double tone = 1;  // [finishtone] (fractures: how bright its own rock colour is; in the code's fraction, under a half)
    if (which != 3 || !Finite(v["finish_tone"], &tone) || tone < 0.0499 || tone > 4) tone = 1;  // (out of its range: as made)
    f.by.emplace(name, which ? -static_cast<float>(2 * which + variant + (tone == 1 ? 0 : tone / 8.5)) : 0.0f);
  }
  return f;
}

bool ApplyPropFinishes(std::string* source) {
  const Edit edits[] = {
      // (DepthPS's leaf cut, then Shade's, each told by what follows it: no more of a comment's words than it takes. [propfinish] A
      // reworded comment there left missions 1, 2 and 6 without their finishes on 2026-12-24)
      {"    clip(cover - 0.02);\n  } else if (kind.x > 0) {\n    clip(albedo.a - kind.x);\n  }\n  cover *= NearFade(i.world, i.position.xy, kind2.y > 0.5 && look > 0.5 && kind.y < 0.5);  // [foliage] (as Shade's)\n",
       kFinishCut},
      {"    clip(cover - 0.02);\n  } else if (kind.x > 0) {\n    clip(albedo.a - kind.x);\n  }\n  // [foliage] (a leaf's coverage", kFinishCut},
      {"    float3 lit = ModernLight(base, metallic, roughness, occlusion, emission, N, i.world, shadow);\n", kFinishSurface},
      {"    return float4(lit * built, kind.y > 0.5 ? albedo.a : cover);\n", kFinishLight},
  };
  return Splice(source, edits, static_cast<int>(sizeof edits / sizeof edits[0]), "a models'");
}

}  // namespace render
