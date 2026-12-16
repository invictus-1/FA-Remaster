// [setonsv123] Astra's SETONS_R, its second part (her delivery v123): the numbers of her look (SETONS_R_astra_look.json) and
// her painted masks (the streams' swift water, pools, fall feet and wet stone; the mesas, scree, fissures and rock walls; the
// surround's rock), read once per world of her SETONS_R (World::astraMap) from the render-only root
// (/remastered-maps/SETONS_R/astra/, remasters.h) and made textures. AstraLook and AstraMasks are hers as written; AstraSetons
// reads and uploads them. Nothing of it without her SETONS_R, or when a file is missing or not as expected (then the first
// part's shapes stand: look.enabled false).
#pragma once

#include "gfx.h"
#include "json.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace render {
struct AstraLook {
 bool enabled=false;
 float rimFill=0;
 float greyFill=0;
 float haze=0;
 float lowFog=0;
 float shaftsNear=0;
 float shaftsFar=0;
 float cloudShadow=0;
 float poolAboveWater=0;
 float pourLength=0;
 float pourUnder=0;
 float pourStep=0;
 float mapExtent[2]{};
 float surroundOrigin[2]{};
 float surroundExtent[2]{};
 float rockLayers[2]{};
 float faultOrigin[2]{};
 float faultAxis[2]{};
 float cliffBandAboveWater[2]{};
 float mesaAboveWater[2]{};
 float knollAboveWater[2]{};
 float screeAboveWater[4]{};
 float wallAboveWater[4]{};
 // Caller supplies the map's water elevation and the resolved, optional JSON text.
 bool Load(const std::string& text,bool requested,bool masksReady,float sea) {
  *this=AstraLook{};
  if(!requested||!masksReady||!std::isfinite(sea)||text.empty())return false;
  JsonValue j;std::string error;
  if(!ReadJson(text,&j,&error)||j["version"].NumberOr(-1)!=1)return false;
  auto one=[](const JsonValue& v,float& f){
   if(v.kind!=JsonValue::Number||!std::isfinite(v.number)||std::abs(v.number)>65536)return false;
   f=float(v.number);return true;
  };
  auto many=[&](const char* k, auto& data){
   const auto& v=j[k];if(v.kind!=JsonValue::Array||v.items.size()!=sizeof(data)/sizeof(float))return false;
   for(size_t n=0;n<v.items.size();++n)if(!one(v.items[n],data[n]))return false;
   return true;
  };
  if(!one(j["rimFill"],rimFill))return false;
  if(!one(j["greyFill"],greyFill))return false;
  if(!one(j["haze"],haze))return false;
  if(!one(j["lowFog"],lowFog))return false;
  if(!one(j["shaftsNear"],shaftsNear))return false;
  if(!one(j["shaftsFar"],shaftsFar))return false;
  if(!one(j["cloudShadow"],cloudShadow))return false;
  if(!one(j["poolAboveWater"],poolAboveWater))return false;
  if(!one(j["pourLength"],pourLength))return false;
  if(!one(j["pourUnder"],pourUnder))return false;
  if(!one(j["pourStep"],pourStep))return false;
  if(!many("mapExtent",mapExtent))return false;
  if(!many("surroundOrigin",surroundOrigin))return false;
  if(!many("surroundExtent",surroundExtent))return false;
  if(!many("rockLayers",rockLayers))return false;
  if(!many("faultOrigin",faultOrigin))return false;
  if(!many("faultAxis",faultAxis))return false;
  if(!many("cliffBandAboveWater",cliffBandAboveWater))return false;
  if(!many("mesaAboveWater",mesaAboveWater))return false;
  if(!many("knollAboveWater",knollAboveWater))return false;
  if(!many("screeAboveWater",screeAboveWater))return false;
  if(!many("wallAboveWater",wallAboveWater))return false;
  for(float f:rockLayers)if(f<1||f>8||std::floor(f)!=f)return false;
  if(rockLayers[0]==rockLayers[1]||std::abs(std::hypot(faultAxis[0],faultAxis[1])-1)>.001f)return false;
  for(int k=0;k<2;++k)if(mapExtent[k]<=0||surroundExtent[k]<=0)return false;
  for(float v:{rimFill,greyFill,haze,lowFog,shaftsNear,shaftsFar,cloudShadow})if(v<0||v>1)return false;
  for(auto b:{mesaAboveWater,knollAboveWater,screeAboveWater,wallAboveWater,cliffBandAboveWater})if(b[0]>=b[1])return false;
  for(auto b:{screeAboveWater,wallAboveWater})if(b[1]>=b[2]||b[2]>=b[3])return false;
  if(pourLength<=0||pourLength>8||pourStep<.05f||pourStep>.5f||pourUnder<=0||pourUnder>=pourLength)return false;
  water=sea;enabled=true;return true;
 }
 float water=0;
 // Prefix only the opt-in shader strings. Layer numbers are compile-time constants.
 std::string Prefix()const {
  if(!enabled)return {};
  std::ostringstream o;o.imbue(std::locale::classic());o<<std::fixed<<std::setprecision(8);
  o<<"static const float astSea="<<water<<";\n";
  o<<"#define AST_DARK "<<int(rockLayers[0])<<"\n#define AST_PALE "<<int(rockLayers[1])<<"\n";
  o<<"static const float ast_poolAboveWater="<<poolAboveWater<<";\n";
  o<<"static const float2 ast_mapExtent=float2("<<mapExtent[0]<<","<<mapExtent[1]<<");\n";
  o<<"static const float2 ast_surroundOrigin=float2("<<surroundOrigin[0]<<","<<surroundOrigin[1]<<");\n";
  o<<"static const float2 ast_surroundExtent=float2("<<surroundExtent[0]<<","<<surroundExtent[1]<<");\n";
  o<<"static const float2 ast_faultOrigin=float2("<<faultOrigin[0]<<","<<faultOrigin[1]<<");\n";
  o<<"static const float2 ast_faultAxis=float2("<<faultAxis[0]<<","<<faultAxis[1]<<");\n";
  o<<"static const float2 ast_cliffBandAboveWater=float2("<<cliffBandAboveWater[0]<<","<<cliffBandAboveWater[1]<<");\n";
  o<<"static const float2 ast_mesaAboveWater=float2("<<mesaAboveWater[0]<<","<<mesaAboveWater[1]<<");\n";
  o<<"static const float2 ast_knollAboveWater=float2("<<knollAboveWater[0]<<","<<knollAboveWater[1]<<");\n";
  o<<"static const float4 ast_screeAboveWater=float4("<<screeAboveWater[0]<<","<<screeAboveWater[1]<<","<<screeAboveWater[2]<<","<<screeAboveWater[3]<<");\n";
  o<<"static const float4 ast_wallAboveWater=float4("<<wallAboveWater[0]<<","<<wallAboveWater[1]<<","<<wallAboveWater[2]<<","<<wallAboveWater[3]<<");\n";
  return o.str();
 }
};
} // namespace render

