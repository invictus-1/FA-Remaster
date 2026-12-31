#include "icons.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bp_reader.h"
#include "core/vfs.h"
#include "dds.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// Positions arrive in screen pixels. The colouring is the original's (its technique TStrategicIcon):
// a pixel whose colour is within half the colour cube's edge of middle grey takes the army's colour;
// black outlines and white markings stay as they are.
const char kShader[] = R"hlsl(
Texture2D symbols : register(t0);

struct VIn {
  float2 position : POSITION;
  float2 uv : TEXCOORD0;
  float4 color : COLOR;
};
struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float4 color : COLOR;
};
VOut VS(VIn i) {
  VOut o;
  o.position = float4(i.position.x * viewport.z * 2 - 1, 1 - i.position.y * viewport.w * 2, 0, 1);
  o.uv = i.uv;
  o.color = i.color;
  return o;
}
float4 PS(VOut i) : SV_Target {
  // [projicons] (a shot's: 4 added to u: its glow, a round soft light, uv 0..1 over the quad; 2 added: its symbol in the
  // picture's own colours, no army's put in - the nuke's yellow lies near the middle grey's edge)
  if (i.uv.x >= 4) {
    float2 d = float2(i.uv.x - 4, i.uv.y) * 2 - 1;
    float fall = saturate(1 - length(d));
    return float4(i.color.rgb, i.color.a * fall * (2 - fall));
  }
  if (i.uv.x >= 2) {
    float4 own = symbols.SampleLevel(samplerPointClamp, float2(i.uv.x - 2, i.uv.y), 0);
    if (own.a <= 0) discard;
    return own;
  }
  float4 c = symbols.SampleLevel(samplerPointClamp, i.uv, 0);
  float3 d = c.rgb - 0.5;
  if (dot(d, d) < 0.25) c.rgb = i.color.rgb;
  c.a *= i.color.a;
  if (c.a <= 0) discard;
  return c;
}
)hlsl";

const char kIconFolder[] = "/textures/ui/common/game/strategicicons/";
constexpr float kGlowWide = 2.2f;  // [projicons] a symbol's glow: this many times the symbol's width
// [projicons] what the game's (the last one: FAF's) projectile blueprints name
const char* const kShotSymbols[] = {
    "/textures/ui/common/game/unit-over/icon-nuke_bmp.dds", "/textures/ui/common/game/strategicicons/icon_strategic_antinuke.dds",
    "/textures/ui/common/game/strategicicons/icon_strategic_artillery.dds", "/textures/ui/common/game/strategicicons/icon_tactical_nuke_missile.dds"};

}  // namespace

bool StrategicIcons::Init(std::string* error) {
  std::string source = std::string(kViewShaderBlock) + kShader;
  gfx::PipelineDesc pd;
  pd.name = "strategic icons";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}, {"TEXCOORD", 0, gfx::AttrType::Float2, 8}, {"COLOR", 0, gfx::AttrType::UByte4N, 16}};
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.blend = gfx::Blend::Alpha;
  pipeline_ = device_->CreatePipeline(pd, error);
  if (!pipeline_) return false;
  gfx::BufferDesc bd;
  bd.stride = sizeof(Vertex);
  bd.dynamic = true;
  buffer_ = device_->CreateBuffer(bd);
  atlasPixels_.assign(static_cast<size_t>(kAtlasSize) * kAtlasSize * 4, 0);
  // the last pixel: plain mid-grey, which the shader draws in whatever colour is asked (the bars)
  for (int c = 0; c < 4; ++c) atlasPixels_[atlasPixels_.size() - 4 + static_cast<size_t>(c)] = c < 3 ? 128 : 255;
  // [projicons] (the shots' few symbols now, not with the first nuke of a game: a new symbol makes the whole texture anew)
  for (const char* path : kShotSymbols)
    if (vfs_->Exists(path)) Load(path, path);
  return true;
}

// The symbol of that name, put into the shared texture when it is first asked for. -1: no such file.
int StrategicIcons::Icon(const std::string& name, const char* suffix) { return Load(name, kIconFolder + name + suffix + ".dds"); }

