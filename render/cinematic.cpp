// [cinematic] [densebranch] Astra's Takumi lighting and her Cybran shield pattern, as options (cinematic.h). Her HLSL is kept
// here and put into a shader's source only when its option is on, so that with them off every source is the same text as
// before (the shader cache and the shipped compiled shaders stay valid). Copied as she wrote it (Chris, 12-15: "yes copy
// its fine"): v112 black.hlsl, v107 lobe.hlsl (LAND107) and Film101, v113 sea.hlsl, v118 reach.hlsl, v121 mountain.hlsl,
// pass74's Lane65 / Trace65 / CybranPattern and its glow.
#include "cinematic.h"

#include <cstdio>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// (inside ModernLight, after the sky's light and before the rain: the ground's branch with LAND107, the units' without)
const char kLight[] = R"hlsl(
#ifdef LAND107
// Inside ModernLight, after indirect illumination and before air.
// Uses this material's existing directional reflection, Fresnel and cloud shadow.
[branch] if (amount107>0 && skyZenith.w>.5 && inspect.x<.5 && occlusion>.32) {
  float oc107=smoothstep(.32,.85,occlusion)*amount107;
  float nv107=saturate(nDotV),lit107=saturate(nDotL*shadow);
  float graze107=1-nv107;
  float edge107=graze107*graze107;
  float up107=.64+.36*N.y;
  float3 sky107=min(skyZenith.rgb,float3(.31,.4,.64));
  float3 shade107=sky107*float3(.60,.78,1)*(1-lit107)*up107;
  float3 ambient107=(albedo+.008)*shade107;
  color+=oc107*ambient107*.32;
}
#else
// No ambient lift on the paint. Broaden only the grazing and sky reflection.
[branch] if(amount107>0 && skyZenith.w>.5 && inspect.x<.5 && occlusion>.32){
  float open112=smoothstep(.32,.88,occlusion);
  float nv112=saturate(nDotV);
  float grazing112=1-nv112;
  float sq112=grazing112*grazing112;
  float3 fresnel112=f0+(max(1-roughness,f0)-f0)*(sq112*sq112*grazing112);
  float rough112=1-.78*roughness;
  float width112=.056+.175*roughness;
  float skyDist112=(R.y-.115)/width112;
  float horizon112=rcp(1+skyDist112*skyDist112);
  float side112=smoothstep(.28,.92,grazing112);
  float face112=smoothstep(.05,.49,N.y+.28);
  float sunWidth112=.05+.16*roughness;
  float ds112=max(0,1-dot(R,L))/(sunWidth112*sunWidth112);
  float glint112=rcp(1+ds112*(1+.34*ds112));
  float3 sky112=skyHorizon.rgb*horizon112*(.14+.86*side112);
  float3 edge112=min(skyZenith.rgb,float3(.35,.42,.58))*(.075*side112*sq112*face112);
  float3 key112=sunRadiance*(shadow*nDotL*glint112*.73);
  float3 trim112=rough112*(edge112+fresnel112*modern.w*(sky112+key112));
  // A bound on the extra energy relative to the unmodified, pre-fog light.
  float y112=dot(max(0,color),float3(.2126,.7152,.0722));
  float tight112=max(horizon112*side112,glint112*nDotL*shadow);
  float budget112=(.024+.54*tight112+.21*side112*sq112)*y112;
  float max112=max(max(trim112.r,trim112.g),trim112.b);
  color+=trim112*(open112*saturate(budget112/max(.00001,max112)));
}
#endif
)hlsl";
const char kFilm[] = R"hlsl(
float3 Film101(float3 x,float enabled) {
  x=max(x,0);
  float3 film=saturate((x*(2.51*x+.03))/(x*(2.43*x+.59)+.14));
  float top=max(x.r,max(x.g,x.b));
  if(enabled<.5 || top<=1.1) return film;
  float3 ratio=x/top;
  float shoulder=.995-(.995-((1.1*(2.51*1.1+.03))/(1.1*(2.43*1.1+.59)+.14)))/(1+1.04*(top-1.1));
  float peak=max(film.r,max(film.g,film.b));
  return lerp(film/peak,ratio,.58*smoothstep(1.1,4.0,top))*shoulder;
}
)hlsl";
const char kSea[] = R"hlsl(
#if defined(SEA113) && !WINTER  // [cinematic] (cinematic.h: Astra's Takumi lighting, 12-15; only with --cinematic)
  // Compress the bright sky component before scene reflections. No new texture reads.
  if(skyZenith.w>.5){
    float y113=dot(mirror,float3(.2126,.7152,.0722))*modern.z;
    float high113=saturate((y113-.15)*.84);
    float side113=saturate(1-R.y*2.2);
    float clear113=saturate(through*.40);
    float wave113=saturate(.50+.95*(R.y+toPixel.y));
    float cut113=(.24+.50*high113)*(.50+.50*side113)*(.72+.28*wave113);
    mirror*=1-cut113*float3(1,.79,.63)*clear113;
  }
