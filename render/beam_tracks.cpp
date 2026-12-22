#include "beam_tracks.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr float kStep = 0.35f;        // a place every so far (world units)
constexpr float kJump = 4.0f;         // farther than this in one frame (or than kSpeed a second, at a fast game speed): the beam
constexpr float kSpeed = 60.0f;       // was put elsewhere, a new line
constexpr float kOnGround = 0.35f;    // the end this near the ground's height is on it
constexpr size_t kMostPlaces = 1200;  // of one line
constexpr size_t kMostStrips = 400;
constexpr float kBurnt = 2;           // it lasts so many times Seconds: hot for the first, burnt dark after

const char kShader[] = R"hlsl(
cbuffer TrackSet : register(b1) {
  float4 options;  // x: the modern look's brightness of what glows
};
struct VIn {
  float3 position : POSITION;
  float2 across : TEXCOORD0;
  float3 info : TEXCOORD1;
  float4 color : TEXCOORD2;
};
struct VOut {
  float4 position : SV_Position;
  float2 across : TEXCOORD0;
  float3 info : TEXCOORD1;
  float4 color : TEXCOORD2;
  float3 world : TEXCOORD3;
};
VOut VS(VIn i) {
  VOut o;
  o.position = mul(viewProj, float4(i.position, 1));
  // (tested as if it lay a hand's breadth nearer the eye, more from afar, where the ground is drawn coarser: the ground's own
  // relief does not cut it, what stands on it does. The projection's z is the same everywhere (linalg.h), so nearer by a share
  // is z over what is left of it, behind the eye too)
  float away = length(cameraPosition - i.position);
  o.position.z /= 1 - min(max(0.12, away * 0.003) / max(away, 1e-3), 0.5);
  o.across = i.across;
  o.info = i.info;
  o.color = i.color;
  o.world = i.position;
  return o;
}
float4 PS(VOut i) : SV_Target {
  float age = i.info.x;
  float3 at = float3(i.world.xz * 2.1, i.info.z);
  float rough = CloudNoise(at), fine = CloudNoise(at * 4.3 + 5.1);  // 0..1, the ground's unevenness
  float r = length(i.across) + (rough - 0.5) * 0.3 + (fine - 0.5) * 0.3;
  // burnt: dark in the middle, a soft uneven edge; from the beam's touch on, fading over the last third
  float burnt = 0.85 * (1 - smoothstep(0.35, 1.0, r)) * (1 - smoothstep(1.3, 2.0, age));
  // hot: hottest in the middle, drawing in from the edges as it cools; a dark crust grows over it, and the glow goes on longest
  // in the crust's cracks
  float cool = saturate(age);
  float veins = 1 - smoothstep(0.0, 0.16, abs(CloudNoise(at * 1.7 + 11.3) * 0.65 + CloudNoise(at * 5.2 + 2.9) * 0.35 - 0.5));
  float crust = smoothstep(0.02, 0.28, cool) * (1 - 0.92 * veins * (1 - 0.35 * fine));
  float heat = exp(-max(r, 0) * max(r, 0) * lerp(2.2, 7.0, sqrt(cool))) * exp(-cool * 3.4) * (1 - smoothstep(0.7, 1.0, cool)) * (1 - 0.9 * crust);
  // (its colour by its heat: a dull red, then Color, then white)
  float3 own = i.color.rgb;
  float3 light = own * float3(0.8, 0.2, 0.1) * smoothstep(0.02, 0.4, heat) * 0.5 + own * own * smoothstep(0.25, 0.8, heat) * 1.3 +
                 lerp(own, float3(1, 0.96, 0.9), 0.75) * smoothstep(0.62, 1.0, heat) * 3.0;
  light *= i.color.w * options.x * (falling.w > 0 ? falling.w : 1);
  float4 c = float4(light, saturate(burnt));
  [branch] if (air.x > 0.5) {  // light in the air (air.h): what covers takes its share of it, what glows is dimmed by it
    float4 a = AirAt(i.world);
    c.rgb = c.rgb * a.a + a.rgb * c.a;
  } else {
    [branch] if (weather.z > 0) {
      float lost = min(1 - exp(-i.position.w * weather.z), weather.w);
      c.rgb = c.rgb * (1 - lost) + AirColor() * (lost * c.a);
    }
    if (mist.x > 0) {
      float lost = MistLost(i.world);
      c.rgb = c.rgb * (1 - lost) + MistColor() * (lost * c.a);
    }
  }
  return c;
}
)hlsl";

}  // namespace

