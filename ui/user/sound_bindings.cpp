// The user state's sound functions: PlaySound and its handles, voices, the categories' volumes.
// Behind them the host's sound system (sound/sound_system.h); without one (a host that gives
// none) they answer as if nothing could be played.
//
// From the original (FA exe): PlaySound(sndParams, prepareOnly) 0x8ad180 takes the parameters
// object Sound{} made and gives a handle or nil (CUserSoundManager::ScriptPlaySound 0x8ab2b0).
// How its sound manager limits and fades is not read; what is here follows the sound files' own
// settings. How it ducks the other sounds under a voice is read (sound/sound_system.h, at Duck).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/log.h"
#include "script/lua.hpp"
#include "script/script_state.h"
#include "sim/blueprints.h"
#include "sound/sound_system.h"
#include "user/bindings.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

const char* const kHandle = "moho64ui.sound";

sound::SoundSystem* System(lua_State* L) { return UserState::From(L)->config().sound; }

// A sound parameters object. In scripts of the interface's own it is the table Sound{} was given
// (Bank, Cue; any case of the names). In a blueprint it is the engine's sound object: the game's
// rules are copied into a session's state with their sounds made into objects (a unit's
// Audio.UISelection, played when it is selected); the engine tells its two names.
bool ReadParams(lua_State* L, int idx, std::string* bank, std::string* cue) {
  if (lua_type(L, idx) == LUA_TUSERDATA) {
    lua_pushcfunction(L, l_GetCueBank);
    lua_pushvalue(L, idx);
    lua_call(L, 1, 2);
    if (lua_isstring(L, -2)) *cue = lua_tostring(L, -2);
    if (lua_isstring(L, -1)) *bank = lua_tostring(L, -1);
    lua_pop(L, 2);
    return !bank->empty() && !cue->empty();
  }
  if (!lua_istable(L, idx)) return false;
  for (const char* name : {"Bank", "bank"}) {
    lua_pushstring(L, name);
    lua_rawget(L, idx);
    if (lua_isstring(L, -1)) *bank = lua_tostring(L, -1);
    lua_pop(L, 1);
  }
  for (const char* name : {"Cue", "cue"}) {
    lua_pushstring(L, name);
    lua_rawget(L, idx);
    if (lua_isstring(L, -1)) *cue = lua_tostring(L, -1);
    lua_pop(L, 1);
  }
  return !bank->empty() && !cue->empty();
}

void PushHandle(lua_State* L, int handle) {
  int* box = static_cast<int*>(lua_newuserdata(L, sizeof(int)));
  *box = handle;
  luaL_getmetatable(L, kHandle);
  lua_setmetatable(L, -2);
}
int ToHandle(lua_State* L, int idx) {
  int* box = static_cast<int*>(luaL_checkudata(L, idx, kHandle));
  return box ? *box : 0;
}

int Play(lua_State* L, bool prepareOnly, bool duck = false) {
  std::string bank, cue;
  sound::SoundSystem* s = System(L);
  int handle = s && ReadParams(L, 1, &bank, &cue) ? s->Play(bank, cue, prepareOnly) : 0;
  if (handle && duck) s->Duck(handle);
  if (handle) PushHandle(L, handle);
  else lua_pushnil(L);
  return 1;
}

// handle = PlaySound(sndParams, prepareOnly)
int l_PlaySound(lua_State* L) { return Play(L, lua_toboolean(L, 2) != 0); }
// PlayVoice(params, duck [, prepareOnly]) (FA exe 0x8ade00: one to three arguments): a voice is a
// cue like any other, its bank among the voices of the language; with prepareOnly it waits for
// StartSound, as a movie's voice does (/lua/maui/movie.lua prepares it at Set and starts it with
// Play). With `duck` the other sounds go softer while it plays (PushDuck, 0x8adef0), from the
// call on, prepared or not, as the original.
int l_PlayVoice(lua_State* L) { return Play(L, lua_toboolean(L, 3) != 0, lua_toboolean(L, 2) != 0); }
// PlayTutorialVO(params [, prepareOnly]) (0x8adc90): its second argument is prepareOnly, and it
// never ducks.
int l_PlayTutorialVO(lua_State* L) { return Play(L, lua_toboolean(L, 2) != 0); }

