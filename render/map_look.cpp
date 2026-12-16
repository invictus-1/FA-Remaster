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
    << " gull roosts, shore foam " << foam;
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

}  // namespace render