bool BeamTracks::Ready() {
  if (tried_) return static_cast<bool>(pipeline_);
  tried_ = true;
  const std::string source = std::string(kViewShaderBlock) + kShader;
  gfx::PipelineDesc pd;
  pd.name = "beams' burnt lines";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, offsetof(Vertex, position)},
              {"TEXCOORD", 0, gfx::AttrType::Float2, offsetof(Vertex, across)},
              {"TEXCOORD", 1, gfx::AttrType::Float3, offsetof(Vertex, info)},
              {"TEXCOORD", 2, gfx::AttrType::Float4, offsetof(Vertex, color)}};
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::None;
  pd.depthWrite = false;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.blend = gfx::Blend::Premultiplied;
  pd.alphaWrite = false;
  std::string error;
  pipeline_ = device_->CreatePipeline(pd, &error);
  if (!pipeline_) {
    fprintf(stderr, "render: the beams' burnt lines cannot be drawn (%s)\n", error.c_str());
    return false;
  }
  gfx::BufferDesc bd;
  bd.stride = sizeof(Vertex);
  bd.dynamic = true;
  buffer_ = device_->CreateBuffer(bd);
  return true;
}

void BeamTracks::Touch(uint64_t key, const Style& style, Vec3 end, double now) {
  if (!groundHeight || style.width <= 0 || style.seconds <= 0) return;
  const float ground = groundHeight(end.x, end.z);
  if (std::fabs(end.y - ground) > kOnGround || (waterHeight && waterHeight(end.x, end.z) > ground)) {
    live_.erase(key);  // (off the ground: on a unit, over water; where it comes down again a new line begins)
    return;
  }
  auto live = live_.find(key);
  Strip* strip = nullptr;
  // (the same shot: a gap of a tick or two as it starts anew, or of a frame, which at ten times the speed is a third of a second)
  if (live != live_.end() && (updates_ - live->second.touched <= 2 || (now >= live->second.at && now - live->second.at < 0.3)))
    if (auto there = strips_.find(live->second.strip); there != strips_.end()) strip = &there->second;
  if (strip) {
    Place& last = strip->places.back();
    const float dx = end.x - last.x, dz = end.z - last.z, far = std::sqrt(dx * dx + dz * dz);
    if (far > std::max(kJump, kSpeed * static_cast<float>(step_))) {
      strip = nullptr;
    } else {
      live->second.touched = updates_, live->second.at = now;
      if (far < kStep) {
        last.left = now;  // (it stays: hot as long as the beam is on it)
      } else if (strip->places.size() < kMostPlaces) {
        // (places between, so that the line follows the ground on the way)
        const double before = last.left;
        const float alongBefore = last.at, fromX = last.x, fromZ = last.z;
        const int steps = std::max(1, static_cast<int>(far / kStep));
        for (int i = 1; i <= steps; ++i) {
          const float t = static_cast<float>(i) / static_cast<float>(steps);
          strip->places.push_back({fromX + dx * t, fromZ + dz * t, before + (now - before) * t, alongBefore + far * t});
        }
      }
      return;
    }
  }
  if (strips_.size() >= kMostStrips) {  // (the oldest goes)
    auto oldest = strips_.begin();
    for (auto it = strips_.begin(); it != strips_.end(); ++it)
      if (it->second.places.back().left < oldest->second.places.back().left) oldest = it;
    strips_.erase(oldest);
  }
  const uint64_t id = next_++;
  Strip& made = strips_[id];
  made.style = style;
  made.seed = static_cast<uint32_t>(id * 7919 % 997);
  made.places.push_back({end.x, end.z, now, 0});
  live_[key] = {id, updates_, now};
}

