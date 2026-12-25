// Border, Histogram and Movie.
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/vfs.h"
#include "draw/movie.h"
#include "maui/control.h"
#include "maui/disk_file.h"
#include "maui/texture_info.h"
#include "maui/ui_scale.h"
#include "maui/world_source.h"
#include "script/script_state.h"
#include "user/bindings.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

// --- Border: six textures drawn around a rectangle (two edges, four corners) ---

class Border : public Control {
 public:
  const char* ClassName() const override { return "border"; }
  void Describe(std::string& out) const override {
    if (solid) out += "colour " + color;
    else if (!textures[0].empty()) out += textures[0];
  }
  // READ (0x784f50): nothing unless all six textures are there. The corners at BorderWidth by BorderHeight (cut to whole
  // pixels), whatever their textures' size; the horizontal texture along the top between them and mirrored along the
  // bottom, when the control is wider than two corners; the vertical one at the left and mirrored at the right, when it is
  // higher than two.
  void Draw(lua_State* L, DrawTarget& target) override {
    Rect r;
    GetRect(&r.x0, &r.y0, &r.x1, &r.y1);
    if (solid) {
      target.FillRect(r, WithAlpha(ParseColor(color), alpha));
      return;
    }
    const Vfs* vfs = ScriptState::From(L)->vfs();
    uint32_t tint = WithAlpha(0xffffffffu, alpha);
    const Image* img[6];
    for (int i = 0; i < 6; ++i) {
      img[i] = textures[i].empty() ? nullptr : &LoadTexture(vfs, textures[i]);
      if (!img[i] || !img[i]->valid()) return;
    }
    const float w = std::floor(borderWidth.Get()), h = std::floor(borderHeight.Get());
    auto put = [&](int i, float x0, float y0, float x1, float y1, bool across = false, bool down = false) {
      Rect from{1, 1, static_cast<float>(img[i]->width - 1), static_cast<float>(img[i]->height - 1)};
      if (across) std::swap(from.x0, from.x1);
      if (down) std::swap(from.y0, from.y1);
      target.DrawImage(*img[i], from, Rect{x0, y0, x1, y1}, tint);
    };
    put(2, r.x0, r.y0, r.x0 + w, r.y0 + h);
    put(3, r.x1 - w, r.y0, r.x1, r.y0 + h);
    put(4, r.x0, r.y1 - h, r.x0 + w, r.y1);
    put(5, r.x1 - w, r.y1 - h, r.x1, r.y1);
    if (r.x1 - r.x0 > w * 2) {
      put(1, r.x0 + w, r.y0, r.x1 - w, r.y0 + h);
      put(1, r.x0 + w, r.y1 - h, r.x1 - w, r.y1, false, true);
    }
    if (r.y1 - r.y0 > h * 2) {
      put(0, r.x0, r.y0 + h, r.x0 + w, r.y1 - h);
      put(0, r.x1 - w, r.y0 + h, r.x1, r.y1 - h, true);
    }
  }

  LazyVar borderWidth, borderHeight;
  std::string textures[6];  // vertical, horizontal, upper left, upper right, lower left, lower right
  bool solid = false;
  std::string color;
  void MakeVars(lua_State* L) {
    AddLazyVar(L, borderWidth, "BorderWidth");
    AddLazyVar(L, borderHeight, "BorderHeight");
  }
};

int l_InternalCreateBorder(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  Control* parent = CheckParent(L);
  Border* c = new Border;
  c->Create(L, 1, parent);
  c->MakeVars(L);
  c->RunInit(L);
  return 0;
}

