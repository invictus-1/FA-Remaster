#include "ribbons.h"

#include "effect_files.h"
#include "fx_mirror.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bp_reader.h"
#include "core/fpenv.h"  // [bandpool]
#include "cpu_times.h"  // [bandpool]
#include "jobs.h"  // [bandpool]
#include "core/vfs.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr float kTick = 0.1f;  // seconds: blueprint times are in simulation ticks

// The band's texture (repeating) times a vertex colour times a ramp. A beam has no ramp (white); a
// trail's ramp is read along its age, and beyond its age it is not there.
const char kShader[] = R"hlsl(
cbuffer RibbonSet : register(b1) {
  float4 options;  // x: how the colour leaves (0 alpha, 1 darkening, 2 adding, 3 premultiplied),
                   // y: brightness of what glows in the modern look, z: 1 = a trail (it ends where its age does), 2 = a trail drawn as a tracer,
                   //    3 = [contrailvapour] a contrail drawn as vapour
                   // w: 1 = adds its colour as it is, whatever its alpha (the original's beams)
  float4 tried;    // [effectspage] (the map tool's; 0 in a game) rgb: another colour, w: 1 + how strong
};
Texture2D bandTexture : register(t0);
Texture2D rampTexture : register(t1);

struct VIn {
  float3 position : POSITION;
  float2 uv : TEXCOORD0;
  float2 rampUv : TEXCOORD1;
  float4 color : COLOR;
};
struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float2 rampUv : TEXCOORD1;
  float4 color : COLOR;
  float3 world : TEXCOORD2;
};
VOut VS(VIn i) {
  VOut o;
  o.position = mul(viewProj, float4(i.position, 1));
  o.world = i.position;
  o.uv = i.uv;
  o.rampUv = i.rampUv;
  o.color = i.color;
  return o;
}
float4 PS(VOut i) : SV_Target {
  if (options.z > 0.5 && (i.rampUv.x <= 0 || i.rampUv.x >= 1)) discard;
#if FX_MIRROR
  // [fxmirror] its mirror image in the water (Ribbons::DrawMirror): what of it stands above the water and is not hidden
  // by something solid on the way from the water to it (fx_mirror.h); the card tests no depth for it
  float shows = MirrorShows(i.world);
  if (shows <= 0) discard;
#endif
  // [beamwidth] a beam's vertex alpha: what a beam widened to a pixel and a half lacks in width (1: none)
  // ([beamglow] an adding beam in the original look carries its file's alpha there: how much it glows, below)
  bool glows = options.w > 0.5 && look < 0.5;
  float thin = options.z < 0.5 && !glows ? i.color.a : 1;
  float4 c = bandTexture.Sample(samplerLinear, i.uv) * rampTexture.Sample(samplerLinearClamp, i.rampUv) * float4(i.color.rgb, options.z < 0.5 ? 1 : i.color.a);
  if (options.x > 0.5 && options.x < 1.5) return float4(saturate(c.rgb) * thin, 1);
  [branch] if (look > 0.5 && options.z > 2.5) {
    // [contrailvapour] vapour, not light: how much of it there is from what the files' adding white gave (its colour by
    // its alpha; the vertex's alpha: what a band widened to a pixel lacks in width); its colour a thin cloud's in the
    // hour's light: the sun's or the moon's where the clouds let it through, and the sky's from every side
    float vapour = saturate(max(c.r, max(c.g, c.b)) * c.a * 0.85);
    float3 sky = skyZenith.w > 0.5 ? SkyAmbient(float3(0, 1, 0)) : pow(max(shadowFill, 0), 2.2) * 1.3;
    float3 light = pow(max(sunColor, 0), 2.2) * (lightMultiplier * modern.x) * (0.75 * CloudShadow(i.world)) + sky * modern.y;
    c = float4(0.8 * light, vapour);
  } else
  if (look > 0.5) c.rgb = pow(max(c.rgb, 0), 2.2) * (options.x > 1.5 && options.x < 2.5 ? options.y * (falling.w > 0 ? falling.w : 1) : 1);
  if (look > 0.5 && options.z > 1.5 && options.z < 2.5) {
    // a tracer: its own brightness in the colours of something hot, by how old that part of the
    // trail is: white at the shell, yellow, orange, a dull red where it ends
    float age = saturate(i.rampUv.x);
    float3 heat = lerp(lerp(float3(1.0, 0.93, 0.72) * 3.5, float3(1.0, 0.45, 0.10) * 1.8, smoothstep(0.0, 0.35, age)),
                       float3(0.7, 0.12, 0.03) * 0.7, smoothstep(0.35, 1.0, age));
    heat += float3(1.0, 0.95, 0.85) * (6.0 * exp(-age * 45.0));  // (the bead at the shell: white hot)
    c.rgb = dot(c.rgb, float3(0.3, 0.6, 0.1)) * heat;
  }
  [branch] if (tried.w > 0) {
    if (any(tried.rgb > 0)) c.rgb = max(c.r, max(c.g, c.b)) * tried.rgb;
    if (options.x > 1.5) c.rgb *= tried.w - 1;
    if (options.x < 0.5 || options.x > 2.5) c.a = saturate(c.a * (tried.w - 1));
  }
  [branch] if (look > 0.5 && air.x > 0.5) {  // light in the air (air.h)
    float4 a = AirAt(i.world);
    c.rgb = options.x > 1.5 && options.x < 2.5 ? c.rgb * a.a : c.rgb * a.a + a.rgb;
  } else if (look > 0.5 && weather.z > 0) {  // thick air between it and the eye
    float lost = min(1 - exp(-i.position.w * weather.z), weather.w);
    c.rgb = options.x > 1.5 && options.x < 2.5 ? c.rgb * (1 - lost) : lerp(c.rgb, AirColor(), lost);
  }
  if (look > 0.5 && mist.x > 0 && air.x < 0.5) {  // and the mist on low ground
    float lost = MistLost(i.world);
    c.rgb = options.x > 1.5 && options.x < 2.5 ? c.rgb * (1 - lost) : lerp(c.rgb, MistColor(), lost);
  }
#if FX_MIRROR
  if (options.w > 0.5) c.a = 1;  // (the device's adding blend weighs by alpha)
#else
  // [beamglow] added as it is, its colour and its alpha each (Blend::Sum). The alpha is what the original look's bloom takes the
  // picture by: as much as the beam's file says (the reclaim beams 0.03). With 1 the ground under a beam shone by itself.
  if (options.w > 0.5) c = float4(c.rgb * thin, glows ? c.a * i.color.a : 1);
#endif
  if (options.x > 2.5) c.rgb *= thin;
  c.a *= thin;
#if FX_MIRROR
  if (options.x > 1.5) c.rgb *= shows;  // (what adds its light, or carries its alpha in its colour)
  if (options.x < 0.5 || options.x > 2.5) c.a *= shows;
#endif
  return c;
}
)hlsl";

