// [unitlook] (unit_look.h says what it does)
#include "unit_look.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace render {

UnitLook::UnitLook() {
  layers[Rust].where = Edges;
  layers[Dirt].where = Ground;
  layers[Dust].where = layers[Snow].where = Up;
}

bool UnitLook::Any() const {
  return std::any_of(layers.begin(), layers.end(), [](const Layer& l) { return l.strength > 0; });
}

std::string UnitLook::Json() const {
  std::string out;
  for (int k = 0; k < Kinds; ++k) {
    const Layer& l = layers[static_cast<size_t>(k)];
    char text[240], color[80] = "null";
    if (l.color[0] >= 0) snprintf(color, sizeof color, "[%.4g,%.4g,%.4g]", l.color[0], l.color[1], l.color[2]);
    snprintf(text, sizeof text, "%s\"%s\":{\"strength\":%.4g,\"size\":%.4g,\"where\":\"%s\",\"color\":%s}", k ? "," : "", kNames[k], l.strength, l.size, kWheres[l.where], color);
    out += text;
  }
  return "{" + out + "}";
}

UnitLookDraw::UnitLookDraw(const UnitLook& look, Vec3 low, Vec3 high) {
  // (their own colours, linear)
  static constexpr float kOwn[UnitLook::Kinds][3] = {{0.115f, 0.043f, 0.018f}, {0.012f, 0.011f, 0.010f}, {0.074f, 0.053f, 0.036f}, {0.30f, 0.245f, 0.175f}, {1, 1, 1}, {0.50f, 0.53f, 0.58f}};
  for (size_t k = 0; k < look.layers.size(); ++k) {
    const UnitLook::Layer& l = look.layers[k];
    float* r = rows + k * 8;
    for (int i = 0; i < 3; ++i) {
      const float c = std::clamp(l.color[i], 0.0f, 1.0f);
      r[i] = l.color[0] < 0 ? kOwn[k][i] : c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
    r[3] = l.strength;
    r[4] = static_cast<float>(l.where);
    r[5] = 1 / std::max(l.size, 0.01f);
  }
  const float tall = std::max(high.y - low.y, 0.05f), wide = std::max({high.x - low.x, high.z - low.z, 0.2f});
  float* r = rows + look.layers.size() * 8;
  r[0] = std::max(low.y, 0.0f);  // (a building's foundation lies in the ground)
  r[1] = 1 / tall;
  r[2] = 4 / std::sqrt(wide);  // (a tank's patches a quarter of a unit across, a factory's three times that)
  r[3] = std::min((high.y - r[0]) * 0.9f, 0.6f * std::sqrt(wide));
}

const char kUnitLookBlock[] = R"hlsl(
float LookNoise(float3 p) { return CloudNoise(p) * 0.5 + CloudNoise(p * 2.7 + 3.1) * 0.3 + CloudNoise(p * 7.3 + 8.7) * 0.2; }

// What is tried on a unit (unit_look.h), over its surface before it is lit. `p`, `n`: the place on the model at rest (world units) and
// its surface's way there; `uv`: its normal map's place; `vN`: its own normal in the world, without its relief.
void UnitLookSurface(float2 uv, float3 p, float3 n, float3 world, float3 vN, float occlusion, float teamMask, inout float3 base, inout float metallic, inout float roughness,
                     inout float3 emission, inout float3 N) {
  float4 shape = unitLook[12];
  float3 wx = ddx(world), wy = ddy(world);
  float close = saturate(1.5 - max(length(wx), length(wy)) * 25);  // (from afar a pixel spans an edge and what lies beside it)
  // how the surface bends here by its normal map, read two texels (or a pixel) to each side: above 0 an edge, below 0 a recess
  float2 size;
  normalsMap.GetDimensions(size.x, size.y);
  float2 ux = ddx(uv) * size, uy = ddy(uv) * size;
  float wide = max(2, sqrt(max(dot(ux, ux), dot(uy, uy)))), level = log2(wide) - 0.5;
  float2 d = wide / size;
  float bend = normalsMap.SampleLevel(samplerLinear, uv + float2(d.x, 0), level).a - normalsMap.SampleLevel(samplerLinear, uv - float2(d.x, 0), level).a +
               normalsMap.SampleLevel(samplerLinear, uv + float2(0, d.y), level).g - normalsMap.SampleLevel(samplerLinear, uv - float2(0, d.y), level).g;
  float edges = smoothstep(0.06, 0.45, bend) * close;
  float recesses = max(saturate((1 - occlusion) * 1.5), smoothstep(0.06, 0.45, -bend) * close);
  float up = smoothstep(0.35, 0.85, lerp(vN.y, N.y, 0.4));
  float high = (p.y - shape.x) / shape.w;  // (0 its lowest point, 1 as far up as the ground's dirt reaches)
  float lit = saturate(1 - dot(emission, float3(0.3, 0.6, 0.1)) * 6);  // (none on a lamp)
  float relief = 0;
  [unroll] for (int k = 0; k < 6; ++k) {
    float4 a = unitLook[k * 2], b = unitLook[k * 2 + 1];
    [branch] if (a.w > 0.001) {
      float3 q = p * (shape.z * b.y);
      // (rust and water run down what stands upright: their patches drawn out)
      if (k == 0 || k == 4) q.y *= lerp(0.22, 1, saturate(abs(n.y) * 1.4));
      float noise = LookNoise(q + k * 5.3), fine = CloudNoise(q * 19 + k);
      float spot = b.x < 0.5 ? 0.95 : b.x < 1.5 ? up : b.x < 2.5 ? recesses : b.x < 3.5 ? 0.3 + 0.7 * max(edges, recesses * 0.5) : saturate(1.25 * a.w + 0.2 - high) * lerp(1, 0.75, up);
      if (k == 3 && b.x > 0.5 && b.x < 1.5) spot = max(spot, recesses * 0.6);  // (dust on what faces up: in its corners too)
      // the more of it there is, the farther from its best places it lies, its edge broken up by its patches
      float d = spot + (noise - 0.5) * 1.5 + (fine - 0.5) * 0.12 - (1 - a.w) * 1.15 - 0.12;
      float soft = k == 3 || k == 4 ? 0.55 : k == 1 ? 0.4 : k == 5 ? 0.16 : 0.35;
      float cover = smoothstep(0, soft, d) * saturate(spot * 4 + a.w * a.w * (b.x < 0.5 ? 1 : 0)) * lit;
      [branch] if (cover > 0.002) {
        float keep = k == 5 ? 1 : 1 - 0.3 * teamMask;  // (the army's colour still reads)
        float shade = 0.75 + 0.5 * fine;
        if (k == 0) {
          base = lerp(base, a.rgb * lerp(0.4, 1.3, saturate(noise * 1.6 - 0.3)) * lerp(1, shade, 0.5), cover * 0.92 * keep);
          roughness = lerp(roughness, 0.88, cover);
          metallic *= 1 - 0.9 * cover;
          relief += cover * fine * 0.003;
        } else if (k == 1) {
          base = lerp(base, a.rgb * shade, cover * 0.9 * keep);
          roughness = lerp(roughness, 0.92, cover);
          metallic *= 1 - 0.7 * cover;
        } else if (k == 2) {
          base = lerp(base, a.rgb * lerp(1, shade, 0.6) * lerp(0.7, 1.3, noise), cover * 0.95 * keep);
          roughness = lerp(roughness, 0.93, cover);
          metallic *= 1 - cover;
          relief += cover * (1 + 0.35 * fine + noise) * 0.005;
        } else if (k == 3) {
          base = lerp(base, a.rgb * lerp(0.9, 1.1, fine), cover * 0.7 * keep);
          roughness = lerp(roughness, 0.92, cover * 0.9);
          metallic *= 1 - 0.8 * cover;
        } else if (k == 4) {
          base *= lerp(1, 0.5, cover * (1 - metallic * 0.6)) * lerp(1, a.rgb, cover * 0.8);
          roughness = lerp(roughness, 0.07, cover);
        } else {
          base = lerp(base, a.rgb * lerp(0.94, 1.03, fine), cover);
          roughness = lerp(roughness, SNOW_ROUGH, cover);
          metallic *= 1 - cover;
          emission *= 1 - cover;
          N = normalize(lerp(N, vN, cover * 0.75));  // (it fills what lies under it)
          relief += cover * (0.8 + 0.4 * noise) * 0.035;
        }
      }
    }
  }
  // what lies thick tilts the surface at its edges
  relief *= close / shape.z * 4;
  float hx = ddx(relief), hy = ddy(relief);
  float3 r1 = cross(wy, N), r2 = cross(N, wx);
  float det = dot(wx, r1);
  float3 bent = abs(det) * N - (det < 0 ? -1 : 1) * (hx * r1 + hy * r2);
  if (dot(bent, bent) > 1e-14) N = normalize(lerp(N, normalize(bent), 0.8));
}
)hlsl";

}  // namespace render