int StrategicIcons::Load(const std::string& name, const std::string& path, int size) {
  auto known = iconByName_.find(name);
  if (known != iconByName_.end()) return known->second;
  int index = -1;
  auto file = vfs_->ReadFile(path);
  DdsImage image;
  std::vector<uint8_t> pixels;
  std::string error;
  if (!file) {
    fprintf(stderr, "render: strategic icon %s: file not found\n", path.c_str());
  } else if (!ParseDds(*file, &image, &error) || !DecodeRgba(image, 0, &pixels)) {
    fprintf(stderr, "render: strategic icon %s: %s\n", path.c_str(), error.empty() ? "a format symbols are not read from" : error.c_str());
  } else {
    if (size > 0 && size < image.width && size < image.height) {
      // made smaller: each new pixel the average of the old ones it covers (colours weighed by
      // their alpha, so see-through pixels do not darken the edge)
      std::vector<uint8_t> small(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
          const int x0 = x * image.width / size, x1 = std::max((x + 1) * image.width / size, x0 + 1);
          const int y0 = y * image.height / size, y1 = std::max((y + 1) * image.height / size, y0 + 1);
          float sum[4] = {0, 0, 0, 0};
          for (int v = y0; v < y1; ++v)
            for (int u = x0; u < x1; ++u) {
              const uint8_t* p = &pixels[(static_cast<size_t>(v) * static_cast<size_t>(image.width) + static_cast<size_t>(u)) * 4];
              const float a = static_cast<float>(p[3]);
              sum[0] += static_cast<float>(p[0]) * a;
              sum[1] += static_cast<float>(p[1]) * a;
              sum[2] += static_cast<float>(p[2]) * a;
              sum[3] += a;
            }
          uint8_t* q = &small[(static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4];
          const float count = static_cast<float>((x1 - x0) * (y1 - y0));
          for (int c = 0; c < 3; ++c) q[c] = static_cast<uint8_t>(sum[3] > 0 ? std::min(sum[c] / sum[3] + 0.5f, 255.0f) : 0.0f);
          q[3] = static_cast<uint8_t>(std::min(sum[3] / count + 0.5f, 255.0f));
        }
      pixels.swap(small);
      image.width = image.height = size;
    }
    return Put(name, image.width, image.height, pixels.data());
  }
  iconByName_.emplace(name, index);
  return index;
}

int StrategicIcons::Put(const std::string& name, int width, int height, const uint8_t* pixels) {
  int index = -1;
  if (rowX_ + width + 1 > kAtlasSize) {  // the row is full: start the next
    rowX_ = 1;
    rowY_ += rowHeight_ + 1;
    rowHeight_ = 0;
  }
  if (width + 2 > kAtlasSize || rowY_ + height + 1 > kAtlasSize) {
    fprintf(stderr, "render: strategic icon %s: no room left in the symbols' texture\n", name.c_str());
  } else {
    for (int y = 0; y < height; ++y)
      std::memcpy(&atlasPixels_[(static_cast<size_t>(rowY_ + y) * kAtlasSize + static_cast<size_t>(rowX_)) * 4],
                  &pixels[static_cast<size_t>(y) * static_cast<size_t>(width) * 4], static_cast<size_t>(width) * 4);
    index = static_cast<int>(rects_.size());
    rects_.push_back({rowX_, rowY_, width, height});
    rowX_ += width + 1;
    rowHeight_ = std::max(rowHeight_, height);
    atlasChanged_ = true;
  }
  iconByName_.emplace(name, index);
  return index;
}

// [offmark] The sign of a thing switched off, or of a unit that is paused, as the game's own picture has it (a red ring with a
// bar from its upper left to its lower right, on black), made smooth at the size asked for: each pixel the average of 8 x 8
// places in it.
int StrategicIcons::OwnMark(int size) {
  const std::string name = "our mark at " + std::to_string(size);
  if (const auto known = iconByName_.find(name); known != iconByName_.end()) return known->second;
  std::vector<uint8_t> pixels(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
  const float half = static_cast<float>(size) * 0.5f;
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      int inside = 0, red = 0;
      for (int k = 0; k < 64; ++k) {
        const float u = (static_cast<float>(x) + (static_cast<float>(k % 8) + 0.5f) / 8 - half) / half;
        const float v = (static_cast<float>(y) + (static_cast<float>(k / 8) + 0.5f) / 8 - half) / half;
        const float r = std::sqrt(u * u + v * v);
        if (r > 1) continue;
        ++inside;
        if ((r < 0.80f && r > 0.53f) || (r <= 0.53f && std::fabs(u - v) < 0.19f)) ++red;  // (|u - v| is the way from the bar's middle times the root of 2)
      }
      uint8_t* p = &pixels[(static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4];
      const float share = inside ? static_cast<float>(red) / static_cast<float>(inside) : 0.0f;
      p[0] = static_cast<uint8_t>(235 * share + 0.5f), p[1] = static_cast<uint8_t>(26 * share + 0.5f), p[2] = static_cast<uint8_t>(20 * share + 0.5f);
      p[3] = static_cast<uint8_t>(static_cast<float>(inside) / 64 * 255 + 0.5f);
    }
  return Put(name, size, size, pixels.data());
}

int StrategicIcons::BlipIcon(const std::string& name, const std::string& motion) {
  // [pick] (ui request 43) the original's blips: one of strategicIcons.lua's four GenericIcons, by what the unit is (its
  // blueprint's Physics.MotionType; CWldSession::RenderStrategicIcons 0x85b6e0, EGenericIconType): no tech level shown.
  // Without a motion type, by its own icon's name; and where the game's files have none of the four, as before (the
  // icon's own shape's generic)
  std::string plain;
  if (motion == "RULEUMT_Air") plain = "icon_fighter_generic";
  else if (motion == "RULEUMT_Water" || motion == "RULEUMT_SurfacingSub") plain = "icon_ship_generic";
  else if (motion.empty() || motion == "RULEUMT_None") {
    const bool mobile = name.find("land") != std::string::npos || name.find("ship") != std::string::npos || name.find("sub") != std::string::npos ||
                        name.find("fighter") != std::string::npos || name.find("bomber") != std::string::npos || name.find("gunship") != std::string::npos ||
                        name.find("commander") != std::string::npos || name.find("experimental") != std::string::npos;
    if (!motion.empty() || !mobile) plain = "icon_structure_generic";
    else if (name.find("ship") != std::string::npos || name.find("sub") != std::string::npos) plain = "icon_ship_generic";
    else if (name.find("fighter") != std::string::npos || name.find("bomber") != std::string::npos || name.find("gunship") != std::string::npos) plain = "icon_fighter_generic";
    else plain = "icon_land_generic";
  } else {
    plain = "icon_land_generic";  // (land, amphibious, hover)
  }
  if (vfs_->Exists(kIconFolder + plain + "_rest.dds")) return Icon(plain);
  const size_t under = name.rfind('_');
  if (under == std::string::npos) return -1;
  const std::string own = name.substr(0, under) + "_generic";
  return vfs_->Exists(kIconFolder + own + "_rest.dds") ? Icon(own) : -1;
}

const StrategicIcons::Kind* StrategicIcons::ForBlueprint(const std::string& blueprintPath) {
  auto known = kinds_.find(blueprintPath);
  if (known != kinds_.end()) return known->second.get();
  Kind* kind = kinds_.emplace(blueprintPath, std::make_unique<Kind>()).first->second.get();
  // (read from the file in either case: the simulation does not say it)
  auto text = vfs_->ReadFile(blueprintPath);
  BpValue bp;
  const bool readable = text && ReadBlueprintFile(*text, &bp);
  if (readable)
    for (const BpValue& weapon : bp["Weapon"].items)
      if (weapon["RenderFireClock"].kind == BpValue::Bool && weapon["RenderFireClock"].boolean) kind->fireClock = true;
  if (readable)  // [lifebarrule]
    kind->noLifeBar = (bp["LifeBarRender"].kind == BpValue::Bool && !bp["LifeBarRender"].boolean) ||
                      (bp["Display"]["HideLifebars"].kind == BpValue::Bool && bp["Display"]["HideLifebars"].boolean);
  if (readable) {  // [iconrules]
    kind->flies = bp["Air"]["CanFly"].kind == BpValue::Bool && bp["Air"]["CanFly"].boolean;
    for (const BpValue& category : bp["Categories"].items)
      if (category.kind == BpValue::String && category.string == "CARRIER") kind->carrier = true;
  }
  auto said = said_.find(blueprintPath);
  if (said != said_.end()) {  // the simulation's word for it, in place of the file's
    const Said& s = said->second;
    std::string name = s.icon;
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!name.empty()) {
      kind->name = name;
      kind->icon = Icon(name);
      if (vfs_->Exists(kIconFolder + name + "_selected.dds")) kind->iconSelected = Icon(name + "_selected", "");
      kind->iconBlip = BlipIcon(name, readable ? bp["Physics"]["MotionType"].StringOr(std::string()) : std::string());
    }
    kind->priority = std::clamp(s.priority, 0, 255);
    if (s.fadeIn > 0) kind->fadeIn = s.fadeIn;
    if (s.selectionX > 0) kind->selectionX = s.selectionX;
    if (s.selectionZ > 0) kind->selectionZ = s.selectionZ;
    kind->selectionGiven = s.selectionX > 0 && s.selectionZ > 0;
    kind->selectionThickness = s.selectionThickness;
    for (int i = 0; i < 3; ++i) kind->selectionOffset[i] = s.selectionOffset[i];
    // (its life bar as the simulation's blueprint says it; where that says none, by the selection's size)
    kind->lifeBarSize = s.lifeBarSize > 0 ? s.lifeBarSize : kind->selectionX * 2;
    if (s.lifeBarHeight > 0) kind->lifeBarHeight = s.lifeBarHeight;
    kind->lifeBarOffset = s.lifeBarOffset > 0 ? s.lifeBarOffset : kind->selectionZ;
    return kind;
  }
  if (!readable) return kind;  // the models report a blueprint that cannot be read
  kind->fadeIn = static_cast<float>(bp["Display"]["Mesh"]["IconFadeInZoom"].NumberOr(130));
  kind->priority = std::clamp(static_cast<int>(bp["StrategicIconSortPriority"].NumberOr(128)), 0, 255);
  std::string name = bp["StrategicIconName"].StringOr(std::string());
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (!name.empty()) {
    kind->name = name;
    kind->icon = Icon(name);
    if (vfs_->Exists(kIconFolder + name + "_selected.dds")) kind->iconSelected = Icon(name + "_selected", "");
    kind->iconBlip = BlipIcon(name, bp["Physics"]["MotionType"].StringOr("RULEUMT_None"));
  }
  kind->selectionX = static_cast<float>(bp["SelectionSizeX"].NumberOr(0.5));
  kind->selectionZ = static_cast<float>(bp["SelectionSizeZ"].NumberOr(0.5));
  kind->selectionGiven = bp["SelectionSizeX"].NumberOr(0) > 0 && bp["SelectionSizeZ"].NumberOr(0) > 0;
  kind->selectionThickness = static_cast<float>(bp["SelectionThickness"].NumberOr(0));
  kind->selectionOffset[0] = static_cast<float>(bp["SelectionCenterOffsetX"].NumberOr(0));
  kind->selectionOffset[1] = static_cast<float>(bp["SelectionCenterOffsetY"].NumberOr(0));
  kind->selectionOffset[2] = static_cast<float>(bp["SelectionCenterOffsetZ"].NumberOr(0));
  kind->lifeBarSize = static_cast<float>(bp["LifeBarSize"].NumberOr(kind->selectionX * 2));
  kind->lifeBarHeight = static_cast<float>(bp["LifeBarHeight"].NumberOr(0.075));
  kind->lifeBarOffset = static_cast<float>(bp["LifeBarOffset"].NumberOr(kind->selectionZ));
  return kind;
}

void StrategicIcons::Define(const std::string& blueprintPath, const std::string& icon, int priority, float fadeIn, float selectionX, float selectionZ,
                            float lifeBarSize, float lifeBarHeight, float lifeBarOffset, float selectionThickness,
                            const float* selectionOffset) {
  Said& s = said_[blueprintPath];
  s = {icon, priority, fadeIn, selectionX, selectionZ, lifeBarSize, lifeBarHeight, lifeBarOffset};
  s.selectionThickness = selectionThickness;
  for (int i = 0; selectionOffset && i < 3; ++i) s.selectionOffset[i] = selectionOffset[i];
  kinds_.erase(blueprintPath);  // read anew the next time a unit of that kind is shown
}

void StrategicIcons::Begin(const View& view) {
  view_ = view;
  listed_.clear();
  marks_.clear();
  under_.clear();
  bars_.clear();
  shotList_.clear();
  pixel_ = scale > 0 ? scale : std::max({1.0f, playerScale, std::floor(static_cast<float>(view.height) / 1080.0f + 0.25f)});
}

// [iconrules] (the original's 0x85d880: rest, selected, over, selectedover; the selected ones for a unit seen now)
int StrategicIcons::PictureOf(const Kind* kind, bool selected, bool blip, bool known, bool pointedAt) {
  if (blip && !known && kind->iconBlip >= 0) return kind->iconBlip;
  if (pointedAt && !kind->name.empty()) {
    int& over = selected && !blip ? kind->iconSelectedOver : kind->iconOver;
    if (over == -2) {
      const std::string form = kind->name + (selected && !blip ? "_selectedover" : "_over");
      over = vfs_->Exists(kIconFolder + form + ".dds") ? Icon(form, "") : -1;
    }
    if (over >= 0) return over;
  }
  return selected && kind->iconSelected >= 0 ? kind->iconSelected : kind->icon;
}

void StrategicIcons::Blit(const Kind* kind, Vec3 color, bool selected, int cx, int cy, uint32_t* pixels, int width, int height, bool blip, bool known, bool pointedAt, int under) {
  const int icon = PictureOf(kind, selected, blip, known, pointedAt);
  if (icon < 0) return;
  if (under >= 0) BlitPicture(under, nullptr, cx, cy, pixels, width, height);  // [underlay]
  BlitPicture(icon, &color, cx, cy, pixels, width, height);
}

void StrategicIcons::BlitPicture(int icon, const Vec3* color, int cx, int cy, uint32_t* pixels, int width, int height) const {
  if (icon < 0) return;
  const Rect& r = rects_[static_cast<size_t>(icon)];
  auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
  const uint32_t army[3] = {color ? byte(color->x) : 0, color ? byte(color->y) : 0, color ? byte(color->z) : 0};
  for (int y = 0; y < r.height; ++y) {
    const int py = cy - r.height / 2 + y;
    if (py < 0 || py >= height) continue;
    for (int x = 0; x < r.width; ++x) {
      const int px = cx - r.width / 2 + x;
      if (px < 0 || px >= width) continue;
      const uint8_t* s = &atlasPixels_[(static_cast<size_t>(r.y + y) * kAtlasSize + static_cast<size_t>(r.x + x)) * 4];
      if (s[3] == 0) continue;
      // the shader's rule: within half the colour cube's edge of middle grey, the army's colour
      const float d0 = static_cast<float>(s[0]) / 255.0f - 0.5f, d1 = static_cast<float>(s[1]) / 255.0f - 0.5f, d2 = static_cast<float>(s[2]) / 255.0f - 0.5f;
      const bool tinted = color && d0 * d0 + d1 * d1 + d2 * d2 < 0.25f;
      const uint32_t c[3] = {tinted ? army[0] : s[0], tinted ? army[1] : s[1], tinted ? army[2] : s[2]};
      uint32_t& to = pixels[static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)];
      const uint32_t a = s[3], ia = 255 - a;
      const uint32_t red = (c[0] * a + ((to >> 16) & 0xff) * ia) / 255, green = (c[1] * a + ((to >> 8) & 0xff) * ia) / 255,
                     blue = (c[2] * a + (to & 0xff) * ia) / 255;
      to = 0xff000000u | red << 16 | green << 8 | blue;
    }
  }
}