float Number(const BpValue& v, float fallback) { return static_cast<float>(v.NumberOr(fallback)); }

uint32_t Pack(const float c[4]) {
  auto byte = [](float v) { return static_cast<uint32_t>(Clamp(v, 0, 1) * 255.0f + 0.5f); };
  return byte(c[3]) << 24 | byte(c[2]) << 16 | byte(c[1]) << 8 | byte(c[0]);
}

// The game's blend mode numbers (0 alpha, 1 modulate inverse, 2 modulate 2x inverse, 3 add,
// 4 premultiplied) as this file's kinds.
int BlendKind(int mode) { return mode == 1 ? 1 : (mode == 2 || mode == 3) ? 2 : mode == 4 ? 3 : 0; }

}  // namespace

bool Ribbons::Init(std::string* error) {
  std::string source = std::string(kViewShaderBlock) + kShader;
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, 0},
              {"TEXCOORD", 0, gfx::AttrType::Float2, 12},
              {"TEXCOORD", 1, gfx::AttrType::Float2, 20},
              {"COLOR", 0, gfx::AttrType::UByte4N, 28}};
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::None;
  pd.depthWrite = false;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  const struct {
    const char* name;
    gfx::Blend blend;
  } kinds[4] = {{"bands, alpha", gfx::Blend::Alpha},
                {"bands, darkening", gfx::Blend::InverseModulate},
                {"bands, adding", gfx::Blend::Additive},
                {"bands, premultiplied", gfx::Blend::Premultiplied}};
  for (int i = 0; i < 4; ++i) {
    pd.name = kinds[i].name;
    pd.blend = i == 2 ? gfx::Blend::Sum : kinds[i].blend;  // [beamglow]
    pipelines_[i] = device_->CreatePipeline(pd, error);
    if (!pipelines_[i]) return false;
    pd.blend = kinds[i].blend;
    pd.alphaWrite = false;  // (a trail's: the original's trails leave the glow as it is; its beams add theirs)
    trailPipelines_[i] = device_->CreatePipeline(pd, error);
    if (!trailPipelines_[i]) return false;
    pd.alphaWrite = true;
  }
  gfx::BufferDesc bd;
  bd.stride = sizeof(Vertex);
  bd.dynamic = true;
  buffer_ = device_->CreateBuffer(bd);
  mirrorTried_ = mirrorMade_ = false;  // [fxmirror] (the mirrored ones made again when wanted: the samples may differ)
  plain_.ok = true;
  plain_.texture = plain_.ramp = textures_->White();
  // a soft-edged band of the game's own, where there is one
  const char* soft = "/textures/particles/beam_white_01.dds";
  if (vfs_->Exists(soft)) plain_.texture = textures_->Get(soft, textures_->White());
  return true;
}

// The two kinds of blueprint, as the original reads them (docs/engine-answers.md, render 10):
// colours are x, y, z, w = red, green, blue, alpha; Thickness and Size push each side of the band
// out by their whole value (the game's shader), so they are half its width; a beam without
// Blendmode adds, without Length is 10 long; a trail's TrailLength is how long a place stays, in
// ticks; v runs along the band; a beam's RepeatRate and a trail's TextureRepeatRate are repeats of
// the texture per world unit; UShift and VShift slide a beam's texture, per tick.
bool Ribbons::Glows(const std::string& blueprint, std::string* rampPath, Vec3* color, const std::string& faction, std::string* picture) {
  const Kind* kind = Blueprint(blueprint, faction);
  if (remastered && !tries_.empty()) {  // [effectspage]
    if (const auto t = tries_.find(moho::Vfs::Normalize(blueprint)); t != tries_.end() && (!t->second.on || t->second.colored || t->second.strength != 1)) {
      const EffectTry tried = t->second;
      const auto kept = std::move(tries_);
      tries_.clear();
      const bool glows = tried.on && tried.strength > 0 && Glows(blueprint, rampPath, color, faction, picture);
      tries_ = kept;
      if (glows && tried.colored) rampPath->clear(), *color = tried.color;
      if (glows && rampPath->empty()) *color = *color * tried.strength;
      return glows;
    }
  }
  // (what adds its light glows; so does a premultiplied beam, which covers what is behind it and adds its own
  // light over it: a mod's beam made so that red over grass stays red keeps its light on the ground)
  if (!kind->ok || (kind->blend != 2 && !(kind->blend == 3 && !kind->trail))) return false;
  if (kind->vapour && contrailVapour) return false;  // [contrailvapour] (vapour lights nothing)
  rampPath->clear();
  if (kind->trail && Hot(*kind)) {  // (a tracer glows warm, whatever its white ramp says)
    *color = Vec3{1.0f, 0.62f, 0.28f};
    return true;
  }
  if (picture) *picture = kind->pictureFile;  // [shotlight]
  if (kind->trail) *rampPath = picture && !kind->rampPath.empty() ? kind->rampFile : kind->rampPath;
  else *color = Vec3{kind->startColor[0], kind->startColor[1], kind->startColor[2]} * (kind->blend == 3 ? 1.0f : std::min(kind->startColor[3] * 4, 1.0f));  // (premultiplied: its colour is weighed already)
  return kind->trail ? !rampPath->empty() : true;
}

