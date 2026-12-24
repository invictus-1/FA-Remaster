#include "deep_tracks.h"
#include "known_ahead.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "bp_reader.h"
#include "models.h"
#include "textures.h"
#include "view.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kNearSize = 2048, kFarSize = 2048, kMapSize = 1024;
constexpr float kNearTexel = 1.0f / 64, kFarTexel = 1.0f / 16;
constexpr size_t kMostQuads = 12000;  // a frame's quads at most (stamps beyond wait for the next frame)

// Stamps (additive: each adds how much it presses down and pushes up), clears (zero) and the fading
// (multiplied), into the atlas. A stamp's quad is its shape with room round it for the berm.
const char kShader[] = R"hlsl(
struct VIn {
  float2 position : POSITION;
  float2 across : TEXCOORD0;
  float4 amounts : TEXCOORD1;  // how much it presses down, pushes up; its texels across (a picture's); 1 a tread's piece, + 2 an HD print
  float4 shape : TEXCOORD2;    // 0 a picture, 1 a disc, 2 two bands; the bands' middles, half widths; the quad's margin
  float4 region : TEXCOORD3;   // the atlas texels it may write: x0, y0, x1, y1
  float2 strip : TEXCOORD4;    // a picture: the columns of it the stamp is (shares of its width; [treadlines])
  float2 world : TEXCOORD5;    // [dents] where it is, in whole texels of the world
  float4 clip : TEXCOORD6;     // [dents] what of them it may write: x0, z0, x1, z1
};
struct VOut {
  float4 position : SV_Position;
  float2 across : TEXCOORD0;
  nointerpolation float4 amounts : TEXCOORD1;
  nointerpolation float4 shape : TEXCOORD2;
  nointerpolation float4 region : TEXCOORD3;
  nointerpolation float2 strip : TEXCOORD4;
  float2 world : TEXCOORD5;
  nointerpolation float4 clip : TEXCOORD6;
};
VOut VS(VIn i) {
  VOut o;
  o.position = float4(i.position, 0, 1);
  o.across = i.across;
  o.amounts = i.amounts;
  o.shape = i.shape;
  o.region = i.region;
  o.strip = i.strip;
  o.world = i.world;
  o.clip = i.clip;
  return o;
}
bool Outside(VOut i) { return any(i.position.xy < i.region.xy) || any(i.position.xy >= i.region.zw); }

Texture2D print : register(t0);
// A print's alpha at a place of it (nothing outside the picture), at a level of its mips. A tread's piece fades
// out only to its sides: along its length it goes on into the next piece, laid end to end with it, and a fading
// there would leave a seam across the track at every join. [hdprints] `hd`: a unit's own print (Model::prints): its one
// channel (red) is how deep it presses, white deepest.
float PrintAlpha(float2 uv, float lod, bool tread, bool hd, float2 strip) {
  float inside = saturate((tread ? min(uv.x, 1 - uv.x) : min(min(uv.x, uv.y), min(1 - uv.x, 1 - uv.y))) * 40);
  // ([treadlines] the stamp's own 0..1 across: the columns of the picture it is)
  float4 c = inside > 0 ? print.SampleLevel(samplerLinearClamp, float2(lerp(strip.x, strip.y, uv.x), uv.y), lod) : 0;
  return (hd ? c.r : c.a) * inside;
}
float Band(float alpha) { return smoothstep(0.05, 0.3, alpha); }

float4 PSStamp(VOut i) : SV_Target {
  if (Outside(i) || any(i.world < i.clip.xy) || any(i.world >= i.clip.zw)) discard;
  float2 p = i.across * i.shape.w;  // (in the shape's own -1..1)
  [branch] if (i.shape.x > 4.5) {
    // [dents] a shell's hole, in the third number: a bowl (as deep as amounts.x in its middle) up to a raised lip (as high
    // as amounts.y), the earth thrown out beyond it thinning away to about twice its width, in rays; its edge not quite
    // round (the stamp is turned at random, so that no two holes are alike)
    float r = length(p), a = atan2(p.y, p.x);
    float x = r / (1 + 0.07 * sin(3 * a + 0.4) + 0.05 * sin(5 * a + 1.9) + 0.03 * sin(9 * a + 4.2));  // (1 at the lip)
    float bowl = saturate(1 - x * x);
    float lip = x < 1 ? smoothstep(0.55, 1.0, x) : exp(-2.6 * (x - 1)) * (1 - smoothstep(1.6, 2.15, x)) * (1 + 0.35 * sin(11 * a + 2.7) * saturate(x - 1));
    return float4(0, 0, lip * i.amounts.y - bowl * i.amounts.x, 1);
  }
  float trough, ring;
  if (i.shape.x < 0.5) {
    // a print's picture: its blurred alpha the band pressed down, its sharp alpha the cleats deeper in it, the
    // band blurred wider the berm beside it (a tread's: to its sides only, pushed out of the way it went; and the
    // piece cut sharp at its ends, where the pieces before and after it go on)
    uint w, h, levels;
    print.GetDimensions(0, w, h, levels);
    float fine = log2(max(float(w) * (i.strip.y - i.strip.x) / max(i.amounts.z, 1), 1));  // ([treadlines] its share of the picture)
    float soft = clamp(fine + 2, fine, max(log2(float(w)) - 3, fine));
    float2 uv = p * 0.5 + 0.5;
    bool hd = i.amounts.w > 1.5, tread = i.amounts.w - (hd ? 2 : 0) > 0.5;  // [hdprints]
    if (hd) uv.y = 1 - uv.y;  // ([hdprints] a unit's own picture has its top at the front; the game's at the back)
    float2 band_uv = uv;
    if (tread) {
      // a tread's piece is the strip of its picture the alpha covers (shape.y to shape.z of its height), laid end to
      // end with the next: its cleats read along the strip, its band (and the berm) across the strip's middle row,
      // at a level of the picture's mips that keeps the strip two rows high, so that it does not fade at its ends
      if (uv.y < 0 || uv.y >= 1) discard;
      uv.y = lerp(i.shape.y, i.shape.z, uv.y);
      band_uv = float2(uv.x, (i.shape.y + i.shape.z) * 0.5);
      soft = min(soft, max(log2(max((i.shape.z - i.shape.y) * float(h) * 0.5, 1)), fine));
    }
    float band = Band(PrintAlpha(band_uv, soft, tread, hd, i.strip));
    // ([hdprints] a unit's own print says how deep itself: its picture as it is, at the level its texels in the field read)
    trough = hd ? saturate(PrintAlpha(uv, fine, tread, true, i.strip)) : band * lerp(0.45, 1.0, smoothstep(0.15, 0.6, PrintAlpha(uv, fine, tread, false, i.strip)));
    float near = 0, far = 0;
    if (tread) {
      [unroll] for (int k = -1; k <= 1; k += 2) {
        near += Band(PrintAlpha(band_uv + float2(k * 0.06, 0), soft, true, hd, i.strip)) * 4;
        far += Band(PrintAlpha(band_uv + float2(k * 0.12, 0), soft, true, hd, i.strip)) * 4;
      }
    } else {
      [unroll] for (int k = 0; k < 8; ++k) {
        float a = k * 0.7853982;
        float2 d = float2(cos(a), sin(a));
        near += Band(PrintAlpha(uv + d * 0.06, soft, false, hd, i.strip));
        far += Band(PrintAlpha(uv + d * 0.12, soft, false, hd, i.strip));
      }
    }
    ring = saturate(((near * 0.6 + far * 0.4) / 8 - band) * 2.4);
  } else if (i.shape.x < 1.5) {  // a soft disc, a ring of berm round it
    float r = length(p);
    trough = 1 - smoothstep(0.55, 1.0, r);
    ring = smoothstep(0.8, 1.05, r) * (1 - smoothstep(1.05, 1.4, r));
  } else {  // two bands along its length, berms beside each
    float d = abs(abs(p.x) - i.shape.y), half = i.shape.z;
    float along = 1 - smoothstep(0.75, 1.0, abs(p.y));
    trough = (1 - smoothstep(half * 0.6, half, d)) * along;
    ring = smoothstep(half * 0.9, half * 1.2, d) * (1 - smoothstep(half * 1.2, half * 2.2, d)) * along;
  }
  return float4(trough * i.amounts.x, ring * i.amounts.y, 0, 1);  // ([dents] the holes' number left as it is)
}

// [churn] A shell's hole dug into what is there (DeepTracks::churnedHoles; its shape as PSStamp's): blended as what is
// drawn + what is there x (1 - its alpha). Within its lip the alpha is 1: the hole takes the place of the older holes
// there, and of the ruts (the first two numbers go to nothing), its bowl dug from its level (amounts.z, at or below the
// ground: what the ground had come to round its middle). Beyond the lip the alpha is the thrown earth's share of the
// lip's height: what is there goes toward the lip's level by as much as lies on it, so an older hole beside it is
// filled nearest the new lip and left farther out, and earth thrown on earth never heaps higher than a lip. On
// untouched ground (level 0) this is the same hole as PSStamp's. amounts.w: how much of a texel it is, where it is
// smaller than one.
float4 PSCrater(VOut i) : SV_Target {
  if (Outside(i) || any(i.world < i.clip.xy) || any(i.world >= i.clip.zw)) discard;
  float2 p = i.across * i.shape.w;
  float r = length(p), a = atan2(p.y, p.x);
  float x = r / (1 + 0.07 * sin(3 * a + 0.4) + 0.05 * sin(5 * a + 1.9) + 0.03 * sin(9 * a + 4.2));  // (1 at the lip)
  float bowl = saturate(1 - x * x);
  float lip = x < 1 ? smoothstep(0.55, 1.0, x) : exp(-2.6 * (x - 1)) * (1 - smoothstep(1.6, 2.15, x)) * (1 + 0.35 * sin(11 * a + 2.7) * saturate(x - 1));
  float cover = (x < 1 ? 1 : saturate(lip)) * i.amounts.w;
  return float4(0, 0, cover * i.amounts.z + lip * i.amounts.y - bowl * i.amounts.x, cover);
}