int StrategicIcons::UnderlayIcon(const std::string& name) {
  return !name.empty() && vfs_->Exists(kIconFolder + name + "_rest.dds") ? Icon(name) : -1;
}

// --- [projicons], [hitblink] ---

bool StrategicIcons::BlinkedOut(uint32_t hitTick, uint32_t tick, float blend) const {
  if (hitTick == 0 || tick < hitTick || !(static_cast<float>(tick - hitTick) < blinkSeconds * 10)) return false;
  const double phase = (static_cast<double>(tick) + static_cast<double>(blend)) * static_cast<double>(blinkRate);
  return phase - std::floor(phase) > 0.5;
}

const StrategicIcons::ShotKind* StrategicIcons::ShotFor(const std::string& path) {
  auto known = shotKinds_.find(path);
  if (known != shotKinds_.end()) return known->second.get();
  ShotKind* kind = shotKinds_.emplace(path, std::make_unique<ShotKind>()).first->second.get();
  auto text = path.empty() ? std::nullopt : vfs_->ReadFile(path);
  BpValue bp;
  if (!text || !ReadBlueprintFile(*text, &bp)) return kind;
  for (const BpValue& category : bp["Categories"].items)
    if (category.kind == BpValue::String && category.string == "PROJECTILE") kind->shows = true;
  if (!kind->shows) return kind;
  kind->square = static_cast<float>(std::clamp(bp["Display"]["StrategicIconSize"].NumberOr(1), 0.0, 64.0));  // (a mod's slip of a million would hold the minimap up)
  const std::string symbol = bp["StrategicIconName"].StringOr(std::string());
  if (symbol.empty()) return kind;
  kind->named = true;
  kind->icon = Load(symbol, symbol);
  if (kind->icon < 0) return kind;
  const Rect& r = rects_[static_cast<size_t>(kind->icon)];
  uint32_t sum[3] = {0, 0, 0}, count = 0;
  for (int y = 0; y < r.height; ++y)
    for (int x = 0; x < r.width; ++x) {
      const uint8_t* p = &atlasPixels_[(static_cast<size_t>(r.y + y) * kAtlasSize + static_cast<size_t>(r.x + x)) * 4];
      if (p[3] < 128 || std::max({p[0], p[1], p[2]}) < 128) continue;
      for (int c = 0; c < 3; ++c) sum[c] += p[c];
      ++count;
    }
  if (count) kind->glow = sum[2] / count << 16 | sum[1] / count << 8 | sum[0] / count;
  return kind;
}