// SoundIsPrepared(handle) (FA exe 0x8ad300): false while the sound library still prepares the cue
// (its state, 0x8ab400); here while one of its waves is not yet in memory (sound_system.h).
int l_SoundIsPrepared(lua_State* L) {
  const int handle = ToHandle(L, 1);
  sound::SoundSystem* s = System(L);
  lua_pushboolean(L, !s || s->Prepared(handle));
  return 1;
}
int l_StartSound(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->Start(ToHandle(L, 1));
  return 0;
}
// StopSound(handle [, immediate = false])
int l_StopSound(lua_State* L) {
  if (lua_isnil(L, 1) || lua_isnone(L, 1)) return 0;
  if (sound::SoundSystem* s = System(L)) s->Stop(ToHandle(L, 1), lua_toboolean(L, 2) != 0);
  return 0;
}
int l_StopAllSounds(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->StopAll();
  return 0;
}

// SetVolume(category, volume), volume = GetVolume(category)
int l_SetVolume(lua_State* L) {
  const char* category = luaL_checkstring(L, 1);
  float volume = static_cast<float>(luaL_checknumber(L, 2));
  sound::SoundSystem* s = System(L);
  if (s && !s->SetVolume(category, volume)) Logf(LogLevel::Warning, "SetVolume: no sound category '%s'", category);
  return 0;
}
int l_GetVolume(lua_State* L) {
  float volume = 1;
  if (sound::SoundSystem* s = System(L)) s->GetVolume(luaL_checkstring(L, 1), &volume);
  lua_pushnumber(L, volume);
  return 1;
}
// PauseSound(category, pause), PauseVoice(category, pause)
int l_PauseSound(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->Pause(luaL_checkstring(L, 1), lua_toboolean(L, 2) != 0);
  return 0;
}
int l_AudioSetLanguage(lua_State* L) {
  // (a session's state runs /lua/SessionInit.lua on the loading thread, which sets it: there the main thread's next
  // frame sets it, the sounds being that thread's)
  sound::SoundSystem* s = System(L);
  if (!s) return 0;
  const std::string language = luaL_checkstring(L, 1);
  if (OnMainThread()) s->SetLanguage(language);
  else s->AskLanguage(language);
  return 0;
}
// HasLocalizedVO(language): whether the game has spoken voices in that language, which is
// whether it has the folder /sounds/voice/<language> (FA exe 0x8ae300, the folder's name at
// 0x8adf87). The game's localisation script falls back to "us" without it.
int l_HasLocalizedVO(lua_State* L) {
  sound::SoundSystem* s = System(L);
  lua_pushboolean(L, s && s->HasLanguage(luaL_checkstring(L, 1)));
  return 1;
}
// DisableWorldSounds(), EnableWorldSounds(): the world's own sounds (units, weapons) off and on (FAF's score screen
// switches them off before its own, score.lua CreateDialog; gamemain.lua switches them on). INFERRED what the
// original's do beyond the names: SoundSystem::SetWorldEnabled says what ours does. (Until 2026-11-10 they did
// nothing: the battle went on sounding under the score screen; the review of 2026-11-09, toolkit T5.)
int l_DisableWorldSounds(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->SetWorldEnabled(false);
  return 0;
}
int l_EnableWorldSounds(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->SetWorldEnabled(true);
  return 0;
}