// SetNewTextures(vertical, horizontal, upperLeft, upperRight, lowerLeft, lowerRight): nil keeps a
// texture. BorderWidth is the vertical texture's width, BorderHeight the horizontal texture's
// height (FA exe 0x784d60). Inferred: the textures are loaded with the usual 1 pixel border.
int l_Border_SetNewTextures(lua_State* L) {
  Border* c = CheckControl<Border>(L, 1);
  for (int i = 0; i < 6; ++i) {
    if (lua_type(L, 2 + i) != LUA_TSTRING) continue;
    c->textures[i] = lua_tostring(L, 2 + i);
    c->solid = false;
    int w = 0, h = 0;
    if (i < 2 && TextureSize(ScriptState::From(L)->vfs(), c->textures[i], &w, &h)) {
      if (i == 0) c->borderWidth.Set(static_cast<float>(w - 2));
      else c->borderHeight.Set(static_cast<float>(h - 2));
    }
  }
  return 0;
}

int l_Border_SetSolidColor(lua_State* L) {
  Border* c = CheckControl<Border>(L, 1);
  c->solid = true;
  c->color = lua_tostring(L, 2) ? lua_tostring(L, 2) : "";
  return 0;
}

// --- Histogram: line graphs over a growing x axis (the score screen's graphs) ---
// NOT DRAWN: the control keeps what the scripts set and shows nothing. No script of the game as FAF ships it makes
// one (looked for on 2026-11-12 in every .lua of the frozen FAF files: only the class's own /lua/maui/histogram.lua
// names it; the score screen's graphs are FAF's hotstats, drawn with bitmaps), so the original's drawing was not
// read. A mod that makes one gets an empty rectangle.

class Histogram : public Control {
 public:
  const char* ClassName() const override { return "histogram"; }
  void Describe(std::string& out) const override { out += std::to_string(series.size()) + " series"; }
  struct Series {
    std::string color;
    std::vector<float> data;
  };
  std::vector<Series> series;
  int xIncrement = 1, yIncrement = 1;
};

int l_InternalCreateHistogram(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  Control* parent = CheckParent(L);
  Histogram* c = new Histogram;
  c->Create(L, 1, parent);
  c->RunInit(L);
  return 0;
}
int l_Histogram_SetXIncrement(lua_State* L) {
  CheckControl<Histogram>(L, 1)->xIncrement = static_cast<int>(luaL_checknumber(L, 2));
  return 0;
}
int l_Histogram_SetYIncrement(lua_State* L) {
  CheckControl<Histogram>(L, 1)->yIncrement = static_cast<int>(luaL_checknumber(L, 2));
  return 0;
}
// SetData({ {color = c, data = {numbers}}, ... })
int l_Histogram_SetData(lua_State* L) {
  Histogram* c = CheckControl<Histogram>(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  c->series.clear();
  for (int i = 1;; ++i) {
    lua_rawgeti(L, 2, i);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      break;
    }
    Histogram::Series s;
    lua_pushstring(L, "color");
    lua_gettable(L, -2);
    s.color = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    lua_pushstring(L, "data");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      for (int k = 1;; ++k) {
        lua_rawgeti(L, -1, k);
        if (lua_type(L, -1) != LUA_TNUMBER) {
          lua_pop(L, 1);
          break;
        }
        s.data.push_back(static_cast<float>(lua_tonumber(L, -1)));
        lua_pop(L, 1);
      }
    }
    lua_pop(L, 2);
    c->series.push_back(std::move(s));
  }
  return 0;
}