// (the camera's zoom, the ui's: worldview.cpp EyeDistance and FovYOf, whose upright field of view is the camera's own over
// the picture's aspect; the original asks its target zoom, which a zoom under way reaches a moment later)
bool StrategicIcons::ShotsShown(const Camera& camera, int width, int height) const {
  const float aspect = std::max(1.0f, static_cast<float>(width) / static_cast<float>(std::max(height, 1)));
  return shots.on && 2 * camera.distance * std::tan(camera.fovY * 0.5f) * aspect >= shots.fromZoom;
}

void StrategicIcons::AddShot(const ShotKind* kind, Vec3 position, Vec3 color, double clock) {
  if (!kind->shows || (kind->named && (kind->icon < 0 || !shots.symbols))) return;
  float x, y;
  if (!OnScreen(position, &x, &y)) return;
  Shot s{std::floor(x + 0.5f), std::floor(y + 0.5f), kind->icon, 0, 0, 0};  // (rounded to whole pixels, as the original)
  float half = 0;
  if (kind->named) {
    const Rect& r = rects_[static_cast<size_t>(kind->icon)];
    half = static_cast<float>(std::max(r.width, r.height)) * pixel_ * shots.size * 0.5f;
    if (shots.glow && shots.glowSeconds > 0) {
      // (the original writes the glow into the picture's alpha, from which its bloom makes the light round the symbol; its
      // clock ran on once for every such shot, so that two nukes pulsed twice as fast: here all keep the one time)
      const double at = std::fmod(std::max(clock, 0.0), static_cast<double>(shots.glowSeconds)) / static_cast<double>(shots.glowSeconds);
      const float up = static_cast<float>(at <= 0.5 ? at * 2 : 2 - at * 2);
      const float alpha = std::clamp(shots.glowMin + (shots.glowMax - shots.glowMin) * up, 0.0f, 1.0f);
      s.glow = kind->glow | static_cast<uint32_t>(alpha * 255.0f) << 24;
      half *= kGlowWide;
    }
  } else {
    s.square = std::max(1.0f, std::floor(kind->square * pixel_ * shots.size + 0.5f));
    half = s.square * 0.5f;
    auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    s.color = shots.yellow ? 0xff00ffffu : 0xff000000u | byte(color.z) << 16 | byte(color.y) << 8 | byte(color.x);
  }
  if (x + half < 0 || y + half < 0 || x - half > static_cast<float>(view_.width) || y - half > static_cast<float>(view_.height)) return;
  shotList_.push_back(s);
}