// moho64ui_SoundInfo() -> {played = cues played so far, wave = the last one's wave ("Interface#11"),
// world = how many of them were sounds of the world, duck = the duck now (0..1)}
int l_SoundInfo(lua_State* L) {
  sound::SoundSystem* s = System(L);
  lua_newtable(L);
  lua_pushstring(L, "played");
  lua_pushnumber(L, s ? s->played() : 0);
  lua_rawset(L, -3);
  lua_pushstring(L, "worldOn");  // (the world's sounds switched on: DisableWorldSounds / EnableWorldSounds)
  lua_pushboolean(L, !s || s->worldEnabled());
  lua_rawset(L, -3);
  lua_pushstring(L, "wave");
  lua_pushstring(L, s ? s->lastWave().c_str() : "");
  lua_rawset(L, -3);
  lua_pushstring(L, "world");
  lua_pushnumber(L, s ? s->worldPlayed() : 0);
  lua_rawset(L, -3);
  lua_pushstring(L, "duck");
  lua_pushnumber(L, s ? s->duck() : 0);
  lua_rawset(L, -3);
  // (the running sounds whose entity the simulation no longer has: at the game's last check, every tenth beat, and
  // the most at any check of this run; GameSession::CheckLoopEntities)
  lua_pushstring(L, "goneLoops");
  lua_pushnumber(L, s ? s->goneLoops() : 0);
  lua_rawset(L, -3);
  lua_pushstring(L, "goneLoopsMost");
  lua_pushnumber(L, s ? s->goneLoopsMost() : 0);
  lua_rawset(L, -3);
  lua_pushstring(L, "loops");  // (the entities' running sounds kept now, heard or not)
  lua_pushnumber(L, s ? static_cast<double>(s->LoopEntities().size()) : 0);
  lua_rawset(L, -3);
  return 1;
}
// moho64ui_SoundBanks([onThread]) -> {onThread = whether waves are touched on the sound system's
// thread, mapped = wave banks mapped, mappedMB = their files' megabytes, streamed = those streamed,
// readWhole = those read whole (a file that could not be mapped), touchedMB / touchedHereMB = the
// megabytes of waves touched on the thread / here, longestPlayMs = the longest a cue's play took
// here since the last call with an argument}. With an argument, touching on the thread is switched
// on or off first (tests).
int l_SoundBanks(lua_State* L) {
  sound::SoundSystem* s = System(L);
  if (s && !lua_isnone(L, 1)) s->SetTouchOnThread(lua_toboolean(L, 1) != 0), s->ResetLongestPlay();
  const sound::SoundSystem::BankStats b = s ? s->bankStats() : sound::SoundSystem::BankStats{};
  lua_newtable(L);
  auto field = [&](const char* name, double value) {
    lua_pushstring(L, name);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  };
  lua_pushstring(L, "onThread");
  lua_pushboolean(L, s && s->touchOnThread());
  lua_rawset(L, -3);
  field("mapped", b.mapped);
  field("mappedMB", b.mappedMB);
  field("streamed", b.streamed);
  field("readWhole", b.readWhole);
  field("touchedMB", b.touchedMB);
  field("touchedHereMB", b.touchedHereMB);
  field("longestPlayMs", b.longestPlayMs);
  return 1;
}
// moho64ui_SoundBanksRead(): waits until the sound system's thread has touched every wave it was
// given (tests: a run without a window goes far quicker than the disk).
int l_SoundBanksRead(lua_State* L) {
  if (sound::SoundSystem* s = System(L)) s->WaitForTouches();
  return 0;
}
// moho64ui_SoundRemastered() -> {on, ready, made, strange}: the remastered sounds (sound/remastered.h), once the book as it is now
// is made (tests)
int l_SoundRemastered(lua_State* L) {
  sound::SoundSystem* s = System(L);
  sound::RemasteredSounds* r = s ? s->remasteredSounds() : nullptr;
  if (r) r->Wait();
  const sound::RemasteredSounds::Counts c = r ? r->counts() : sound::RemasteredSounds::Counts{};
  lua_newtable(L);
  lua_pushstring(L, "on");
  lua_pushboolean(L, s && s->remastered());
  lua_rawset(L, -3);
  for (const auto& [name, value] : {std::pair{"ready", c.ready}, {"made", c.made}, {"strange", c.strange}}) {
    lua_pushstring(L, name);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  }
  return 1;
}
// moho64ui_SoundListener(eyeX, eyeY, eyeZ, focusX, focusY, focusZ, zoom): where the world's sounds
// are heard from (a game tells this itself, from its camera); the screen's right is the map's east.
int l_SoundListener(lua_State* L) {
  float eye[3], focus[3], right[3] = {1, 0, 0};
  for (int i = 0; i < 3; ++i) eye[i] = static_cast<float>(luaL_checknumber(L, 1 + i)), focus[i] = static_cast<float>(luaL_checknumber(L, 4 + i));
  if (sound::SoundSystem* s = System(L)) s->SetListener(eye, focus, right, static_cast<float>(luaL_checknumber(L, 7)));
  return 0;
}
// moho64ui_SoundPlace(handle) -> left, right: how a playing sound is set among the ears, on top
// of its own loudness (its curves, the duck); nil when it plays no more
int l_SoundPlace(lua_State* L) {
  float left = 0, right = 0;
  sound::SoundSystem* s = System(L);
  if (!s || !s->Placement(ToHandle(L, 1), &left, &right)) return 0;
  lua_pushnumber(L, left);
  lua_pushnumber(L, right);
  return 2;
}
// moho64ui_SoundWhere(handle) -> wave, seconds: what a sound plays ("Music#3") and how far in it is; nothing when it
// plays no more or is being stopped. moho64ui_PlaySoundFrom(params, wave, seconds) -> a handle as PlaySound's: the cue
// with that wave from there on (a saved game's music: ui/data/hook/lua/UserMusic.lua).
int l_SoundWhere(lua_State* L) {
  std::string wave;
  double seconds = 0;
  sound::SoundSystem* s = System(L);
  if (!s || !s->Where(ToHandle(L, 1), &wave, &seconds)) return 0;
  lua_pushstring(L, wave.c_str());
  lua_pushnumber(L, static_cast<lua_Number>(seconds));
  return 2;
}
int l_PlaySoundFrom(lua_State* L) {
  std::string bank, cue;
  const std::string wave = luaL_checkstring(L, 2);
  const double seconds = luaL_checknumber(L, 3);
  sound::SoundSystem* s = System(L);
  const int handle = s && ReadParams(L, 1, &bank, &cue) ? s->PlayFrom(bank, cue, wave, seconds) : 0;
  if (!handle) return 0;
  PushHandle(L, handle);
  return 1;
}

