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
  return !parts.empty() || std::any_of(layers.begin(), layers.end(), [](const Layer& l) { return l.strength > 0; });
}

std::string UnitLook::PartsJson() const {
  std::string out;
  for (const auto& [name, p] : parts) {
    char text[320], color[80] = "null";
    if (p.color[0] >= 0) snprintf(color, sizeof color, "[%.4g,%.4g,%.4g]", p.color[0], p.color[1], p.color[2]);
    snprintf(text, sizeof text, "\",\"size\":%.4g,\"strength\":%.4g,\"color\":%s,\"roughness\":%.4g,\"metal\":%.4g,\"relief\":%.4g,\"wear\":%.4g,\"dirt\":%.4g}", p.size, p.strength, color, p.roughness, p.metal,
             p.relief, p.wear, p.dirt);
    out += (out.empty() ? "\"" : ",\"") + name + "\":{\"material\":\"" + (p.material.empty() ? "own" : p.material) + text;
  }
  return "{" + out + "}";
}

namespace {
float Linear(float c) {
  c = std::clamp(c, 0.0f, 1.0f);
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// What a part takes of what is set for the whole unit: painted markings keep their paint (they wear and get dirty), unless they are set themselves.
UnitLook::Part OfWhole(UnitLook::Part whole, const std::string& name) {
  if (name == "Markings") whole.material.clear(), whole.color[0] = -1, whole.metal = 0;
  return whole;
}
}  // namespace

std::string Recipe(const std::string& id, const UnitLook& look, const std::vector<UnitPart>& there, const std::vector<UnitMaterial>& materials) {
  std::string parts, layers;
  auto add = [&](const std::string& name, const UnitLook::Part& p) {
    if (name == "Lamps" || name == "Glass") return;
    const bool army = name == "Army colour";
    float size = 1;
    for (const UnitMaterial& m : materials)
      if (m.name == p.material) size = m.size;
    char text[400], paint[160] = "";
    if (!army) {
      float t[3] = {1, 1, 1};
      for (int i = 0; i < 3 && p.color[0] >= 0; ++i) t[i] = Linear(p.color[i]);
      snprintf(paint, sizeof paint, "\"tint\": [%.4g, %.4g, %.4g], \"strength\": %.4g, ", t[0], t[1], t[2], p.strength);
    }
    snprintf(text, sizeof text, "\"repeat\": %.4g, %s\"roughness\": %.4g, \"metal\": %.4g, \"relief\": %.4g, \"edge_wear\": %.4g, \"recess_dirt\": %.4g}", size * p.size, paint, p.roughness,
             army ? 0.0f : p.metal, p.relief, p.wear, p.dirt);
    parts += (parts.empty() ? "\n  \"" : ",\n  \"") + name + "\": {\"material\": " + (p.material.empty() ? "null" : "\"" + p.material + "\"") + ", " + text;
  };
  // (what is set for the whole unit: for each part without values of its own)
  const auto whole = look.parts.find(UnitLook::kWhole);
  for (const UnitPart& part : there) {
    const auto own = look.parts.find(part.name);
    if (own != look.parts.end()) add(part.name, own->second);
    else if (whole != look.parts.end()) add(part.name, OfWhole(whole->second, part.name));
  }
  if (there.empty() && whole != look.parts.end()) add(whole->first, whole->second);
  for (size_t k = 0; k < look.layers.size(); ++k) {
    const UnitLook::Layer& l = look.layers[k];
    if (l.strength <= 0) continue;
    char text[240], color[96] = "";
    if (l.color[0] >= 0) snprintf(color, sizeof color, ", \"tint\": [%.4g, %.4g, %.4g]", Linear(l.color[0]), Linear(l.color[1]), Linear(l.color[2]));
    snprintf(text, sizeof text, "%s\n  {\"layer\": \"%s\", \"strength\": %.4g, \"size\": %.4g, \"where\": \"%s\"%s}", layers.empty() ? "" : ",", UnitLook::kNames[k], l.strength, l.size, UnitLook::kWheres[l.where], color);
    layers += text;
  }
  return "{\n \"unit\": \"" + id + "\", \"kind\": \"look\", \"version\": 1,\n \"parts\": {" + parts + "\n },\n \"layers\": [" + layers + "\n ]\n}\n";
}

void UnitLookDraw::SetParts(const UnitLook& look, const std::vector<UnitPart>& there, const std::vector<UnitMaterial>& slices) {
  const auto whole = look.parts.find(UnitLook::kWhole);
  for (int id = 0; id < kParts; ++id) {
    const UnitPart* part = nullptr;
    for (const UnitPart& p : there)
      if (p.id == id) part = &p;
    const auto own = part ? look.parts.find(part->name) : look.parts.end();
    UnitLook::Part p = own != look.parts.end() ? own->second : whole != look.parts.end() ? OfWhole(whole->second, part ? part->name : "") : UnitLook::Part();
    float* r = rows + (kPartsAt + id * 3) * 4;
    const bool lamps = part && (part->name == "Lamps" || part->name == "Glass"), army = part && part->name == "Army colour";
    if (lamps) p = UnitLook::Part();
    if (army) p.color[0] = -1, p.metal = 0;  // (the army's colour stays what it is: shine, relief and wear only)
    for (int i = 0; i < 3; ++i) r[i] = p.color[0] < 0 ? 1.0f : Linear(p.color[i]);
    r[3] = p.strength;
    r[4] = -1;
    for (size_t s = 0; s < slices.size(); ++s)
      if (slices[s].name == p.material) {
        r[4] = static_cast<float>(s);
        r[5] = 1 / std::max(slices[s].size * p.size, 0.01f);
      }
    r[6] = p.roughness;
    r[7] = p.metal;
    r[8] = army ? -p.relief - 0.001f : p.relief;  // (below 0: the material's colour is not laid)
    r[9] = p.wear;
    r[10] = p.dirt;
    r[11] = part ? 0.2126f * Linear(part->color[0]) + 0.7152f * Linear(part->color[1]) + 0.0722f * Linear(part->color[2]) : 0;
  }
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
Texture2D<float> unitPartMap : register(t17);
Texture2D unitWearMap : register(t18);
Texture2DArray unitAlbedo : register(t19);
Texture2DArray unitNormal : register(t20);
Texture2DArray unitArh : register(t21);
float LookNoise(float3 p) { return CloudNoise(p) * 0.5 + CloudNoise(p * 2.7 + 3.1) * 0.3 + CloudNoise(p * 7.3 + 8.7) * 0.2; }

// What is tried on a unit (unit_look.h), over its surface before it is lit. `p`, `n`: the place on the model at rest (world units) and
// its surface's way there; `uv`: its normal map's place, `paint` its other textures'; `vN`: its own normal in the world, without its relief.
void UnitLookSurface(float2 uv, float2 paint, float3 p, float3 n, float3 world, float3 vN, float occlusion, float teamMask, inout float3 base, inout float metallic, inout float roughness,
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
  uint2 across;
  unitPartMap.GetDimensions(across.x, across.y);
  float3 worn = unitWearMap.Sample(samplerAniso, paint).rgb;
  // (the bake marks a box's edges with 0.3, its recesses nearly black and white, whole shaded sides among them: a part of that only)
  if (across.x > 1) edges = max(edges * 0.7, smoothstep(0.12, 0.32, worn.r)), recesses = max(recesses, worn.g * 0.45);
  float2 paintSlope = 0;  // (the materials' relief: how its height changes a pixel to the right and down)
  // [unitmaterials] the part's material, its paint's own light and dark kept in it
  {
    uint part = across.x > 1 ? (uint)(unitPartMap.Load(int3(frac(paint) * across, 0)) * 255 + 0.5) : 0;
    if (part > 15) part = 0;
    float4 a = unitLook[13 + part * 3], b = unitLook[14 + part * 3], c = unitLook[15 + part * 3];
    bool army = c.x < 0;
    float light = dot(base, float3(0.2126, 0.7152, 0.0722));
    float own = c.w > 0.001 ? clamp(pow(max(light, 1e-4) / c.w, 0.7), 0.15, 2.2) : clamp(0.55 + light * 2.5, 0.15, 1.6);
    float still = saturate(1 - dot(emission, float3(0.3, 0.6, 0.1)) * 6);
    float3 dpx = ddx(p), dpy = ddy(p);
    float3 w = pow(abs(n), 6);
    w /= w.x + w.y + w.z;
    [branch] if (b.x >= 0) {
      float3 colour = 0;
      float4 arh = 0;
      [unroll] for (int k = 0; k < 3; ++k) {
        // (v runs down what stands upright)
        float2 at = k == 0 ? float2(p.z, -p.y) : k == 1 ? p.xz : float2(p.x, -p.y);
        float2 atx = k == 0 ? float2(dpx.z, -dpx.y) : k == 1 ? dpx.xz : float2(dpx.x, -dpx.y);
        float2 aty = k == 0 ? float2(dpy.z, -dpy.y) : k == 1 ? dpy.xz : float2(dpy.x, -dpy.y);
        [branch] if (w[k] > 0.01) {
          float3 place = float3(at * b.y, b.x);
          colour += w[k] * ToLinear(unitAlbedo.SampleGrad(samplerAniso, place, atx * b.y, aty * b.y).rgb);
          arh += w[k] * unitArh.SampleGrad(samplerAniso, place, atx * b.y, aty * b.y);
          float2 t = unitNormal.SampleGrad(samplerAniso, place, atx * b.y, aty * b.y).rg * 2 - 1;
          t = float2(t.x, -t.y) / sqrt(max(1 - dot(t, t), 0.05));
          paintSlope -= w[k] * float2(dot(t, atx), dot(t, aty));
        }
      }
      float strength = a.w * still;
      if (!army) {
        base = lerp(base, colour * a.rgb * own, strength);
        metallic = lerp(metallic, arh.a, strength);
      }
      roughness = lerp(roughness, arh.g, strength);
      base *= lerp(1, arh.r, strength * 0.6);
      paintSlope *= abs(c.x) * strength;
    } else if (!army) {
      base *= lerp(1, a.rgb, a.w * still);
    }
    metallic = saturate(metallic + b.w * still);
    roughness = clamp(roughness + b.z * still, 0.04, 1);
    float rubbed = CloudNoise(p * shape.z * 9) * 0.6 + CloudNoise(p * shape.z * 31) * 0.4;
    float bare = smoothstep(0, 0.25, edges * (0.2 + rubbed * 1.6) - 1.1 + c.y) * saturate(c.y * 8) * still;
    base = lerp(base, float3(0.36, 0.355, 0.345), bare);
    metallic = lerp(metallic, 0.95, bare);
    roughness = lerp(roughness, 0.42, bare);
    float filth = saturate(recesses * (0.6 + 0.8 * rubbed) * c.z * 1.3) * still;
    base = lerp(base, float3(0.1, 0.076, 0.05) * (0.6 + 0.8 * rubbed), filth * 0.9);
    metallic *= 1 - 0.8 * filth;
    roughness = lerp(roughness, 0.9, filth);
  }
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
  float hx = ddx(relief) + paintSlope.x, hy = ddy(relief) + paintSlope.y;
  float3 r1 = cross(wy, N), r2 = cross(N, wx);
  float det = dot(wx, r1);
  float3 bent = abs(det) * N - (det < 0 ? -1 : 1) * (hx * r1 + hy * r2);
  if (dot(bent, bent) > 1e-14) N = normalize(lerp(N, normalize(bent), 0.8));
}
)hlsl";

}  // namespace render
