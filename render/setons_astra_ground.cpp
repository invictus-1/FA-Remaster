// [setonsastra] A private study of SETONS_R's ground (setons_astra_ground.h): its HLSL kept here as it was written and put
// into the terrain's and the surround's shader sources at text anchors only in Astra's SETONS_R (cinematic.h,
// World::astraMap), as cinematic.cpp's ApplySetons77 does: with the switch off every source is the same text as before (the
// shader cache and the shipped compiled shaders stay valid). Its places are SETONS_R's (mirrored about the map's middle).
#include "setons_astra_ground.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "cinematic.h"
#include "setons_astra_look.h"  // [setonsv123] (AstraLook)
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {
// [setonsastra] (terrain.cpp, Ground: before the layers are read) the two mesas' and the knoll's breakup (a fault, scree chips, turf
// tongues, a gravel fissure), the scree apron under the bluff, near turf and the beach's wrack at the water's 17.5
const char kGroundMesa[] = R"hlsl(

  // Both mesas share one continuous field. Offset the opposing cap boundaries
  // in different directions along the fault, then expose broken rock and scree.
  float2 landP=xz.x>512?xz:float2(1024,1024)-xz;
  float2 ridgeP=landP-float2(916,475);
  float2 ridgeST=float2(dot(ridgeP,float2(.8,.6)),dot(ridgeP,float2(-.6,.8)));
  float mesa=(1-smoothstep(50,64,abs(ridgeST.x)))*(1-smoothstep(14,25,abs(ridgeST.y)))*smoothstep(29,36,i.world.y);
  float knoll=(1-smoothstep(11,21,length((landP-float2(789,290))*float2(.75,1.4))))*smoothstep(19,21,i.world.y);
  [branch] if(mesa+knoll>.001) {
    float2 s=ridgeST;
    float crags=CloudNoise(float3(s*float2(.19,.32),5.3));
    float cracks=CloudNoise(float3(s*float2(.63,.91),1.3));
    float arcs=CloudNoise(float3(s*float2(.085,.16),13.1));
    float2 wander=float2(crags-.5,arcs-.5)*5.7+float2(cracks-.5,crags-.5)*2.2;
    float2 offsetXZ=float2(.8*wander.x-.6*wander.y,.6*wander.x+.8*wander.y)*(xz.x>512?1:-1);
    float2 q=uv+offsetXZ*mapSize.zw;
    float4 shelfLow=LayersHere(saturate(maskLow.SampleLevel(samplerLinearClamp,q,0)*2-1),1);
    float4 shelfHigh=LayersHere(saturate(maskHigh.SampleLevel(samplerLinearClamp,q,0)*2-1),5);
    float chip=smoothstep(.50,.73,.42*crags+.31*cracks+.27*arcs);
    // Broad grass tongues and isolated outcrops follow the long axis of each mesa.
    float strata = CloudNoise(float3(s*float2(.083,.28),27.6));
    float flank = smoothstep(.38,.68,.45*strata+.32*arcs+.23*cracks);
    float grassTongue = smoothstep(.54,.73,.59*arcs+.41*crags);
    float shoulder = smoothstep(.59,.95, sqrt(saturate(1-dot(normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1,normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1))));
    float band=saturate(mesa+.54*knoll)*smoothstep(.42,.83, sqrt(saturate(1-dot(normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1,normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1))))*(1-smoothstep(110,240,distance(i.world,cameraPosition)));
    float keepGravel=smoothstep(.34,.96,high.y);
    band*=1-.55*keepGravel;
    low=lerp(low,shelfLow,.79*band);
    high=lerp(high,shelfHigh,.79*band);
    high.y=lerp(high.y,1,chip*band*.85);
    high.z=max(high.z,band*smoothstep(.52,.75,.61*crags+.39*cracks)*.84);
    low.z=max(low.z,band*.44*smoothstep(.34,.70,arcs));
    float t=band*shoulder*grassTongue*.86;
    low.y=lerp(low.y,1,t);
    low.w*=1-t;
    high.yzw*=1-t;
    float exposed=band*shoulder*flank*.84;
    high.y=max(high.y,exposed*.82);
    high.w=max(high.w,exposed*smoothstep(.26,.73,crags)*.84);
    // Run turf across some shelves. Split the old ring with a diagonal seam of gravel.
    float2 ridgeLine=float2(s.x + 2.5*(cracks-.5),s.y + 2.0*(crags-.5));
    float patch=CloudNoise(float3(ridgeLine*float2(.072,.21),43.8));
    float broken=smoothstep(.35,.65, .59*patch+.26*cracks+.15*strata);
    float fill=band*shoulder*broken;
    low.y=lerp(low.y,1,fill);
    low.z=lerp(low.z,.18,fill*.7);
    low.w*=1-.86*fill;
    high.yzw*=1-.94*fill;
    float fissure=1-smoothstep(.26,1.38,abs(ridgeLine.y-.38*ridgeLine.x+4.8));
    high.y=max(high.y,mesa*fissure*shoulder*(.6+.32*cracks));
    rawLow=low;rawHigh=high;
  }
  // Broken fans of small stones collect at the base of this bluff. Trace the
  // rising ground to keep them against the cliff and leave the open field clear.
  float apronArea=(1-smoothstep(15,23,length((landP-float2(910,481))*float2(.87,1.32)))) *
                  (1-smoothstep(24,28,i.world.y))*smoothstep(20.4,21.8,i.world.y);
  [branch] if(apronArea>.001){
    float2 inward=normalize(float2(.56,-.83));
    float2 probe=landP+inward*4.8;
    float back=HeightBilinear(probe);
    float2 tilt=normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1;
    float surface=sqrt(saturate(1-dot(tilt,tilt)));
    float deposition=smoothstep(.55,4.7,back-i.world.y)*smoothstep(.42,.84,surface);
    float fans=CloudNoise(float3(ridgeST*float2(.35,.17),8.17));
    float grains=CloudNoise(float3(landP*1.2,5.19));
    float spread=apronArea*deposition*smoothstep(.30,.68,.68*fans+.32*grains);
    // Let isolated patches of turf show through, with exposed soil between stones.
    low.w=max(low.w,spread*.72);
    high.y=max(high.y,spread*.99);
    rawLow.w=lerp(rawLow.w,low.w,spread);
    rawHigh.y=lerp(rawHigh.y,high.y,spread);
  }



 float closeMix=1-smoothstep(55,155,distance(i.world,cameraPosition));
 float2 surfaceP=i.world.xz;
 float hummock=CloudNoise(float3(surfaceP*.125,9.8));
 float tussock=CloudNoise(float3(surfaceP*float2(.32,.51),5.13));
 float grit=CloudNoise(float3(surfaceP*2.74,12.3));
 float weathered=.46*hummock+.34*tussock+.2*grit;
 float turfMix=low.y*(1-low.w)*(1-high.x)*(1-high.y)*(1-high.z)*(1-high.w)*closeMix;
 low.z=max(low.z,turfMix*.46*smoothstep(.46,.72,weathered));
 low.w=max(low.w,turfMix*.29*smoothstep(.59,.79,.55*grit+.45*tussock));
 float wrackH=i.world.y-17.5+.28*(hummock-.5)+.16*(grit-.5);
 float beachMix=(1-low.y)*(1-low.z)*(1-low.w)*(1-high.x)*(1-high.z)*(1-high.w)*closeMix;
 float deposit=smoothstep(.12,.39,wrackH)*(1-smoothstep(.39,1.05,wrackH));
 high.y=max(high.y,.72*deposit*beachMix*smoothstep(.48,.71,.53*grit+.47*tussock));
 low.x*=1-.33*deposit*beachMix*(1-weathered);
 
)hlsl";
// [setonsastra] (terrain.cpp, Ground: after the normal, before the under-water tint) the cliffs projected from the side (layers 7
// and 8: sideAmount, with the bank's wall band at the two outlets), then the field's, the beach's and broken rock's tint
const char kGroundCliff[] = R"hlsl(

  // Private Setons preview. Blend planar layers into world-space cliff projections.
  float3 faceDx = ddx(i.world) * exp2(temporal.x);
  float3 faceDy = ddy(i.world) * exp2(temporal.x);
  float3 faceN = normalize(base);
  float rockCoverage = 1; 