void StrategicIcons::BlitShot(const ShotKind* kind, Vec3 color, int cx, int cy, uint32_t* pixels, int width, int height) const {
  if (!shots.on || !kind->shows || (kind->named && (kind->icon < 0 || !shots.symbols))) return;
  const Rect r = kind->named ? rects_[static_cast<size_t>(kind->icon)] : Rect{};
  const int w = std::max(1, static_cast<int>(std::floor((kind->named ? static_cast<float>(r.width) : kind->square) * shots.size + 0.5f)));
  const int h = std::max(1, static_cast<int>(std::floor((kind->named ? static_cast<float>(r.height) : kind->square) * shots.size + 0.5f)));
  auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
  const uint32_t square = shots.yellow ? 0xffffff00u : 0xff000000u | byte(color.x) << 16 | byte(color.y) << 8 | byte(color.z);
  for (int y = 0; y < h; ++y) {
    const int py = cy - h / 2 + y;
    if (py < 0 || py >= height) continue;
    for (int x = 0; x < w; ++x) {
      const int px = cx - w / 2 + x;
      if (px < 0 || px >= width) continue;
      uint32_t& to = pixels[static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)];
      if (!kind->named) {
        to = square;
        continue;
      }
      const uint8_t* s = &atlasPixels_[(static_cast<size_t>(r.y + y * r.height / h) * kAtlasSize + static_cast<size_t>(r.x + x * r.width / w)) * 4];
      const uint32_t a = s[3], ia = 255 - a;
      if (a == 0) continue;
      to = 0xff000000u | (s[0] * a + ((to >> 16) & 0xff) * ia) / 255 << 16 | (s[1] * a + ((to >> 8) & 0xff) * ia) / 255 << 8 | (s[2] * a + (to & 0xff) * ia) / 255;
    }
  }
}

// Where a place in the world is in the picture, in pixels; false: behind the camera.
bool StrategicIcons::OnScreen(Vec3 position, float* x, float* y) const {
  const Mat4& m = view_.constants.viewProj;
  const float w = m.m[3][0] * position.x + m.m[3][1] * position.y + m.m[3][2] * position.z + m.m[3][3];
  if (w <= 1e-4f) return false;
  const float nx = (m.m[0][0] * position.x + m.m[0][1] * position.y + m.m[0][2] * position.z + m.m[0][3]) / w;
  const float ny = (m.m[1][0] * position.x + m.m[1][1] * position.y + m.m[1][2] * position.z + m.m[1][3]) / w;
  *x = (nx * 0.5f + 0.5f) * static_cast<float>(view_.width);
  *y = (0.5f - ny * 0.5f) * static_cast<float>(view_.height);
  return true;
}