// --- Movie: a video file shown in a rectangle ---
//
// The game's movies are .sfd files: an MPEG program stream with MPEG-1 video, decoded by
// MovieDecoder (ui/draw/movie.h: pl_mpeg). As the original's CMauiMovie (read by a helper; FA exe
// 0x79ee20 .., CRI's player under it): InternalSet opens the movie paused on its first picture;
// Play runs it (by real time: the interface's frame steps), Stop pauses it where it is; each
// frame step (OnFrame, 0x79f1c0): not playing -> OnFinished and no more frame steps; the script's
// OnFrame; stopped -> OnStopped and no more frame steps; at the end a looping movie starts again
// silently, else OnFinished; else the movie moves on. Drawn stretched over the control while it
// plays (a stopped one shows its paused picture, a finished one nothing), in the control's alpha.
// The game's movies carry no sound: its scripts play cues beside them (/lua/maui/movie.lua). The
// main menu's film (/movies/main_menu.sfd) is not decoded: the host's moving picture of a map is
// shown there instead (UserState::Config::backdrop, Chris, 2026-10-12: the new front-end
// background).
class Movie : public Control {
 public:
  const char* ClassName() const override { return "movie"; }
  void Describe(std::string& out) const override {
    out += file.empty() ? "no file" : file + (loaded ? "" : " (not loaded)") + (playing ? " playing" : "") + (stopped ? " stopped" : "") +
                                          (loop ? " loop" : "");
  }
  LazyVar movieWidth, movieHeight;
  std::string file;
  bool loaded = false;
  bool playing = false, loop = false, stopped = false;  // (the original's +0x120, +0x121, +0x122)
  bool paused = true;  // the movie itself (CRI's pause): until Play, and after Stop
  float frameRate = 0;
  // The part of the film's picture shown (fractions of its width and height): all of it, as the original's; SetUV, the
  // same as Bitmap's SetUV (ours: the remastered loading films laid as a cover, gamemain.lua RemasterCover).
  float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
  MovieDecoder decoder;
  bool IsMenuFilm() const {
    std::string name = file;
    for (char& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const std::string menu = "/main_menu.sfd";
    return name.size() >= menu.size() && name.compare(name.size() - menu.size(), menu.size(), menu) == 0;
  }
  // (In all three ends the frame steps are switched off BEFORE the script hears of it, as the original's: +0xeb
  // cleared at 0x79f1e7, 0x79f226 and 0x79f281, RunScript after each. A handler that plays the movie again, Play
  // 0x79fa40 setting +0xeb, so keeps its frame steps: a film looped or chained by its own OnFinished / OnStopped.)
  void FrameUpdate(lua_State* L, float seconds) override {
    if (!playing) {
      needsFrameUpdate = false;
      RunScript(L, "OnFinished");
      return;
    }
    Control::FrameUpdate(L, seconds);  // (the script's OnFrame)
    if (dead()) return;
    if (stopped) {
      needsFrameUpdate = false;
      RunScript(L, "OnStopped");
      return;
    }
    if (decoder.IsOpen() && decoder.Ended()) {
      if (loop) {
        decoder.Rewind();
      } else {
        playing = false;
        needsFrameUpdate = false;
        RunScript(L, "OnFinished");
      }
      return;
    }
    if (!paused) decoder.Advance(seconds);
  }
  void Draw(lua_State* L, DrawTarget& target) override {
    if (!playing) return;
    Rect r;
    GetRect(&r.x0, &r.y0, &r.x1, &r.y1);
    if (r.x1 <= r.x0 || r.y1 <= r.y0) return;
    if (IsMenuFilm()) {
      BackdropSource* backdrop = UserState::From(L)->config().backdrop;
      if (!backdrop) return;
      int w = static_cast<int>(r.x1 - r.x0), h = static_cast<int>(r.y1 - r.y0);
      const int x = static_cast<int>(r.x0), y = static_cast<int>(r.y0);
      if (backdrop->DrawsToWindow()) {
        // (The window's picture shows the map under the interface: the movie's part is left to it but for the veil.
        // The world fills the whole window, also where a window wider than the film's 16:9 lies beside the movie
        // (main.lua's CreateBackMovie fits the film to the window's height; the original's film, and our picture
        // until 2026-12-17, showed black bars there): the veil is laid over the whole window. Chris, 2026-12-17:
        // "fill it". The picture's height is the movie's (Show), so nothing is stretched: a wider window sees more.)
        const int veil = backdrop->Show(r.x0, r.y0, r.x1, r.y1);
        const float W = static_cast<float>(target.Width()), H = static_cast<float>(target.Height());
        if (veil > 0) target.FillRect({0, 0, W, H}, static_cast<uint32_t>(std::min(veil, 255)) << 24);
        return;
      }
      const int pw = PixelSpan(x, w, target.ScaleX()), ph = PixelSpan(y, h, target.ScaleY());
      if (const uint32_t* pixels = backdrop->Latest(pw, ph)) target.DrawPixels(pixels, pw, ph, x, y);
      return;
    }
    const Image& picture = decoder.Picture();
    if (!picture.valid()) return;
    // (The loading screen's film over the whole window: drawn by the graphics card where the renderer's picture shows
    // the window, ui REQUESTS 38; the film's frame is handed over only when it is a new one. Its texels SetUV's part:
    // all of it unless a script set another.)
    const float pw = static_cast<float>(picture.width), ph = static_cast<float>(picture.height);
    const Rect src{u0 * pw, v0 * ph, u1 * pw, v1 * ph};
    if (OfferToCard(L, target, r, picture, src, alpha)) return;
    target.DrawImage(picture, src, r, WithAlpha(0xffffffffu, alpha));
  }
  void MakeVars(lua_State* L) {
    AddLazyVar(L, movieWidth, "MovieWidth");
    AddLazyVar(L, movieHeight, "MovieHeight");
  }
};

// The first MPEG video sequence header (00 00 01 B3): 12 bits width, 12 bits height, 4 bits
// aspect, 4 bits frame rate code.
bool MpegVideoInfo(const std::string& d, int* w, int* h, float* fps) {
  static const float kRates[16] = {0, 23.976f, 24, 25, 29.97f, 30, 50, 59.94f, 60, 0, 0, 0, 0, 0, 0, 0};
  size_t limit = d.size() < (4u << 20) ? d.size() : (4u << 20);
  for (size_t i = 0; i + 8 <= limit; ++i) {
    if (d[i] != 0 || d[i + 1] != 0 || d[i + 2] != 1 || static_cast<uint8_t>(d[i + 3]) != 0xb3) continue;
    uint8_t a = static_cast<uint8_t>(d[i + 4]), b = static_cast<uint8_t>(d[i + 5]), c = static_cast<uint8_t>(d[i + 6]);
    *w = a << 4 | b >> 4;
    *h = (b & 0x0f) << 8 | c;
    *fps = kRates[static_cast<uint8_t>(d[i + 7]) & 0x0f];
    return *w > 0 && *h > 0;
  }
  return false;
}

int l_InternalCreateMovie(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  Control* parent = CheckParent(L);
  Movie* c = new Movie;
  c->Create(L, 1, parent);
  c->MakeVars(L);
  c->RunInit(L);
  return 0;
}

// bool Movie:InternalSet(filename) (0x79f770): the file read and opened, paused on its first picture;
// false when it is missing or no movie (the script then calls OnStopped). The playing and stopped
// flags stay as they were, as the original's.
int l_Movie_InternalSet(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  c->file = luaL_checkstring(L, 2);
  c->loaded = false;
  c->paused = true;
  for (std::string a : UserState::From(L)->config().gameArgs) {  // (the original's /nomovie: no movies at all)
    for (char& ch : a) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (a == "/nomovie") {
      lua_pushboolean(L, 0);
      return 1;
    }
  }
  int w = 0, h = 0;
  if (c->IsMenuFilm()) {
    // (Not decoded: only its size and frame rate are read, from its first video header. The file is 42 MB and read
    // whole: what was read is kept for the program's run, so the main menu coming back after a game does not read it
    // again, a 30-50 ms frame at 4K. This program's own; only about time.)
    struct FilmInfo {
      bool valid = false;
      int w = 0, h = 0;
      float fps = 0;
    };
    static std::map<std::string, FilmInfo> films;
    const std::string key = Vfs::Normalize(c->file);
    auto it = films.find(key);
    if (it == films.end()) {
      FilmInfo info;
      if (auto data = ScriptState::From(L)->vfs()->ReadFile(c->file)) info.valid = MpegVideoInfo(*data, &info.w, &info.h, &info.fps);
      it = films.emplace(key, info).first;
    }
    if (it->second.valid) w = it->second.w, h = it->second.h, c->frameRate = it->second.fps, c->loaded = true;
    if (c->loaded) {
      c->movieWidth.Set(static_cast<float>(w));
      c->movieHeight.Set(static_cast<float>(h));
    }
    lua_pushboolean(L, c->loaded);
    return 1;
  }
  // (A plain file of the disk is read as it plays; one in an archive, or one the file reader refuses, whole.)
  const Vfs& vfs = *ScriptState::From(L)->vfs();
  static const bool whole = std::getenv("MOHO64UI_MOVIE_WHOLE") != nullptr;  // (to compare: every movie read whole)
  const auto info = whole ? std::nullopt : vfs.GetFileInfo(c->file);
  const std::string disk = info ? PlainDiskFile(vfs, c->file, *info) : std::string();
  const bool fromDisk = !disk.empty() && c->decoder.OpenFile(disk, info->size);
  std::optional<std::string> data;
  if (!fromDisk) data = vfs.ReadFile(c->file);
  if (fromDisk || (data && c->decoder.Open(std::move(*data)))) {
    c->loaded = true;
    w = c->decoder.Width(), h = c->decoder.Height();
    c->frameRate = static_cast<float>(c->decoder.FrameRate());
  } else if (data) {
    Logf(LogLevel::Warning, "%s is not a valid SFD file", c->file.c_str());
  } else {
    Logf(LogLevel::Warning, "Movie \"%s\" doesn't exist.", c->file.c_str());
  }
  if (c->loaded) {
    c->movieWidth.Set(static_cast<float>(w));
    c->movieHeight.Set(static_cast<float>(h));
  }
  lua_pushboolean(L, c->loaded);
  return 1;
}
int l_Movie_IsLoaded(lua_State* L) {
  lua_pushboolean(L, CheckControl<Movie>(L, 1)->loaded);
  return 1;
}
int l_Movie_Loop(lua_State* L) {
  CheckControl<Movie>(L, 1)->loop = lua_toboolean(L, 2) != 0;
  return 0;
}
// Play() (0x79fa40): the frame steps on; with a movie it runs on from where it stands (after Stop
// too) and plays; without one the next frame step calls OnFinished.
int l_Movie_Play(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  c->playing = false;
  c->needsFrameUpdate = true;
  if (c->loaded) {
    c->paused = false;
    c->playing = true;
    c->stopped = false;
  }
  return 0;
}
// Stop() (0x79fba0): a pause where it stands; the next frame step calls OnStopped.
int l_Movie_Stop(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  c->stopped = true;
  c->paused = true;
  return 0;
}
// SetUV(u0, v0, u1, v1): the part of the film's picture shown, in fractions of its width and height, stretched over the
// control (as Bitmap's SetUV). Ours: the original's movie has none (the remastered loading films laid as a cover).
int l_Movie_SetUV(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  c->u0 = static_cast<float>(luaL_checknumber(L, 2));
  c->v0 = static_cast<float>(luaL_checknumber(L, 3));
  c->u1 = static_cast<float>(luaL_checknumber(L, 4));
  c->v1 = static_cast<float>(luaL_checknumber(L, 5));
  return 0;
}
int l_Movie_GetFrameRate(lua_State* L) {
  lua_pushnumber(L, CheckControl<Movie>(L, 1)->frameRate);
  return 1;
}
// GetNumFrames(): the length by the stream's time stamps times its frame rate.
int l_Movie_GetNumFrames(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  lua_pushnumber(L, c->decoder.IsOpen() ? c->decoder.Frames() : 0);
  return 1;
}

// moho64ui_MovieStep(movie, seconds) -> pictures turned into pixels by the step, whether the picture changed: the
// film's clock moved on by hand, whatever the control's state (tests: a step of some seconds, as after a stall).
int l_MovieStep(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  c->decoder.Finish();
  const int before = c->decoder.Converted();
  const uint64_t serial = c->decoder.Picture().serial;
  c->decoder.Advance(luaL_checknumber(L, 2));
  c->decoder.Finish();  // (a big film's step runs on its own thread: waited for)
  lua_pushnumber(L, c->decoder.Converted() - before);
  lua_pushboolean(L, c->decoder.Picture().serial != serial);
  return 2;
}

// moho64ui_MovieShown(movie) -> whether the film has a picture to show (its first is decoded when it is opened), the
// pictures turned into pixels so far: the loading screen keeps the remastered still under a remastered film until the
// film has one (gamemain.lua); tests.
int l_MovieShown(lua_State* L) {
  Movie* c = CheckControl<Movie>(L, 1);
  lua_pushboolean(L, c->decoder.IsOpen() && c->decoder.Picture().valid());
  lua_pushnumber(L, c->decoder.Converted());
  return 2;
}

// SetMovieVolume(v) / GetMovieVolume() (FA exe 0x875020 / 0x875180): the original keeps
// trunc(-10000 + 10000 * v) (hundredths of a decibel, v brought into 0..1) and nothing reads it; Get
// gives that number back. No script of the game calls either.
float g_movieVolume = 0;
int l_SetMovieVolume(lua_State* L) {
  float v = static_cast<float>(luaL_checknumber(L, 1));
  v = v < 0 ? 0 : v > 1 ? 1 : v;
  g_movieVolume = static_cast<float>(static_cast<int>(-10000.0f + 10000.0f * v));
  return 0;
}
int l_GetMovieVolume(lua_State* L) {
  lua_pushnumber(L, g_movieVolume);
  return 1;
}

}  // namespace

