// [setonsastra] The streams' part of a private study of SETONS_R's display, put into the streams' shader source
// (stream_water.cpp, StreamWater::Prepare) only in Astra's SETONS_R (World::astraMap; cinematic.h's setonsAstraMap): each piece of
// her HLSL in place of one text of ours (an anchor that must be there exactly once), all on a copy, the source replaced
// only if every one is found. Off, the source is not touched. Its places are SETONS_R's (mirrored about the middle:
// x > 512 ? xz : 1024 - xz).
#include "setons_astra_stream.h"

#include <cstring>

#include "cinematic.h"
#include "log_print.h"  // [logsink] (the last include)

namespace render {
namespace {

struct StreamSplice {
  const char* what;    // (for the line printed when it is not found)
  const char* anchor;  // ours, exactly once in the source
  const char* text;    // hers, in its place
};

// [setonsastra] (in the order of the shader: the stream's water PS, the outlet's stone SeepPS, the white water WhitePS)
const StreamSplice kStreamSplices[] = {
    {"a second, finer noise in the shore's wavering (ShoreWaver)",
     R"hlsl(  return (CloudNoise(float3(downstream * 1.3, side * 5.0, 0.5)) - 0.5) * min(0.16, halfW * 0.3) + sin(time * 1.7 + downstream * 2.3) * 0.006;
)hlsl",
     R"hlsl(  return (CloudNoise(float3(downstream * 1.3, side * 5.0, 0.5)) - 0.5) * min(.22, halfW * .32) + (CloudNoise(float3(downstream*5.2,side*11,1.7))-.5)*min(.072,halfW*.11) + sin(time * 1.7 + downstream * 2.3) * 0.006;
)hlsl"},
    {"SprayField and RiverGrain, before PS",
     R"hlsl(float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
)hlsl",
     R"hlsl(

float SprayField(float3 world, float3 dir, float2 drift, float phase, float grain){
  float3 current=normalize(dir+float3(1e-6,0,0));
  float3 a=(world-current*drift.x)*float3(14,5,14);
  float3 b=(world-current*drift.y)*float3(14,5,14)+33.7;
  float mist=lerp(CloudNoise(b),CloudNoise(a),phase);
  float drop=lerp(CloudNoise(b*2.7),CloudNoise(a*2.7),phase);
  return (mist-.5)*(1-smoothstep(.024,.095,grain))+(drop-.5)*.67*(1-smoothstep(.01,.043,grain));
}
float RiverGrain(float2 q, float2 drift, float mixA, float grain, float fast) {
  float2 freq=float2(16+11*fast,9-4*fast);
  float2 a=(q-float2(0,drift.x))*freq;
  float2 b=(q-float2(0,drift.y))*freq+float2(17.3,32.8);
  float coarse=lerp(CloudNoise(float3(b*.36,8.6)),CloudNoise(float3(a*.36,2.4)),mixA);
  float cells=lerp(CloudNoise(float3(b,21.5)),CloudNoise(float3(a,0.4)),mixA);
  float specks=lerp(CloudNoise(float3(b*2.23,44.7)),CloudNoise(float3(a*2.23,7.9)),mixA);
  return (coarse-.5)*.7*(1-smoothstep(.05,.19,grain))+(cells-.5)*(1-smoothstep(.018,.075,grain))+(specks-.5)*.62*(1-smoothstep(.008,.036,grain));
}

float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
)hlsl"},
    {"the swift section's place (fxy, swift) and the wet bank mottled",
     R"hlsl(  float wet = saturate(1 + inside / kWetBank);
  wet *= wet;
)hlsl",
     R"hlsl(  

  float2 fxy=(i.world.x>512?i.world.xz:1024-i.world.xz)-float2(893.7,476.0);
  float suspended=(1-smoothstep(.48,.9,abs(fxy.x)))*smoothstep(-3.1,-2.5,fxy.y)*(1-smoothstep(-.4,.5,fxy.y));
  float swift=max(suspended,saturate(i.more.z*6)*i.lip.x);
  float wet=saturate(1+inside/kWetBank)*(1-swift);
 