const Ribbons::Kind* Ribbons::Blueprint(const std::string& path, const std::string& faction) {
  // [zoomhitch] (asked again with the same path, faction and look: the answer kept, without making its key afresh)
  std::unordered_map<std::string, const Kind*>& quick = quick_[!remastered ? 0 : !aeonBuild ? 1 : aeonGold ? 3 : 2][path];
  if (auto there = quick.find(faction); there != quick.end()) return there->second;
  const Kind* found = ReadKind(path, faction);
  quick.emplace(faction, found);
  return found;
}

// [effectspage] (ribbons.h)
const Ribbons::Kind* Ribbons::Asked(const Kind* kind, const std::string& as) {
  const std::string path = moho::Vfs::Normalize(as);
  if (played) {
    auto it = std::find_if(played->begin(), played->end(), [&](const EffectPlayed& p) { return p.path == path; });
    if (it == played->end()) {
      EffectPlayed p;
      p.path = path, p.blend = kind->blend, p.first = now_, p.band = kind->trail ? 2 : 1;
      // (remastered: the file the kind was read from, a faction's own included; the shared path's otherwise)
      p.ours = kind->file.empty() ? EffectFile(*vfs_, path, true) != path : kind->file.starts_with(std::string(kRemasteredEffects) + "/");
      it = played->insert(played->end(), p);
    }
    if (kind->trail || !it->count) ++it->count;  // (a beam is asked for each frame)
  }
  const auto t = tries_.find(path);
  if (t == tries_.end()) return kind;
  if (!t->second.on) return nullptr;
  std::unique_ptr<Kind>& made = tried_[kind];
  if (made) return made.get();
  made = std::make_unique<Kind>(*kind);
  made->halfWidth *= t->second.size;
  made->track.width *= t->second.size;
  made->life *= t->second.time;
  const float most = std::max({t->second.color.x, t->second.color.y, t->second.color.z, 1e-4f});
  if (t->second.colored) made->tried[0] = std::max(t->second.color.x / most, 1e-4f), made->tried[1] = t->second.color.y / most, made->tried[2] = t->second.color.z / most;
  made->tried[3] = 1 + t->second.strength;
  for (std::shared_ptr<Kind>& layer : made->layers) {  // [beamlayers]
    layer = std::make_shared<Kind>(*layer);
    layer->halfWidth *= t->second.size;
    std::copy(std::begin(made->tried), std::end(made->tried), std::begin(layer->tried));
  }
  return made.get();
}

void Ribbons::SetTries(const std::unordered_map<std::string, EffectTry>& tries) {
  trails_.clear();
  beams_.clear();
  batches_.clear();  // (they name kinds)
  tried_.clear();
  tries_ = tries;
}

const Ribbons::Kind* Ribbons::ReadKind(const std::string& path, const std::string& faction) {
  if (remastered && aeonBuild)  // [aeonbuild]
    if (const std::string made = AeonNewFile(*vfs_, path, faction, true, false, aeonGold); !made.empty()) return ReadKind(made, std::string());
  // (a faction's own blueprint where the visuals track has made one, as Particles::Blueprint)
  std::string key = moho::Vfs::Normalize(path) + (remastered ? "|remastered" : "");
  bool own = false;
  if (remastered && !faction.empty()) {
    const std::string asked = key + "|" + faction;
    auto there = factionFiles_.find(asked);
    if (there == factionFiles_.end()) there = factionFiles_.emplace(asked, vfs_->Exists(FactionEffectFile(path, faction))).first;
    if (there->second) {
      key = asked;
      own = true;
    }
  }
  auto known = kinds_.find(key);
  if (known != kinds_.end()) return known->second.get();
  Kind* kind = kinds_.emplace(key, std::make_unique<Kind>()).first->second.get();
  const std::string file = own ? FactionEffectFile(path, faction) : moho::Vfs::Normalize(EffectFile(*vfs_, path, remastered));
  kind->file = file;
  auto text = vfs_->ReadFile(file);
  BpValue v;
  if (!text || !ReadBlueprintFile(*text, &v)) {
    fprintf(stderr, "render: beam or trail %s: %s\n", file.c_str(), text ? "the blueprint cannot be read" : "no such blueprint");
    return kind;
  }
  kind->ramp = textures_->White();
  if (v["RepeatTexture"].kind == BpValue::String) {  // a trail
    kind->trail = true;
    kind->texture = textures_->Get(EffectFile(*vfs_, v["RepeatTexture"].StringOr(std::string()), remastered), textures_->White());
    kind->ramp = textures_->Get(EffectFile(*vfs_, v["RampTexture"].StringOr(std::string()), remastered), textures_->White());
    kind->rampPath = v["RampTexture"].StringOr(std::string());
    kind->rampFile = EffectFile(*vfs_, kind->rampPath, remastered);  // [shotlight]
    kind->pictureFile = EffectFile(*vfs_, v["RepeatTexture"].StringOr(std::string()), remastered);
    kind->blend = BlendKind(static_cast<int>(Number(v["BlendMode"], 3)));
    {
      std::string ramp = kind->rampPath;
      for (char& c : ramp) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      kind->hot = kind->blend == 2 && ramp.find("ramp_white") != std::string::npos;
      std::string name = file;  // [contrailvapour]
      for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      kind->vapour = name.find("contrail") != std::string::npos;
      kind->energy = name.find("seraphim_") != std::string::npos || name.find("aeon_") != std::string::npos ||
                     name.find("torpedo") != std::string::npos;  // [tracerkinds]
    }
    kind->halfWidth = Number(v["Size"], 0.1f);
    kind->life = std::max(0.05f, Number(v["TrailLength"], 1) * kTick);
    // [gausstip] (ribbons.h) the swollen head's whole width against how long the trail is behind a shell of the usual 25 units a
    // second: up to a fifth it reads as a bead at the tip (the game's other tracers: 1 to 17 hundredths, but the Phalanx's 60)
    kind->swells = 2 * 4.3f * kind->halfWidth <= 0.2f * 25 * kTick * Number(v["TrailLength"], 1);
    kind->repeatRate = Number(v["TextureRepeatRate"], 1);
  } else {
    kind->texture = textures_->Get(EffectFile(*vfs_, v["TextureName"].StringOr(std::string()), remastered), textures_->White());
    kind->blend = BlendKind(static_cast<int>(Number(v["Blendmode"], 3)));
    kind->halfWidth = Number(v["Thickness"], 0.05f);
    kind->length = Number(v["Length"], 10);
    kind->repeatRate = Number(v["RepeatRate"], 0);
    const struct {
      const char* name;
      float* to;
    } colors[2] = {{"StartColor", kind->startColor}, {"EndColor", kind->endColor}};
    for (const auto& c : colors) {
      const BpValue& color = v[c.name];
      if (!color.IsTable()) continue;
      c.to[0] = Number(color["x"], 1);
      c.to[1] = Number(color["y"], 1);
      c.to[2] = Number(color["z"], 1);
      c.to[3] = Number(color["w"], 1);
    }
  }
  kind->uShift = Number(v["UShift"], 0) / kTick;
  kind->vShift = Number(v["VShift"], 0) / kTick;
  kind->ok = true;
  if (!kind->trail && remastered && file.starts_with(kRemasteredEffects)) {  // [beamlayers] (only from the remaster's files)
    auto breath = [](const BpValue& of, Kind* to) {
      to->brightness = std::max(Number(of["Brightness"], to->brightness), 0.0f);
      if (const BpValue& p = of["Pulse"]; p.IsTable()) {
        to->pulseSeconds = std::max(Number(p["Seconds"], to->pulseSeconds), 0.0f);
        to->pulseLow = std::clamp(Number(p["Low"], to->pulseLow), 0.0f, 1.0f);
      }
    };
    breath(v, kind);
    if (const BpValue& t = v["Track"]; t.IsTable()) {
      kind->track.width = std::clamp(Number(t["Width"], 1), 0.0f, 20.0f);
      kind->track.seconds = std::clamp(Number(t["Seconds"], 5), 0.1f, 60.0f);
      kind->track.brightness = std::max(Number(t["Brightness"], 1), 0.0f);
      const BpValue& c = t["Color"];  // ({ x = 1, y = .55, z = .25 } or { 1, .55, .25 })
      const char* const axis[3] = {"x", "y", "z"};
      for (size_t k = 0; k < 3; ++k) kind->track.color[k] = Number(c[axis[k]], Number(c.Item(k), kind->track.color[k]));
    }
    const BpValue& over = v["Layers"];
    if (over.items.size() > 4) fprintf(stderr, "render: beam %s: %zu Layers, the first 4 are drawn\n", file.c_str(), over.items.size());
    for (size_t i = 0; i < std::min<size_t>(over.items.size(), 4); ++i) {
      const BpValue& l = over.items[i];
      if (!l.IsTable()) continue;
      auto layer = std::make_shared<Kind>(*kind);
      layer->layers.clear();
      layer->track = {};
      layer->brightness = 1;
      ReadBand(l, layer.get());
      breath(l, layer.get());
      kind->layers.push_back(std::move(layer));
    }
  }
  return kind;
}