void RegisterSimpleControlBindings(lua_State* L) {
  SetGlobal(L, "InternalCreateBorder", l_InternalCreateBorder);
  SetMethod(L, "CMauiBorder", "SetNewTextures", l_Border_SetNewTextures);
  SetMethod(L, "CMauiBorder", "SetSolidColor", l_Border_SetSolidColor);

  SetGlobal(L, "InternalCreateHistogram", l_InternalCreateHistogram);
  SetMethod(L, "CMauiHistogram", "SetXIncrement", l_Histogram_SetXIncrement);
  SetMethod(L, "CMauiHistogram", "SetYIncrement", l_Histogram_SetYIncrement);
  SetMethod(L, "CMauiHistogram", "SetData", l_Histogram_SetData);

  SetGlobal(L, "InternalCreateMovie", l_InternalCreateMovie);
  SetMethod(L, "CMauiMovie", "InternalSet", l_Movie_InternalSet);
  SetMethod(L, "CMauiMovie", "IsLoaded", l_Movie_IsLoaded);
  SetMethod(L, "CMauiMovie", "Loop", l_Movie_Loop);
  SetMethod(L, "CMauiMovie", "Play", l_Movie_Play);
  SetMethod(L, "CMauiMovie", "Stop", l_Movie_Stop);
  SetMethod(L, "CMauiMovie", "SetUV", l_Movie_SetUV);
  SetMethod(L, "CMauiMovie", "GetFrameRate", l_Movie_GetFrameRate);
  SetMethod(L, "CMauiMovie", "GetNumFrames", l_Movie_GetNumFrames);
  lua_register(L, "moho64ui_MovieStep", l_MovieStep);
  lua_register(L, "moho64ui_MovieShown", l_MovieShown);
  SetGlobal(L, "SetMovieVolume", l_SetMovieVolume);
  SetGlobal(L, "GetMovieVolume", l_GetMovieVolume);
}

}  // namespace moho::ui