#endif
#if defined(REACH118) && !WINTER && !OCEAN
  float3 farSky118 = mirror;
#endif
)hlsl";
const char kReach[] = R"hlsl(
#if defined(REACH118) && !WINTER && !OCEAN  // [cinematic] (cinematic.h: Astra's Takumi lighting, 12-15; only with --cinematic): v118 reach.hlsl, v121 mountain.hlsl
  float far118 = smoothstep(52.,168.,distance);
  float angle118 = 1.-smoothstep(.014,.087,abs(toPixel.y));
  float share118 = .91*far118*angle118;
  mirror=lerp(mirror,farSky118*float3(.56,.62,.68),share118);
  #if defined(MOUNTAIN121) && RAYS
  // Supplement the missing distant ridge using only far, above-water scene color.
  // Project from the water along the near-flat reflection with a small wave perturbation.
  float weight121=smoothstep(21.,58.,distance)*(1.-smoothstep(.08,.165,abs(toPixel.y)));
  [branch] if (weight121>0 && rayEffects.x>.5) {
    float3 ray121=lerp(reflect(toPixel,float3(0,1,0)),R,.095);
    float4 c121=mul(viewProj,float4(i.world+ray121*640.,1));
    float2 uv121=c121.xy/max(c121.w,.01)*float2(.5,-.5)+.5;
    float2 edge121=min(uv121,1.-uv121);
    float fade121=saturate(min(edge121.x,edge121.y)*14.);
    int2 pt121=int2(min(saturate(uv121)*viewport.xy,viewport.xy-1));
    float d121=SCENE_DEPTH(pt121,0);
    float3 hit121=WorldAt(float2(pt121)+.5,d121);
    float z121=cameraBack.w/max(d121,1e-7);
    float remote121=smoothstep(140.,320.,z121-distance)*smoothstep(.4,5.,hit121.y-i.world.y);
    float3 color121=behind.SampleLevel(samplerLinearClamp,uv121,0).rgb;
    float share121=MOUNTAIN121*weight121*fade121*remote121;
    if(d121>0 && c121.w>0)mirror+=min(color121-mirror,0.)*share121;
  }
  #endif
#endif
)hlsl";
const char kDense[] = R"hlsl(
// Joined signal paths. Each square exits through all four edge midpoints.
float Lane65(float d,float w,float px){
  return saturate((w+.5*px-abs(d))/px)*min(1.,2*w/px);
}
float Trace65(float2 uv,float seed,float2 px,out float node){
  float2 cell=floor(uv), f=frac(uv)-.5;
  float3 key=PatternHash3(float3(cell,seed));
  f.x*=key.x>.5?1:-1;
  // Corners carry one bevel at 45 degrees. A neighbouring tile always joins.
  float2 q=f*(f.x+f.y<0?-1:1);
  float d=min(min(q.x,q.y),.707107*(q.x+q.y-.235));
  float aa=max(.001,lerp(px.x,px.y,smoothstep(-.09,.09,q.x-q.y)));
  float spine=Lane65(d,.0165,aa);
  float flank=Lane65(abs(d)-.059,.0068,aa);
  float2 v=q-float2(.1175,.1175);
  float cut=max(max(abs(v.x),abs(v.y)),(abs(v.x)+abs(v.y))*.715);
  float pad=Lane65(cut-.078,.011,aa);
  float core=Lane65(cut,.029,aa);
  float enabled=step(.52,key.y);
  node=enabled*max(pad,core);
  float keep=lerp(1,smoothstep(.069,.094,cut),enabled);
  float fine=1-smoothstep(.028,.065,aa);
  // Secondary bus follows a parallel track, then folds into a small octagonal via.
  float side=(key.z>.5 ? -1.0:1.0);
  float2 w=float2(q.x+q.y-.235,q.x-q.y)*.70710678;
  w.y*=side;
  float via=max(max(abs(w.x-.245),abs(w.y-.085)),.71*(abs(w.x-.245)+abs(w.y-.085)));
  float branch=Lane65(w.y-clamp(w.x-.101,0.,.085),.012,aa)*
        smoothstep(.012,.035,w.x)*(1.-smoothstep(.225,.247,w.x));
  float spur=max(branch,Lane65(via-.041,.011,aa));
  float dual=Lane65(w.y-clamp(w.x-.101,0.,.085)+.043,.008,aa)*
        smoothstep(.032,.054,w.x)*(1.-smoothstep(.17,.202,w.x));
  spur=max(spur,dual*fine)*step(.22,key.z)*(1-smoothstep(.06,.13,aa));
  node=max(node,spur*.86);
  float pulse=.81+.13*cos(7*time+6.28*key.z);
  return max(node,keep*max(spine*pulse,flank*fine*.60))*(1-smoothstep(.14,.32,aa));
}
float CybranPattern(float3 n,float radius,out float crackle){
  if(info.x<.5){crackle=1;return 0;}
  float3 coord=n*max(4.,radius/.86);
  float3 px=max(fwidth(coord),.001);
  float3 w=n*n;
  w*=w; w*=w; w*=w;
  w/=max(dot(w,1.0),.00001);
  float3 node,s;
  s.x=Trace65(coord.yz,17.3,px.yz,node.x);
  s.y=Trace65(coord.xz,34.6,px.xz,node.y);
  s.z=Trace65(coord.xy,51.9,px.xy,node.z);
  crackle=.96+.54*dot(w,node);
  return dot(w,s);
}
)hlsl";
const char kGlow[] = R"hlsl(
  glow += tint * (hitLines * ((h * 3.2 * frameInfo.w + flare * 3.5) * crackle * on + (faction==2 ? 0.0 : 0.05 * rim * night)) + glyph * 1.6 * tint) * (tint * 0.5 + 0.5);
  if(faction==2){
    float wave=saturate(h+flare);
    float facing=1-smoothstep(-.05,.025,-dot(m,v));
    float cool=hitLines*(.96*wave)*facing;
    glow+=float3(.31,.44,1.0)*cool+float3(.68,.43,.82)*hitLines*wave*max(0,crackle-.96);
  }
)hlsl";