void StrategicIcons::AddBar(Vec3 position, float fraction, float widthPixels, int kind, float drop, float thick) {
  float x, y;
  if (!OnScreen(position, &x, &y)) return;
  if (x < -100 || y < -100 || x > static_cast<float>(view_.width) + 100 || y > static_cast<float>(view_.height) + 100) return;
  bars_.push_back({x, y + drop, widthPixels, std::clamp(fraction, 0.0f, 1.0f), kind, thick});
}

// [thinbars] How high a bar's filling is (0x85cd40): a pixel less than the bar, at least two.
static float BarFill(float thick) { return std::max(thick - 1, 2.0f); }

bool StrategicIcons::BarsAnchor(size_t from, float* x, float* y) const {
  bool any = false;
  for (size_t i = from; i < bars_.size(); ++i) {
    const Bar& bar = bars_[i];
    const float bottom = std::floor(bar.y) + std::max(bar.thick, 1 + BarFill(bar.thick));  // (as Draw)
    *x = std::floor(bar.x);
    *y = any ? std::max(*y, bottom) : bottom;
    any = true;
  }
  return any;
}

void StrategicIcons::AddMark(int icon, Vec3 position, float lift) {
  if (icon < 0) return;
  float x, y;
  if (!OnScreen(position, &x, &y)) return;
  y -= lift;
  if (x < -100 || y < -100 || x > static_cast<float>(view_.width) + 100 || y > static_cast<float>(view_.height) + 100) return;
  // [markzoom] (Chris's test of 2026-12-03, the ui's request 61: "Pause marks too big" with the camera far out, where allies'
  // marks filled the screen) twice its picture's size up to the zoom markZoom, smaller in step with the zoom from there on,
  // never under markSmall times its picture (kept in the entry's priority, in hundredths; markZoom 0: twice at every zoom)
  float big = 2.0f;
  if (markZoom > 0) big = std::clamp(2.0f * markZoom / std::max(Depth(position), 1.0f), markSmall, 2.0f);
  if (ownMark) {  // [offmark]
    // (its width in whole pairs of the screen's pixels, so that it stays as sharp while the zoom runs)
    const float share = markZoom > 0 ? (big - markSmall) / std::max(2.0f - markSmall, 1e-3f) : 1.0f;
    const int size = std::max(8, static_cast<int>(std::lround((7 + 7 * std::clamp(share, 0.0f, 1.0f)) * pixel_ * 0.5f)) * 2);
    // (the first time at a scale of the screen every size it can take there, so that the symbols' texture is made anew once, not with
    // each step of a zoom)
    if (marksMadeFor_ != pixel_) {
      marksMadeFor_ = pixel_;
      for (int s = std::max(8, static_cast<int>(std::lround(7 * pixel_ * 0.5f)) * 2); s <= static_cast<int>(std::lround(14 * pixel_ * 0.5f)) * 2; s += 2) OwnMark(s);
    }
    if (const int own = OwnMark(size); own >= 0) {
      marks_.push_back({x, y - 3.5f * pixel_ - static_cast<float>(size) * 0.5f, own, 0xffffffffu, 0});  // (0: pixel for pixel)
      return;
    }
  }
  marks_.push_back({x, y, icon, 0xffffffffu, static_cast<int>(big * 100.0f + 0.5f)});
}

void StrategicIcons::AddPlainMark(int icon, Vec3 position) {
  float x, y;
  if (icon < 0 || !OnScreen(position, &x, &y)) return;
  if (x < -40 || y < -40 || x > static_cast<float>(view_.width) + 40 || y > static_cast<float>(view_.height) + 40) return;
  Listed l{x, y, icon, 0xffffffffu, 100};
  l.plain = true;
  marks_.push_back(l);
}

void StrategicIcons::AddUnder(int icon, Vec3 position, float alpha) {
  if (icon < 0 || alpha <= 0.004f) return;
  float x, y;
  if (!OnScreen(position, &x, &y)) return;
  if (x < -40 || y < -40 || x > static_cast<float>(view_.width) + 40 || y > static_cast<float>(view_.height) + 40) return;
  under_.push_back({x, y, icon, (static_cast<uint32_t>(std::min(alpha, 1.0f) * 255.0f + 0.5f) << 24) | 0xffffffu, 0});
}

void StrategicIcons::Add(const Kind* kind, Vec3 position, Vec3 color, bool selected, bool blip, bool known, float share, int layer, int under) {
  if (kind->icon < 0) return;
  const int icon = PictureOf(kind, selected, blip, known, layer == kPointedAt);
  // how far it has come in ([iconzoom] ComeIn: by the zoom, as the original measures it)
  float alpha = ComeIn(kind, position);
  if (blip || always) alpha = 1;  // (a blip is all there is to see of the unit; or the player wants them at every distance)
  alpha *= share;
  if (alpha <= 0) return;
  float x, y;
  if (!OnScreen(position, &x, &y)) return;
  const Rect& r = rects_[static_cast<size_t>(icon)];
  const float halfW = static_cast<float>(r.width) * pixel_ * 0.5f, halfH = static_cast<float>(r.height) * pixel_ * 0.5f;
  if (x + halfW < 0 || y + halfH < 0 || x - halfW > static_cast<float>(view_.width) || y - halfH > static_cast<float>(view_.height)) return;
  auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
  listed_.push_back({x, y, icon, byte(alpha) << 24 | byte(color.z) << 16 | byte(color.y) << 8 | byte(color.x), kind->priority, layer, under});
}