  wet *= lerp(wet,1,.34+.23*CloudNoise(float3(i.world.xz*8.5,1.8)));
)hlsl"},
    {"the wet bank's colour",
     R"hlsl(  float3 wetBank = lerp(straight * lerp(1, 0.6, wet), ThroughAirTo(sky, i.world), wet * 0.06);
)hlsl",
     R"hlsl(  float3 wetBank = lerp(straight * lerp(1, .68, wet), ThroughAirTo(sky, i.world), wet * .028);
)hlsl"},
    {"the swift section's speed",
     R"hlsl(  float speed = streamLook.z * min(0.14 + 1.5 * sqrt(slope), 2.4);
)hlsl",
     R"hlsl(  float speed=streamLook.z*lerp(min(.14+1.5*sqrt(slope),2.4),1.94,.77*swift);
)hlsl"},
    {"a jitter across the channel",
     R"hlsl(  float2 q = float2(across, downstream);

)hlsl",
     R"hlsl(  float2 q = float2(across, downstream);
  q.x += (CloudNoise(float3(i.world.xz*1.8,6.1))-.5)*min(.105,.16*halfW);

)hlsl"},
    {"the deep channel's tint and the swift section's",
     R"hlsl(  float3 body = color;
)hlsl",
     R"hlsl(  

  float channel=smoothstep(.01,.34,bedDepth);
  color=lerp(color,under*float3(.81,.98,.94),.34*(1-channel));
  color=lerp(color,(light+lamps)*float3(.034,.112,.104),.18*channel);
  

  color=lerp(color,(light+lamps)*float3(.12,.21,.245)+under*.19,.39*swift);
  float3 body=color;




)hlsl"},
    {"a finer froth",
     R"hlsl(  float2 froth = float2(1 + 1.6 * fast, 1 + 0.2 * fast);
)hlsl",
     R"hlsl(  float2 froth = float2(1.7 + 1.9 * fast, 1.28 + 0.18 * fast);
)hlsl"},
    {"aerated foam and spindrift, the two plunge pools, the swift section's slick, the foam's colour",
     R"hlsl(  color = lerp(color, (light + lamps) * 0.85, foam * 0.92);
)hlsl",
     R"hlsl(  

  float river=RiverGrain(q,offsets,w,grain,fast);
  float churn=saturate(.52*rough+.48*steep+.72*spill+.42*eases+.42*meet+.35*wake+.6*lip+.5*i.lip.z);
  float flecks=smoothstep(.72-.27*churn,.87-.27*churn,lace+river*.57);
  float eddy=smoothstep(.13,.56,river+.28*lace)*saturate(.62*meet+.44*wake+.56*eases+.32*spill);
  float aerated=(.11+.49*churn)*flecks+eddy*.42+churn*.095;
  foam=saturate(lerp(aerated,foam*.63,smoothstep(.029,.11,grain)))*smoothstep(0,.095,inside);
  float spindrift=SprayField(i.world,alongDir-float3(0,slope,0),offsets,w,grain);
  float curl=saturate(.66*eases+.42*steep+.39*wake+.38*meet+.22*lip);
  float pale=smoothstep(.16,.51,spindrift+.20*river+.17*lace);
  foam=saturate(foam*clamp(.81+1.44*spindrift,.14,1.12)+pale*(.036+.38*curl)*smoothstep(.01,.18,inside));
  

  // Seton's twin plunge pools. Keep the water footprint and existing flow phase.
  float2 inletPos=(i.world.x>512?i.world.xz:1024.0-i.world.xz)-float2(893.7,476.78);
  [branch] if(dot(inletPos,inletPos)<6.25 && abs(i.world.y-22.12)<.7){
    float progress=inletPos.y;
    float curve=smoothstep(.02,1.68,progress);
    float crossFlow=inletPos.x+.86*curve;
    float width=.41+.35*smoothstep(-.23,1.15,progress);
    float edgeNoise=.10*river+.08*(lace-.5);
    float lane=1-smoothstep(.12,width,abs(crossFlow)+edgeNoise);
    float impact=lane*smoothstep(-.96,-.31,progress)*(1-smoothstep(.06,1.66,progress));
    float lather=saturate(.38+.7*spindrift+.61*river+.54*(lace-.42));
    float scatter=lerp(.27+.67*lather,.48,smoothstep(.022,.09,grain));
    foam=lerp(foam,max(foam,scatter),impact*smoothstep(.01,.15,inside));
  }

  

  float sink=1-smoothstep(.04,.76,abs(fxy.y-.25));
  float turbulence=saturate(.38+spindrift*.74+river*.52+.27*(lace-.5));
  float slick=saturate(.082+.48*turbulence+.30*sink);
  foam=lerp(foam,max(foam,slick),swift*smoothstep(.0,.14,inside));
 