float4 PSClear(VOut i) : SV_Target {
  if (Outside(i)) discard;
  return 0;
}

// The fading: each texel multiplied by what it keeps of itself since the level was last faded. A slow fade
// keeps nearly all of it, which half floats cannot hold apart from all of it: there a texel instead loses a
// twenty-fifth at once, by chance as often as the fade asks. The chance is drawn once for the whole level
// from the count of fadings, so that neighbours fade alike (a chance of each place's own would leave a track
// grainy as it fades, its texels some hundredths apart, which its relief would show) and a texel's copies on
// the edges with it.
cbuffer Fade : register(b1) {
  float4 window;   // x, z of the level's window's first texel (whole texels of the world); its texels across; 1 = it wraps
  float4 region;   // the atlas texels of its region: x0, y0 (its copied edge's, when it wraps), x1, y1
  float4 rates;    // x: seconds since it was last faded; y: what falling snow adds to the fading (1 / s); z: rain's; w: the count
  float4 mapInfo;  // x, y: 1 / the map's width and height; z: the level's texel (world units); w: 1 = the kinds are given
};
Texture2D kinds : register(t1);  // Terrain::GroundKinds: sand, grass, snow (a layer of it), hard ground
uint FadeHash(uint x) {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}
float4 PSFade(VOut i) : SV_Target {
  if (any(i.position.xy < region.xy) || any(i.position.xy >= region.zw)) discard;
  int2 local = int2(i.position.xy - region.xy);
  int n = int(window.z);
  int2 world = local;
  if (window.w > 0.5) {
    int2 k = ((local - 1) % n + n) % n;  // (the copied edges: the texels of the far side)
    int2 o = int2(window.xy);
    world = o + ((k - o) % n + n) % n;
  }
  float4 kind = 0;
  if (mapInfo.w > 0.5) kind = kinds.SampleLevel(samplerLinearClamp, (world + 0.5) * mapInfo.z * mapInfo.xy, 0);
  // how fast tracks go (1 / seconds): dirt and mud in a quarter of an hour, sand blown smooth in two minutes, grass
  // risen again in four, a snow layer drifted over in ten, scuffs on rock in two; then falling snow and rain
  float rest = saturate(1 - kind.x - kind.y - kind.z - kind.w);
  float rate = rest / 900 + kind.x / 120 + kind.y / 240 + kind.z / 600 + kind.w / 120 + rates.y + rates.z;
  float keep = exp(-rates.x * rate);
  // [dents] the holes slower (deeper than a rut): dirt and mud in forty minutes, sand in seven, grass in half an hour, a
  // snow layer in twenty, scuffs on rock in five; falling snow fills them in two and a half minutes at its heaviest, rain
  // softens them in twenty-five (DeepTracks::Draw keeps the same count of what is left of each, for pressing it again)
  float holes = rest / 2400 + kind.x / 400 + kind.y / 1800 + kind.z / 1200 + kind.w / 300 + rates.y * 0.6 + rates.z * 0.6;
  float keepHoles = exp(-rates.x * holes);
  const float drop = 0.04;
  uint h = FadeHash(uint(rates.w) * 83492791u + 0x68e31da4u);
  float chance = float(h & 0xffffffu) / 16777216.0;
  if (1 - keep < drop) keep = chance < (1 - keep) / drop ? 1 - drop : 1;
  if (1 - keepHoles < drop) keepHoles = chance < (1 - keepHoles) / drop ? 1 - drop : 1;
  return float4(keep, keep, keepHoles, 1);
}
)hlsl";

struct FadeConstants {
  float window[4], region[4], rates[4], mapInfo[4];
};

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// [treadlines] The separate treads of a unit's own print picture (one channel, BC4: how deep, white deepest), side by side:
// the runs of its columns (of four texels: its blocks) that press (more than a tenth of its deepest); runs closer than
// a twenty-fifth of its width are one. Each a little wider than its run, into the gap beside it (so that it does not fade
// at its own edge). None when it is one run, or not BC4.
std::vector<std::pair<float, float>> TreadStrips(const std::string& file) {
  std::vector<std::pair<float, float>> strips;
  if (file.size() < 148 || std::memcmp(file.data(), "DDS ", 4) != 0) return strips;
  auto word = [&](size_t at) {
    uint32_t v;
    std::memcpy(&v, file.data() + at, 4);
    return v;
  };
  const uint32_t height = word(12), width = word(16), fourCC = word(84);
  const bool dx10 = fourCC == 0x30315844u;  // "DX10"
  const bool bc4 = dx10 ? (word(128) == 80 || word(128) == 79) : (fourCC == 0x31495441u || fourCC == 0x55344342u);  // ATI1, BC4U
  const size_t at = dx10 ? 148 : 128;
  const uint32_t bw = (width + 3) / 4, bh = (height + 3) / 4;
  if (!bc4 || width < 16 || at + static_cast<size_t>(bw) * bh * 8 > file.size()) return strips;
  std::vector<int> column(bw, 0);
  for (uint32_t by = 0; by < bh; ++by)
    for (uint32_t bx = 0; bx < bw; ++bx) {
      // (a block: its two ends, the values between them, and a value of those for each of its 16 texels, 3 bits each)
      const uint8_t* b = reinterpret_cast<const uint8_t*>(file.data()) + at + (static_cast<size_t>(by) * bw + bx) * 8;
      int value[8] = {b[0], b[1]};
      const int steps = b[0] > b[1] ? 7 : 5;
      for (int k = 1; k < steps; ++k) value[k + 1] = ((steps - k) * b[0] + k * b[1]) / steps;
      if (steps == 5) value[6] = 0, value[7] = 255;
      uint64_t bits = 0;
      for (int k = 0; k < 6; ++k) bits |= static_cast<uint64_t>(b[2 + k]) << (8 * k);
      for (int k = 0; k < 16; ++k) column[bx] = std::max(column[bx], value[(bits >> (3 * k)) & 7]);
    }
  const int deepest = *std::max_element(column.begin(), column.end());
  if (deepest < 16) return strips;
  const float gap = 1.0f / 25;
  for (uint32_t x = 0; x < bw; ++x) {
    if (column[x] * 10 <= deepest) continue;
    const float a = static_cast<float>(x) / static_cast<float>(bw), b = static_cast<float>(x + 1) / static_cast<float>(bw);
    if (!strips.empty() && a - strips.back().second < gap) strips.back().second = b;
    else strips.push_back({a, b});
  }
  if (strips.size() < 2) return {};
  // (widened into the gaps: at most half of each, and a fiftieth of the picture)
  std::vector<std::pair<float, float>> wide = strips;
  for (size_t k = 0; k < strips.size(); ++k) {
    const float before = k == 0 ? strips[k].first : (strips[k].first - strips[k - 1].second) * 0.5f;
    const float after = k + 1 == strips.size() ? 1 - strips[k].second : (strips[k + 1].first - strips[k].second) * 0.5f;
    wide[k].first = strips[k].first - std::min(before, 0.02f);
    wide[k].second = strips[k].second + std::min(after, 0.02f);
  }
  return wide;
}