// `what` put before the one `anchor` in `s` (replacing it when `replace`); false, and `s` left alone, if it is not there once.
bool Put(std::string* s, const char* anchor, const std::string& what, bool replace = false) {
  const size_t at = s->find(anchor);
  if (at == std::string::npos || s->find(anchor, at + 1) != std::string::npos) return false;
  if (replace) s->erase(at, std::char_traits<char>::length(anchor));
  s->insert(at, what);
  return true;
}

}  // namespace

bool ApplyCinematic(std::string* source, CinematicPart part) {
  if (cinematicLight < 3) return true;
  std::string s = *source;
  bool ok = true;
  if (part == CinematicPart::kUnits || part == CinematicPart::kGround) {
    ok = ok && Put(&s, "// The modern light on a surface. `albedo` is linear;", "static float amount107 = 0;  // [cinematic] (set before ModernLight)\n");
    ok = ok && Put(&s, "  // rain on what faces up: each small square", kLight);
  }
  if (part == CinematicPart::kUnits)  // (her v112 metal.cpp: the bare surfaces of units, not structures nor team colour)
    ok = ok && Put(&s, "    float3 lit = ModernLight(base, metallic, roughness, occlusion, emission, N, i.world, shadow);",
                   "    amount107 = (kind.w > .5 && kind.z < .5 && kind.y < .5 && kind4.x < .5 && !building && teamMask <= 0) ? 1 : 0;\n");
  if (part == CinematicPart::kGround)
    ok = ok && Put(&s, "    float3 lit = ModernLight(ToLinear(albedo.rgb), 0, roughness, creases, ToLinear(glowing) * 2.5, N, i.world, shadow);",
                   "    amount107 = 1;\n");
  if (part == CinematicPart::kPresent) {
    ok = ok && Put(&s, "float3 Finished(float2 uv) {", kFilm);
    ok = ok && Put(&s, "    c = saturate((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14));", "    c = Film101(c, 1);", true);
  }
  if (part == CinematicPart::kWater) {
    ok = ok && Put(&s, "#if RAYS\n  [branch] if (rayEffects.x > 0.5) {\n    // by ray tracing (ray_scene.h): what the mirrored ray meets", kSea);
    ok = ok && Put(&s, "  // [fxmirror] the effects' mirror image (World::waterFxMirror", kReach);
  }
  if (!ok) {
    fprintf(stderr, "render: --cinematic: a shader's source is not as expected (part %d): left as it is\n", static_cast<int>(part));
    return false;
  }
  const char* defines = part == CinematicPart::kGround  ? "#define CINE116 1\n#define LAND107 1\n"
                        : part == CinematicPart::kWater ? "#define SEA113 1\n#define REACH118 1\n#define MOUNTAIN121 .20\n"
                                                        : "#define CINE116 1\n";
  *source = defines + s;
  return true;
}

void SetLightPrototype(LightPrototype p) {  // [lightproto]
  lightPrototype = p;
  cinematicLight = p == LightPrototype::kOff ? 0 : 3;
  setonsRun77 = p == LightPrototype::kSetons;
  setonsRun77OurLight = false;
}