color=lerp(color,(light+lamps)*float3(.53,.63,.65),foam);


)hlsl"},
    {"the mirror by the channel's depth",
     R"hlsl(  color = lerp(color, mirror, fresnel * (1 - foam));
)hlsl",
     R"hlsl(  color = lerp(color, mirror, fresnel * (.72+.22*channel) * (1 - foam));
)hlsl"},
    {"the glint cut at the join",
     R"hlsl(  color += sunLight * (glint * 0.9 * shadow * (1 - foam));
)hlsl",
     R"hlsl(  

  float2 localJoin=i.world.x>512?i.world.xz:1024.0-i.world.xz;
  float blendJoin=1-smoothstep(1.35,3.8,length(localJoin-float2(843.93,446.62)));
  color += sunLight*(glint*.9*shadow*(1-foam)*lerp(1,.085,blendJoin));


)hlsl"},
    {"the tail washed into the sea, a wider bank blend",
     R"hlsl(  return float4(lerp(wetBank, color, smoothstep(0, min(0.12, halfW * 0.35), inside)) * share, share);
)hlsl",
     R"hlsl(  

  // Lose the underwater tail in the already drawn sea. Keep the separate foam pass.
  if(i.more.z>0 && i.lip.x>.95 && seaInfo.x>0){
   float wash=1-smoothstep(-.105,.082,i.world.y-seaInfo.x+.052*river);
   color=lerp(color,straight,wash);
   wetBank=lerp(wetBank,straight,wash);
  }
 