#ifdef GROUND_MORE
  rockCoverage = saturate(high.z + high.w * (1.0 - high.z));
#endif
  float sideAmount = rockCoverage * smoothstep(0.36,0.68,1.0-faceN.y) * smoothstep(16.5,19.5,i.world.y);
  float2 bankP=(i.world.x>512?i.world.xz:1024-i.world.xz)-float2(822.6,482.2);
  float wallBand=(1-smoothstep(4,8,length(bankP)))*smoothstep(17.15,17.86,i.world.y)*(1-smoothstep(18.75,20.25,i.world.y));
  sideAmount=max(sideAmount,wallBand*.86*smoothstep(.12,.53,1-faceN.y));
  [branch] if (sideAmount>0.001 && albedoTile[7].y>0.5) {
    float2 sideWeights = pow(abs(faceN.xz),7);
    sideWeights /= max(0.0001,sideWeights.x+sideWeights.y);
    float3 faceColour=0, faceSlope=0;
    float2 faceAR=0;
    float pale = saturate(0.04+0.94*high.w);
    [unroll] for (int wallAxis=0;wallAxis<2;wallAxis++) {
      float3 faceU=wallAxis==0?float3(0,0,1):float3(1,0,0);
      float3 faceV=float3(0,-1,0);
      // Turn the bedding away from plumb without scaling one axis more than the other.
      float3 axisU=faceU;
      float roll=wallAxis==0 ? -.38 : .27;
      faceU=cos(roll)*axisU+sin(roll)*faceV;
      faceV=-sin(roll)*axisU+cos(roll)*faceV;
      float2 faceUV=float2(dot(i.world,faceU),dot(i.world,faceV));
      float2 faceX=float2(dot(faceDx,faceU),dot(faceDx,faceV)), faceY=float2(dot(faceDy,faceU),dot(faceDy,faceV));
      float wt=sideWeights[wallAxis];
      [branch] if(wt>0.001) {
        [unroll] for(int rk=7;rk<=8;rk++) {
          float part=wt*(rk==7?1-pale:pale);
          [branch] if(part>0.00001) {
            float tileA=albedoTile[rk].x*1.48, tileN=normalTile[rk].x*1.48;
            float3 mineral=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*tileA,faceY*tileA).rgb;
            float3 mineralMean=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*(tileA*5),faceY*(tileA*5)).rgb;
            float closeRock=1-smoothstep(.09,.42,max(length(faceX),length(faceY)));
            faceColour+=part*saturate(mineral+clamp(mineral-mineralMean,-.14,.14)*(.63*closeRock));
            faceAR+=part*materialMaps.SampleGrad(samplerAniso,float3(faceUV*tileA,rk),faceX*tileA,faceY*tileA).rg;
            float3 localN=LayerNormal(normalMaps[rk].SampleGrad(samplerAniso,faceUV*tileN,faceX*tileN,faceY*tileN),normalTile[rk].y).xyz;
            faceSlope+=part*(faceU*localN.x+faceV*localN.y)/max(localN.z,0.45);
          }
        }
      }
    }
    float3 tangentSlope=faceSlope-faceN*dot(faceN,faceSlope);

    // Preserve original small normals on ledges. The two orientations lose contrast
    // when averaged, so recover the RMS length of the detail during the transition.


    float rms=rsqrt(max(.5,sideAmount*sideAmount+(1-sideAmount)*(1-sideAmount)));
    float3 grounded=N/max(dot(N,faceN),.48)-faceN;
    float3 rockDetail=lerp(grounded*(1.0+.72*sideAmount),tangentSlope*1.52,sideAmount)*rms;
    N=normalize(faceN+rockDetail*(1+.16*sideAmount));
    matter=lerp(matter,float3(faceAR,1),sideAmount);
    // Reduce periodic rock repetition with low-frequency, world-anchored variations.
    float banding=CloudNoise(float3(i.world.xz*.103,i.world.y*.22));
    faceColour*=.90+.19*banding;
    // Darken cavities using the existing material's occlusion, not a painted shadow.
    faceColour*=lerp(.72,1.035,saturate(faceAR.x));
    matter.x=pow(saturate(matter.x),1+.42*sideAmount);
    // Preserve the broad weathering and deep cracks. Taper the top projection to zero at vertical.
    float pigment=sideAmount*lerp(.49,1.0,smoothstep(.60,.80,1-faceN.y));
    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);
  }



 float4 plant=low,capMat=high;
 float fieldView=1-smoothstep(85,220,distance(cameraPosition,i.world));
 float2 soilP=i.world.xz;
 float shoreH=i.world.y-17.5;
 float shelter=CloudNoise(float3(soilP*.108,9.8));
 float2 contour=soilP+float2(1.6,-1.1)*(shelter-.5);
 float strawN=CloudNoise(float3(contour*float2(.28,.43),5.13));
 float microN=CloudNoise(float3(soilP*1.91,1.82));
 float scatterN=.46*shelter+.34*strawN+.20*microN;
 float greenMix=saturate(plant.y+plant.z*(1-plant.y))*(1-plant.w)*(1-capMat.x)*(1-capMat.y)*(1-capMat.z)*(1-capMat.w);
 float dryMix=smoothstep(.32,.71,scatterN);
 float3 fieldHue=lerp(float3(.89,1.025,.95),float3(1.18,1.115,.96),dryMix);
 albedo.rgb*=lerp(1.0.xxx,fieldHue*(.93+.19*microN),greenMix*fieldView);
 float bareBeach=(1-plant.y)*(1-plant.z)*(1-plant.w)*(1-capMat.x)*(1-capMat.y)*(1-capMat.z)*(1-capMat.w);
 float strand=shoreH+.22*(shelter-.5)+.08*(microN-.5);
 float swash=(1-smoothstep(.09,.47,strand))*smoothstep(-.35,.03,strand);
 float dryEdge=smoothstep(.23,.78,strand)*(1-smoothstep(1.65,2.75,strand));
 float sandAmt=bareBeach*fieldView*smoothstep(.69,.96,faceN.y);
 float3 beachHue=lerp(float3(.80,.83,.86),float3(1.05,1.03,1.0),smoothstep(.25,.68,scatterN));
 albedo.rgb*=lerp(1.0.xxx,beachHue*(1-.06*swash+.06*dryEdge),sandAmt);
 float minerals=smoothstep(.24,.74,.68*CloudNoise(float3(soilP*.27,i.world.y*.62))+.32*microN);
 float brokenRock=saturate(capMat.z+capMat.w)*fieldView;
 albedo.rgb*=lerp(1.0.xxx,lerp(float3(.87,.9,.93),float3(1.085,1.05,1.01),minerals),brokenRock);
 matter.y=lerp(matter.y,max(.71,matter.y),brokenRock*.83);
 
)hlsl";
// [setonsastra] (surround.cpp, the detail look: before the shares are laid) where it is meadow
const char kSurMeadow[] = R"hlsl(
  float meadowMix=smoothstep(.10,.64,m.g+m.b)*smoothstep(.53,.87,base.y)*(1-own);
)hlsl";
// [setonsastra] (replaces the shares' normal weights: under meadow, soft from nought)
const char kSurRaw[] = R"hlsl(
    raw[j] = lerp(c[j] > 0.002 ? 0.5 + 0.5 * c[j] : 0, (0.5 + 0.5 * c[j]) * smoothstep(0.002, 0.155, c[j]), meadowMix);
)hlsl";
// [setonsastra] (the same for the rim's layer)
const char kSurRimRaw[] = R"hlsl(
    raw[rimLayer] = lerp(c[rimLayer] > 0.002 ? 0.5 + 0.5 * c[rimLayer] : 0, (0.5 + 0.5 * c[rimLayer]) * smoothstep(0.002, 0.155, c[rimLayer]), meadowMix);
)hlsl";
// [edgecracks] (in RICH, before a layer is read) SETONS_R's masks have a trace of most layers nearly everywhere, and by the
// surround's own rule a trace lays half of a layer's shapes: cracks of rock on grass and soil past the border. Here by the
// share of its colour in the whole outer land, as the map's own ground (terrain.cpp, [layernormals]). The other maps' outer
// lands keep the surround's rule past the border: their sand looks better with those shapes.
const char kSurRich[] = "\n"
    "    if (groundLook.z > 0.5 && albedoTile[n].y > 0.5) raw[n] = c[n]; \\\n";