// [beamlayers] One of a beam's Layers: what it says itself, the rest stays as the main band's.
void Ribbons::ReadBand(const BpValue& v, Kind* kind) const {
  if (v["TextureName"].kind == BpValue::String) kind->texture = textures_->Get(EffectFile(*vfs_, v["TextureName"].string, true), textures_->White());
  if (v["Blendmode"].kind == BpValue::Number) kind->blend = BlendKind(static_cast<int>(v["Blendmode"].number));
  kind->halfWidth = Number(v["Thickness"], kind->halfWidth);
  kind->repeatRate = Number(v["RepeatRate"], kind->repeatRate);
  kind->uShift = Number(v["UShift"], kind->uShift * kTick) / kTick;
  kind->vShift = Number(v["VShift"], kind->vShift * kTick) / kTick;
  const struct {
    const char* name;
    float* to;
  } colors[2] = {{"StartColor", kind->startColor}, {"EndColor", kind->endColor}};
  for (const auto& c : colors) {
    const BpValue& color = v[c.name];
    if (!color.IsTable()) continue;
    c.to[0] = Number(color["x"], 1), c.to[1] = Number(color["y"], 1), c.to[2] = Number(color["z"], 1), c.to[3] = Number(color["w"], 1);
  }
}

float Ribbons::GlowOf(const Kind& k) const {
  if (k.brightness == 1 && k.pulseSeconds <= 0) return glow;
  float breath = 1;
  if (k.pulseSeconds > 0) breath = k.pulseLow + (1 - k.pulseLow) * (0.5f + 0.5f * static_cast<float>(std::sin(std::fmod(now_ / static_cast<double>(k.pulseSeconds), 1.0) * 6.283185307179586)));
  return glow * k.brightness * breath;
}

void Ribbons::Push(const Kind* kind, Vec3 start, Vec3 end) {
  beams_.push_back({kind, start, end, {1, 1, 1}, kind->halfWidth});
  for (const std::shared_ptr<Kind>& layer : kind->layers) beams_.push_back({layer.get(), start, end, {1, 1, 1}, layer->halfWidth});
}

bool Ribbons::Beam(const std::string& blueprint, Vec3 start, Vec3 end, const std::string& faction, uint64_t key) {
  const Kind* kind = Blueprint(blueprint, faction);
  if (!kind->ok || kind->trail) return false;
  if (remastered && (played || !tries_.empty()) && !(kind = Asked(kind, blueprint))) return true;
  Push(kind, start, end);
  if (key && kind->track.width > 0) tracks.Touch(key ^ std::hash<std::string>{}(blueprint), kind->track, end, now_);  // (two beams of one thing: two lines)
  return true;
}

bool Ribbons::BeamAlong(const std::string& blueprint, Vec3 start, Vec3 direction, const std::string& faction) {
  const Kind* kind = Blueprint(blueprint, faction);
  if (!kind->ok || kind->trail) return false;
  if (remastered && (played || !tries_.empty()) && !(kind = Asked(kind, blueprint))) return true;
  Push(kind, start, start + direction * kind->length);
  return true;
}