// moho64ui_SoundCategory(name) -> {limit = sounds of it at a time (255: none), replace = whether a new sound takes
// the oldest one's place when it is full (else it is not played), behaviour = the file's own number for that,
// sounds = how many of its sounds sound or wait now, voices = how many voices those are}; nil: no such category
int l_SoundCategory(lua_State* L) {
  sound::SoundSystem* s = System(L);
  const std::string name = luaL_checkstring(L, 1);
  int index = -1;
  for (size_t i = 0; s && i < s->categories().size(); ++i)
    if (s->categories()[i].name == name) index = static_cast<int>(i);
  if (index < 0) return 0;
  const sound::Category& cat = s->categories()[static_cast<size_t>(index)];
  int voices = 0;
  const int sounds = s->mixer().CountOf(index, nullptr, &voices);
  lua_newtable(L);
  auto field = [&](const char* name, double value) {
    lua_pushstring(L, name);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  };
  field("limit", cat.maxInstances);
  field("behaviour", cat.fullBehaviour);
  field("sounds", sounds);
  field("voices", voices);
  lua_pushstring(L, "replace");
  lua_pushboolean(L, cat.replaceOldest);
  lua_rawset(L, -3);
  return 1;
}
// moho64ui_SoundVoices() -> a text: one line for every voice that plays or waits
int l_SoundVoices(lua_State* L) {
  sound::SoundSystem* s = System(L);
  lua_pushstring(L, s ? s->mixer().Describe().c_str() : "");
  return 1;
}
// moho64ui_SoundAt(bank, cue, x, y, z) -> true when the sound is heard from where the listener is
int l_SoundAt(lua_State* L) {
  float position[3];
  for (int i = 0; i < 3; ++i) position[i] = static_cast<float>(luaL_checknumber(L, 3 + i));
  sound::SoundSystem* s = System(L);
  lua_pushboolean(L, s && s->PlayAt(luaL_checkstring(L, 1), luaL_checkstring(L, 2), position) != 0);
  return 1;
}
bool g_testFileWrites = false;