// [iconzoom] The original (CWldSession::RenderStrategicIcons): the unit's x and z, the map's elevation there
// (STIMap::GetElevation 0x44fb90; the water's where that is higher), plus two small heights read from the unit (+0xb0 of
// one of its objects and +0x2dc of another: not identified, taken as 0 here), dotted with the camera's scaled view row
// (+0x294..+0x2a0, the one 0x85ba52 reads too) and compared with the mesh blueprint's IconFadeInZoom (+0x70): below it,
// no symbol. That row gives the width of the world the view spans at the place's depth, times the camera's LOD scale
// ([lodscale]; GeomCamera3::Init 0x470915..0x470b4f: the distance between the view's left and right middle points on the
// near and the far plane, linear in the depth between). The blueprint's zoom counts up to 0.89 times the camera's farthest
// (0x85c15f: its vt+0x50, 0x7a7310), so that on a very small playable ground the symbols come in at all.
float StrategicIcons::Measure(Vec3 position) const {
  return Depth(position) * 2 * std::tan(view_.fovY * 0.5f) * static_cast<float>(view_.width) / static_cast<float>(std::max(view_.height, 1));
}

// The view's depth is the projection's w row (Mat4::Perspective: the distance along the view).
float StrategicIcons::Depth(Vec3 position) const {
  if (groundHeight) position.y = groundHeight(position.x, position.z);
  const Mat4& m = view_.constants.viewProj;
  return (m.m[3][0] * position.x + m.m[3][1] * position.y + m.m[3][2] * position.z + m.m[3][3]) * view_.lodScale;
}

float StrategicIcons::ComeIn(const Kind* kind, Vec3 position) const {
  // nothing below (1 - fadeShare) of its zoom, all of it from the zoom on (fadeShare 0: all or nothing at the zoom)
  const float zoom = Measure(position);
  const float whole = view_.farthestZoom > 0 ? std::min(kind->fadeIn, 0.89f * view_.farthestZoom) : kind->fadeIn;
  const float from = whole * (1 - fadeShare);
  const float alpha = whole > from ? (zoom - from) / (whole - from) : (zoom >= whole ? 1.0f : 0.0f);
  return std::clamp(alpha, 0.0f, 1.0f);
}