void Ribbons::TextureBeam(const std::string& texture, Vec3 start, Vec3 end, float halfWidth) {
  const std::string key = "texture:" + moho::Vfs::Normalize(texture);
  std::unique_ptr<Kind>& kind = kinds_[key];
  if (!kind) {
    kind = std::make_unique<Kind>();
    kind->ok = true;
    kind->texture = textures_->Get(texture, textures_->White());
    kind->ramp = textures_->White();
  }
  const Kind* as = kind.get();
  if (remastered && (played || !tries_.empty()) && !(as = Asked(as, texture))) return;
  if (const auto t = tries_.find(moho::Vfs::Normalize(texture)); as != kind.get() && t != tries_.end()) halfWidth *= t->second.size;  // [effectspage]
  beams_.push_back({as, start, end, {1, 1, 1}, halfWidth});
}

void Ribbons::PlainBeam(Vec3 start, Vec3 end, Vec3 color, float width) { beams_.push_back({&plain_, start, end, color, width * 0.5f}); }

uint32_t Ribbons::StartTrail(const std::string& blueprint, Vec3 position, const std::string& faction) {
  const Kind* kind = Blueprint(blueprint, faction);
  if (!kind->ok || !kind->trail) return 0;
  if (remastered && (played || !tries_.empty()) && !(kind = Asked(kind, blueprint))) return 0;
  Trail t;
  t.id = nextId_++;
  t.kind = kind;
  t.head = position;
  t.started = t.headAt = now_;
  t.points.push_back({position, now_, 0});
  trails_.push_back(std::move(t));
  return trails_.back().id;
}

// [zoomhitch] The trails are kept in the order of their numbers (each new one is given the next and goes on the end; Update
// takes the ended ones out keeping the order), so a trail is found by halving: each trail moved or stopped in a frame was
// looked for from the start of all of them (a late game's effects, Chris's snapshot item 20).
Ribbons::Trail* Ribbons::Find(uint32_t id) {
  auto it = std::lower_bound(trails_.begin(), trails_.end(), id, [](const Trail& t, uint32_t want) { return t.id < want; });
  return it != trails_.end() && it->id == id ? &*it : nullptr;
}

void Ribbons::MoveTrail(uint32_t trail, Vec3 position) {
  if (Trail* found = Find(trail); found && !found->stopped) {
    Trail& t = *found;
    // a new place once the emitter has moved a little (a third of the band's width, at least a
    // fiftieth of a second apart; the original adds one a tick, which at a high frame rate shows corners)
    const TrailPoint& last = t.points.back();
    t.head = position;
    t.headAt = now_;  // (trails: when it was last moved there, StopTrail)
    t.travelled = last.travelled + Length(position - last.position);
    if (Length(position - last.position) > t.kind->halfWidth * 0.6f && now_ - last.born > 0.02) t.points.push_back({position, now_, t.travelled});
  }
}

void Ribbons::StopTrail(uint32_t trail) {
  if (Trail* found = Find(trail); found && !found->stopped) {
    Trail& t = *found;
    // (trails) where the emitter had got to stays as the trail's last place, as laid when it was last moved there: the
    // original stops a trail at the beat after its thing is gone, its last segment running to where the thing was then
    // (the engine's reading of CEfxTrailEmitter::ProcessLifetime, 0x6717e0); before, the stretch since the last place
    // laid (up to a fiftieth of a second of a shot's way) went at once. Every place then lives out the trail's own
    // TrailLength from when it was laid, as the original's segments do (Update).
    if (!t.points.empty() && Length(t.head - t.points.back().position) > 1e-4f) t.points.push_back({t.head, t.headAt, t.travelled});
    t.stopped = true;
  }
}

void Ribbons::Update(double now) {
  now_ = now;
  tracks.Update(now);
  for (Trail& t : trails_) {
    const double oldest = now - static_cast<double>(t.kind->life);
    // keep one place older than the trail's life, so the band's far end runs out smoothly
    size_t drop = 0;
    while (drop + 1 < t.points.size() && t.points[drop + 1].born < oldest) ++drop;
    t.points.erase(t.points.begin(), t.points.begin() + static_cast<std::ptrdiff_t>(drop));
  }
  trails_.erase(std::remove_if(trails_.begin(), trails_.end(),
                               [&](const Trail& t) { return t.stopped && (t.points.empty() || now - t.points.back().born > static_cast<double>(t.kind->life)); }),
                trails_.end());
}

Ribbons::Batch* Ribbons::BatchFor(const Kind* kind) {
  for (Batch& b : batches_)
    if (b.kind == kind) return &b;
  batches_.push_back({kind, {}});
  return &batches_.back();
}