// [setonsastra] (the layers' normals: the turf's own relief under sparse grass)
const char kSurTurf[] = R"hlsl(
    // Use the original stratum relief under sparse turf. Soft limit high slopes.
    float turfWeight=meadowMix*(1-smoothstep(.02,.58,raw[3]))*(1-smoothstep(30,80,away));
    [branch] if(turfWeight>.001){
      float2 ripple=NORMAL(3).xy;
      float2 ridge=ripple*rsqrt(1+5.2*dot(ripple,ripple));
      n.xyz=normalize(n.xyz+float3(ridge*.98*turfWeight,0));
    }
    float tufting=meadowMix*(1-smoothstep(18,65,away));
    n.xyz=normalize(float3(n.xy*(1+.225*tufting),n.z));
)hlsl";
// [setonsastra] (replaces the small relief: a little more under meadow)
const char kSurRelief[] = R"hlsl(
  float relief = micro * (1 + .21 * meadowMix) + lift * grain * (1 - own);
)hlsl";
// [setonsastra] (before the roughness: the terrain's cliff projection as it was copied (without GROUND_MORE: every steep slope
// over 16.5 has rock), the field's and beach's tint and the needles at the woods' edges, and the near stone's ridged grain)
const char kSurCliff[] = R"hlsl(

  // Private Setons preview. Blend planar layers into world-space cliff projections.
  float3 faceDx = ddx(i.world) * exp2(temporal.x);
  float3 faceDy = ddy(i.world) * exp2(temporal.x);
  float3 faceN = normalize(base);
  float rockCoverage = 1; 