return float4(lerp(wetBank, color, smoothstep(0, min(.205,halfW*.44), inside)) * share, share);
)hlsl"},
    {"the outlet stone's continuity at the fall",
     R"hlsl(  float3 n = normalize(cross(ddx(p), ddy(p)) + 1e-7);
)hlsl",
     R"hlsl(  

  float3 dx=ddx(p),dy=ddy(p);
  float stretch=max(length(dx),length(dy))/max(.001,length(p-cameraPosition)*viewport.w);
  float2 waterfall=(p.x>512?p.xz:1024-p.xz)-float2(893.7,476.8);
  float continuity=1-smoothstep(2.2,6.0,stretch)*(1-smoothstep(2.1,3.1,length(waterfall)));
  float3 n=normalize(cross(dx,dy)+1e-7);


)hlsl"},
    {"the outlet stone's wet cut by it",
     R"hlsl(  wet = saturate(wet * 1.3);
)hlsl",
     R"hlsl(  wet = saturate(wet * 1.3)*continuity; if(wet<.001)discard;
)hlsl"},
    {"the wet stone's sky film",
     R"hlsl(  c += ThroughAirTo(sky, p) * ((fresnel * 0.6 + 0.04 + trickle * 0.06) * wet);
)hlsl",
     R"hlsl(  // Rough wet stone in shadow receives diffuse sky, with a soft shoulder on the reflection.
  float lowLight=1-smoothstep(.08,.4,sunDirection.y);
  float lightLevel=dot(c,float3(.25,.65,.10));
  float shelter=lowLight*(1-smoothstep(.015,.17,lightLevel));
  // Silhouettes and depth steps are unreliable for a normal inferred from screen depth.
  // Use broad sky irradiance on rough stone. Retain a muted reflection on smooth patches.
  float bevel = 1-smoothstep(1.3,3.8,stretch);
  float3 diffuseSky = SkyAmbient(float3(0,1,0));
  float3 softSky = sky / (1+max(sky.r,max(sky.g,sky.b))*2.0);
  float reflectance = bevel * (1-shelter) * .28;
  float3 reflected = lerp(diffuseSky*.52,softSky,reflectance);
  fresnel = .025+.13*fresnel*bevel;
  float3 filmSky=ThroughAirTo(reflected,p)*(fresnel*.6+.04+trickle*.06);
  float energy=max(filmSky.r,max(filmSky.g,filmSky.b));
  float knee=lerp(.18,.012,shelter);
  float hot=max(0,energy-knee);
  float softened=knee+hot/(1+hot*lerp(3,66,shelter));
  c+=filmSky*(wet*min(1,softened/max(.0001,energy)));
)hlsl"},
    {"white water's fibres and bubbles, the fall's foot broken up, the plume's bloom",
     R"hlsl(  a *= ends * ends * (3 - 2 * ends);
)hlsl",
     R"hlsl(  

  float detail=RiverGrain(float2(across,downstream),offsets,w,grain,saturate(slope*2));
  float fibers=smoothstep(-.34,.42,detail);
  float cascade=saturate(slope*1.8);
  float broken=lerp(.19,.94,fibers);
  a=lerp(a*broken+.075*cascade*sides*(.5+fibers),a*.8,smoothstep(.026,.11,grain));
  float bubbles=SprayField(i.world,i.along-float3(0,slope,0),offsets,w,grain);
  a*=clamp(.70+1.45*bubbles,.09,1.15);
  a+=sides*cascade*.19*smoothstep(-.12,.42,bubbles+.21*detail);
  

  float2 footPos=(i.world.x>512?i.world.xz:1024.0-i.world.xz)-float2(893.7,476.78);
  float breakUp=1-smoothstep(.16,.69,abs(footPos.x));
  float arrival=smoothstep(-.95,-.08,footPos.y+.14*detail)*(1-smoothstep(.12,.65,footPos.y));
  a*=1-.31*breakUp*arrival*(1-smoothstep(.22,.75,abs(i.world.y-22.12)));
 

  

  if(plume){
   float bloom=(1-smoothstep(.06,1.78,i.more.x))*smoothstep(0,.14,i.more.x);
   a+=bloom*sides*(.28+.52*smoothstep(.23,.69,lace+.54*detail));
  }
  a=saturate(a)*ends*ends*(3-2*ends);




)hlsl"},
    {"white water's tint",
     R"hlsl(  float3 color = ThroughAirTo((light + lamps) * 0.85 * float3(0.9, 0.94, 0.95) + lamps * 0.35, i.world);
)hlsl",
     R"hlsl(  float3 color = ThroughAirTo((light + lamps) * 0.85 * float3(.76,.88,.91) + lamps * 0.35, i.world);
)hlsl"},
};

}  // namespace