// The rows of a print's picture its alpha covers: the first and the last row of a small level of its mips where it is
// more than a fifth (shares of the picture's height from its top). The game's tread pictures differ: some are a
// tread's whole length, some a short strip at the bottom of a large square (laid often, overlapping). DXT5 and plain
// 32-bit pictures; others: all of it.
struct AlphaSpan {
  float first = 0, last = 1;
};
AlphaSpan AlphaLength(const std::string& file) {
  if (file.size() < 128 || std::memcmp(file.data(), "DDS ", 4) != 0) return {};
  auto word = [&](size_t at) {
    uint32_t v;
    std::memcpy(&v, file.data() + at, 4);
    return v;
  };
  const uint32_t height = word(12), width = word(16), mips = std::max(word(28), 1u);
  const uint32_t flags = word(80), fourCC = word(84), bits = word(88), alphaMask = word(104);
  const bool dxt5 = (flags & 4) && fourCC == 0x35545844u;  // "DXT5"
  const bool plain = !(flags & 4) && bits == 32 && alphaMask != 0;
  if ((!dxt5 && !plain) || width == 0 || height == 0) return {};
  // the level nearest 64 high, as far as the file holds it
  size_t at = 128;
  uint32_t w = width, h = height, level = 0;
  auto bytes = [&](uint32_t lw, uint32_t lh) { return dxt5 ? static_cast<size_t>(std::max(1u, (lw + 3) / 4)) * std::max(1u, (lh + 3) / 4) * 16 : static_cast<size_t>(lw) * lh * 4; };
  while (h > 64 && level + 1 < mips && at + bytes(w, h) < file.size()) {
    at += bytes(w, h);
    w = std::max(w / 2, 1u);
    h = std::max(h / 2, 1u);
    ++level;
  }
  if (at + bytes(w, h) > file.size()) return {};
  std::vector<float> rows(h, 0.0f);
  if (dxt5) {
    const uint32_t bw = std::max(1u, (w + 3) / 4), bh = std::max(1u, (h + 3) / 4);
    for (uint32_t by = 0; by < bh; ++by)
      for (uint32_t bx = 0; bx < bw; ++bx) {
        const uint8_t* b = reinterpret_cast<const uint8_t*>(file.data() + at + (static_cast<size_t>(by) * bw + bx) * 16);
        float a[8];
        a[0] = b[0] / 255.0f;
        a[1] = b[1] / 255.0f;
        if (b[0] > b[1]) {
          for (int k = 1; k < 7; ++k) a[k + 1] = ((7 - k) * a[0] + k * a[1]) / 7;
        } else {
          for (int k = 1; k < 5; ++k) a[k + 1] = ((5 - k) * a[0] + k * a[1]) / 5;
          a[6] = 0;
          a[7] = 1;
        }
        uint64_t indices = 0;
        for (int k = 0; k < 6; ++k) indices |= static_cast<uint64_t>(b[2 + k]) << (8 * k);
        for (uint32_t py = 0; py < 4; ++py)
          for (uint32_t px = 0; px < 4; ++px) {
            const uint32_t y = by * 4 + py;
            if (y >= h || bx * 4 + px >= w) continue;
            rows[y] = std::max(rows[y], a[(indices >> (3 * (py * 4 + px))) & 7]);
          }
      }
  } else {
    int shift = 0;
    while (shift < 32 && !((alphaMask >> shift) & 1)) ++shift;
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x) rows[y] = std::max(rows[y], ((word(at + (static_cast<size_t>(y) * w + x) * 4) & alphaMask) >> shift) / 255.0f);
  }
  int first = -1, last = -1;
  for (uint32_t y = 0; y < h; ++y)
    if (rows[y] > 0.2f) {
      if (first < 0) first = static_cast<int>(y);
      last = static_cast<int>(y);
    }
  AlphaSpan span;
  if (first < 0) return span;
  span.first = static_cast<float>(first) / static_cast<float>(h);
  span.last = std::max(static_cast<float>(last + 1) / static_cast<float>(h), span.first + 0.05f);
  return span;
}

}  // namespace

DeepTracks::~DeepTracks() {
  for (gfx::Pipeline p : {stamp_, clear_, fade_, crater_})
    if (p) device_->Destroy(p);
  if (atlas_) device_->Destroy(atlas_);
  if (buffer_) device_->Destroy(buffer_);
}

bool DeepTracks::Init(std::string* error) {
  const std::string source = std::string(kViewShaderBlock) + kShader;
  gfx::PipelineDesc pd;
  pd.name = "deep tracks: pressed";
  pd.vertexSource = pd.pixelSource = source;
  pd.pixelEntry = "PSStamp";
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, offsetof(Vertex, x)},
              {"TEXCOORD", 0, gfx::AttrType::Float2, offsetof(Vertex, u)},
              {"TEXCOORD", 1, gfx::AttrType::Float4, offsetof(Vertex, trough)},
              {"TEXCOORD", 2, gfx::AttrType::Float4, offsetof(Vertex, shape)},
              {"TEXCOORD", 3, gfx::AttrType::Float4, offsetof(Vertex, x0)},
              {"TEXCOORD", 4, gfx::AttrType::Float2, offsetof(Vertex, stripX0)},
              {"TEXCOORD", 5, gfx::AttrType::Float2, offsetof(Vertex, wx)},
              {"TEXCOORD", 6, gfx::AttrType::Float4, offsetof(Vertex, clipX0)}};
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.blend = gfx::Blend::Additive;
  // ([dents] three numbers a texel: the trough, the berm and the holes' height; the fourth is not used, and the stamps
  // leave it alone: the additive blend adds their alpha there)
  pd.colorFormat = gfx::Format::RGBA16F;
  pd.alphaWrite = false;
  stamp_ = device_->CreatePipeline(pd, error);
  if (!stamp_) return false;
  // [churn] (a hole dug into what is there: what is drawn + what is there x (1 - its alpha), PSCrater)
  pd.name = "deep tracks: a hole dug";
  pd.pixelEntry = "PSCrater";
  pd.blend = gfx::Blend::Premultiplied;
  crater_ = device_->CreatePipeline(pd, error);
  if (!crater_) return false;
  pd.alphaWrite = true;
  pd.name = "deep tracks: cleared";
  pd.pixelEntry = "PSClear";
  pd.blend = gfx::Blend::Opaque;
  clear_ = device_->CreatePipeline(pd, error);
  if (!clear_) return false;
  pd.name = "deep tracks: faded";
  pd.pixelEntry = "PSFade";
  pd.blend = gfx::Blend::Multiply;
  fade_ = device_->CreatePipeline(pd, error);
  if (!fade_) return false;
  gfx::BufferDesc bd;
  bd.stride = sizeof(Vertex);
  bd.dynamic = true;
  buffer_ = device_->CreateBuffer(bd);
  // the atlas: level 0 and level 1 each with their copied edges, then the map's level
  levels_[0].size = kNearSize;
  levels_[0].texel = kNearTexel;
  levels_[0].wraps = true;
  levels_[0].atlasX = 0;
  levels_[1].size = kFarSize;
  levels_[1].texel = kFarTexel;
  levels_[1].wraps = true;
  levels_[1].atlasX = kNearSize + 2;
  levels_[2].size = kMapSize;
  levels_[2].wraps = false;
  levels_[2].atlasX = kNearSize + 2 + kFarSize + 2;
  atlasWidth_ = levels_[2].atlasX + kMapSize;
  atlasHeight_ = std::max({kNearSize + 2, kFarSize + 2, kMapSize});
  gfx::TargetDesc td;
  td.width = atlasWidth_;
  td.height = atlasHeight_;
  td.format = gfx::Format::RGBA16F;  // ([dents] its third number the holes')
  atlas_ = device_->CreateTarget(td);
  if (!atlas_ || !buffer_) {
    if (error) *error = "the deep tracks' field cannot be made";
    return false;
  }
  fresh_ = true;
  return true;
}

void DeepTracks::SetMap(float width, float height) {
  mapWidth_ = width;
  mapHeight_ = height;
  levels_[2].texel = std::max(std::max(width, height), 1.0f) / static_cast<float>(kMapSize);
  for (Level& l : levels_) {
    l.placed = false;
    l.fadedAt = -1;
  }
  fresh_ = true;
  stamps_.clear();
  clears_.clear();
  moving_.clear();
  feet_.clear();
  printers_.clear();
  lines_.clear();
  walkers_.clear();
  unitPrints_.clear();  // [hdprints]
  craters_.clear();     // [dents]
  cratersFaded_ = -1;
  lastPressed_ = -1e30;
}

float DeepTracks::RegionX1(int level) const {
  const Level& l = levels_[level];
  return static_cast<float>(l.atlasX + l.size + (l.wraps ? 2 : 0));
}

void DeepTracks::Begin(Vec3 target, double clock) {
  ++frame_;
  clock_ = clock;
  if (!atlas_ || !on) return;  // (off: the windows stay where they were, and what lies in them: Draw)
  // levels 0 and 1 round what the camera looks at, in whole texels; what comes into a window is cleared
  for (int i = 0; i < 2; ++i) {
    Level& l = levels_[i];
    const int ox = static_cast<int>(std::floor(target.x / l.texel)) - l.size / 2, oz = static_cast<int>(std::floor(target.z / l.texel)) - l.size / 2;
    if (!l.placed) {
      l.originX = ox, l.originZ = oz, l.placed = true;
      clears_.push_back({i, 1, 0, 0, 0});
      PressCratersAgain(i, ox, oz, ox + l.size, oz + l.size);  // [dents]
      continue;
    }
    if (ox == l.originX && oz == l.originZ) continue;
    const int dx = ox - l.originX, dz = oz - l.originZ;
    if (std::abs(dx) >= l.size || std::abs(dz) >= l.size) {
      clears_.push_back({i, 1, 0, 0, 0});
      PressCratersAgain(i, ox, oz, ox + l.size, oz + l.size);  // [dents]
    } else {
      if (dx > 0) clears_.push_back({i, l.originX + l.size, oz, ox + l.size, oz + l.size});
      if (dx < 0) clears_.push_back({i, ox, oz, l.originX, oz + l.size});
      if (dz > 0) clears_.push_back({i, ox, l.originZ + l.size, ox + l.size, oz + l.size});
      if (dz < 0) clears_.push_back({i, ox, oz, ox + l.size, l.originZ});
      // [dents] the holes in what came into the window: the strip along x, then the one along z without the first's
      // columns (the two overlap in a corner, which would have them twice)
      const int keepX0 = std::max(ox, l.originX), keepX1 = std::min(ox + l.size, l.originX + l.size);
      if (dx > 0) PressCratersAgain(i, l.originX + l.size, oz, ox + l.size, oz + l.size);
      if (dx < 0) PressCratersAgain(i, ox, oz, l.originX, oz + l.size);
      if (dz > 0) PressCratersAgain(i, keepX0, l.originZ + l.size, keepX1, oz + l.size);
      if (dz < 0) PressCratersAgain(i, keepX0, oz, keepX1, l.originZ);
    }
    l.originX = ox, l.originZ = oz;
  }
  if (moving_.size() > 40000) moving_.clear();  // (ids pile up over a long game)
  if (feet_.size() > 20000) feet_.clear();
  if (printers_.size() > 40000) printers_.clear();
  if (lines_.size() > 20000) lines_.clear();
  if (walkers_.size() > 40000) walkers_.clear();
  if (unitPrints_.size() > 40000) unitPrints_.clear();  // [hdprints]
}