void StrategicIcons::Draw() {
  if (!showSymbols) listed_.clear();
  drawn = static_cast<int>(listed_.size());
  shotsDrawn = static_cast<int>(shotList_.size());
  if (listed_.empty() && bars_.empty() && marks_.empty() && under_.empty() && shotList_.empty()) return;
  if (atlasChanged_) {  // symbols were added: the texture is made anew (a game uses a few dozen, early on)
    if (atlas_) device_->Destroy(atlas_);
    gfx::TextureDesc td;
    td.width = td.height = kAtlasSize;
    td.format = gfx::Format::RGBA8;
    td.data = atlasPixels_.data();
    td.dataSize = atlasPixels_.size();
    atlas_ = device_->CreateTexture(td);
    atlasChanged_ = false;
  }
  // bottom first: [iconrules] layer by layer; in each the highest priority numbers, then down to 0; within one number in the list's order
  const auto place = [](const Listed& l) { return static_cast<size_t>(l.layer * 256 + 255 - l.priority); };
  uint32_t starts[(kPlaces + 1) * 256] = {};  // first how many there are, then where each group begins
  for (const Listed& l : listed_) ++starts[place(l)];
  uint32_t total = 0;
  for (uint32_t& s : starts) {
    const uint32_t count = s;
    s = total;
    total += count;
  }
  order_.resize(listed_.size());
  for (uint32_t i = 0; i < listed_.size(); ++i) order_[starts[place(listed_[i])]++] = i;

  vertices_.clear();
  vertices_.reserve((under_.size() + listed_.size() * 2 + marks_.size() + shotList_.size() * 2) * 6);
  const float texel = 1.0f / static_cast<float>(kAtlasSize);
  // (what lies under the symbols first, then the symbols; the marks come after them, over them)
  const size_t first = under_.size(), last = first + order_.size();
  for (size_t n = 0; n < last + marks_.size(); ++n) {
    const Listed& l = n < first ? under_[n] : n < last ? listed_[order_[n - first]] : marks_[n - last];
    const Rect& r = rects_[static_cast<size_t>(l.icon)];
    // (a mark: up to twice its picture's size, [markzoom]; [offmark] ours, 0: as many of the screen's pixels as its own)
    const float big = n < last ? 1.0f : l.priority > 0 ? static_cast<float>(l.priority) * 0.01f : 1 / pixel_;
    // on whole pixels, so every pixel of the symbol covers the same number of the screen's
    const float x0 = std::floor(l.x - static_cast<float>(r.width) * pixel_ * big * 0.5f + 0.5f), y0 = std::floor(l.y - static_cast<float>(r.height) * pixel_ * big * 0.5f + 0.5f);
    const float x1 = x0 + static_cast<float>(r.width) * pixel_ * big, y1 = y0 + static_cast<float>(r.height) * pixel_ * big;
    const float own = l.plain ? 2.0f : 0.0f;  // (2 added to u: its own colours)
    const float u0 = own + static_cast<float>(r.x) * texel, v0 = static_cast<float>(r.y) * texel;
    const float u1 = own + static_cast<float>(r.x + r.width) * texel, v1 = static_cast<float>(r.y + r.height) * texel;
    const Vertex a{x0, y0, u0, v0, l.color}, b{x1, y0, u1, v0, l.color}, c{x1, y1, u1, v1, l.color}, d{x0, y1, u0, v1, l.color};
    if (l.under >= 0) {  // [underlay] (right under its own symbol, over those below it; 2 added to u: its own colours)
      const Rect& q = rects_[static_cast<size_t>(l.under)];
      const float w = static_cast<float>(q.width) * pixel_, h = static_cast<float>(q.height) * pixel_;
      const float qx = std::floor(l.x - w * 0.5f + 0.5f), qy = std::floor(l.y - h * 0.5f + 0.5f);
      const float s0 = 2 + static_cast<float>(q.x) * texel, t0 = static_cast<float>(q.y) * texel;
      const float s1 = 2 + static_cast<float>(q.x + q.width) * texel, t1 = static_cast<float>(q.y + q.height) * texel;
      const Vertex e{qx, qy, s0, t0, l.color}, f{qx + w, qy, s1, t0, l.color}, g{qx + w, qy + h, s1, t1, l.color}, k{qx, qy + h, s0, t1, l.color};
      for (const Vertex& v : {e, f, g, e, g, k}) vertices_.push_back(v);
    }
    for (const Vertex& v : {a, b, c, a, c, d}) vertices_.push_back(v);
  }
  // the life bars, over the symbols: a dark frame and the filled part in it
  const float grey = (static_cast<float>(kAtlasSize) - 0.5f) * texel;
  auto rect = [&](float x0, float y0, float x1, float y1, uint32_t color) {
    const Vertex a{x0, y0, grey, grey, color}, b{x1, y0, grey, grey, color}, c{x1, y1, grey, grey, color}, d{x0, y1, grey, grey, color};
    for (const Vertex& v : {a, b, c, a, c, d}) vertices_.push_back(v);
  };
  for (const Bar& bar : bars_) {
    const float half = std::floor(bar.width * 0.5f), x0 = std::floor(bar.x) - half, y0 = std::floor(bar.y);
    // (never lower than its filling, at least two pixels, and the frame's one: the original's thinnest bars had no black where they were empty)
    const float high = std::max(bar.thick, 1 + BarFill(bar.thick));  // ([thinbars] not times pixel_: the height is worked out in the screen's own pixels)
    rect(x0, y0, x0 + 2 * half, y0 + high, 0xff000000u);  // (the original's frame shows at the left and above: the filling begins a pixel in)
    // 0xAABBGGRR: green above three quarters, yellow above one, else red (the original's 0xf57ba4, 0xf57ba8); a unit's work in orange, its shield in pale blue
    const uint32_t color = bar.kind == 1 ? 0xff0099ffu : bar.kind == 2 ? 0xfff7c300u : bar.kind == 3 ? 0xff4decf4u : bar.kind == 4 ? 0xff0000ffu : bar.fraction > 0.75f ? 0xff00ff00u : bar.fraction > 0.25f ? 0xff00ffffu : 0xff0000ffu;
    // ([workbar] a unit's work filled as far as it has come, from empty: Chris's big test of 2026-11-01, a mex's upgrade
    // "starts with too much orange it should be empty then fill" - the least filling of two pixels, a tenth of a small
    // building's bar on his 4K screen, showed at once. Life and shield keep it: a unit near death still shows its red.)
    const float inner = std::max(2 * half - 1, 1.0f);
    const float filled = bar.kind == 1 ? std::floor(inner * bar.fraction + 0.5f) : std::max(std::min(2.0f, inner), inner * bar.fraction);
    if (bar.fraction > 0 && filled > 0) rect(x0 + 1, y0 + 1, x0 + 1 + filled, y0 + 1 + BarFill(bar.thick), color);
  }
  // [projicons] the shots last, over the units' symbols, as the original's pass after RenderStrategicIcons
  auto quad = [&](float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t color) {
    const Vertex a{x0, y0, u0, v0, color}, b{x1, y0, u1, v0, color}, c{x1, y1, u1, v1, color}, d{x0, y1, u0, v1, color};
    for (const Vertex& v : {a, b, c, a, c, d}) vertices_.push_back(v);
  };
  for (const Shot& s : shotList_) {
    if (s.icon < 0) {
      const float x0 = std::floor(s.x - s.square * 0.5f + 0.5f), y0 = std::floor(s.y - s.square * 0.5f + 0.5f);
      rect(x0, y0, x0 + s.square, y0 + s.square, s.color);
      continue;
    }
    const Rect& r = rects_[static_cast<size_t>(s.icon)];
    const float wide = static_cast<float>(r.width) * pixel_ * shots.size, high = static_cast<float>(r.height) * pixel_ * shots.size;
    const float x0 = std::floor(s.x - wide * 0.5f + 0.5f), y0 = std::floor(s.y - high * 0.5f + 0.5f);
    quad(x0, y0, x0 + wide, y0 + high, 2 + static_cast<float>(r.x) * texel, static_cast<float>(r.y) * texel,
         2 + static_cast<float>(r.x + r.width) * texel, static_cast<float>(r.y + r.height) * texel, 0xffffffffu);
    const float gx = wide * 0.5f * kGlowWide, gy = high * 0.5f * kGlowWide;
    if (s.glow >> 24) quad(s.x - gx, s.y - gy, s.x + gx, s.y + gy, 4, 0, 5, 1, s.glow);
  }
  device_->SetPipeline(pipeline_);
  device_->SetConstants(0, &view_.constants, sizeof view_.constants);
  device_->SetTexture(0, atlas_);
  device_->UpdateBuffer(buffer_, vertices_.data(), static_cast<uint32_t>(vertices_.size() * sizeof(Vertex)));
  device_->SetVertexBuffer(buffer_);
  device_->Draw(static_cast<uint32_t>(vertices_.size()));
}

}  // namespace render