void Ribbons::Band(const Kind& kind, std::vector<Vertex>* out, const View& view, Vec3 a, Vec3 b, float halfA, float halfB, const float uvA[2],
                   const float uvB[2], const float rampA[2], const float rampB[2], uint32_t colorA, uint32_t colorB) const {
  const Vec3 along = b - a;
  if (Dot(along, along) < 1e-10f) return;
  // sideways: square to the band and to the line of sight
  Vec3 sideA = Cross(along, view.eye - a), sideB = Cross(along, view.eye - b);
  if (Dot(sideA, sideA) < 1e-12f || Dot(sideB, sideB) < 1e-12f) return;  // seen end on
  sideA = Normalize(sideA) * halfA;
  sideB = Normalize(sideB) * halfB;
  auto vertex = [&](Vec3 p, float u, const float uv[2], const float ramp[2], uint32_t color) {
    // u runs across the band: the texture's u, and for a trail the ramp's v
    return Vertex{{p.x, p.y, p.z}, {u + uv[0], uv[1]}, {ramp[0], kind.trail ? u : ramp[1]}, color};
  };
  // (a trail fades away close to the eye: a few of its widths off a wide one - a contrail - is haze one is in, not a band
  // across the picture (the unit check saw the game's contrails as a thick beige band in a low camera); a thin shot's trail
  // only right at the eye. By how it is laid over what is behind: its alpha, its added light, or both)
  if (kind.trail && kind.blend != 1) {
    auto fade = [&](uint32_t c, Vec3 p, float half) {
      const float d = Length(view.eye - p), lo = half * 6, hi = half * 24;
      float k = std::clamp((d - lo) / std::max(hi - lo, 1e-4f), 0.0f, 1.0f);
      k = k * k * (3 - 2 * k);
      if (k >= 1) return c;
      auto scale = [k](uint32_t v) { return static_cast<uint32_t>(static_cast<float>(v) * k + 0.5f); };
      uint32_t r = c & 0xff, g = (c >> 8) & 0xff, bl = (c >> 16) & 0xff, al = c >> 24;
      if (kind.blend != 0) r = scale(r), g = scale(g), bl = scale(bl);  // (what adds its light, or is premultiplied)
      if (kind.blend != 2) al = scale(al);
      return r | (g << 8) | (bl << 16) | (al << 24);
    };
    colorA = fade(colorA, a, std::fabs(halfA));
    colorB = fade(colorB, b, std::fabs(halfB));
  }
  const Vertex a0 = vertex(a - sideA, 0, uvA, rampA, colorA), a1 = vertex(a + sideA, 1, uvA, rampA, colorA);
  const Vertex b0 = vertex(b - sideB, 0, uvB, rampB, colorB), b1 = vertex(b + sideB, 1, uvB, rampB, colorB);
  for (const Vertex& v : {a0, a1, b1, a0, b1, b0}) out->push_back(v);
}

// [fxmirror] The mirrored variants (DrawMirror; fx_mirror.h), the first time they are wanted: the same shader built
// with FX_MIRROR, into the mirrored picture (one sample a pixel, no depth: the shader asks what hides it). Alpha, adding,
// premultiplied (what darkens is not mirrored); what covers writes its alpha, what adds leaves it.
bool Ribbons::MirrorReady() {
  if (mirrorTried_) return mirrorMade_;
  mirrorTried_ = true;
  std::string error;
  const std::string source = "#define FX_MIRROR 1\n#define FX_MIRROR_SAMPLES " + std::to_string(gSceneSamples) + "\n" + kViewShaderBlock +
                             kFxMirrorShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, 0},
              {"TEXCOORD", 0, gfx::AttrType::Float2, 12},
              {"TEXCOORD", 1, gfx::AttrType::Float2, 20},
              {"COLOR", 0, gfx::AttrType::UByte4N, 28}};
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.colorFormat = kFxMirrorFormat;
  pd.samples = 1;
  const struct {
    const char* name;
    gfx::Blend blend;
    bool alpha;
  } kinds[3] = {{"bands, mirrored in the water, alpha", gfx::Blend::Alpha, true},
                {"bands, mirrored in the water, adding", gfx::Blend::Additive, false},
                {"bands, mirrored in the water, premultiplied", gfx::Blend::Premultiplied, true}};
  mirrorMade_ = true;
  for (int i = 0; i < 3; ++i) {
    pd.name = kinds[i].name;
    pd.blend = kinds[i].blend;
    pd.alphaWrite = kinds[i].alpha;
    mirrorPipelines_[i] = device_->CreatePipeline(pd, &error);
    if (!mirrorPipelines_[i]) mirrorMade_ = false;
  }
  if (!mirrorBuffer_) {
    gfx::BufferDesc bd;
    bd.stride = sizeof(Vertex);
    bd.dynamic = true;
    mirrorBuffer_ = device_->CreateBuffer(bd);
  }
  if (!mirrorMade_) fprintf(stderr, "render: beams and trails cannot be mirrored in the water (%s)\n", error.c_str());
  return mirrorMade_;
}

// [fxmirror] This frame's beams and all trails as the water mirrors them, into the mirrored picture's pass, before Draw
// (which draws and forgets the beams): the bands laid again for the mirrored eye, which they face.
void Ribbons::DrawMirror(const View& mirrored, const FxMirror& mirror) {
  if ((beams_.empty() && trails_.empty()) || !MirrorReady()) return;
  const int bands = drawnBands;
  Lay(mirrored);
  drawnBands = bands;
  all_.clear();
  for (const Batch& b : batches_)
    if (b.kind->blend != 1) all_.insert(all_.end(), b.vertices.begin(), b.vertices.end());
  if (all_.empty()) return;
  device_->UpdateBuffer(mirrorBuffer_, all_.data(), static_cast<uint32_t>(all_.size() * sizeof(Vertex)));
  uint32_t first = 0;
  for (const Batch& b : batches_) {
    if (b.vertices.empty() || b.kind->blend == 1) continue;
    const bool vapour = Vapour(*b.kind);  // [contrailvapour] (it covers: the alpha pipeline)
    const int blend = vapour ? 0 : b.kind->blend;
    device_->SetPipeline(mirrorPipelines_[blend == 0 ? 0 : blend == 2 ? 1 : 2]);
    device_->SetConstants(0, &mirrored.constants, sizeof mirrored.constants);
    mirror.Bind();
    const float options[8] = {static_cast<float>(blend), GlowOf(*b.kind), vapour ? 3.0f : b.kind->trail ? (Hot(*b.kind) ? 2.0f : 1.0f) : 0.0f,
                              !b.kind->trail && b.kind->blend == 2 ? 1.0f : 0.0f, b.kind->tried[0], b.kind->tried[1], b.kind->tried[2], b.kind->tried[3]};
    device_->SetConstants(1, options, sizeof options);
    device_->SetTexture(0, b.kind->texture);
    device_->SetTexture(1, b.kind->ramp);
    device_->SetVertexBuffer(mirrorBuffer_);
    device_->Draw(static_cast<uint32_t>(b.vertices.size()), first);
    first += static_cast<uint32_t>(b.vertices.size());
  }
}