const std::vector<uint32_t>& DeepTracks::FootBones(const Model* model, const std::string& blueprintPath) {
  auto found = footBones_.find(model);
  if (found != footBones_.end()) return found->second;
  KnownAhead::FirstTime("the feet", blueprintPath);
  std::vector<uint32_t>& list = footBones_[model];
  if (!model || !Info(blueprintPath).walks) return list;  // (only a walker's)
  const std::vector<std::string>& named = Info(blueprintPath).feet;
  const size_t n = model->bones.size();
  std::vector<std::string> names(n);
  for (size_t b = 0; b < n; ++b) names[b] = Lower(model->bones[b].name);
  std::vector<uint32_t> candidates;
  // the bones the game's scripts lay footprints at
  for (const std::string& f : named)
    for (size_t b = 0; b < n; ++b)
      if (names[b] == f) candidates.push_back(static_cast<uint32_t>(b));
  const bool given = !candidates.empty();
  // else those named as feet; else the lowest bones of the legs (a bone named as a leg's that no other leg's bone
  // hangs from: the game's bots, whose legs end in a shin)
  if (candidates.empty())
    for (size_t b = 0; b < n; ++b)
      if (names[b].find("foot") != std::string::npos) candidates.push_back(static_cast<uint32_t>(b));
  if (candidates.empty()) {
    std::vector<bool> hasLeg(n, false);
    for (size_t b = 0; b < n; ++b) {
      const int up = model->bones[b].parent;
      if (names[b].find("leg") != std::string::npos && up >= 0 && static_cast<size_t>(up) < n) hasLeg[static_cast<size_t>(up)] = true;
    }
    for (size_t b = 0; b < n; ++b)
      if (names[b].find("leg") != std::string::npos && !hasLeg[b]) candidates.push_back(static_cast<uint32_t>(b));
  }
  // one a foot, low on the model at rest (not an arm's bone of the same name): of bones close together the lowest
  const Vec3 lo = model->boundsMin, hi = model->boundsMax;
  const float apart = 0.12f * std::max(hi.x - lo.x, hi.z - lo.z);
  std::sort(candidates.begin(), candidates.end(), [&](uint32_t a, uint32_t b) { return model->bones[a].position.y < model->bones[b].position.y; });
  for (uint32_t b : candidates) {
    const Vec3 p = model->bones[b].position;
    if (!given && p.y > lo.y + 0.4f * (hi.y - lo.y)) continue;
    bool near = false;
    for (uint32_t k : list) {
      const Vec3 q = model->bones[k].position;
      near = near || (p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z) < apart * apart;
    }
    if (!near && list.size() < 8) list.push_back(b);
  }
  if (debug_) {
    printf("render: deep tracks: %s's feet:", blueprintPath.c_str());
    for (uint32_t b : list) printf(" %s", model->bones[b].name.c_str());
    printf("\n");
  }
  return list;
}

const DeepTracks::UnitInfo& DeepTracks::Info(const std::string& blueprintPath) {
  auto found = infos_.find(blueprintPath);
  if (found != infos_.end()) return found->second;
  KnownAhead::FirstTime("the tracks' blueprint", blueprintPath);
  UnitInfo& info = infos_[blueprintPath];
  BpValue bp;
  auto file = textures_->ReadFile(blueprintPath);
  if (file && ReadBlueprintFile(*file, &bp)) {
    const std::string motion = bp["Physics"]["MotionType"].StringOr(std::string());
    // (an elevation in its blueprint is a float over the ground only for what has no treads: the Fatboy, amphibious, has
    // Elevation 1 and its treads on the ground; the frame's own test, over the ground or not, below)
    info.hovers = motion == "RULEUMT_Hover" ||
                  (bp["Physics"]["Elevation"].NumberOr(0) > 0.05 && !bp["Display"]["MovementEffects"]["Land"]["Treads"].IsTable());
    info.flies = motion == "RULEUMT_Air";
    // (a walker: footfalls of its own, or a walking animation; every land unit of the game without tread marks
    // or footfalls has one: the bots)
    info.walks = bp["Display"]["MovementEffects"]["Land"]["Footfall"].IsTable() || !bp["Display"]["AnimationWalk"].StringOr(std::string()).empty();
    for (const BpValue& b : bp["Display"]["MovementEffects"]["Land"]["Footfall"]["Bones"].items) {
      const std::string bone = b["FootBone"].StringOr(std::string());
      if (!bone.empty()) info.feet.push_back(Lower(bone));
    }
  }
  return info;
}

const DeepTracks::Picture& DeepTracks::PictureOf(const std::string& name, bool hd) {
  auto found = pictures_.find(name);
  if (found != pictures_.end()) return found->second;
  KnownAhead::FirstTime("a print's picture", name);
  Picture& p = pictures_[name];
  p.texture = picture ? picture(name) : gfx::Texture{};
  p.hd = hd;  // [hdprints] (a unit's own: all of the picture is the piece)
  if (p.texture && !hd) {  // (the share of its length the alpha covers: its file read once more)
    std::string path = name;
    AlphaSpan span;
    if (path.empty() || path[0] != '/') {
      for (const char* folder : {"/env/common/splats/", "/env/common/decals/"}) {
        auto file = textures_->ReadFile(std::string(folder) + name + ".dds");
        if (file) {
          span = AlphaLength(*file);
          break;
        }
      }
    } else if (auto file = textures_->ReadFile(path)) {
      span = AlphaLength(*file);
    }
    p.first = span.first;
    p.last = std::min(span.last, 1.0f);
  }
  if (p.texture && hd)  // [treadlines]
    if (auto file = textures_->ReadFile(name)) {
      p.strips = TreadStrips(*file);
      if (debug_) {
        printf("render: deep tracks: %s: %zu bytes, %zu treads:", name.c_str(), file->size(), p.strips.size());
        for (const auto& s : p.strips) printf(" %.3f-%.3f", s.first, s.second);
        printf("\n");
      }
    }
  return p;
}

// [unitkinds] What a unit's tracks are made from, by its blueprint and its model: all that is looked up by name.
DeepTracks::Kind DeepTracks::KindOf(const std::string& blueprintPath, const Model* model) {
  Kind k;
  k.info = &Info(blueprintPath);
  k.prints = model && model->prints.Any();
  // [hdprints] its own prints, where its model brings them (by its blueprint, copied once)
  if (k.prints) {
    auto f = ownPrints_.find(blueprintPath);
    if (f == ownPrints_.end()) {
      OwnPrints o;
      auto copy = [](const Model::Print& from, OwnPrint* to) { to->texture = from.texture, to->width = from.width, to->length = from.length; };
      copy(model->prints.tread, &o.tread);
      copy(model->prints.tyre, &o.tyre);
      copy(model->prints.foot, &o.foot);
      f = ownPrints_.emplace(blueprintPath, std::move(o)).first;
      if (debug_)
        printf("render: deep tracks: %s's own prints: tread %s, tyre %s, foot %s\n", blueprintPath.c_str(), f->second.tread.texture.c_str(),
               f->second.tyre.texture.c_str(), f->second.foot.texture.c_str());
    }
    k.own = &f->second;
  }
  // (its pictures, where it has them and they could be read)
  const OwnPrints* own = k.own;
  k.sole = own && !own->foot.texture.empty() ? &PictureOf(own->foot.texture, true) : nullptr;
  if (k.sole && !k.sole->texture) k.sole = nullptr;
  k.band = own ? (!own->tread.texture.empty() ? &own->tread : !own->tyre.texture.empty() ? &own->tyre : nullptr) : nullptr;
  k.bandPicture = k.band ? &PictureOf(k.band->texture, true) : nullptr;
  if (k.bandPicture && !k.bandPicture->texture) k.bandPicture = nullptr;
  return k;
}

void DeepTracks::Know(const std::string& blueprintPath, const Model* model, Kind* kind) {  // [unitwork]
  if (on && atlas_ && (!kind->info || kind->prints != (model && model->prints.Any()))) *kind = KindOf(blueprintPath, model);
}