// moho64ui_SoundMix(milliseconds [, file]) -> the loudest sample (0..1) of that much sound, mixed
// here and now. For runs without a sound device: it moves the sounds on as a device would. With a
// file's name the sound is added to that file as it is (16 bits, stereo, 48000 a second), to be
// compared with the game's sound data; only in a run with a test script (TestFileWritesAllowed).
// The waves given to the sound system's thread are touched first (as a device's mixing, far behind
// the frames of a run without a window, would find them).
int l_SoundMix(lua_State* L) {
  sound::SoundSystem* s = System(L);
  int frames = static_cast<int>(luaL_checknumber(L, 1) * sound::Mixer::kRate / 1000.0);
  int peak = 0;
  if (s && frames > 0) {
    s->WaitForTouches();
    std::vector<int16_t> out(static_cast<size_t>(frames) * 2);
    s->mixer().Mix(out.data(), frames);
    for (int16_t v : out) peak = std::max(peak, v < 0 ? -static_cast<int>(v) : static_cast<int>(v));
    if (lua_isstring(L, 2) && !g_testFileWrites) {
      static bool said = false;
      if (!said) Logf(LogLevel::Warning, "moho64ui_SoundMix: a file is written only in a run with --lua or --game-lua");
      said = true;
    } else if (lua_isstring(L, 2)) {  // and added to a file as it is: 16 bits, stereo, 48000 a second
      if (std::FILE* f = std::fopen(lua_tostring(L, 2), "ab")) {
        std::fwrite(out.data(), sizeof(int16_t), out.size(), f);
        std::fclose(f);
      }
    }
  }
  lua_pushnumber(L, peak / 32767.0);
  return 1;
}

// moho64ui_SoundGround(kind [, height, wide]) (tests): the echo of the place over a made-up map of 512 x 512 in place of the
// session's: "plain"; "valley" (a floor `wide` units wide from north to south, walls `height` high on both sides, open at its ends);
// "wall" (one, `wide` units east of the middle); "sea" (all water, 20 over the bottom).
int l_SoundGround(lua_State* L) {
  sound::SoundSystem* s = System(L);
  if (!s || !g_testFileWrites) return 0;
  const std::string kind = luaL_checkstring(L, 1);
  const float height = static_cast<float>(luaL_optnumber(L, 2, 40)), wide = static_cast<float>(luaL_optnumber(L, 3, 80));
  constexpr int n = 512;
  auto raw = std::make_shared<std::vector<uint16_t>>(static_cast<size_t>((n + 1) * (n + 1)));
  for (int z = 0; z <= n; ++z)
    for (int x = 0; x <= n; ++x) {
      const float east = static_cast<float>(x - n / 2);
      const bool high = kind == "valley" ? std::fabs(east) > wide / 2 : kind == "wall" && east > wide;
      (*raw)[static_cast<size_t>(z * (n + 1) + x)] = static_cast<uint16_t>((10 + (high ? height : 0)) * 128);
    }
  const bool sea = kind == "sea";
  s->SetGround([raw, sea] { return sound::PlaceMap{raw->data(), n, n, 1.0f / 128, sea, 30.0f}; });
  return 0;
}
// moho64ui_SoundPlaceEcho(x, y, z) -> {closed, sea, count, distance}: how a place answers a sound (sound/place.h)
int l_SoundPlaceEcho(lua_State* L) {
  sound::SoundSystem* s = System(L);
  if (!s) return 0;
  const float at[3] = {static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3))};
  const sound::PlaceEcho e = sound::MeasurePlace(s->Map(), at);
  lua_newtable(L);
  for (const auto& [name, value] : {std::pair{"closed", e.closed}, {"sea", e.sea}, {"count", static_cast<float>(e.count)}, {"distance", e.count ? e.walls[0].distance : 0.0f}}) {
    lua_pushstring(L, name);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  }
  return 1;
}
// moho64ui_SoundMeasure(milliseconds) -> {left, right, jump, high}: that much sound mixed as moho64ui_SoundMix does: each ear's mean
// loudness, the largest bend between neighbouring samples (a click), and the share of the loudness above about 3 kHz
int l_SoundMeasure(lua_State* L) {
  sound::SoundSystem* s = System(L);
  const int frames = static_cast<int>(luaL_checknumber(L, 1) * sound::Mixer::kRate / 1000.0);
  if (!s || frames < 3) return 0;
  s->WaitForTouches();
  std::vector<int16_t> out(static_cast<size_t>(frames) * 2);
  s->mixer().Mix(out.data(), frames);
  static int16_t before[4] = {0, 0, 0, 0};  // (the last two frames of the call before: a click between two calls counts)
  auto at = [&out](size_t i) { return (i < 4 ? before[i] : out[i - 4]) / 32767.0; };
  double sum[2] = {0, 0}, high = 0, low[2] = {0, 0}, jump = 0;
  for (size_t i = 0; i < out.size(); ++i) {
    const size_t ear = i & 1;
    const double v = out[i] / 32767.0;
    sum[ear] += v * v;
    low[ear] += (v - low[ear]) * 0.325;  // (one pole at 3 kHz)
    high += (v - low[ear]) * (v - low[ear]);
    jump = std::max(jump, std::fabs(v - 2 * at(i + 2) + at(i)));
  }
  std::copy(out.end() - 4, out.end(), before);
  lua_newtable(L);
  for (const auto& [name, value] : {std::pair{"left", std::sqrt(sum[0] / frames)}, {"right", std::sqrt(sum[1] / frames)}, {"jump", jump}, {"high", std::sqrt(high / std::max(1e-12, sum[0] + sum[1]))}}) {
    lua_pushstring(L, name);
    lua_pushnumber(L, value);
    lua_rawset(L, -3);
  }
  return 1;
}

