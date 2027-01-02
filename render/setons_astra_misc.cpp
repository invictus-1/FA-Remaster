// [setonsastra] (setons_astra_misc.h) A private study of SETONS_R: its ground cover, leaf and sea edits, kept here as she
// wrote them (her numbers) and put into the shaders' sources at text anchors only in Astra's SETONS_R (World::astraMap), so that elsewhere every
// source is the same text as before (the shader cache and the shipped compiled shaders stay valid).
#include "setons_astra_misc.h"

#include <cctype>
#include <cstdio>
#include <vector>

#include "cinematic.h"

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// ---- the ground cover (grass.cpp): kCoverShared's MeadowColour, the blades' VS (kShader), the plants' VS (kPlantShader)

// (MeadowColour) seed patches
const char kSeedPatch[] = R"hlsl(
  // [setonsastra] seed patches
  float seedPatch=smoothstep(.31,.73,CloudNoise(float3(xz*float2(.16,.28),5.13)));
  return c * (1.01+.42*pale)*lerp(float3(.92,1.01,.94),float3(1.11,1.04,.87),seedPatch);
)hlsl";
// (the blades) dunes and the turf's edge: fewer blades on the low sand above the water
const char kBladeDunes[] = R"hlsl(
  // [setonsastra] dunes and the turf's edge
  float duneEdge=smoothstep(.43,1.40,ground-mapInfo.w);
  float dunes=(1-smoothstep(2.2,6.5,ground-mapInfo.w))*(1-smoothstep(.12,.62,c.a))*(1-smoothstep(-.01,.033,c.g-c.r));
  float turfEdge=saturate(max(duneEdge,smoothstep(.14,.62,c.a)));
  if (chance > grassy * thin * gathered * turfEdge*(1-.85*dunes)) return o;
)hlsl";
// (the blades) outcrop thinning: fewer, shorter, narrower, duller blades on steep bare banks
const char kBladeOutcrop[] = R"hlsl(
  // [setonsastra] outcrop thinning
  float2 bankN=groundNormals.SampleLevel(samplerLinearClamp,xz/mapInfo.xy,0).ag*2-1;
  float outcrop=smoothstep(.14,.46,length(bankN))*(1-smoothstep(.008,.068,c.g-c.r))*(1-dunes);
  if(chance>.96-.89*outcrop && outcrop>.05) return o;
  height*=(1-.36*dunes)*(1-.39*outcrop); float turn = GrassRand(GrassHash(hb + 4)) * 6.2832;
)hlsl";
// (the blades) patchy dry blades, duller on outcrops
const char kBladeDry[] = R"hlsl(
  base*=lerp(float3(1,1,1),float3(.56,.62,.51),outcrop);  // [setonsastra] (outcrops; patchy dry blades)
  float dry = GrassRand(GrassHash(hb + 7)) < (.05+.18*smoothstep(.29,.72,CloudNoise(float3(xz*.29,5.13)))) ? 1 : 0;
)hlsl";
// (the plants) dunes: few stalks and tufts on the low sand, the tufts shorter
const char kPlantDunes[] = R"hlsl(
  // [setonsastra] dunes
  float4 shoreRGB=cover.SampleLevel(samplerLinearClamp,xz/mapInfo.xy,0);
  float dune=(1-smoothstep(.12,.62,shoreRGB.a))*(1-smoothstep(2.2,6.5,ground-mapInfo.w))*(1-smoothstep(-.01,.033,shoreRGB.g-shoreRGB.r));
  if(group==4 && PlantRand(PlantHash(h+812))<.985*dune) return o;
  if(tuft && PlantRand(PlantHash(h+823))<.81*dune) return o;
  if(tuft) height*=1-.32*dune;
  height *= grown * (1 - 0.5 * bare);
)hlsl";

// ---- the models (mesh_renderer.cpp, Shade): the trees' leaves