void DeepTracks::AddUnit(uint32_t id, const std::string& blueprintPath, Vec3 position, const Quat& orientation, Vec3 size, const Vec3* feet,
                         int footCount, const Model* model, const float* footTurns, Kind* kept) {
  if (!on || !atlas_) return;
  Kind made;
  Kind& kind = kept ? *kept : made;
  if (!kind.info || kind.prints != (model && model->prints.Any())) kind = KindOf(blueprintPath, model);
  const UnitInfo& info = *kind.info;
  walkers_[id] = info.walks;
  const OwnPrints* own = kind.own;
  if (!own) unitPrints_.erase(id);  // [lightcheck] (the number was a dead unit's with prints of its own)
  else unitPrints_[id] = own;  // [hdprints] (by the unit, for the prints its scripts lay: AddPrint)
  const Picture *sole = kind.sole, *bandPicture = kind.bandPicture;
  const OwnPrint* band = kind.band;
  if (debug_ && frame_ % 60 == 0)
    printf("render: deep tracks: unit %u (%s): hovers %d flies %d walks %d, %d feet, at %.2f,%.2f, %.2f over the ground %.2f, prints %d\n", id, blueprintPath.c_str(),
           info.hovers, info.flies, info.walks, footCount, position.x, position.z, position.y, groundHeight ? groundHeight(position.x, position.z) : 0.0f,
           printers_.count(id) ? 1 : 0);
  if (info.hovers || info.flies) return;
  // [hdprints] a vehicle with its own tread or tyre: that picture a piece at a time, end to end along its way, each frame
  // (PressPrint's line), in place of the two bands, and of the tread prints its scripts lay (AddPrint: laid where the script
  // lays them, a fifth of a second apart, the pieces would follow a bend in long chords, and the scripts pause them)
  if (bandPicture && !info.walks) {
    if (groundHeight) {
      const float ground = groundHeight(position.x, position.z);
      if (ground < waterLevel - 0.05f || position.y - ground > 0.35f) return;
    }
    const Vec3 ahead = Rotate(orientation, {0, 0, 1});
    const float heading = std::atan2(ahead.x, ahead.z);
    if (bandPicture->strips.empty()) {
      PressPrint(id, position, band->width, band->length, heading, *bandPicture, false);
      return;
    }
    // [treadlines] each of its treads a line of its own, at its place across the unit (the picture's x the unit's x,
    // a stamp's x as the decals': (cos, -sin) of its heading), pressing as deep as the whole picture would
    const float width = std::fabs(band->width), weight = std::clamp(std::sqrt(width * std::fabs(band->length)) / 0.5f, 0.75f, 2.2f);
    const Vec3 right{std::cos(heading), 0, -std::sin(heading)};
    for (size_t k = 0; k < bandPicture->strips.size(); ++k) {
      const auto [x0, x1] = bandPicture->strips[k];
      PressPrint(id, position + right * (((x0 + x1) * 0.5f - 0.5f) * width), (x1 - x0) * width, band->length, heading, *bandPicture, false,
                 static_cast<int>(k), weight);
    }
    return;
  }
  {  // a unit that lays prints: they are its track
    auto p = printers_.find(id);
    if (p != printers_.end() && clock_ - p->second < 3) return;
  }
  if (groundHeight) {  // (on the ground, not in the water)
    const float ground = groundHeight(position.x, position.z);
    if (ground < waterLevel - 0.05f || position.y - ground > 0.35f) return;
  }
  const float width = std::max(size.x, 0.1f), length = std::max(size.z, 0.1f);
  const float weight = std::clamp(std::sqrt(width * length) / 0.55f, 0.7f, 2.2f);
  const Vec3 forward = Rotate(orientation, {0, 0, 1});
  const float heading = std::atan2(forward.x, forward.z);
  if (info.walks) {
    // a walker's feet: a footprint where one is set down (it stops going down, as low as the lowest of them, while
    // the unit goes on); one print a step (it is set down again once it has risen)
    footCount = std::clamp(footCount, 0, 8);
    Feet& f = feet_[id];
    const bool fresh = f.seen == 0 || f.seen + 3 < frame_ || f.count != footCount;
    const float moved = std::sqrt((position.x - f.x) * (position.x - f.x) + (position.z - f.z) * (position.z - f.z));
    f.seen = frame_;
    f.x = position.x, f.z = position.z;
    f.count = footCount;
    const float lift = std::max(0.04f * size.y, 0.02f);
    float heights[8];
    float lowest = 1e30f;
    for (int k = 0; k < footCount; ++k) {
      heights[k] = feet[k].y - (groundHeight ? groundHeight(feet[k].x, feet[k].z) : position.y);
      lowest = std::min(lowest, heights[k]);
    }
    for (int k = 0; k < footCount && !fresh; ++k) {
      const float h = heights[k];
      if (h < f.height[k] - 1e-4f) {
        f.falling[k] = true;
      } else if (f.falling[k]) {  // (it stopped going down)
        f.falling[k] = false;
        if (!f.pressed[k] && f.height[k] < lowest + lift && moved > 1e-4f && moved < 30) {
          Footprint(feet[k], heading + (footTurns ? footTurns[k] : 0.0f), width, weight, sole, sole ? own->foot.width : 0,
                    sole ? own->foot.length : 0);
          f.pressed[k] = true;
          f.pressedAt[k] = f.height[k];
          f.stepped = clock_;
        }
      }
      if (f.pressed[k] && h > f.pressedAt[k] + lift) f.pressed[k] = false;
    }
    for (int k = 0; k < footCount; ++k) f.height[k] = heights[k];
    if (clock_ - f.stepped < 1.5) return;  // (its feet are its track)
    // its feet not seen setting down (no bones for them, or a pose that does not show them): prints left and right
    // by turns, a stride apart, as it goes
    if (fresh || moved > 30) {
      f.walked = 0;
      return;
    }
    f.walked += moved;
    const float stride = std::max(0.3f * length, 0.08f);
    if (f.walked >= stride) {
      f.walked = std::fmod(f.walked, stride);
      f.side = -f.side;
      Footprint(position + Rotate(orientation, {f.side * 0.2f * width, 0, 0}), heading, width, weight, sole, sole ? own->foot.width : 0,
                sole ? own->foot.length : 0);
    }
    return;
  }
  Moving& m = moving_[id];
  const bool fresh = m.seen == 0 || m.seen + 3 < frame_;
  m.seen = frame_;
  if (fresh) {
    m.x = position.x, m.z = position.z;
    return;
  }
  // a vehicle: a stamp each time it has gone a step on, the way between filled
  const float step = std::max(0.25f * length, 0.06f);
  const float dx = position.x - m.x, dz = position.z - m.z, far = std::sqrt(dx * dx + dz * dz);
  if (far < step) return;
  if (far > 30) {  // (carried or made anew elsewhere: no track between)
    m.x = position.x, m.z = position.z;
    return;
  }
  const int count = std::min(static_cast<int>(far / step), 8);
  for (int k = 1; k <= count; ++k) {
    const float t = static_cast<float>(k) / static_cast<float>(count);
    Stamp s{};
    s.x = m.x + dx * t;
    s.z = m.z + dz * t;
    s.heading = heading;
    // two bands, each place under them pressed as the whole length goes over
    s.shape = 2;
    s.halfX = 0.5f * width;
    s.halfZ = 0.45f * length;
    s.bandX = 0.68f;
    s.bandHalf = 0.17f;
    const float coverage = std::max(2 * s.halfZ * 0.9f / (far / static_cast<float>(count)), 1.0f);
    s.trough = 0.9f * weight / coverage;
    s.berm = 0.55f * weight / coverage;
    stamps_.push_back(s);
  }
  m.x = position.x, m.z = position.z;
  lastPressed_ = clock_;
}

// A walker's footprint (one it does not lay itself): a sole pressed in, the ground pushed up round it.
void DeepTracks::Footprint(Vec3 at, float heading, float width, float weight, const Picture* sole, float sizeX, float sizeZ) {
  Stamp s{};
  s.x = at.x;
  s.z = at.z;
  s.heading = heading;
  s.shape = 1;
  s.halfX = 0.07f * width;
  s.halfZ = 0.1f * width;
  s.trough = 0.9f * weight;
  s.berm = 0.5f * weight;
  if (sole && sizeX > 0 && sizeZ > 0) {  // [hdprints] its own sole, at its own size
    s.shape = 0;
    s.texture = sole->texture;
    s.hd = true;
    s.halfX = 0.5f * sizeX;
    s.halfZ = 0.5f * sizeZ;
  }
  stamps_.push_back(s);
  lastPressed_ = clock_;
}

bool DeepTracks::AddPrint(uint32_t id, Vec3 centre, float sizeX, float sizeZ, float heading, const std::string& texture) {
  if (debug_ && printers_.count(id) == 0) printf("render: deep tracks: unit %u lays %s, %.2f x %.2f\n", id, texture.c_str(), sizeX, sizeZ);
  if (!on || !atlas_ || sizeX == 0 || sizeZ == 0) return false;
  // a walker's prints are footprints, each where it is laid; by the name where the unit is not known yet
  auto walker = walkers_.find(id);
  const std::string low = walker == walkers_.end() ? Lower(texture) : std::string();
  const bool foot = walker != walkers_.end() ? walker->second : low.find("print") != std::string::npos || low.find("foot") != std::string::npos;
  // [hdprints] the unit's own picture in the game's place, at its own size (where the script lays it, turned as it lays it)
  const Picture* pic = nullptr;
  auto own = unitPrints_.find(id);
  if (own != unitPrints_.end()) {
    const OwnPrint* mine = foot ? &own->second->foot : !own->second->tread.texture.empty() ? &own->second->tread : &own->second->tyre;
    if (!mine->texture.empty()) {
      const Picture& p = PictureOf(mine->texture, true);
      if (p.texture && !foot) {  // (its tread or tyre: pressed along its way by AddUnit while the script lays them)
        printers_[id] = clock_;
        return true;
      }
      if (p.texture) pic = &p, sizeX = mine->width, sizeZ = mine->length;
    }
  }
  if (!pic) pic = &PictureOf(texture);
  if (!pic->texture) return false;
  printers_[id] = clock_;
  PressPrint(id, centre, sizeX, sizeZ, heading, *pic, foot);
  return true;
}