#ifdef GROUND_MORE
  rockCoverage = saturate(high.z + high.w * (1.0 - high.z));
#endif
  float sideAmount = rockCoverage * smoothstep(0.36,0.68,1.0-faceN.y) * smoothstep(16.5,19.5,i.world.y);
  [branch] if (sideAmount>0.001 && albedoTile[7].y>0.5) {
    float2 sideWeights = pow(abs(faceN.xz),7);
    sideWeights /= max(0.0001,sideWeights.x+sideWeights.y);
    float3 faceColour=0, faceSlope=0;
    float2 faceAR=0;
    float pale = saturate(0.04+0.94*c[8]);
    [unroll] for (int wallAxis=0;wallAxis<2;wallAxis++) {
      float3 faceU=wallAxis==0?float3(0,0,1):float3(1,0,0);
      float3 faceV=float3(0,-1,0);
      // Turn the bedding away from plumb without scaling one axis more than the other.
      float3 axisU=faceU;
      float roll=wallAxis==0 ? -.38 : .27;
      faceU=cos(roll)*axisU+sin(roll)*faceV;
      faceV=-sin(roll)*axisU+cos(roll)*faceV;
      float2 faceUV=float2(dot(i.world,faceU),dot(i.world,faceV));
      float2 faceX=float2(dot(faceDx,faceU),dot(faceDx,faceV)), faceY=float2(dot(faceDy,faceU),dot(faceDy,faceV));
      float wt=sideWeights[wallAxis];
      [branch] if(wt>0.001) {
        [unroll] for(int rk=7;rk<=8;rk++) {
          float part=wt*(rk==7?1-pale:pale);
          [branch] if(part>0.00001) {
            float tileA=albedoTile[rk].x*1.48, tileN=normalTile[rk].x*1.48;
            float3 mineral=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*tileA,faceY*tileA).rgb;
            float3 mineralMean=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*(tileA*5),faceY*(tileA*5)).rgb;
            float closeRock=1-smoothstep(.09,.42,max(length(faceX),length(faceY)));
            faceColour+=part*saturate(mineral+clamp(mineral-mineralMean,-.14,.14)*(.63*closeRock));
            faceAR+=part*materialMaps.SampleGrad(samplerAniso,float3(faceUV*tileA,rk),faceX*tileA,faceY*tileA).rg;
            float3 localN=LayerNormal(normalMaps[rk].SampleGrad(samplerAniso,faceUV*tileN,faceX*tileN,faceY*tileN),normalTile[rk].y).xyz;
            faceSlope+=part*(faceU*localN.x+faceV*localN.y)/max(localN.z,0.45);
          }
        }
      }
    }
    float3 tangentSlope=faceSlope-faceN*dot(faceN,faceSlope);

    // Preserve original small normals on ledges. The two orientations lose contrast
    // when averaged, so recover the RMS length of the detail during the transition.


    float rms=rsqrt(max(.5,sideAmount*sideAmount+(1-sideAmount)*(1-sideAmount)));
    float3 grounded=N/max(dot(N,faceN),.48)-faceN;
    float3 rockDetail=lerp(grounded*(1.0+.72*sideAmount),tangentSlope*1.52,sideAmount)*rms;
    N=normalize(faceN+rockDetail*(1+.16*sideAmount));
    matter=lerp(matter,float3(faceAR,1),sideAmount);
    // Reduce periodic rock repetition with low-frequency, world-anchored variations.
    float banding=CloudNoise(float3(i.world.xz*.103,i.world.y*.22));
    faceColour*=.90+.19*banding;
    // Darken cavities using the existing material's occlusion, not a painted shadow.
    faceColour*=lerp(.72,1.035,saturate(faceAR.x));
    matter.x=pow(saturate(matter.x),1+.42*sideAmount);
    // Preserve the broad weathering and deep cracks. Taper the top projection to zero at vertical.
    float pigment=sideAmount*lerp(.49,1.0,smoothstep(.60,.80,1-faceN.y));
    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);
  }



 float4 plant=float4(c[1],c[2],c[3],c[4]),capMat=float4(c[5],c[6],c[7],c[8]);
 float fieldView=1-smoothstep(85,220,distance(cameraPosition,i.world));
 float2 soilP=i.world.xz;
 float shoreH=i.world.y-17.5;
 float shelter=CloudNoise(float3(soilP*.108,9.8));
 float2 contour=soilP+float2(1.6,-1.1)*(shelter-.5);
 float strawN=CloudNoise(float3(contour*float2(.28,.43),5.13));
 float microN=CloudNoise(float3(soilP*1.91,1.82));
 float scatterN=.46*shelter+.34*strawN+.20*microN;
 float greenMix=saturate(plant.y+plant.z*(1-plant.y))*(1-plant.w)*(1-capMat.x)*(1-capMat.y)*(1-capMat.z)*(1-capMat.w);
 float dryMix=smoothstep(.32,.71,scatterN);
 float3 fieldHue=lerp(float3(.89,1.025,.95),float3(1.18,1.115,.96),dryMix);
 albedo.rgb*=lerp(1.0.xxx,fieldHue*(.93+.19*microN),greenMix*fieldView);
 float woodlandRim=smoothstep(.025,.42,forest)*(1-smoothstep(.48,.87,forest));
 float needles=woodlandRim*greenMix*fieldView*(1-own)*smoothstep(.39,.66,scatterN)*smoothstep(.66,.96,faceN.y);
 albedo.rgb*=lerp(1.0.xxx,float3(1.22,1.02,.86),needles);
 float bareBeach=(1-plant.y)*(1-plant.z)*(1-plant.w)*(1-capMat.x)*(1-capMat.y)*(1-capMat.z)*(1-capMat.w);
 float strand=shoreH+.22*(shelter-.5)+.08*(microN-.5);
 float swash=(1-smoothstep(.09,.47,strand))*smoothstep(-.35,.03,strand);
 float dryEdge=smoothstep(.23,.78,strand)*(1-smoothstep(1.65,2.75,strand));
 float sandAmt=bareBeach*fieldView*smoothstep(.69,.96,faceN.y);
 float3 beachHue=lerp(float3(.80,.83,.86),float3(1.05,1.03,1.0),smoothstep(.25,.68,scatterN));
 albedo.rgb*=lerp(1.0.xxx,beachHue*(1-.06*swash+.06*dryEdge),sandAmt);
 float minerals=smoothstep(.24,.74,.68*CloudNoise(float3(soilP*.27,i.world.y*.62))+.32*microN);
 float brokenRock=saturate(capMat.z+capMat.w)*fieldView;
 albedo.rgb*=lerp(1.0.xxx,lerp(float3(.87,.9,.93),float3(1.085,1.05,1.01),minerals),brokenRock);
 matter.y=lerp(matter.y,max(.71,matter.y),brokenRock*.83);

 // Near stone, ridged grain in world space. Fade subpixel detail at grazing angles too.
 float slabPixel=max(length(ddx(i.world)),length(ddy(i.world)));
 float slabWeight=(1-smoothstep(.012,.047,slabPixel))*(1-smoothstep(9,32,distance(cameraPosition,i.world)));
 slabWeight*=max(brokenRock,smoothstep(.035,.24,1-faceN.y)*(1-greenMix))*smoothstep(.05,.84,shoreH);
 [branch] if(slabWeight>.001){
   float3 seamP=float3(.86*i.world.x+.51*i.world.z,i.world.y+.19*i.world.x,.86*i.world.z-.51*i.world.x);
   float bed=CloudNoise(seamP*float3(6,18,8)+microN*1.4);
   float chip=CloudNoise(i.world*28+bed*.52);
   float quartz=smoothstep(.61,.88,chip)*smoothstep(.36,.68,bed);
   float fissure=1-smoothstep(.12,.39,bed);
   float grain=.41*(chip-.5)+.17*quartz-.20*fissure+.013;
   albedo.rgb*=1+slabWeight*grain;
   float3 flake=float3(chip-.5,.18*(bed-.5),bed-.5);
   N=normalize(N+.24*slabWeight*(flake-dot(flake,N)*N));
 }

 
)hlsl";