void BeamTracks::Update(double now) {
  ++updates_;
  step_ = std::clamp(now - clock_, 0.0, 1.0);
  clock_ = now;
  if (strips_.empty()) return;
  for (auto it = strips_.begin(); it != strips_.end();) {
    std::vector<Place>& p = it->second.places;
    const double gone = now - static_cast<double>(it->second.style.seconds * kBurnt);
    size_t drop = 0;
    while (drop + 1 < p.size() && p[drop + 1].left < gone) ++drop;
    p.erase(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(drop));
    // (a clock that went back - a replay run again from an earlier moment - takes the lines burnt after it away)
    if (p.back().left < gone || p.back().left > now + 0.5) it = strips_.erase(it);
    else ++it;
  }
  std::erase_if(live_, [&](const auto& l) { return !strips_.count(l.second.strip); });
}

void BeamTracks::Draw(const View& view, float glow, double now) {
  if (strips_.empty() || !Ready()) return;
  std::vector<uint64_t> order;  // (oldest first: the same picture each time)
  for (const auto& [id, strip] : strips_) order.push_back(id);
  std::sort(order.begin(), order.end());
  vertices_.clear();
  for (const uint64_t id : order) {
    const Strip& strip = strips_.at(id);
    const std::vector<Place>& p = strip.places;
    const float half = strip.style.width * 0.5f;
    struct Row {
      Vertex v[3];
    };
    // one row across the line: its left edge, middle and right edge, each on the ground there
    auto row = [&](float x, float z, float sideX, float sideZ, float past, double left, float along) {
      Row r;
      for (int k = 0; k < 3; ++k) {
        const float s = static_cast<float>(k - 1);
        Vertex& v = r.v[k];
        v.position[0] = x + sideX * half * s;
        v.position[2] = z + sideZ * half * s;
        v.position[1] = groundHeight(v.position[0], v.position[2]) + 0.03f;
        v.across[0] = s, v.across[1] = past;
        v.info[0] = std::max(static_cast<float>((now - left) / static_cast<double>(strip.style.seconds)), 0.0f);
        v.info[1] = along, v.info[2] = static_cast<float>(strip.seed);
        for (int c = 0; c < 3; ++c) v.color[c] = strip.style.color[c];
        v.color[3] = strip.style.brightness;
      }
      return r;
    };
    auto join = [&](const Row& a, const Row& b) {
      for (int k = 0; k < 2; ++k)
        for (const Vertex& v : {a.v[k], a.v[k + 1], b.v[k + 1], a.v[k], b.v[k + 1], b.v[k]}) vertices_.push_back(v);
    };
    // the way at each place: from half a width before to half a width after (so that a slow wandering end does not fold the
    // line over itself)
    auto way = [&](size_t i, float* x, float* z) {
      size_t back = i, on = i;
      while (back > 0 && p[i].at - p[back].at < half) --back;
      while (on + 1 < p.size() && p[on].at - p[i].at < half) ++on;
      const Place &a = p[back], &b = p[on];
      const float dx = b.x - a.x, dz = b.z - a.z, l = std::sqrt(dx * dx + dz * dz);
      *x = l > 1e-4f ? dx / l : 1, *z = l > 1e-4f ? dz / l : 0;
    };
    float wx, wz;
    way(0, &wx, &wz);
    Row before = row(p[0].x - wx * half, p[0].z - wz * half, wz, -wx, 1, p[0].left, p[0].at - half);  // (a round end)
    for (size_t i = 0; i < p.size(); ++i) {
      way(i, &wx, &wz);
      const Row here = row(p[i].x, p[i].z, wz, -wx, 0, p[i].left, p[i].at);
      join(before, here);
      before = here;
    }
    const Place& last = p.back();
    join(before, row(last.x + wx * half, last.z + wz * half, wz, -wx, 1, last.left, last.at + half));
  }
  device_->UpdateBuffer(buffer_, vertices_.data(), static_cast<uint32_t>(vertices_.size() * sizeof(Vertex)));
  device_->SetPipeline(pipeline_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  const float options[4] = {glow, 0, 0, 0};
  device_->SetConstants(1, options, sizeof options);
  device_->SetVertexBuffer(buffer_);
  device_->Draw(static_cast<uint32_t>(vertices_.size()), 0);
}

}  // namespace render