void DeepTracks::PressPrint(uint32_t id, Vec3 centre, float sizeX, float sizeZ, float heading, const Picture& pic, bool foot, int strip,
                            float weight) {
  lastPressed_ = clock_;
  sizeX = std::fabs(sizeX), sizeZ = std::fabs(sizeZ);
  if (weight <= 0) weight = std::clamp(std::sqrt(sizeX * sizeZ * (pic.last - pic.first)) / 0.5f, 0.75f, 2.2f);
  Stamp s{};
  s.x = centre.x;
  s.z = centre.z;
  s.halfX = sizeX * 0.5f;
  s.halfZ = sizeZ * 0.5f;
  s.heading = heading;
  s.trough = 0.9f * weight;
  s.berm = 0.6f * weight;
  s.shape = 0;
  s.texture = pic.texture;
  s.hd = pic.hd;  // [hdprints]
  if (strip >= 0 && strip < static_cast<int>(pic.strips.size())) s.stripX0 = pic.strips[strip].first, s.stripX1 = pic.strips[strip].second;
  else strip = -1;
  if (foot) {
    stamps_.push_back(s);
    return;
  }
  // a tread's piece: the line of them it continues (the same picture, the line's end near). A piece is the strip of the
  // picture its alpha covers, where the script lays it; the line is laid a whole piece at a time, end to end from where
  // its last piece ends toward where this one's front is, each turned along the way it goes: the track has no gaps and
  // no overlaps, so the cleats' pattern runs on unbroken (pieces laid where the script lays them, every fifth of a
  // second or so, would overlap or leave gaps by the unit's speed); what is left short of a piece waits for the next
  // print.
  // ([hdprints] a unit's own tread picture is one piece of its track, laid in four parts, each the next quarter of the
  // picture, so that a bend is followed four times as closely and its pattern still runs on unbroken: its picture's top is
  // the front, so the part laid in front of the last is the quarter above it)
  // ([treadlines] a long one, as the Fatboy's, in more: parts at most 0.8 long, so that its chords on a bend stay short)
  const int parts = pic.hd ? std::clamp(static_cast<int>(std::ceil(sizeZ * (pic.last - pic.first) / 0.8f)), 4, 16) : 1;
  const float piece = std::max(sizeZ * (pic.last - pic.first) / static_cast<float>(parts), 0.02f), off = ((pic.first + pic.last) * 0.5f - 0.5f) * sizeZ;
  const float fx = std::sin(heading), fz = std::cos(heading);
  s.tread = true;
  s.bandX = pic.first;
  s.bandHalf = pic.hd ? 1.0f / static_cast<float>(parts) : pic.last;
  s.halfZ = piece * 0.5f;
  s.x = centre.x + fx * off;  // (the strip's middle)
  s.z = centre.z + fz * off;
  const float frontX = s.x + fx * piece * 0.5f, frontZ = s.z + fz * piece * 0.5f;
  std::vector<Line>& lines = lines_[id];
  const float reach = 3 * sizeZ + 1.5f;
  Line* line = nullptr;
  float best = reach * reach;
  for (Line& l : lines) {
    const float dx = frontX - l.x, dz = frontZ - l.z, d2 = dx * dx + dz * dz;
    if (l.texture.id == pic.texture.id && l.strip == strip && clock_ - l.clock < 2 && d2 < best) {
      best = d2;
      line = &l;
    }
  }
  if (!line) {
    lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const Line& l) { return clock_ - l.clock >= 2; }), lines.end());
    if (lines.size() < 8) lines.push_back({frontX, frontZ, clock_, pic.texture, 0, strip});
    stamps_.push_back(s);
    return;
  }
  line->clock = clock_;
  float dx = frontX - line->x, dz = frontZ - line->z, far = std::sqrt(dx * dx + dz * dz);
  if (debug_ && debugStamps_ < 40)
    printf("render: deep tracks: unit %u's tread: %.3f from its line's end (a piece %.3f long, heading %.2f, way %.2f)\n", id, far, piece, heading,
           std::atan2(dx, dz));
  int laid = 0;
  while (far >= piece && laid < 40) {
    const float ux = dx / far, uz = dz / far;
    if (std::fabs(ux * fx + uz * fz) < 0.6f) {  // (the tread going sideways, as a unit turns on the spot: not laid)
      line->x = frontX, line->z = frontZ;
      break;
    }
    Stamp e = s;
    e.x = line->x + ux * piece * 0.5f;
    e.z = line->z + uz * piece * 0.5f;
    e.heading = std::atan2(ux, uz);
    if (parts > 1) {  // [hdprints] (the next part of the picture)
      line->phase = (line->phase + parts - 1) % parts;
      e.bandX = static_cast<float>(line->phase) / static_cast<float>(parts);
      e.bandHalf = static_cast<float>(line->phase + 1) / static_cast<float>(parts);
    }
    stamps_.push_back(e);
    line->x += ux * piece;
    line->z += uz * piece;
    dx = frontX - line->x, dz = frontZ - line->z, far = std::sqrt(dx * dx + dz * dz);
    ++laid;
  }
  if (laid == 40) line->x = frontX, line->z = frontZ;  // (a jump: the line goes on from here)
}

// [dents] A shell's hole, listed (the newest last; the oldest let go past a most) and pressed into every level that holds
// its place. Its bowl is about a third of the scorch's size across each way from its middle (the scorch, wider, is the
// burnt earth thrown out round it); as deep as 0.3 of its bowl's width across (0.2 for a scuff), never more than a world
// unit; its lip a third as high. Turned at random by its place.
void DeepTracks::PressCrater(Vec3 at, float size) {
  if (!on || !atlas_ || !(size > 0.05f)) return;
  uint32_t h = static_cast<uint32_t>(static_cast<int32_t>(std::floor(at.x * 16))) * 73856093u ^ static_cast<uint32_t>(static_cast<int32_t>(std::floor(at.z * 16))) * 19349663u;
  h = (h ^ (h >> 13)) * 0x5bd1e995u;
  h ^= h >> 15;
  Crater c;
  c.x = at.x;
  c.z = at.z;
  c.size = std::min(size, 40.0f);
  c.heading = static_cast<float>(h & 0xffffu) / 65536.0f * 6.2831853f;
  {
    // [churn] the level it is dug from: what the listed holes have made of the ground round its middle (there and at six
    // places half its bowl out), never above the ground (a hole struck into a lip levels it) and no lower than leaves
    // its own depth above the deepest a hole may be
    const float out = 0.5f * 0.32f * c.size;
    float level = HolesAt(c.x, c.z);
    for (int k = 0; k < 6; ++k) {
      const float turn = c.heading + 1.0471976f * static_cast<float>(k);
      level += HolesAt(c.x + out * std::cos(turn), c.z + out * std::sin(turn));
    }
    c.base = std::clamp(level / 7, std::min(CraterStamp(c).trough - kDeepestHole, 0.0f), 0.0f);
  }
  if (craters_.size() >= 4096) craters_.erase(craters_.begin(), craters_.begin() + 512);
  craters_.push_back(c);
  stamps_.push_back(CraterStamp(c));
  lastPressed_ = clock_;
  if (debug_) printf("render: deep tracks: a hole %.2f across at %.2f,%.2f (turned %.4f, dug from %.3f)\n", size, at.x, at.z, c.heading, c.base);
}

DeepTracks::Stamp DeepTracks::CraterStamp(const Crater& c) const {
  Stamp s{};
  s.shape = 5;
  s.x = c.x;
  s.z = c.z;
  s.heading = c.heading;
  const float bowl = 0.32f * c.size;
  // (a scuff shallow, a hole deep; [dents] a big shell's deeper still, Chris 2026-11-08)
  const float steep = 0.2f + 0.1f * std::clamp((c.size - 0.2f) / 0.8f, 0.0f, 1.0f) + 0.06f * std::clamp((c.size - 1.0f) / 2.0f, 0.0f, 1.0f);
  const float depth = std::min(2 * bowl * steep, 1.6f);
  s.halfX = s.halfZ = bowl;
  s.trough = depth * c.kept;
  s.berm = depth * 0.33f * c.kept;
  s.base = c.base * c.kept;  // [churn]
  return s;
}