// [setonsv123] Her second part (v123) as written, each in place of a part of the first one's blocks above (Swapped): her
// land masks for the mesas, knoll, fissure and scree apron (kGroundMesa: from its landP through the apron); her layers'
// shares and rock wall mask for the cliffs and the bank's wall (kGroundCliff), her rock paint for the surround's cliffs
// (kSurCliff: from faceDx through the projection). Her numbers from her look's prefix (AstraLook::Prefix).
const char kMesaV123[] = R"hlsl(float2 landP=xz.x>ast_mapExtent.x*.5?xz:ast_mapExtent-xz;
  float2 ridgeP=landP-ast_faultOrigin;
  float2 astSide=float2(-ast_faultAxis.y,ast_faultAxis.x);
  float2 ridgeST=float2(dot(ridgeP,ast_faultAxis),dot(ridgeP,astSide));
  float astH=i.world.y-astSea;
  float4 astLand=astLandA.SampleLevel(samplerLinearClamp,xz/ast_mapExtent,0);
  float mesa=astLand.g*smoothstep(ast_mesaAboveWater.x,ast_mesaAboveWater.y,astH);
  float knoll=astLandB.SampleLevel(samplerLinearClamp,xz/ast_mapExtent,0).r*smoothstep(ast_knollAboveWater.x,ast_knollAboveWater.y,astH);
  [branch] if(mesa+knoll>.001) {
    float2 s=ridgeST;
    float crags=CloudNoise(float3(s*float2(.19,.32),5.3));
    float cracks=CloudNoise(float3(s*float2(.63,.91),1.3));
    float arcs=CloudNoise(float3(s*float2(.085,.16),13.1));
    float2 wander=float2(crags-.5,arcs-.5)*5.7+float2(cracks-.5,crags-.5)*2.2;
    float2 offsetXZ=(ast_faultAxis*wander.x+astSide*wander.y)*(xz.x>ast_mapExtent.x*.5?1:-1);
    float2 q=uv+offsetXZ*mapSize.zw;
    float4 shelfLow=LayersHere(saturate(maskLow.SampleLevel(samplerLinearClamp,q,0)*2-1),1);
    float4 shelfHigh=LayersHere(saturate(maskHigh.SampleLevel(samplerLinearClamp,q,0)*2-1),5);
    float chip=smoothstep(.50,.73,.42*crags+.31*cracks+.27*arcs);
    // Broad grass tongues and isolated outcrops follow the long axis of each mesa.
    float strata = CloudNoise(float3(s*float2(.083,.28),27.6));
    float flank = smoothstep(.38,.68,.45*strata+.32*arcs+.23*cracks);
    float grassTongue = smoothstep(.54,.73,.59*arcs+.41*crags);
    float shoulder = smoothstep(.59,.95, sqrt(saturate(1-dot(normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1,normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1))));
    float band=saturate(mesa+.54*knoll)*smoothstep(.42,.83, sqrt(saturate(1-dot(normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1,normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1))))*(1-smoothstep(110,240,distance(i.world,cameraPosition)));
    float keepGravel=smoothstep(.34,.96,high.y);
    band*=1-.55*keepGravel;
    low=lerp(low,shelfLow,.79*band);
    high=lerp(high,shelfHigh,.79*band);
    high.y=lerp(high.y,1,chip*band*.85);
    high.z=max(high.z,band*smoothstep(.52,.75,.61*crags+.39*cracks)*.84);
    low.z=max(low.z,band*.44*smoothstep(.34,.70,arcs));
    float t=band*shoulder*grassTongue*.86;
    low.y=lerp(low.y,1,t);
    low.w*=1-t;
    high.yzw*=1-t;
    float exposed=band*shoulder*flank*.84;
    high.y=max(high.y,exposed*.82);
    high.w=max(high.w,exposed*smoothstep(.26,.73,crags)*.84);
    // Run turf across some shelves. Split the old ring with a diagonal seam of gravel.
    float2 ridgeLine=float2(s.x + 2.5*(cracks-.5),s.y + 2.0*(crags-.5));
    float patch=CloudNoise(float3(ridgeLine*float2(.072,.21),43.8));
    float broken=smoothstep(.35,.65, .59*patch+.26*cracks+.15*strata);
    float fill=band*shoulder*broken;
    low.y=lerp(low.y,1,fill);
    low.z=lerp(low.z,.18,fill*.7);
    low.w*=1-.86*fill;
    high.yzw*=1-.94*fill;
    float fissure=astLandA.SampleLevel(samplerLinearClamp,(landP+ast_faultAxis*2.5*(cracks-.5)+astSide*2.0*(crags-.5))/ast_mapExtent,0).b;
    high.y=max(high.y,mesa*fissure*shoulder*(.6+.32*cracks));
    rawLow=low;rawHigh=high;
  }
  // Broken fans of small stones collect at the base of this bluff. Trace the
  // rising ground to keep them against the cliff and leave the open field clear.
  float apronArea=astLand.r*(1-smoothstep(ast_screeAboveWater.z,ast_screeAboveWater.w,astH))*smoothstep(ast_screeAboveWater.x,ast_screeAboveWater.y,astH);
  [branch] if(apronArea>.001){
    float2 inward=normalize(float2(.56,-.83));
    float2 probe=landP+inward*4.8;
    float back=HeightBilinear(probe);
    float2 tilt=normalMap.SampleLevel(samplerLinearClamp,uv,0).ag*2-1;
    float surface=sqrt(saturate(1-dot(tilt,tilt)));
    float deposition=smoothstep(.55,4.7,back-i.world.y)*smoothstep(.42,.84,surface);
    float fans=CloudNoise(float3(ridgeST*float2(.35,.17),8.17));
    float grains=CloudNoise(float3(landP*1.2,5.19));
    float spread=apronArea*deposition*smoothstep(.30,.68,.68*fans+.32*grains);
    // Let isolated patches of turf show through, with exposed soil between stones.
    low.w=max(low.w,spread*.72);
    high.y=max(high.y,spread*.99);
    rawLow.w=lerp(rawLow.w,low.w,spread);
    rawHigh.y=lerp(rawHigh.y,high.y,spread);
  }
)hlsl";
const char kCliffV123[] = R"hlsl(float3 faceDx = ddx(i.world) * exp2(temporal.x);
  float3 faceDy = ddy(i.world) * exp2(temporal.x);
  float3 faceN = normalize(base);
  float astShares[9]={0,low.x,low.y,low.z,low.w,high.x,high.y,high.z,high.w};
  float astPale=astShares[AST_PALE];
  float rockCoverage=saturate(astShares[AST_DARK]+astPale*(1-astShares[AST_DARK]));
  float sideAmount = rockCoverage * smoothstep(0.36,0.68,1.0-faceN.y) * smoothstep(ast_cliffBandAboveWater.x,ast_cliffBandAboveWater.y,i.world.y-astSea);
  float astHeight=i.world.y-astSea;
  float wallBand=astLandA.SampleLevel(samplerLinearClamp,i.world.xz/ast_mapExtent,0).a*smoothstep(ast_wallAboveWater.x,ast_wallAboveWater.y,astHeight)*(1-smoothstep(ast_wallAboveWater.z,ast_wallAboveWater.w,astHeight));
  sideAmount=max(sideAmount,wallBand*.86*smoothstep(.12,.53,1-faceN.y));
  [branch] if (sideAmount>0.001 && albedoTile[AST_DARK].y>0.5) {
    float2 sideWeights = pow(abs(faceN.xz),7);
    sideWeights /= max(0.0001,sideWeights.x+sideWeights.y);
    float3 faceColour=0, faceSlope=0;
    float2 faceAR=0;
    float pale=saturate(.04+.94*astPale);
    [unroll] for (int wallAxis=0;wallAxis<2;wallAxis++) {
      float3 faceU=wallAxis==0?float3(0,0,1):float3(1,0,0);
      float3 faceV=float3(0,-1,0);
      // Turn the bedding away from plumb without scaling one axis more than the other.
      float3 axisU=faceU;
      float roll=wallAxis==0 ? -.38 : .27;
      faceU=cos(roll)*axisU+sin(roll)*faceV;
      faceV=-sin(roll)*axisU+cos(roll)*faceV;
      float2 faceUV=float2(dot(i.world,faceU),dot(i.world,faceV));
      float2 faceX=float2(dot(faceDx,faceU),dot(faceDx,faceV)), faceY=float2(dot(faceDy,faceU),dot(faceDy,faceV));
      float wt=sideWeights[wallAxis];
      [branch] if(wt>0.001) {
        [unroll] for(int astI=0;astI<2;astI++) {
          const int rk=astI==0?AST_DARK:AST_PALE;
          float part=wt*(rk==AST_DARK?1-pale:pale);
          [branch] if(part>0.00001) {
            float tileA=albedoTile[rk].x*1.48, tileN=normalTile[rk].x*1.48;
            float3 mineral=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*tileA,faceY*tileA).rgb;
            float3 mineralMean=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*(tileA*5),faceY*(tileA*5)).rgb;
            float closeRock=1-smoothstep(.09,.42,max(length(faceX),length(faceY)));
            faceColour+=part*saturate(mineral+clamp(mineral-mineralMean,-.14,.14)*(.63*closeRock));
            faceAR+=part*materialMaps.SampleGrad(samplerAniso,float3(faceUV*tileA,rk),faceX*tileA,faceY*tileA).rg;
            float3 localN=LayerNormal(normalMaps[rk].SampleGrad(samplerAniso,faceUV*tileN,faceX*tileN,faceY*tileN),normalTile[rk].y).xyz;
            faceSlope+=part*(faceU*localN.x+faceV*localN.y)/max(localN.z,0.45);
          }
        }
      }
    }
    float3 tangentSlope=faceSlope-faceN*dot(faceN,faceSlope);

    // Preserve original small normals on ledges. The two orientations lose contrast
    // when averaged, so recover the RMS length of the detail during the transition.


    float rms=rsqrt(max(.5,sideAmount*sideAmount+(1-sideAmount)*(1-sideAmount)));
    float3 grounded=N/max(dot(N,faceN),.48)-faceN;
    float3 rockDetail=lerp(grounded*(1.0+.72*sideAmount),tangentSlope*1.52,sideAmount)*rms;
    N=normalize(faceN+rockDetail*(1+.16*sideAmount));
    matter=lerp(matter,float3(faceAR,1),sideAmount);
    // Reduce periodic rock repetition with low-frequency, world-anchored variations.
    float banding=CloudNoise(float3(i.world.xz*.103,i.world.y*.22));
    faceColour*=.90+.19*banding;
    // Darken cavities using the existing material's occlusion, not a painted shadow.
    faceColour*=lerp(.72,1.035,saturate(faceAR.x));
    matter.x=pow(saturate(matter.x),1+.42*sideAmount);
    // Preserve the broad weathering and deep cracks. Taper the top projection to zero at vertical.
    float pigment=sideAmount*lerp(.49,1.0,smoothstep(.60,.80,1-faceN.y));
    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);
  }
)hlsl";
const char kSurCliffV123[] = R"hlsl(float3 faceDx = ddx(i.world) * exp2(temporal.x);
  float3 faceDy = ddy(i.world) * exp2(temporal.x);
  float3 faceN = normalize(base);
  float rockCoverage=astRock.SampleLevel(samplerLinearClamp,(i.world.xz-ast_surroundOrigin)/ast_surroundExtent,0).r;
  float astPale=c[AST_PALE];
  float sideAmount = rockCoverage * smoothstep(0.36,0.68,1.0-faceN.y) * smoothstep(ast_cliffBandAboveWater.x,ast_cliffBandAboveWater.y,i.world.y-astSea);
  [branch] if (sideAmount>0.001 && albedoTile[AST_DARK].y>0.5) {
    float2 sideWeights = pow(abs(faceN.xz),7);
    sideWeights /= max(0.0001,sideWeights.x+sideWeights.y);
    float3 faceColour=0, faceSlope=0;
    float2 faceAR=0;
    float pale=saturate(.04+.94*astPale);
    [unroll] for (int wallAxis=0;wallAxis<2;wallAxis++) {
      float3 faceU=wallAxis==0?float3(0,0,1):float3(1,0,0);
      float3 faceV=float3(0,-1,0);
      // Turn the bedding away from plumb without scaling one axis more than the other.
      float3 axisU=faceU;
      float roll=wallAxis==0 ? -.38 : .27;
      faceU=cos(roll)*axisU+sin(roll)*faceV;
      faceV=-sin(roll)*axisU+cos(roll)*faceV;
      float2 faceUV=float2(dot(i.world,faceU),dot(i.world,faceV));
      float2 faceX=float2(dot(faceDx,faceU),dot(faceDx,faceV)), faceY=float2(dot(faceDy,faceU),dot(faceDy,faceV));
      float wt=sideWeights[wallAxis];
      [branch] if(wt>0.001) {
        [unroll] for(int astI=0;astI<2;astI++) {
          const int rk=astI==0?AST_DARK:AST_PALE;
          float part=wt*(rk==AST_DARK?1-pale:pale);
          [branch] if(part>0.00001) {
            float tileA=albedoTile[rk].x*1.48, tileN=normalTile[rk].x*1.48;
            float3 mineral=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*tileA,faceY*tileA).rgb;
            float3 mineralMean=albedoMaps[rk].SampleGrad(samplerAniso,faceUV*tileA,faceX*(tileA*5),faceY*(tileA*5)).rgb;
            float closeRock=1-smoothstep(.09,.42,max(length(faceX),length(faceY)));
            faceColour+=part*saturate(mineral+clamp(mineral-mineralMean,-.14,.14)*(.63*closeRock));
            faceAR+=part*materialMaps.SampleGrad(samplerAniso,float3(faceUV*tileA,rk),faceX*tileA,faceY*tileA).rg;
            float3 localN=LayerNormal(normalMaps[rk].SampleGrad(samplerAniso,faceUV*tileN,faceX*tileN,faceY*tileN),normalTile[rk].y).xyz;
            faceSlope+=part*(faceU*localN.x+faceV*localN.y)/max(localN.z,0.45);
          }
        }
      }
    }
    float3 tangentSlope=faceSlope-faceN*dot(faceN,faceSlope);

    // Preserve original small normals on ledges. The two orientations lose contrast
    // when averaged, so recover the RMS length of the detail during the transition.


    float rms=rsqrt(max(.5,sideAmount*sideAmount+(1-sideAmount)*(1-sideAmount)));
    float3 grounded=N/max(dot(N,faceN),.48)-faceN;
    float3 rockDetail=lerp(grounded*(1.0+.72*sideAmount),tangentSlope*1.52,sideAmount)*rms;
    N=normalize(faceN+rockDetail*(1+.16*sideAmount));
    matter=lerp(matter,float3(faceAR,1),sideAmount);
    // Reduce periodic rock repetition with low-frequency, world-anchored variations.
    float banding=CloudNoise(float3(i.world.xz*.103,i.world.y*.22));
    faceColour*=.90+.19*banding;
    // Darken cavities using the existing material's occlusion, not a painted shadow.
    faceColour*=lerp(.72,1.035,saturate(faceAR.x));
    matter.x=pow(saturate(matter.x),1+.42*sideAmount);
    // Preserve the broad weathering and deep cracks. Taper the top projection to zero at vertical.
    float pigment=sideAmount*lerp(.49,1.0,smoothstep(.60,.80,1-faceN.y));
    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);
  }
)hlsl";

