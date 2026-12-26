// The Options' graphics-memory strip's numbers (ours; Chris's wish of 2026-11-14: "a small vram calculator spot that
// tells you how much vram it'll eat and if too much is on it'll recommend to lower a few settings"; ui/REQUESTS.md 57,
// the renderer's WorldPicture::EstimateCardMemory and CardMemory, render 106f227f). The strip itself is Lua: the Options
// dialog's hook (data/hook/lua/ui/dialogs/options.lua). The original game has no such thing.
#include "user/user_state.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "core/log.h"
#include "script/script_state.h"
#include "user/bindings.h"
#ifdef MOHO64UI_WORLD_PICTURE
#include "render/world_picture.h"
#endif
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#endif

namespace moho::ui {
namespace {

#ifdef MOHO64UI_WORLD_PICTURE
// (a field of the choice's table: its number, or `otherwise`; a truth value counts as 1 / 0)
double Field(lua_State* L, int t, const char* name, double otherwise) {
  lua_pushstring(L, name);
  lua_gettable(L, t);
  double v = otherwise;
  if (lua_isnumber(L, -1)) v = lua_tonumber(L, -1);
  else if (lua_isboolean(L, -1)) v = lua_toboolean(L, -1) ? 1 : 0;
  lua_pop(L, 1);
  return v;
}

// moho64ui_CardMemoryEstimate(choice) -> { total = MB, margin = MB, parts = { {id, name, mb, measured}, ... } }: the
// renderer's estimate of the card's memory for a set of settings (pure arithmetic; any time, no picture needed).
// `choice` holds plain values as the renderer's CardMemoryChoice: width, height, upscale, temporalUpscale,
// frameGeneration, samples, textureDetail (0 High, 1 Medium, 2 Low), rayTracing, shadowSize (4096 / 2048 / 1024; 0
// off), softShadows, atmosphere, groundDetail, weatherEffects, realOcean, surround, textureStreaming (the side: 512 on, 0 or less
// off; the renderer's request 101), deepClouds, effectsLight (its request 104), gameSize ("small", "medium", "large"), snowBake (on / off).
// A part with mb 0 and measured false is NOT COUNTED YET (never free: the strip says so).
// Ours on top of the renderer's parts: "snow_bake", Snow Bake's map-wide texture (WorldPicture::SetSnowBake, render
// [snowswitch], its request 99; the renderer's figures: two bytes a texel, two texels a world unit each way, 8 MB on a map
// 1024 units wide such as Seton's, 32 MB at 2048, at most 128 MB, only on maps with lying snow). Counted at 32 MB (a map
// 2048 wide, as the strip counts the large case) while on, 0 off; 10 % of it into the margin as the renderer's measured
// parts. Until the renderer's estimate has a part of its own for it.
constexpr double kSnowBakeMB = 32.0;  // (Snow Bake's texture on a map 2048 units wide: see above)
int l_CardMemoryEstimate(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  render::WorldPicture::CardMemoryChoice c;
  c.width = static_cast<int>(Field(L, 1, "width", c.width));
  c.height = static_cast<int>(Field(L, 1, "height", c.height));
  c.upscale = static_cast<float>(Field(L, 1, "upscale", c.upscale));
  c.temporalUpscale = Field(L, 1, "temporalUpscale", c.temporalUpscale ? 1 : 0) != 0;
  c.frameGeneration = Field(L, 1, "frameGeneration", c.frameGeneration ? 1 : 0) != 0;
  c.samples = static_cast<int>(Field(L, 1, "samples", c.samples));
  c.textureDetail = static_cast<int>(Field(L, 1, "textureDetail", c.textureDetail));
  c.rayTracing = Field(L, 1, "rayTracing", c.rayTracing ? 1 : 0) != 0;
  c.shadowSize = static_cast<int>(Field(L, 1, "shadowSize", c.shadowSize));
  c.softShadows = Field(L, 1, "softShadows", c.softShadows ? 1 : 0) != 0;
  c.atmosphere = Field(L, 1, "atmosphere", c.atmosphere ? 1 : 0) != 0;
  c.groundDetail = Field(L, 1, "groundDetail", c.groundDetail ? 1 : 0) != 0;
  c.weatherEffects = Field(L, 1, "weatherEffects", c.weatherEffects ? 1 : 0) != 0;
  c.realOcean = static_cast<int>(Field(L, 1, "realOcean", c.realOcean));  // (its request 104: -1 not said: counted with the weather effects)
  c.surround = Field(L, 1, "surround", c.surround ? 1 : 0) != 0;
  c.textureStreaming = static_cast<int>(Field(L, 1, "textureStreaming", c.textureStreaming));
  c.deepClouds = static_cast<int>(Field(L, 1, "deepClouds", c.deepClouds));  // (the renderer's numbers: 0 off, 1 full, 2 light; its request 104)
  c.effectsLight = Field(L, 1, "effectsLight", c.effectsLight ? 1 : 0) != 0;
  lua_pushstring(L, "gameSize");
  lua_gettable(L, 1);
  if (lua_isstring(L, -1)) {
    const std::string size = lua_tostring(L, -1);
    if (size == "small") c.gameSize = render::WorldPicture::CardMemoryChoice::GameSize::Small;
    else if (size == "medium") c.gameSize = render::WorldPicture::CardMemoryChoice::GameSize::Medium;
  }
  lua_pop(L, 1);
  render::WorldPicture::CardMemoryEstimate e = render::WorldPicture::EstimateCardMemory(c);
  {
    render::WorldPicture::CardMemoryPart snow;
    snow.id = "snow_bake";
    snow.name = "Snow bake (maps with snow)";
    snow.megabytes = Field(L, 1, "snowBake", 1) != 0 ? kSnowBakeMB : 0;
    snow.measured = true;
    e.parts.push_back(snow);
    e.totalMB += snow.megabytes;
    e.marginMB += 0.10 * snow.megabytes;
  }
  lua_newtable(L);
  lua_pushstring(L, "total");
  lua_pushnumber(L, e.totalMB);
  lua_rawset(L, -3);
  lua_pushstring(L, "margin");
  lua_pushnumber(L, e.marginMB);
  lua_rawset(L, -3);
  lua_pushstring(L, "parts");
  lua_newtable(L);
  for (size_t i = 0; i < e.parts.size(); ++i) {
    const auto& p = e.parts[i];
    lua_newtable(L);
    lua_pushstring(L, "id");
    lua_pushstring(L, p.id ? p.id : "");
    lua_rawset(L, -3);
    lua_pushstring(L, "name");
    lua_pushstring(L, p.name ? p.name : "");
    lua_rawset(L, -3);
    lua_pushstring(L, "mb");
    lua_pushnumber(L, p.megabytes);
    lua_rawset(L, -3);
    lua_pushstring(L, "measured");
    lua_pushboolean(L, p.measured ? 1 : 0);
    lua_rawset(L, -3);
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  lua_rawset(L, -3);
  return 1;
}
#endif

#ifdef _WIN32
// The memory of the hardware adapter with the most of its own, in MB (0: none listed): the fallback where the
// renderer's own WorldPicture::AdapterMemoryMB cannot tell (below). INFERRED to be the card the renderer draws on (on
// a PC with one card, or a laptop whose stronger card has more memory, it is the same).
double LargestAdapterMB() {
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) return 0;
  double best = 0;
  for (UINT i = 0;; ++i) {
    IDXGIAdapter1* adapter = nullptr;
    if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) break;
    DXGI_ADAPTER_DESC1 d = {};
    if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
      best = (std::max)(best, d.DedicatedVideoMemory / 1048576.0);
    adapter->Release();
  }
  factory->Release();
  return best;
}
#endif

// moho64ui_CardMemoryNow() -> { total = MB, budget = MB, used = MB [, adapter = true] } | nil: the card's memory as the picture shown
// sees it now (the renderer's CardMemory: the card's own, or MOHO64UI_CARD_IMITATION's; the budget the system gives
// the program; what it uses). nil without a picture of the world on this thread (a run without the renderer, the
// front end of a run without a window, whose menu background draws on its own thread).
int l_CardMemoryNow(lua_State* L) {
  double total = 0, budget = 0, used = 0;
  const auto& ask = UserState::From(L)->config().cardMemoryNow;
  bool adapter = false;
  if (!ask || !ask(&total, &budget, &used) || total <= 0) {
    // (no picture of the world on this thread: the card's own size alone, from the system's list; budget and use 0)
    total = budget = used = 0;
    // (the renderer's own pick of the adapter, asked of DXGI without a device: WorldPicture::AdapterMemoryMB, render
    // d64904d3, made for this on 2026-11-17; where it cannot tell (0: not Windows, or a build without the renderer)
    // the largest hardware adapter of the system's list stands in, INFERRED the same card)
    static const double listed = [] {
      TakeWantedCard();  // (the card asked for is the one whose memory counts)
      double mb = 0;
#ifdef MOHO64UI_WORLD_PICTURE
      mb = render::WorldPicture::AdapterMemoryMB();
#endif
#ifdef _WIN32
      if (mb <= 0) mb = LargestAdapterMB();
#endif
      return mb;
    }();
    total = listed;
    if (total <= 0) return lua_pushnil(L), 1;
    adapter = true;
  }
  lua_newtable(L);
  if (adapter) {
    lua_pushstring(L, "adapter");
    lua_pushboolean(L, 1);
    lua_rawset(L, -3);
  }
  lua_pushstring(L, "total");
  lua_pushnumber(L, total);
  lua_rawset(L, -3);
  lua_pushstring(L, "budget");
  lua_pushnumber(L, budget);
  lua_rawset(L, -3);
  lua_pushstring(L, "used");
  lua_pushnumber(L, used);
  lua_rawset(L, -3);
  return 1;
}

// moho64ui_SuggestedPreset([presetNow [, streaming [, renderScale [, fsr3]]]]) -> { preset = 0..4, texture_level = 0..2, shadow_quality = 1..3, reason = text,
// pending = bool, card_ms = number, card_ms_now = number } | nil: what the renderer suggests for this card (the option
// keys' own values: remaster_preset, texture_level, shadow_quality), by its memory and ray tracing and, once known, by the
// card's speed ([speedtest], ui/REQUESTS.md 97): pending while the speed test runs (ask again); card_ms / card_ms_now about
// how long the card takes for the world's picture with the preset suggested / with `presetNow` (the Remastered Preset set;
// none or 5, Custom: not known), below 0 when not known. nil without a picture of the world on this thread. It changes
// nothing: the Options' strip shows it and the player may take it (Chris, 2026-11-17: recommended, never set by itself;
// max stays the default). `streaming` (the renderer's request 102: the advice by the need with or without Texture
// Streaming): the side, 512 on, 0 off, as the dialog has it chosen; none: the player's setting. `renderScale` (1 .. 0.5) and
// `fsr3` (0 or 1): the card's speed as it would be with them (2026-12-25, the first start's advice); none: as they are set.
int l_SuggestedPreset(lua_State* L) {
  PresetAdvice a;
  const int presetNow = lua_isnumber(L, 1) ? static_cast<int>(lua_tonumber(L, 1)) : -1;
  const int streaming = lua_isnumber(L, 2) ? std::max(0, static_cast<int>(lua_tonumber(L, 2))) : -1;
  const float asUpscale = lua_isnumber(L, 3) ? static_cast<float>(lua_tonumber(L, 3)) : -1.0f;
  const int asTemporal = lua_isnumber(L, 4) ? (lua_tonumber(L, 4) > 0 ? 1 : 0) : -1;
  const auto& ask = UserState::From(L)->config().suggestedPreset;
  if (!ask || !ask(presetNow, streaming, asUpscale, asTemporal, &a) || a.preset < 0) return lua_pushnil(L), 1;
  lua_newtable(L);
  auto num = [L](const char* key, double value) {
    lua_pushstring(L, key);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  };
  num("preset", a.preset);
  num("texture_level", a.textureLevel);
  num("shadow_quality", a.shadowQuality);
  lua_pushstring(L, "reason");
  lua_pushstring(L, a.reason.c_str());
  lua_rawset(L, -3);
  lua_pushstring(L, "pending");
  lua_pushboolean(L, a.pending);
  lua_rawset(L, -3);
  num("card_ms", a.cardMs);
  num("card_ms_now", a.cardMsNow);
  return 1;
}

// [speedtest] (ui/REQUESTS.md 97; the renderer's WorldPicture::StartSpeedTest, render/speed_test.h) The card's speed test,
// for the first start's advice (/moho64ui/lua/firstadvice.lua):
// moho64ui_StartSpeedTest() -> bool (false: no picture drawn into the window, nothing started); moho64ui_StopSpeedTest();
// moho64ui_SpeedTestText() -> the result as a line to keep, "" while there is none; moho64ui_SetSpeedTest(text) -> bool
// (a kept line given back: false where there is no window picture, or it is another card's, driver's or test version's).
int l_StartSpeedTest(lua_State* L) {
  const auto& f = UserState::From(L)->config().startSpeedTest;
  lua_pushboolean(L, f && f());
  return 1;
}

int l_StopSpeedTest(lua_State* L) {
  const auto& f = UserState::From(L)->config().stopSpeedTest;
  if (f) f();
  return 0;
}

int l_SpeedTestText(lua_State* L) {
  const auto& f = UserState::From(L)->config().speedTestText;
  lua_pushstring(L, f ? f().c_str() : "");
  return 1;
}

int l_SetSpeedTest(lua_State* L) {
  const auto& f = UserState::From(L)->config().setSpeedTest;
  const char* text = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
  lua_pushboolean(L, f && text && f(text));
  return 1;
}

struct ListedCard {
  std::string key, name, why;
  int kind = 0;
  bool usable = false, automatic = false;
};

std::vector<ListedCard> ListCards(bool vulkan) {
  std::vector<ListedCard> out;
  if (const char* v = std::getenv("MOHO64UI_CARDS")) {  // (tests: "key|name|kind|usable|automatic;...")
    std::istringstream all(v);
    for (std::string one; std::getline(all, one, ';');) {
      std::istringstream parts(one);
      std::string p[5];
      for (std::string& s : p) std::getline(parts, s, '|');
      ListedCard c;
      c.key = p[0], c.name = p[1], c.kind = std::atoi(p[2].c_str()), c.usable = p[3] == "1", c.automatic = p[4] == "1";
      out.push_back(std::move(c));
    }
    return out;
  }
#ifdef MOHO64UI_WORLD_PICTURE
  for (const auto& c : render::WorldPicture::Cards(vulkan)) {
    ListedCard l;
    l.key = c.key, l.name = c.name, l.why = c.why, l.kind = c.kind, l.usable = c.usable, l.automatic = c.automatic;
    out.push_back(std::move(l));
  }
#endif
  return out;
}

// moho64ui_GraphicsCards([wait]) -> { {key, name, kind, usable, automatic, why}, ... } | nil: the graphics cards of this PC for
// the Graphics API set (WorldPicture::Cards: kind 1 a card of its own, 2 in the processor, 3 the processor itself). The drivers
// take some tenths of a second to answer, so the first call only begins it, on a thread of its own, and gives nil until the
// list is there; with `wait` true it is waited for. The main menu begins it, so the Options find it ready.
struct CardLists {
  std::future<std::vector<ListedCard>> asked[2];
  std::vector<ListedCard> listed[2];
  int tries[2] = {};
};
CardLists& Lists() {
  static CardLists& lists = *new CardLists;  // (never taken down: EndCardList waits for its threads)
  return lists;
}

int l_GraphicsCards(lua_State* L) {
  auto& [asked, listed, tries] = Lists();
  const bool vulkan = Looks().vulkan;
  if (listed[vulkan].empty() && tries[vulkan] < 3) {  // (nothing listed: the drivers may have been busy, so it is asked again, three times at most)
    auto& f = asked[vulkan];
    bool failed = false;
    try {
      if (!f.valid()) f = std::async(std::launch::async, ListCards, vulkan);
      if (!lua_toboolean(L, 1) && f.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return lua_pushnil(L), 1;
      listed[vulkan] = f.get();
    } catch (const std::exception& e) {
      Logf(LogLevel::Warning, "moho64ui: the graphics cards could not be listed: %s", e.what());
      failed = true;
    }
    ++tries[vulkan];
    if (!failed && listed[vulkan].empty()) Logf(LogLevel::Warning, "moho64ui: no graphics card was listed");
    for (const ListedCard& c : listed[vulkan])
      Logf(LogLevel::Info, "moho64ui: graphics card: %s%s%s%s", c.name.c_str(), c.kind == 2 ? " (in the processor)" : c.kind == 3 ? " (software)" : "",
           c.automatic ? ", the automatic choice" : "", c.usable ? "" : (", cannot be used: " + c.why).c_str());
  }
  lua_newtable(L);
  int n = 0;
  for (const ListedCard& c : listed[vulkan]) {
    lua_newtable(L);
    const auto text = [&](const char* name, const std::string& value) {
      lua_pushstring(L, name);
      lua_pushstring(L, value.c_str());
      lua_rawset(L, -3);
    };
    text("key", c.key), text("name", c.name), text("why", c.why);
    lua_pushstring(L, "kind");
    lua_pushnumber(L, c.kind);
    lua_rawset(L, -3);
    lua_pushstring(L, "usable");
    lua_pushboolean(L, c.usable);
    lua_rawset(L, -3);
    lua_pushstring(L, "automatic");
    lua_pushboolean(L, c.automatic);
    lua_rawset(L, -3);
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}

}  // namespace

void EndCardList() {
  for (auto& f : Lists().asked)
    if (f.valid()) f.wait();
}

void TakeWantedCard() {
  static std::once_flag once;
  std::call_once(once, [] {
    const std::string& card = Looks().card;
    if (card.empty()) return;
    Logf(LogLevel::Info, "moho64ui: the graphics card asked for (Options, Graphics Card): %s", card.c_str());
#ifdef MOHO64UI_WORLD_PICTURE
    render::WorldPicture::SetWantedCard(card);
#endif
  });
}

void RegisterCardMemoryBindings(lua_State* L) {
#ifdef MOHO64UI_WORLD_PICTURE
  SetGlobal(L, "moho64ui_CardMemoryEstimate", l_CardMemoryEstimate);
#endif
  SetGlobal(L, "moho64ui_CardMemoryNow", l_CardMemoryNow);
  SetGlobal(L, "moho64ui_GraphicsCards", l_GraphicsCards);
  SetGlobal(L, "moho64ui_SuggestedPreset", l_SuggestedPreset);
  SetGlobal(L, "moho64ui_StartSpeedTest", l_StartSpeedTest);  // [speedtest]
  SetGlobal(L, "moho64ui_StopSpeedTest", l_StopSpeedTest);
  SetGlobal(L, "moho64ui_SpeedTestText", l_SpeedTestText);
  SetGlobal(L, "moho64ui_SetSpeedTest", l_SetSpeedTest);
}

}  // namespace moho::ui