// leaf tint near the camera
const char kLeafTint[] = R"hlsl(
    // [setonsastra] leaf tint near the camera
    [branch] if(kind2.y>0.5){
      float leafClose=1-smoothstep(25,105,distance(cameraPosition,i.world));
      float pigment=saturate((base.g-base.b)*12)*saturate(base.g*26);
      float sunTips=CloudNoise(float3(i.world.xz*4.8,i.world.y*5.4));
      float leafPatch=CloudNoise(i.world*1.85);
      float leafWeight=leafClose*pigment;
      float3 lush=lerp(float3(.78,.94,.89),float3(1.15,1.22,1.03),leafPatch);
      base*=lerp(float3(1,1,1),lush*(.81+.48*sunTips),leafWeight);
      base+=float3(.004,.009,.003)*leafWeight;
      roughness=lerp(roughness,max(.68,roughness),leafWeight);
    }
)hlsl";
// leaf glare roll-off
const char kLeafGlare[] = R"hlsl(
    // [setonsastra] Roll off only the glare on green and dry leaf tips, retaining hue and dark stems.
    [branch] if(kind2.y>.5){
      float living = smoothstep(.012,.080,base.g-base.b) * smoothstep(-.09,.015,base.g-base.r);
      float power = dot(lit,float3(.23,.69,.08));
      float excess=max(0,power-.24);
      float rolled=.24+excess/(1+2.2*excess);
      lit*=lerp(1.0,min(1.0,rolled/max(power,.0001)),living);
    }
)hlsl";

// ---- the sea (water.cpp, the modern look's PS)

// surf tilt limited at grazing angles
const char kSurfTilt[] = R"hlsl(
  // [setonsastra] Limit the slope added by the breaking wave at grazing angles.
  // Small ripples keep their original slope. Fade out the limit overhead.
  float churn = smoothstep(0.012,0.16,length(surf.tilt));
  float shoreLimit = 1.0 - smoothstep(0.45, 0.85, saturate(-toPixel.y));
  surf.tilt *= rsqrt(1.0 + (196.0 * shoreLimit) * dot(surf.tilt, surf.tilt));
)hlsl";
// low-sun mirror cut
const char kMirrorCut[] = R"hlsl(
  // [setonsastra] low-sun mirror and glint cut
  float lowSunCut=0.44*(1-smoothstep(.08,.35,abs(sunDirection.y)))*smoothstep(.01,.08,sunDirection.y);
  mirror*=1-lowSunCut*.65*smoothstep(.65,3.0,max(mirror.r,max(mirror.g,mirror.b)));
)hlsl";
// (left out: her "fresnel *= 1 - .77 * churn * shoreLimit". Our surf has since drawn its swells' crests far out from the
// shore, so the cut laid a hard dark line along one on the open sea at both outlets; renderer, 12-16)

struct Edit {
  const char* anchor;
  std::string what;
  bool replace;
};

std::string Body(const char* block) { return std::string(block + 1); }  // (without the raw string's first newline)

}  // namespace