// An edit: `what` put before the one `anchor` (in its place when `replace`).
struct Edit {
  const char* anchor;
  const char* what;
  bool replace;
};

// The edits made to a copy, the source replaced only if every anchor is there once; else one line and the source left alone.
bool Splice(std::string* source, const Edit* edits, int count, const char* which) {
  std::string s = *source;
  for (int k = 0; k < count; ++k) {
    const std::string anchor = edits[k].anchor;
    const size_t at = s.find(anchor);
    if (at == std::string::npos || s.find(anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: Astra's SETONS_R: ground: a shader's source is not as expected (%s, edit %d of %d): left as it is\n", which, k + 1,
              count);
      return false;
    }
    if (edits[k].replace) s.erase(at, anchor.size());
    s.insert(at, edits[k].what + 1);  // (+ 1: the raw string's first line break)
  }
  *source = s;
  return true;
}

// [setonsv123] `block` with its part from `from` through `through` (each there once, in that order) given over to `hers`;
// empty when it is not so.
std::string Swapped(const char* block, const char* from, const char* through, const char* hers) {
  const std::string s = block;
  const size_t a = s.find(from), b = s.find(through);
  if (a == std::string::npos || b == std::string::npos || b < a || s.find(from, a + 1) != std::string::npos ||
      s.find(through, b + 1) != std::string::npos)
    return {};
  return s.substr(0, a) + hers + s.substr(b + std::strlen(through));
}