// [churn] The listed holes one over another at a place, the oldest first, each as PSCrater lays it (its shape as the
// shader's): what the field's finer levels hold there, but for what the ground's kind and the weather have taken of it
// since (the list fades as dirt does).
float DeepTracks::HolesAt(float x, float z) const {
  auto smooth = [](float from, float to, float v) {
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  };
  float height = 0;
  for (const Crater& c : craters_) {
    const float bowl = 0.32f * c.size;
    const float dx = x - c.x, dz = z - c.z;
    if (dx * dx + dz * dz > 6.4f * bowl * bowl) continue;  // (beyond the earth thrown round it: 2.15 of its bowl, and its uneven edge)
    const Stamp s = CraterStamp(c);
    const float cs = std::cos(c.heading), sn = std::sin(c.heading);
    const float px = (dx * cs - dz * sn) / bowl, pz = (dx * sn + dz * cs) / bowl;  // (in the stamp's own frame, Quad)
    const float r = std::sqrt(px * px + pz * pz), a = std::atan2(pz, px);
    const float u = r / (1 + 0.07f * std::sin(3 * a + 0.4f) + 0.05f * std::sin(5 * a + 1.9f) + 0.03f * std::sin(9 * a + 4.2f));
    const float dug = std::clamp(1 - u * u, 0.0f, 1.0f);
    const float lip = u < 1 ? smooth(0.55f, 1.0f, u)
                            : std::exp(-2.6f * (u - 1)) * (1 - smooth(1.6f, 2.15f, u)) * (1 + 0.35f * std::sin(11 * a + 2.7f) * std::clamp(u - 1, 0.0f, 1.0f));
    const float cover = u < 1 ? 1.0f : std::clamp(lip, 0.0f, 1.0f);
    height = height * (1 - cover) + cover * s.base + lip * s.berm - dug * s.trough;
  }
  return height;
}

void DeepTracks::PressCratersAgain(int level, int x0, int z0, int x1, int z1) {
  if (craters_.empty() || x1 <= x0 || z1 <= z0) return;
  const Level& l = levels_[level];
  const float inv = 1 / l.texel;
  for (const Crater& c : craters_) {
    if (c.kept < 0.02f) continue;
    const float reach = 0.32f * c.size * 2.3f * inv + 2;  // (the earth thrown round it, and a texel or two)
    const float cx = c.x * inv, cz = c.z * inv;
    if (cx + reach < static_cast<float>(x0) || cx - reach > static_cast<float>(x1) || cz + reach < static_cast<float>(z0) || cz - reach > static_cast<float>(z1)) continue;
    Stamp s = CraterStamp(c);
    s.level = level;
    s.clip[0] = static_cast<float>(x0), s.clip[1] = static_cast<float>(z0), s.clip[2] = static_cast<float>(x1), s.clip[3] = static_cast<float>(z1);
    stamps_.push_back(s);
  }
}

void DeepTracks::Emit(const Vertex c[4]) {
  for (int k : {0, 1, 2, 0, 2, 3}) vertices_.push_back(c[k]);
}

// A stamp into one level: its corners in the level's texels; a wrapping level takes it where it falls in its
// window and, where it reaches over an edge, again a window's width over (the copies write the copied edges too).
void DeepTracks::Quad(const Stamp& s, int level) {
  const Level& l = levels_[level];
  float halfX = s.halfX, halfZ = s.halfZ, trough = s.trough, berm = s.berm;
  float share = 1;  // [churn] (a hole smaller than the level's texel: how much of the texel it is)
  int shape = s.shape;
  // the room the berm needs round the shape
  float margin = shape == 0 ? 1.35f : shape == 1 ? 1.45f : (s.bandX + 2.3f * s.bandHalf);
  margin = std::max(margin, 1.05f);
  if (shape == 5) {
    // [dents] a hole: the earth thrown round it to 2.15 of its bowl; one smaller than the level's texel (the map's level:
    // most) as wide as a texel and less deep by as much, the same in all; the map's level without its lip
    margin = 2.2f;
    if (halfX < l.texel) {
      const float r = l.texel, area = (halfX * halfX) / (r * r);
      trough *= area;
      berm *= area;
      share = area;
      halfX = halfZ = r;
    }
    if (level == 2) berm = 0;
  } else if (level == 2 || (shape == 0 && 2 * std::max(halfX, halfZ) < 2 * l.texel)) {
    // too small for the level to hold its shape: a disc as wide as it, or a texel and a half, pressing as much in all
    const float r = std::max(std::max(halfX, halfZ), 0.75f * l.texel);
    const float area = (halfX * halfZ) / (r * r);
    trough *= std::min(area, 1.0f) * (shape == 0 ? 0.6f : 1.0f);
    berm = level == 2 ? 0 : berm * std::min(area, 1.0f) * 0.5f;
    halfX = halfZ = r;
    shape = 1;
    margin = 1.45f;
  }
  const float inv = 1 / l.texel;
  const float c = std::cos(s.heading), sn = std::sin(s.heading);
  const float ax = halfX * margin, az = halfZ * margin;
  // (the corners' offsets from the middle, in texels: as decals turn their footprint)
  const float cornerX[4] = {-1, 1, 1, -1}, cornerZ[4] = {-1, -1, 1, 1};
  float ox[4], oz[4];
  float reachX = 0, reachZ = 0;
  for (int k = 0; k < 4; ++k) {
    const float fx = cornerX[k] * ax, fz = cornerZ[k] * az;
    ox[k] = (fx * c + fz * sn) * inv;
    oz[k] = (-fx * sn + fz * c) * inv;
    reachX = std::max(reachX, std::fabs(ox[k]));
    reachZ = std::max(reachZ, std::fabs(oz[k]));
  }
  float mx = s.x * inv, mz = s.z * inv;  // the middle in whole texels of the world
  const float n = static_cast<float>(l.size);
  if (l.wraps) {
    // (outside the window: nothing)
    if (mx + reachX < static_cast<float>(l.originX) || mx - reachX > static_cast<float>(l.originX) + n || mz + reachZ < static_cast<float>(l.originZ) ||
        mz - reachZ > static_cast<float>(l.originZ) + n)
      return;
    mx = mx - n * std::floor(mx / n) + 1;  // (into the region, after its copied edge)
    mz = mz - n * std::floor(mz / n) + 1;
  }
  const float x0 = static_cast<float>(l.atlasX), x1 = RegionX1(level), y1 = static_cast<float>(l.wraps ? l.size + 2 : l.size);
  const float sx = 2.0f / static_cast<float>(atlasWidth_), sy = 2.0f / static_cast<float>(atlasHeight_);
  const float across = 2 * std::max(halfX, halfZ) * inv;
  const int copies = l.wraps ? 1 : 0;
  for (int a = -copies; a <= copies; ++a)
    for (int b = -copies; b <= copies; ++b) {
      const float px = mx + static_cast<float>(a) * n, pz = mz + static_cast<float>(b) * n;
      if (px + reachX < 0 || px - reachX > x1 - x0 || pz + reachZ < 0 || pz - reachZ > y1) continue;
      Vertex v[4];
      for (int k = 0; k < 4; ++k) {
        const float atlasX = x0 + px + ox[k], atlasY = pz + oz[k];
        // ([churn] a hole: its level and its share of a texel, in the two numbers a picture's stamp has its texels across
        // and its kind in: PSCrater)
        v[k] = Vertex{atlasX * sx - 1, 1 - atlasY * sy, cornerX[k], cornerZ[k], trough, berm, shape == 5 ? s.base : across,
                      shape == 5 ? share : (s.tread ? 1.0f : 0.0f) + (s.hd && shape == 0 ? 2.0f : 0.0f),
                      static_cast<float>(shape), s.bandX, s.bandHalf, margin, x0, 0, x1, y1, s.stripX0, s.stripX1,
                      s.x * inv + ox[k], s.z * inv + oz[k], s.clip[0], s.clip[1], s.clip[2], s.clip[3]};  // ([dents] where, and what it may write)
      }
      Emit(v);
      ++stamped;
    }
}

void DeepTracks::Quads(const Stamp& s) {
  if (s.level >= 0 && s.level < kLevels) return Quad(s, s.level);  // ([dents] a hole pressed again into one level)
  for (int level = 0; level < kLevels; ++level) Quad(s, level);
}

// Zero over whole texels of the world [x0, x1) x [z0, z1) of a wrapping level (where they fall in its region, and
// a window's width over).
void DeepTracks::ClearQuad(int level, int x0, int z0, int x1, int z1) {
  const Level& l = levels_[level];
  const float n = static_cast<float>(l.size);
  const float rx0 = static_cast<float>(l.atlasX), rx1 = RegionX1(level), ry1 = n + 2;
  const float sx = 2.0f / static_cast<float>(atlasWidth_), sy = 2.0f / static_cast<float>(atlasHeight_);
  const float w = static_cast<float>(x1 - x0), h = static_cast<float>(z1 - z0);
  const float bx = static_cast<float>(x0) - n * std::floor(static_cast<float>(x0) / n) + 1, bz = static_cast<float>(z0) - n * std::floor(static_cast<float>(z0) / n) + 1;
  for (int a = -1; a <= 1; ++a)
    for (int b = -1; b <= 1; ++b) {
      const float px = bx + static_cast<float>(a) * n, pz = bz + static_cast<float>(b) * n;
      if (px + w < 0 || px > n + 2 || pz + h < 0 || pz > n + 2) continue;
      const float ax0 = rx0 + px, ax1 = rx0 + px + w, az0 = pz, az1 = pz + h;
      Vertex v[4];
      const float xs[4] = {ax0, ax1, ax1, ax0}, zs[4] = {az0, az0, az1, az1};
      for (int k = 0; k < 4; ++k) v[k] = Vertex{xs[k] * sx - 1, 1 - zs[k] * sy, 0, 0, 0, 0, 0, 0, 3, 0, 0, 1, rx0, 0, rx1, ry1};
      Emit(v);
    }
}