bool ApplySetonsAstraMisc(std::string* source, AstraMiscPart part, bool on) {
  if (!on) return true;
  std::vector<Edit> edits;
  // (MeadowColour, in kCoverShared: both the blades' and the plants' text)
  if (part == AstraMiscPart::kBlades || part == AstraMiscPart::kPlants)
    edits.push_back({"  return c * (0.95 + 0.4 * pale);\n", Body(kSeedPatch), true});
  if (part == AstraMiscPart::kBlades) {
    // tuft, height and lean
    edits.push_back({"  float gathered = 0.3 + 1.4 * smoothstep(0.25, 0.75, CloudNoise(float3(xz * 0.7, 1.7)));",
                     "  float gathered = 0.19 + 1.68 * smoothstep(0.25, 0.75, CloudNoise(float3(xz * 0.7, 1.7)));  // [setonsastra]", true});
    edits.push_back({"  if (chance > grassy * thin * gathered) return o;\n", Body(kBladeDunes), true});
    edits.push_back({"  float height = blades.x * (0.7 + 0.3 * GrassRand(GrassHash(hb + 3)))",
                     "  float height = blades.x * (0.73 + 0.45 * GrassRand(GrassHash(hb + 3)))", true});
    edits.push_back({"  float turn = GrassRand(GrassHash(hb + 4)) * 6.2832;\n", Body(kBladeOutcrop), true});
    edits.push_back({"  float lean = 0.12 + 0.22 * GrassRand(GrassHash(hb + 5));",
                     "  float lean = 0.18 + 0.39 * GrassRand(GrassHash(hb + 5));  // [setonsastra]", true});
    // width taper (and the dunes', the outcrops')
    edits.push_back({"  float wide = max(blades.y, mapInfo.z * far * 0.8) * kWide[at.x];",
                     "  float wide = max(blades.y, mapInfo.z * far * 0.8) * kWide[at.x]*(1-.72*dunes)*lerp(.69,1,smoothstep(7,28,far))*(1-.38*outcrop)*(1-.22*v);  // [setonsastra]",
                     true});
    edits.push_back({"  float dry = GrassRand(GrassHash(hb + 7)) < 0.14 ? 1 : 0;\n", Body(kBladeDry), true});
  }
  if (part == AstraMiscPart::kPlants) {
    edits.push_back({"  height *= grown * (1 - 0.5 * bare);  // [cover]\n", Body(kPlantDunes), true});
    edits.push_back({"shown.z * length(root - cameraPosition) * 0.8) * kTuftWide[at.x];",
                     "shown.z * length(root - cameraPosition) * 0.8) * kTuftWide[at.x]*(1-.72*dune);  // [setonsastra]", true});
    edits.push_back({"    colour *= (0.85 + 0.3 * PlantRand(PlantHash(hb + 6))) * lerp(0.8, 1.35, v);",
                     "    colour *= 1-.24*dune; /* [setonsastra] */ colour *= (0.85 + 0.3 * PlantRand(PlantHash(hb + 6))) * lerp(0.8, 1.35, v);", true});
  }
  if (part == AstraMiscPart::kModels) {
    edits.push_back({"    // leaves: some of the light that falls on their far side comes through (World::leafLight: deeper in colour and\n",
                     Body(kLeafTint), false});
    edits.push_back({"    return float4(lit * built, kind.y > 0.5 ? albedo.a : cover);\n", Body(kLeafGlare), false});
  }
  if (part == AstraMiscPart::kWater) {
    // (the surf's tilt and its churn: inside the source's own #if SURF, as hers)
    edits.push_back({"  N = normalize(N + float3(surf.tilt.x, 0, surf.tilt.y) * lerp(0.4, 1.0, saturate(-toPixel.y * 2.5)));\n", Body(kSurfTilt), false});
    edits.push_back({"  color = lerp(color, mirror, fresnel * (1 - foam));\n", Body(kMirrorCut), false});
    edits.push_back({"  // the sun's (or the moon's) glint ([shore] with World::waterDetail:",
                     "  sunLight *= 1-lowSunCut; // [setonsastra] the sun's (or the moon's) glint ([shore] with World::waterDetail:", true});
  }
  // (all edits to a copy, each anchor there once; the source replaced only if all of them took)
  std::string s = *source;
  for (const Edit& e : edits) {
    const size_t at = s.find(e.anchor);
    if (at == std::string::npos || s.find(e.anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: Astra's SETONS_R: misc: a shader's source is not as expected (part %d, at \"%.48s\"): left as it is\n",
              static_cast<int>(part), e.anchor);
      return false;
    }
    if (e.replace) s.erase(at, std::char_traits<char>::length(e.anchor));
    s.insert(at, e.what);
  }
  *source = s;
  return true;
}

namespace astra_misc {
bool IsSetonsR(const std::string& mapPath) {
  std::string low = mapPath;
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return low == "/maps/setons_r/setons_r.scmap" || low == "/maps/setons_r_old/setons_r_old.scmap";  // [setonsold]
}

bool IsSetonsProp(const std::string& blueprint) {
  std::string low = blueprint.substr(0, 24);
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return low.starts_with("/maps/setons_r/") || low.starts_with("/maps/setons_r_old/");
}
}  // namespace astra_misc

}  // namespace render