// [setonsv123] Her look's numbers (AstraLook::Prefix) and her masks, declared at `slot` on (each `names` one more).
std::string V123Head(const AstraLook& look, int slot, std::initializer_list<const char*> names) {
  std::string head = look.Prefix();
  for (const char* name : names) head += "Texture2D " + std::string(name) + " : register(t" + std::to_string(slot++) + ");\n";
  return head;
}

}  // namespace

bool ApplySetonsAstraGround(std::string* source, bool on, const AstraLook* v123, int landSlot) {
  if (!on) return true;
  // [setonsv123] her blocks in place of the first part's point math, where her look was read and her masks have slots
  std::string mesa = kGroundMesa, cliff = kGroundCliff;
  bool hers = v123 && v123->enabled && landSlot >= 0;
  if (hers) {
    mesa = Swapped(kGroundMesa, "float2 landP=xz.x>512?xz:float2(1024,1024)-xz;\n",
                   "    rawHigh.y=lerp(rawHigh.y,high.y,spread);\n  }\n", kMesaV123);
    cliff = Swapped(kGroundCliff, "float3 faceDx = ddx(i.world) * exp2(temporal.x);\n",
                    "    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);\n  }\n", kCliffV123);
    if (mesa.empty() || cliff.empty()) {  // (not as expected: the first part's blocks)
      fprintf(stderr, "render: Astra's SETONS_R: ground: her v123 blocks do not fit the terrain's first ones: those stand\n");
      mesa = kGroundMesa, cliff = kGroundCliff, hers = false;
    }
  }
  const Edit edits[] = {
      {"  // (read with the place's own steps, so that a layer can be skipped where it is not there at all:\n", mesa.c_str(), false},
      {"  // under water: tinted toward the ramp's colour by depth\n", cliff.c_str(), false},
  };
  if (!Splice(source, edits, static_cast<int>(sizeof edits / sizeof edits[0]), "the terrain's")) return false;
  if (hers) source->insert(0, V123Head(*v123, landSlot, {"astLandA", "astLandB"}));
  return true;
}