void Ribbons::Draw(const View& view) {
  if (remastered && view.constants.look > 0.5f) tracks.Draw(view, glow, now_);  // [beamlayers]
  Lay(view);
  beams_.clear();

  all_.clear();
  for (const Batch& b : batches_) all_.insert(all_.end(), b.vertices.begin(), b.vertices.end());
  if (all_.empty()) return;
  device_->UpdateBuffer(buffer_, all_.data(), static_cast<uint32_t>(all_.size() * sizeof(Vertex)));
  uint32_t first = 0;
  for (const Batch& b : batches_) {
    if (b.vertices.empty()) continue;
    const bool vapour = Vapour(*b.kind);  // [contrailvapour] (it covers: the alpha pipeline)
    const int blend = vapour ? 0 : b.kind->blend;
    device_->SetPipeline(b.kind->trail ? trailPipelines_[blend] : pipelines_[blend]);
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    const float options[8] = {static_cast<float>(blend), GlowOf(*b.kind), vapour ? 3.0f : b.kind->trail ? (Hot(*b.kind) ? 2.0f : 1.0f) : 0.0f,
                              !b.kind->trail && b.kind->blend == 2 ? 1.0f : 0.0f, b.kind->tried[0], b.kind->tried[1], b.kind->tried[2], b.kind->tried[3]};
    device_->SetConstants(1, options, sizeof options);
    device_->SetTexture(0, b.kind->texture);
    device_->SetTexture(1, b.kind->ramp);
    device_->SetVertexBuffer(buffer_);
    device_->Draw(static_cast<uint32_t>(b.vertices.size()), first);
    first += static_cast<uint32_t>(b.vertices.size());
  }
}

// This frame's beams and all trails laid as bands facing `view`'s eye, batch by batch (Draw; [fxmirror] and DrawMirror,
// for the mirrored eye: the beams stay until Draw forgets them).
int Ribbons::LayRun(const View& view, size_t from, size_t to, std::vector<std::vector<Vertex>>* out) const {
  int bands = 0;
  const float now = static_cast<float>(now_);
  const float noRamp[2] = {0.5f, 0.5f};
  const size_t beams = beams_.size();
  for (size_t at = from; at < std::min(to, beams); ++at) {
    const PendingBeam& beam = beams_[at];
    const Kind& k = *beam.kind;
    const float length = Length(beam.end - beam.start);
    // v runs along the beam and slides with time
    // ([lightcheck] after hours the slide is so far along that a float has no small steps left: its whole pictures left out then)
    auto slid = [&](float shift) {
      const double s = static_cast<double>(shift) * now_;
      return std::fabs(s) < 1024 ? shift * now : static_cast<float>(std::fmod(s, 1.0));
    };
    const float u0 = slid(k.uShift), v0 = slid(k.vShift), v1 = v0 + (k.repeatRate > 0 ? length * k.repeatRate : 1.0f);
    const float uvA[2] = {u0, v0}, uvB[2] = {u0, v1};
    uint32_t colorA, colorB;
    if (&k == &plain_) {
      const float c[4] = {beam.color.x, beam.color.y, beam.color.z, 1};
      colorA = colorB = Pack(c);
    } else {
      const uint32_t whole = k.blend == 2 && view.constants.look < 0.5f ? 0 : 0xff000000u;  // [beamglow] (its file's alpha: its glow)
      colorA = Pack(k.startColor) | whole;  // (many beams give alpha 0: they add their colour as it is)
      colorB = Pack(k.endColor) | whole;
    }
    // [beamwidth] (Chris, 2026-12-07: "I noticed the adjacency lines are flickering") in the modern look never thinner than a
    // pixel and a half, and the fainter for it: an adjacency's line (0.015 wide) fell between the places where the picture
    // is sampled, and the temporal upscaler's jitter moved which pieces of it were hit
    float half[2] = {beam.halfWidth, beam.halfWidth};
    uint32_t* color[2] = {&colorA, &colorB};
    if (view.constants.look > 0.5f && beam.halfWidth > 0)
      for (int end = 0; end < 2; ++end) {
        const float pixel = 2 * std::tan(view.fovY * 0.5f) / static_cast<float>(std::max(view.height, 1)) * Length((end ? beam.end : beam.start) - view.eye) * pixelScale;
        half[end] = std::max(beam.halfWidth, 0.75f * pixel);
        // (by the root of its share: by the share itself it would be gone from where one builds)
        const float share = std::sqrt(beam.halfWidth / half[end]);
        *color[end] = (*color[end] & 0x00ffffffu) | static_cast<uint32_t>(share * 255.0f + 0.5f) << 24;
      }
    Band(k, &(*out)[batchOf_[at]], view, beam.start, beam.end, half[0], half[1], uvA, uvB, noRamp, noRamp, colorA, colorB);
    ++bands;
  }
  for (size_t at = std::max(from, beams); at < to; ++at) {
    const Trail& t = trails_[at - beams];
    const Kind& k = *t.kind;
    std::vector<Vertex>* batch = &(*out)[batchOf_[at]];
    // from the oldest place to the newest, then on to where the emitter is now
    auto place = [&](size_t i, Vec3* p, float* age, float* v) {
      const bool head = i == t.points.size();
      const double born = head ? now_ : t.points[i].born;
      *p = head ? t.head : t.points[i].position;
      *age = static_cast<float>((now_ - born) / static_cast<double>(k.life));
      *v = (head ? t.travelled : t.points[i].travelled) * k.repeatRate;  // the texture is laid down along the way gone
    };
    const size_t count = t.points.size() + (t.stopped ? 0 : 1);
    for (size_t i = 0; i + 1 < count; ++i) {
      Vec3 a, b;
      float ageA, ageB, vA, vB;
      place(i, &a, &ageA, &vA);
      place(i + 1, &b, &ageB, &vB);
      const float uvA[2] = {0, vA}, uvB[2] = {0, vB};
      const float rampA[2] = {ageA, 0}, rampB[2] = {ageB, 0};
      // (a tracer: wider at the shell, thinner toward its end, and nowhere under a pixel's width,
      // or from far up it is a line that flickers in and out)
      auto half = [&](Vec3 p, float age) {
        if (Vapour(k)) {  // [contrailvapour] it spreads as it ages; never thinner than a pixel and a half
          const float pixel = 2 * std::tan(view.fovY * 0.5f) / static_cast<float>(std::max(view.height, 1)) * Length(p - view.eye) * pixelScale;
          return std::max(k.halfWidth * (1 + std::clamp(age, 0.0f, 1.0f)), 0.75f * pixel);
        }
        if (!Hot(k)) return k.halfWidth;
        const float pixel = 2 * std::tan(view.fovY * 0.5f) / static_cast<float>(std::max(view.height, 1)) * Length(p - view.eye) * pixelScale;  // (photofix)
        if (!k.swells) return std::max(k.halfWidth, 0.6f * pixel);  // [gausstip]
        // (and a head: over the first twentieth of its length it swells to a bright bead at the shell)
        const float t = std::clamp(age, 0.0f, 1.0f);
        return std::max(k.halfWidth, 0.6f * pixel) * (1.7f - 1.2f * t + 2.6f * std::exp(-t * 45.0f));
      };
      // ([contrailvapour] what the band is wider than the vapour is, it shows the less: the same vapour over more pixels)
      auto thin = [&](float drawn, float age) {
        if (!Vapour(k)) return 0xffffffffu;
        const float share = std::clamp(k.halfWidth * (1 + std::clamp(age, 0.0f, 1.0f)) / std::max(drawn, 1e-6f), 0.0f, 1.0f);
        return static_cast<uint32_t>(share * 255.0f + 0.5f) << 24 | 0x00ffffffu;
      };
      const float halfA = half(a, ageA), halfB = half(b, ageB);
      Band(k, batch, view, a, b, halfA, halfB, uvA, uvB, rampA, rampB, thin(halfA, ageA), thin(halfB, ageB));
    }
    if (count > 1) ++bands;
  }
  return bands;
}