// moho64ui_SoundTrace(file | seed [, frames [, place [, out, from, seconds]]]) -> the samples' hash, a text of the time each kind of call took: a list of
// calls (MOHO64UI_SOUND_TRACE's file, or one made by chance from a seed) played through a sound system of its own,
// without a device (user/sound_trace.h). `place`: with the echo of the place, over the map of the running game (or of
// moho64ui_SoundGround). `out`: a file the mixed sound is added to, from a second of the list on for so many. Only in a run with a
// test script.
int l_SoundTrace(lua_State* L) {
  if (!g_testFileWrites) return 0;
  const Vfs* vfs = ScriptState::From(L)->vfs();
  std::vector<sound::SoundCall> calls;
  if (lua_type(L, 1) == LUA_TNUMBER) calls = sound::RandomCalls(vfs, static_cast<uint32_t>(lua_tonumber(L, 1)), static_cast<int>(luaL_optnumber(L, 2, 2000)));
  else if (!sound::ReadCalls(luaL_checkstring(L, 1), &calls)) return 0;
  sound::TraceWay way;
  if (sound::SoundSystem* s = System(L); s && lua_toboolean(L, 3)) way.ground = s->ground();
  if (lua_isstring(L, 4)) way.file = lua_tostring(L, 4);
  way.fromSeconds = luaL_optnumber(L, 5, 0), way.seconds = luaL_optnumber(L, 6, 1e9);
  const sound::TraceResult r = sound::PlayCalls(vfs, calls, way);
  char hash[32], line[200];
  std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(r.samples));
  std::snprintf(line, sizeof line, "%d frames, %d calls, voices %.1f on average, %d at most; mixing %.1f ms, the longest frame's calls %.2f ms", r.frames, r.calls,
                r.frames ? static_cast<double>(r.voicesSum) / r.frames : 0.0, r.mostVoices, r.mixMs, r.longestFrameMs);
  std::string text = line;
  for (int k = 0; k < sound::SoundCall::kKinds; ++k) {
    const size_t i = static_cast<size_t>(k);
    if (!r.count[i]) continue;
    std::snprintf(line, sizeof line, "; %s %d: %.1f ms", sound::SoundCallName(k), r.count[i], r.ms[i]);
    text += line;
  }
  lua_pushstring(L, hash);
  lua_pushstring(L, text.c_str());
  return 2;
}

// moho64ui_SoundDevice(kind, milliseconds [, lostAfterMs, awayMs]) -> what the device says of itself, the frames
// mixed meanwhile; nil when there is none to be had (or one runs already: a live window's). For tests in a run
// without a window, which has no device: one is opened here, left to run for that many REAL milliseconds (the run
// waits), and closed again. Kind "silent": the mixer on the clock with no output (SoundSystem::RunWithoutDevice).
// Kind "output": the system's default output, as a live window opens it; it plays what the mixer holds (nothing,
// unless the test started a sound), and with lostAfterMs it loses its output that long after it opened and finds
// none for awayMs after that (sound/device.h SetDeviceTestLoss; the Windows session device).
int l_SoundDevice(lua_State* L) {
  sound::SoundSystem* s = System(L);
  const std::string kind = luaL_checkstring(L, 1);
  const int ms = static_cast<int>(luaL_checknumber(L, 2));
  if (!s || s->HasDevice() || ms < 0 || ms > 10000 || (kind != "silent" && kind != "output")) {
    lua_pushnil(L);
    return 1;
  }
  if (kind == "output") {
    sound::SetDeviceTestLoss(static_cast<int>(luaL_optnumber(L, 3, -1)), static_cast<int>(luaL_optnumber(L, 4, 0)));
    const bool open = s->OpenDevice();
    sound::SetDeviceTestLoss(-1, 0);
    if (!open) {
      lua_pushnil(L);
      return 1;
    }
  } else {
    s->RunWithoutDevice();
  }
  const int64_t before = s->mixer().framesMixed();
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  const std::string state = s->DeviceState();
  s->CloseDevice();
  lua_pushstring(L, state.c_str());
  lua_pushnumber(L, static_cast<lua_Number>(s->mixer().framesMixed() - before));
  return 2;
}