bool ApplySetonsAstraSurround(std::string* source, bool on, const AstraLook* v123, int rockSlot) {
  if (!on) return true;
  std::string cliff = kSurCliff;  // [setonsv123] (her cliffs by her rock paint, as the terrain's)
  bool hers = v123 && v123->enabled && rockSlot >= 0;
  if (hers) {
    cliff = Swapped(kSurCliff, "float3 faceDx = ddx(i.world) * exp2(temporal.x);\n",
                    "    albedo.rgb=lerp(albedo.rgb,faceColour,pigment);\n  }\n", kSurCliffV123);
    if (cliff.empty()) {
      fprintf(stderr, "render: Astra's SETONS_R: ground: her v123 block does not fit the surround's first one: that stands\n");
      cliff = kSurCliff, hers = false;
    }
  }
  const Edit edits[] = {
      {"  float above = 0, most = 0;\n", kSurMeadow, false},
      {"    raw[j] = c[j] > 0.002 ? 0.5 + 0.5 * c[j] : 0;\n", kSurRaw, true},
      {"    raw[rimLayer] = c[rimLayer] > 0.002 ? 0.5 + 0.5 * c[rimLayer] : 0;\n", kSurRimRaw, true},
      {"    [branch] if (albedoTile[n].y > 0.5 && raw[n] > 0.002) { \\\n", kSurRich, false},
      {"    float3 detail = float3(n.x, sqrt(saturate(1 - dot(n.xy, n.xy))), n.y);\n", kSurTurf, false},
      {"  float relief = micro + lift * grain * (1 - own);\n", kSurRelief, true},
      {"  // a rough, non-metal surface, as the map's ground; a slope a little darker in its creases (as the block-out's), not\n", cliff.c_str(), false},
  };
  if (!Splice(source, edits, static_cast<int>(sizeof edits / sizeof edits[0]), "the surround's")) return false;
  if (hers) source->insert(0, V123Head(*v123, rockSlot, {"astRock"}));
  return true;
}

}  // namespace render