void DeepTracks::RegionQuad(int level, float shape) {
  const Level& l = levels_[level];
  const float x0 = static_cast<float>(l.atlasX), x1 = RegionX1(level), y1 = static_cast<float>(l.wraps ? l.size + 2 : l.size);
  const float sx = 2.0f / static_cast<float>(atlasWidth_), sy = 2.0f / static_cast<float>(atlasHeight_);
  const float xs[4] = {x0, x1, x1, x0}, zs[4] = {0, 0, y1, y1};
  Vertex v[4];
  for (int k = 0; k < 4; ++k) v[k] = Vertex{xs[k] * sx - 1, 1 - zs[k] * sy, 0, 0, 0, 0, 0, 0, shape, 0, 0, 1, x0, 0, x1, y1};
  Emit(v);
}

void DeepTracks::Draw(float snowing, float raining, gfx::Texture kinds) {
  stamped = 0;
  faded = -1;
  if (!atlas_) return;
  if (!on) {  // (off: nothing pressed; what was pressed before goes on fading as it would, unseen, for when it is on again)
    if (!stamps_.empty()) levels_[0].placed = levels_[1].placed = false;  // (some still waited: the holes pressed again then)
    stamps_.clear();
  }
  vertices_.clear();
  // [dents] what is left of each hole listed, as the field's fading leaves it on dirt (PSFade: the slowest of the ground's
  // kinds but mud's) in this weather; those all but gone let go
  {
    if (cratersFaded_ < 0 || clock_ < cratersFaded_) cratersFaded_ = clock_;
    const double since = clock_ - cratersFaded_;
    if (since > 0.5) {
      cratersFaded_ = clock_;
      const float keep = static_cast<float>(std::exp(-since * (1.0 / 2400 + std::max(snowing, 0.0f) / 150.0 + std::max(raining, 0.0f) / 1500.0)));
      for (Crater& c : craters_) c.kept *= keep;
      craters_.erase(std::remove_if(craters_.begin(), craters_.end(), [](const Crater& c) { return c.kept < 0.02f; }), craters_.end());
    }
    craters = static_cast<int>(craters_.size());
  }
  // the fading: one level a frame, each when a fifth of a second (the map's level: a second) has passed since it was
  // last faded; not at all a while after nothing has pressed (all is gone by then)
  FadeConstants fade{};
  size_t fadeEnd = 0;
  {
    const int level = static_cast<int>(fadeCount_ % kLevels);
    Level& l = levels_[level];
    if (l.fadedAt < 0 || clock_ < l.fadedAt) l.fadedAt = clock_;
    const double since = clock_ - l.fadedAt;
    ++fadeCount_;
    if (since >= (level == 2 ? 1.0 : 0.2) && clock_ - lastPressed_ < 3600 && !fresh_ && (l.placed || !l.wraps)) {
      l.fadedAt = clock_;
      faded = level;
      fade.window[0] = static_cast<float>(l.originX);
      fade.window[1] = static_cast<float>(l.originZ);
      fade.window[2] = static_cast<float>(l.size);
      fade.window[3] = l.wraps ? 1.0f : 0.0f;
      fade.region[0] = static_cast<float>(l.atlasX);
      fade.region[1] = 0;
      fade.region[2] = RegionX1(level);
      fade.region[3] = static_cast<float>(l.wraps ? l.size + 2 : l.size);
      fade.rates[0] = static_cast<float>(since);
      fade.rates[1] = std::max(snowing, 0.0f) / 90.0f;  // (heavy snow fills a track in a minute and a half)
      fade.rates[2] = std::max(raining, 0.0f) / 900.0f;
      fade.rates[3] = static_cast<float>(fadeCount_ & 0xffffff);
      fade.mapInfo[0] = 1 / std::max(mapWidth_, 1.0f);
      fade.mapInfo[1] = 1 / std::max(mapHeight_, 1.0f);
      fade.mapInfo[2] = l.texel;
      fade.mapInfo[3] = kinds ? 1.0f : 0.0f;
      RegionQuad(level, 4);
      fadeEnd = vertices_.size();
    }
  }
  // what came into the windows: zero
  for (const auto& c : clears_) {
    if (c[3] <= c[1]) RegionQuad(c[0], 3);  // (the whole region)
    else ClearQuad(c[0], c[1], c[2], c[3], c[4]);
  }
  clears_.clear();
  const size_t clearEnd = vertices_.size();
  // what pressed: by picture (the shapes made in the shader first, with no picture)
  // ([churn] the holes dug into what is there first, in the order they struck: each is blended over the one before)
  const bool dug = churnedHoles && static_cast<bool>(crater_);
  std::stable_sort(stamps_.begin(), stamps_.end(), [dug](const Stamp& a, const Stamp& b) {
    const bool holeA = dug && a.shape == 5, holeB = dug && b.shape == 5;
    if (holeA != holeB) return holeA;
    return (a.shape ? 0u : a.texture.id) < (b.shape ? 0u : b.texture.id);
  });
  struct Run {
    size_t first, count;
    gfx::Texture texture;
    bool hole = false;  // [churn]
  };
  std::vector<Run> runs;
  size_t used = 0;
  for (const Stamp& s : stamps_) {
    if (vertices_.size() / 6 >= kMostQuads) break;
    const size_t before = vertices_.size();
    Quads(s);
    ++used;
    if (vertices_.size() == before) continue;
    const gfx::Texture t = s.shape ? gfx::Texture{} : s.texture;
    const bool hole = dug && s.shape == 5;  // [churn]
    if (runs.empty() || runs.back().texture.id != t.id || runs.back().hole != hole) runs.push_back({before, 0, t, hole});
    runs.back().count = vertices_.size() - runs.back().first;
  }
  debugStamps_ += static_cast<int>(used), debugQuads_ += stamped, debugFades_ += faded >= 0 ? 1 : 0;
  if (debug_ && frame_ % 60 == 0) {
    printf("render: deep tracks: frame %u: in the last 60 frames %d stamps, %d quads, %d fadings; level 0 at %d,%d, clock %.2f\n", frame_, debugStamps_,
           debugQuads_, debugFades_, levels_[0].originX, levels_[0].originZ, clock_);
    debugStamps_ = debugQuads_ = debugFades_ = 0;
  }
  stamps_.erase(stamps_.begin(), stamps_.begin() + static_cast<std::ptrdiff_t>(used));
  if (stamps_.size() > 20000) stamps_.clear();  // (a backlog never drawn: dropped)
  if (vertices_.empty() && !fresh_) return;
  gfx::PassDesc pass;
  pass.color = atlas_;
  pass.clearColor = fresh_;
  fresh_ = false;
  device_->BeginPass(pass);
  if (vertices_.empty()) return;
  device_->UpdateBuffer(buffer_, vertices_.data(), static_cast<uint32_t>(vertices_.size() * sizeof(Vertex)));
  device_->SetVertexBuffer(buffer_);
  if (fadeEnd > 0) {
    device_->SetPipeline(fade_);
    device_->SetConstants(1, &fade, sizeof fade);
    device_->SetTexture(1, kinds ? kinds : textures_->Black());
    device_->Draw(static_cast<uint32_t>(fadeEnd), 0);
    device_->SetTexture(1, {});
  }
  if (clearEnd > fadeEnd) {
    device_->SetPipeline(clear_);
    device_->Draw(static_cast<uint32_t>(clearEnd - fadeEnd), static_cast<uint32_t>(fadeEnd));
  }
  if (!runs.empty()) {
    bool hole = false;
    device_->SetPipeline(stamp_);
    for (const Run& r : runs) {
      if (r.hole != hole) device_->SetPipeline(r.hole ? crater_ : stamp_);  // [churn]
      hole = r.hole;
      device_->SetTexture(0, r.texture ? r.texture : textures_->White());
      device_->Draw(static_cast<uint32_t>(r.count), static_cast<uint32_t>(r.first));
    }
    device_->SetTexture(0, {});
  }
}

TrackFieldConstants DeepTracks::Constants() const {
  TrackFieldConstants c;
  if (!atlas_ || !on) return c;
  for (int i = 0; i < kLevels; ++i) {
    const Level& l = levels_[i];
    c.level[i][0] = static_cast<float>(l.originX);
    c.level[i][1] = static_cast<float>(l.originZ);
    c.level[i][2] = 1 / l.texel;
    c.level[i][3] = static_cast<float>(l.size);
    c.atlas[i][0] = static_cast<float>(l.atlasX + (l.wraps ? 1 : 0));
    c.atlas[i][1] = l.wraps ? 1.0f : 0.0f;
    c.atlas[i][2] = l.wraps ? 1.0f : 0.0f;
    c.atlas[i][3] = l.texel;
  }
  c.info[0] = 1.0f / static_cast<float>(atlasWidth_);
  c.info[1] = 1.0f / static_cast<float>(atlasHeight_);
  c.info[2] = churnedHoles ? 2.0f : 1.0f;  // ([churn] 2: the holes dug one into another, none deeper than kDeepestHole)
  c.info[3] = static_cast<float>(debugView_);
  return c;
}

}  // namespace render