int l_GetCueBank(lua_State* L) {
  std::string bank, cue;
  moho::SoundNames(L, 1, &bank, &cue);
  lua_pushstring(L, cue.c_str());
  lua_pushstring(L, bank.c_str());
  return 2;
}

}  // namespace

void AllowTestFileWrites(bool allowed) {
  g_testFileWrites = allowed;
  AllowScriptFileReads(allowed);
}
bool TestFileWritesAllowed() { return g_testFileWrites; }

void RegisterSoundBindings(lua_State* L) {
  luaL_newmetatable(L, kHandle);
  lua_pop(L, 1);
  SetGlobal(L, "PlaySound", l_PlaySound);
  // GetCueBank(sound) -> cue, bank (the original's is in every state, FA exe 0x4e0090): by the engine's
  // SoundNames, which takes a sound object (by its class) or a parameter table and nothing else (empty strings).
  SetGlobal(L, "GetCueBank", l_GetCueBank);
  SetGlobal(L, "PlayVoice", l_PlayVoice);
  SetGlobal(L, "PlayTutorialVO", l_PlayTutorialVO);
  SetGlobal(L, "SoundIsPrepared", l_SoundIsPrepared);
  SetGlobal(L, "StartSound", l_StartSound);
  SetGlobal(L, "StopSound", l_StopSound);
  SetGlobal(L, "StopAllSounds", l_StopAllSounds);
  SetGlobal(L, "SetVolume", l_SetVolume);
  SetGlobal(L, "GetVolume", l_GetVolume);
  SetGlobal(L, "PauseSound", l_PauseSound);
  SetGlobal(L, "PauseVoice", l_PauseSound);
  SetGlobal(L, "AudioSetLanguage", l_AudioSetLanguage);
  SetGlobal(L, "HasLocalizedVO", l_HasLocalizedVO);
  SetGlobal(L, "DisableWorldSounds", l_DisableWorldSounds);
  SetGlobal(L, "EnableWorldSounds", l_EnableWorldSounds);
  lua_register(L, "moho64ui_SoundInfo", l_SoundInfo);
  lua_register(L, "moho64ui_SoundWhere", l_SoundWhere);
  lua_register(L, "moho64ui_PlaySoundFrom", l_PlaySoundFrom);
  lua_register(L, "moho64ui_SoundBanks", l_SoundBanks);
  lua_register(L, "moho64ui_SoundBanksRead", l_SoundBanksRead);
  lua_register(L, "moho64ui_SoundRemastered", l_SoundRemastered);
  lua_register(L, "moho64ui_SoundListener", l_SoundListener);
  lua_register(L, "moho64ui_SoundAt", l_SoundAt);
  lua_register(L, "moho64ui_SoundVoices", l_SoundVoices);
  lua_register(L, "moho64ui_SoundCategory", l_SoundCategory);
  lua_register(L, "moho64ui_SoundPlace", l_SoundPlace);
  lua_register(L, "moho64ui_SoundMix", l_SoundMix);
  lua_register(L, "moho64ui_SoundDevice", l_SoundDevice);
  lua_register(L, "moho64ui_SoundTrace", l_SoundTrace);
  lua_register(L, "moho64ui_SoundGround", l_SoundGround);
  lua_register(L, "moho64ui_SoundPlaceEcho", l_SoundPlaceEcho);
  lua_register(L, "moho64ui_SoundMeasure", l_SoundMeasure);
}

}  // namespace moho::ui