bool ApplyDenseBranches(std::string* source) {
  if (!denseBranchShields) return true;
  std::string s = *source;
  const char* head = "float CybranPattern(float3 n, float radius, out float crackle) {";
  const size_t at = s.find(head), end = at == std::string::npos ? at : s.find("\n}\n", at);
  bool ok = at != std::string::npos && end != std::string::npos && s.find(head, at + 1) == std::string::npos;
  if (ok) s.replace(at, end + 3 - at, kDense);
  ok = ok && Put(&s, "  glow += tint * (hitLines * ((h * 3.2 * frameInfo.w + flare * 3.5) * crackle * on + 0.05 * rim * night) + glyph * 1.6 * tint) * (tint * 0.5 + 0.5);\n",
                 kGlow, true);
  if (!ok) {
    fprintf(stderr, "render: --dense-branch-shields: the shields' shader is not as expected: left as it is\n");
    return false;
  }
  *source = s;
  return true;
}


// [setons77] Astra's SETONS_R display edits (her interior trial: run69's relief limit over bare stone and the ocean's
// broken short-wave repetition, run72's white water at the two stream outlets), the same way: only with
// --setons-run77, for SETONS_R (the outlets' places are that map's). Her run77 bank shading needs her run47 ground
// (sideAmount), which ours has not: left out. Her two outlet rocks turned: world.cpp.
namespace {
const char kReliefLimit[] = R"hlsl(
  // Limit long relief rays over exposed stone without flattening grazing meadow views.
  {
    float turf=saturate(low.y+low.z*(1-low.y))*(1-low.w)*(1-high.x)*(1-high.y)*(1-high.z)*(1-high.w);
    float overRay=across*fade/25.0;
    float limit=rsqrt(sqrt(1+overRay*overRay*overRay*overRay));
    fade*=lerp(limit,1.0,turf);
  }
)hlsl";
const char kSeaPatches[] = R"hlsl(
    // Break the short-wave repetition from above. Preserve the long swell and near water.
    float2 seaCoord=xz;
    if(c>0){
      float limit=smoothstep(.67,.96,calm)*smoothstep(.18,.5,min(length(dxdx),length(dxdy)));
      [branch] if(limit>0){
        float2 patchDrift=float2(CloudNoise(float3(xz*.072,3.1)),CloudNoise(float3(xz*.061,8.3)))-.5;
        seaCoord+=patchDrift*3.0*limit*(c==1?1:.45);
      }
    }
    float2 uv = seaCoord * oceanCascade[c].x + oceanCascade[c].w;
)hlsl";
const char kOutletFoam[] = R"hlsl(
  // Let the stream's own white water read through the incoming beach wash at both outlets.
  float breaking=SurfFoam(surf,lace)*(1-smoothstep(.6,1.2,bed.y-surf.ground));
  float2 bankPos=i.world.xz;
  float2 lipP=(bankPos.x>512?bankPos:1024-bankPos)-float2(822.6,482.2);
  float lipR2=dot(lipP,lipP);
  [branch] if(lipR2<81 && breaking>.0001){
    float local=1-smoothstep(3,9,sqrt(lipR2));
    float plume=1-smoothstep(1.0,2.1,abs(dot(lipP,float2(.486,.874))));
    float spray=CloudNoise(float3(bankPos*1.6,time*.36));
    float web=smoothstep(.405,.64,lace*.68+spray*.32);
    float rim=(.045+.58*web)*(1-.77*plume);
    breaking*=lerp(1,rim,local);
  }
  foam=saturate(foam+breaking);
)hlsl";
}  // namespace

bool ApplySetons77(std::string* source, CinematicPart part) {
  if (!setonsRun77) return true;
  std::string s = *source;
  bool ok = true;
  if (part == CinematicPart::kGround) ok = Put(&s, "  [branch] if (fade <= 0) return world.xz;", std::string(kReliefLimit + 1) + "\n");
  if (part == CinematicPart::kWater) {
    if (s.find("    float2 uv = xz * oceanCascade[c].x + oceanCascade[c].w;") != std::string::npos)  // (the ocean's block: only where it is in)
      ok = Put(&s, "    float2 uv = xz * oceanCascade[c].x + oceanCascade[c].w;\n", std::string(kSeaPatches + 1) + "\n", true);
    if (s.find("  foam = saturate(foam + SurfFoam(surf, lace) *") != std::string::npos)
      ok = ok && Put(&s, "  foam = saturate(foam + SurfFoam(surf, lace) * (1 - smoothstep(0.6, 1.2, bed.y - surf.ground)));\n", std::string(kOutletFoam + 1) + "\n", true);
  }
  if (!ok) {
    fprintf(stderr, "render: --setons-run77: a shader's source is not as expected (part %d): left as it is\n", static_cast<int>(part));
    return false;
  }
  *source = s;
  return true;
}

}  // namespace render