namespace render {
// Fixed resource layout for look version 1. No I/O or graphics API dependencies.
// read(stem, side, bytes) resolves only the requested map's decoded R8 plane.
// For the exterior stem use MAP_surround_astra_rock.png, else MAP_astra_STEM.png.
struct AstraMasks {
 struct Plane { unsigned side=0, channels=0; std::vector<uint8_t> pixels; };
 Plane streamA, streamB, landA, landB, exterior;
 template<class ReadGrey>
 bool Pack(const std::string& text,ReadGrey&& read){
  *this=AstraMasks{};
  JsonValue j;std::string error;
  if(!ReadJson(text,&j,&error)||j["version"].NumberOr(-1)!=1)return false;
  AstraMasks tmp;
  auto group=[&](const char* name,Plane& dst,unsigned n,unsigned c,std::array<const char*,4> expected){
   const auto& a=j["packRGBA"][name];
   if(a.kind!=JsonValue::Array||a.items.size()!=4)return false;
   for(unsigned k=0;k<4;++k){
    if(k>=c){if(a.items[k].kind!=JsonValue::Null)return false;continue;}
    if(a.items[k].kind!=JsonValue::String||a.items[k].text!=expected[k])return false;
   }
   const size_t count=size_t(n)*n;
   dst.side=n;dst.channels=c;
   dst.pixels.resize(count*c);
   for(unsigned k=0;k<c;++k){
    std::vector<uint8_t> plane;
    if(!read(expected[k],n,plane)||plane.size()!=count)return false;
    for(size_t i=0;i<count;++i)dst.pixels[c*i+k]=plane[i];
   }
   return true;
  };
  if(!group("streamA",tmp.streamA,2048,4,{"swift","pool","fallfoot","outletstone"})||
     !group("streamB",tmp.streamB,2048,2,{"sink","join"})||
     !group("landA",tmp.landA,1024,4,{"scree","turftongue","fissure","rockwall"})||
     !group("landB",tmp.landB,1024,1,{"knoll"})||
     !group("exterior",tmp.exterior,3072,1,{"surround_astra_rock"}))return false;
  *this=std::move(tmp);return true;
 }
};
}

namespace render {

// [setonsv123] (World) her look and masks for one world of her SETONS_R. Open reads `read(name)` (a file of
// /remastered-maps/SETONS_R/astra/) and makes the five textures (linear, one level: her shaders read level 0); look.enabled
// only when all of it was read and made. Close lets go of them.
struct AstraSetons {
  AstraLook look;
  gfx::Texture streamA, streamB, landA, landB, rock;  // (RGBA8, RG8, RGBA8, R8, R8; sides 2048, 2048, 1024, 1024, 3072)
  bool Open(gfx::Device* device, const std::function<std::optional<std::string>(const std::string&)>& read, float sea,
            std::string* why);
  void Close(gfx::Device* device);
  bool on() const { return look.enabled; }
};

}  // namespace render