bool ApplySetonsAstraStream(std::string* source, bool on) {
  if (!on) return true;
  std::string s = *source;
  for (const StreamSplice& k : kStreamSplices) {
    const size_t at = s.find(k.anchor);
    if (at == std::string::npos || s.find(k.anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: Astra's SETONS_R: stream: a shader's source is not as expected (%s): left as it is\n", k.what);
      return false;
    }
    s.replace(at, std::strlen(k.anchor), k.text);
  }
  *source = s;
  return true;
}

namespace {

// [setonsv123] (her second part) her stream masks' declarations (Stream.hlsl), after the pass's own textures, and her six
// sites (StreamSites.hlsl) in place of the first part's point math above; each anchor is the first part's text.
const StreamSplice kV123Splices[] = {
    {"her masks and their functions (Stream.hlsl)",
     R"hlsl(Texture2D foamMap : register(t4);           // (kStreamFoamSlot)
)hlsl",
     R"hlsl(Texture2D foamMap : register(t4);           // (kStreamFoamSlot)
// [setonsv123] her stream masks (AstraSetons streamA, streamB), linear, one level
Texture2D astStreamA : register(t5);  // (kStreamAstraASlot)
Texture2D astStreamB : register(t6);  // (kStreamAstraBSlot)
// Global functions. Bind astStreamA, astStreamB as linear RGBA and RG from the look file.
float4 AstraStream(float2 p){return astStreamA.SampleLevel(samplerLinearClamp,p/ast_mapExtent,0);}
float2 AstraFlow(float2 p){return astStreamB.SampleLevel(samplerLinearClamp,p/ast_mapExtent,0).rg;}
float AstraImpact(float3 p,float painted,float river,float lace){
  float pool=1-smoothstep(.56,.70,abs(p.y-astSea-ast_poolAboveWater));
  return saturate(painted*(1-.10*river-.08*(lace-.5)))*pool;
}
float AstraFoot(float3 p,float detail){
  return AstraStream(p.xz).b*(1-smoothstep(.22,.75,abs(p.y-astSea-ast_poolAboveWater)))*saturate(.94+.12*detail);
}
)hlsl"},
    {"the swift section's place (her 342-343)",
     R"hlsl(  float2 fxy=(i.world.x>512?i.world.xz:1024-i.world.xz)-float2(893.7,476.0);
  float suspended=(1-smoothstep(.48,.9,abs(fxy.x)))*smoothstep(-3.1,-2.5,fxy.y)*(1-smoothstep(-.4,.5,fxy.y));
)hlsl",
     R"hlsl(float4 astMask=AstraStream(i.world.xz);
float2 astFlow=AstraFlow(i.world.xz);
float suspended=astMask.r;
)hlsl"},
    {"the plunge pools (her 526-534; 535 on kept)",
     R"hlsl(  float2 inletPos=(i.world.x>512?i.world.xz:1024.0-i.world.xz)-float2(893.7,476.78);
  [branch] if(dot(inletPos,inletPos)<6.25 && abs(i.world.y-22.12)<.7){
    float progress=inletPos.y;
    float curve=smoothstep(.02,1.68,progress);
    float crossFlow=inletPos.x+.86*curve;
    float width=.41+.35*smoothstep(-.23,1.15,progress);
    float edgeNoise=.10*river+.08*(lace-.5);
    float lane=1-smoothstep(.12,width,abs(crossFlow)+edgeNoise);
    float impact=lane*smoothstep(-.96,-.31,progress)*(1-smoothstep(.06,1.66,progress));
)hlsl",
     R"hlsl([branch] if(astMask.g>0){
  float impact=AstraImpact(i.world,astMask.g,river,lace);
)hlsl"},
    {"the swift section's sink (her 544)",
     R"hlsl(  float sink=1-smoothstep(.04,.76,abs(fxy.y-.25));
)hlsl",
     R"hlsl(float sink=astFlow.r;
)hlsl"},
    {"the glint cut at the join (her 605-606)",
     R"hlsl(  float2 localJoin=i.world.x>512?i.world.xz:1024.0-i.world.xz;
  float blendJoin=1-smoothstep(1.35,3.8,length(localJoin-float2(843.93,446.62)));
)hlsl",
     R"hlsl(float blendJoin=astFlow.g;
)hlsl"},
    {"the outlet stone's continuity (her 665-666)",
     R"hlsl(  float2 waterfall=(p.x>512?p.xz:1024-p.xz)-float2(893.7,476.8);
  float continuity=1-smoothstep(2.2,6.0,stretch)*(1-smoothstep(2.1,3.1,length(waterfall)));
)hlsl",
     R"hlsl(float continuity=1-smoothstep(2.2,6.0,stretch)*AstraStream(p.xz).a;
)hlsl"},
    {"the fall's foot broken up (her 796-799)",
     R"hlsl(  float2 footPos=(i.world.x>512?i.world.xz:1024.0-i.world.xz)-float2(893.7,476.78);
  float breakUp=1-smoothstep(.16,.69,abs(footPos.x));
  float arrival=smoothstep(-.95,-.08,footPos.y+.14*detail)*(1-smoothstep(.12,.65,footPos.y));
  a*=1-.31*breakUp*arrival*(1-smoothstep(.22,.75,abs(i.world.y-22.12)));
)hlsl",
     R"hlsl(a*=1-.31*AstraFoot(i.world,detail);
)hlsl"},
};

}  // namespace

bool ApplySetonsV123Stream(std::string* source, const std::string& prefix) {
  if (prefix.empty()) return false;
  std::string s = *source;
  for (const StreamSplice& k : kV123Splices) {
    const size_t at = s.find(k.anchor);
    if (at == std::string::npos || s.find(k.anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: Astra's SETONS_R: stream: her masks' sites not found (%s): her first part stands\n", k.what);
      return false;
    }
    s.replace(at, std::strlen(k.anchor), k.text);
  }
  *source = prefix + s;
  return true;
}

}  // namespace render