// [bandpool] The bands laid for a view: the batches found (made) for each beam and trail first, on this thread and in the
// loop's order as ever, so that batches_ is the same; then the bands in one run here, or in runs on the jobs pool joined in
// their order (ribbons.h, layThreads).
void Ribbons::Lay(const View& view) {
  struct Part {  // (--timings: the laying a part of its own, then back to the one it was in; only on the frames' thread and
    // inside a part: a null one would end the profiler's zone the caller is in, which the rest of its stage belongs to)
    const char* outer = CpuTimes::elsewhere ? nullptr : CpuTimes::Current();
    Part() {
      if (outer) CpuTimes::Part("bands laid");
    }
    ~Part() {
      if (outer) CpuTimes::Part(outer);
    }
  } part;
  const size_t n = beams_.size() + trails_.size();
  batchOf_.resize(n);
  for (size_t at = 0; at < n; ++at) {
    const Kind* kind = at < beams_.size() ? beams_[at].kind : trails_[at - beams_.size()].kind;
    const Batch* batch = BatchFor(kind);  // (first: it may make one, and batches_ move)
    batchOf_[at] = static_cast<uint32_t>(batch - batches_.data());
  }
  const size_t lists = batches_.size();
  const int pieces = layThreads == 1 || n < kLayAloneFrom ? 1 : layThreads > 1 ? layThreads : Jobs::Shared().Workers() + 1;
  std::vector<std::vector<Vertex>>& mine = layMine_;  // (one run: the batches' own lists, lent and given back)
  mine.resize(lists);
  auto alone = [&](std::vector<std::vector<Vertex>>* into) {
    for (size_t b = 0; b < lists; ++b) (*into)[b].clear();
    return LayRun(view, 0, n, into);
  };
  if (pieces <= 1) {
    for (size_t b = 0; b < lists; ++b) mine[b].swap(batches_[b].vertices);
    drawnBands = alone(&mine);
    for (size_t b = 0; b < lists; ++b) batches_[b].vertices.swap(mine[b]);
    return;
  }
  if (runs_.size() < static_cast<size_t>(pieces)) runs_.resize(static_cast<size_t>(pieces));
  runBands_.assign(static_cast<size_t>(pieces), 0);
  const size_t each = (n + static_cast<size_t>(pieces) - 1) / static_cast<size_t>(pieces);
  // (a worker does its sums as the frames' thread does: its floating-point state, rounding and flushing, taken for the run)
  const moho::FpState fp = moho::GetFpState();
  Jobs::Shared().Run(pieces, [&](int k) {
    struct Here {  // (put back whatever happens)
      moho::FpState was = moho::GetFpState();
      explicit Here(const moho::FpState& fp) { moho::SetFpState(fp); }
      ~Here() { moho::SetFpState(was); }
    } here(fp);
    std::vector<std::vector<Vertex>>& run = runs_[static_cast<size_t>(k)];
    run.resize(lists);
    for (std::vector<Vertex>& list : run) list.clear();
    const size_t from = std::min(n, static_cast<size_t>(k) * each), to = std::min(n, from + each);
    runBands_[static_cast<size_t>(k)] = LayRun(view, from, to, &run);
  });
  drawnBands = 0;
  for (int k = 0; k < pieces; ++k) drawnBands += runBands_[static_cast<size_t>(k)];
  for (size_t b = 0; b < lists; ++b) {
    std::vector<Vertex>& to = batches_[b].vertices;
    to.clear();
    for (int k = 0; k < pieces; ++k) {
      const std::vector<Vertex>& run = runs_[static_cast<size_t>(k)][b];
      to.insert(to.end(), run.begin(), run.end());
    }
  }
  if (layCheck) {  // (checks) the one thread's answer, compared to the bit
    const int bands = alone(&mine);
    bool same = bands == drawnBands;
    for (size_t b = 0; same && b < lists; ++b)
      same = mine[b].size() == batches_[b].vertices.size() &&
             (mine[b].empty() || std::memcmp(mine[b].data(), batches_[b].vertices.data(), mine[b].size() * sizeof(Vertex)) == 0);
    ++layChecked;
    if (!same) {
      ++layDiffered;
      fprintf(stderr, "render: bandcheck: the bands laid on %d runs differ from one thread's (%zu beams, %zu trails)\n", pieces, beams_.size(), trails_.size());
    }
  }
}


}  // namespace render
