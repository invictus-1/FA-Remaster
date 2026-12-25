// (panels.h)
#include "panels.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef near
#undef far

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "../../render/maptool/map_commands.h"
#include "../../render/maptool/rock_maker.h"
#include "../../render/maptool/unit_seams.h"
#include "../../render/remasters.h"
#include "../../render/world.h"
#include "sim/map_check.h"
#include "sim/terrain.h"
#include "icons.h"
#include "imgui.h"
#include "imgui_gfx.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"
#include "pictures.h"
#include "sound_page.h"
#include "test_script.h"
#include "try_game.h"
#include "widgets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

namespace takumi {

using render::JsonValue;
using render::Vec3;

namespace {

// Inter (fonts/OFL.txt), within the program
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr unsigned char kMedium[] = {
#embed "fonts/Inter-Medium.ttf"
};
constexpr unsigned char kSemibold[] = {
#embed "fonts/Inter-Semibold.ttf"
};
#pragma clang diagnostic pop

enum Page { kPageMap, kPageUnit, kPageEffects, kPageRocks = 4, kPageTextures, kPageSound };  // (as they lie in the top bar; Rocks is a door into the map's Place)
enum UnitTool { kUnitChoose, kUnitMaterials, kUnitParts, kUnitLights, kUnitDeath, kUnitTools };
enum EffectTool { kEffectUnit, kEffectWeapons, kEffectAlone, kEffectTools };
enum Tool { kToolLook, kToolSculpt, kToolPaint, kToolMaterials, kToolWater, kToolPlace, kTools };

struct Shape {  // a way to use the height brush
  const char* name;
  const char* icon;
  const char* tool;    // the command's
  const char* turned;  // with Shift
  bool height;         // by a height; else by a strength
  float hardness;
};
constexpr Shape kShapes[] = {
    {"Hill", icon::kHill, "raise", "lower", true, 0.0f},
    {"Mountain", icon::kMountain, "ridges", "lower", true, 0.1f},
    {"Valley", icon::kValley, "lower", "raise", true, 0.15f},
    {"Cliff", icon::kCliff, "raise", "lower", true, 0.85f},
    {"Flatten", icon::kFlatten, "flatten", "flatten", false, 0.4f},
    {"Smooth", icon::kSmooth, "smooth", "smooth", false, 0.2f},
    {"Rough", icon::kRough, "noise", "smooth", true, 0.2f},
    {"Restore", icon::kRestore, "restore", "restore", false, 0.5f},
};

struct Weather {
  const char* name;  // the command's
  const char* tip;
  const char* icon;
  bool strength;
};
constexpr Weather kWeather[] = {{"fair", "Fair", icon::kSun, false}, {"overcast", "Overcast", icon::kCloud, false}, {"fog", "Fog", icon::kFog, true},
                                {"rain", "Rain", icon::kRain, true}, {"storm", "Storm", icon::kStorm, true},         {"snow", "Snow", icon::kSnow, true}};
constexpr int kWeathers = IM_ARRAYSIZE(kWeather);

std::string Number(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", v);
  return text;
}
std::string Triple(const float* v) { return "[" + Number(v[0]) + "," + Number(v[1]) + "," + Number(v[2]) + "]"; }

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool Same(const std::string& a, const std::string& b) { return Lower(a) == Lower(b); }

// "setonsr_grass_dry" -> "Grass dry"; "/env/evergreen/layers/eg_grass001_albedo.dds" -> "Grass001"
std::string Friendly(std::string s) {
  s = s.substr(s.find_last_of("/\\") + 1);
  s = Lower(s.substr(0, s.find('.')));
  if (const size_t at = s.rfind("_albedo"); at != std::string::npos) s.resize(at);
  const size_t first = s.find('_');
  if (first != std::string::npos && (first <= 3 || s.rfind("setonsr_", 0) == 0)) s = s.substr(first + 1);
  std::replace(s.begin(), s.end(), '_', ' ');
  if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
  return s;
}

}  // namespace

struct Panels::Impl {
  HWND window = nullptr;
  WNDPROC before = nullptr;
  render::WorldPicture* picture = nullptr;
  maptool::MapCommands* commands = nullptr;
  const moho::Vfs* vfs = nullptr;
  std::string work;
  ImGuiContext* context = nullptr;
  std::unique_ptr<ImguiGfx> gfx;
  std::unique_ptr<Pictures> pictures;
  TestScript script;
  bool unitsRead = false;
  int busyFrames = 0;
  std::unique_ptr<SoundPage> sound;  // made when its page is first opened
  bool soundPick = false;            // its unit is being chosen

  // the settings kept
  int theme = 0, size = 0;  // size: percent, 0 by the window

  Page page = kPageMap;
  Tool tool = kToolLook;
  bool side = true;
  std::string map;  // as the commands had it last frame
  unsigned heard = 0;
  std::deque<std::pair<uint32_t, std::string>> mine;  // the commands asked for here and not answered yet, numbered
  uint32_t asked = 0;
  float busy = 0;                // seconds a command has been at work
  bool stale = true;  // what is shown of the map is to be asked for again
  std::string notice;
  bool noticeBad = false;
  float noticeLeft = 0;
  enum Ask { kAskNothing, kAskClose, kAskOpen, kAskNew, kAskRock, kAskTries } ask = kAskNothing;
  std::string askMap;
  bool closing = false;
  bool triesGiven = false;  // the yes to losing what was tried, for the close it was given for
  std::string theirs;  // the last step over the channel
  int theirsUndo = 0;  // how many steps of undo there were with it
  int stepsSeen = 0;  // and the frame before

  // as the commands answered
  JsonValue layers;
  render::LayerLook layerLooks[10];
  render::PlanetLight planet;
  bool ownLight = true;
  float hour = 12, strength = 0.5f;
  int weather = 0;
  struct {
    bool on = false, own = true;
    float hour = 12;
    int weather = 0;
  } night;  // the light before the Lights panel's Night
  bool looks[5] = {true, true, true, true, true};
  std::string keep = "walked", blend = "own";
  bool showKept = false, keepStale = true;
  std::vector<std::string> materials;
  std::map<std::string, std::string> materialFiles;
  struct MapEntry {
    std::string id, name;
    bool own = false;  // made here
  };
  std::vector<MapEntry> maps;
  bool mapsAsked = false;

  // A value being dragged is one step of undo: each new value takes the last one back first.
  bool dragging = false, dragEnds = false;
  int dragSteps = 0;        // MapCommands::UndoPlace before it
  unsigned dragNumber = 0;  // MapCommands::LastChange after its last value
  std::string dragCommand, dragValues;  // the newest, until the one before is done
  std::string dragKind;     // its command and its values' names: another slider's is a step of its own
  unsigned dragId = 0;
  int layer = 0;
  bool pickMaterial = false;
  bool pickMix = false, pickColour = false;  // the material chosen is mixed in; the next click on the ground takes a colour
  int groundHow = 0;                         // All of it, One colour, Mix
  struct Own {
    std::string name, from;
    float to[3] = {-1, -1, -1};  // the colour given to one of its own
  };
  // A recoloured one's new colour, on the corner of its tile (the picture is the texture without changes).
  void Dot(const float to[3], ImVec2 at, float each) const {
    if (to[0] < 0) return;
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 c(at.x + each - S(11), at.y + each - S(11));
    list->AddCircleFilled(c, S(7), ImGui::ColorConvertFloat4ToU32(ImVec4(to[0], to[1], to[2], 1)));
    list->AddCircle(c, S(7), IM_COL32_WHITE, 0, S(1.5f));
  }
  void TakeOwns(const JsonValue& v) {
    owns.clear();
    for (const JsonValue& m : v["mine"].items) {
      Own o{m["name"].text, m["from"].StringOr("")};
      std::ifstream in(work + "/materials/" + o.name + ".json");
      JsonValue recipe;
      std::string why;
      if (render::ReadJson(std::string(std::istreambuf_iterator<char>(in), {}), &recipe, &why) && recipe["to"].items.size() == 3)
        for (size_t c = 0; c < 3; ++c) o.to[c] = static_cast<float>(recipe["to"].items[c].number);
      owns.push_back(std::move(o));
    }
  }
  std::vector<Own> owns;  // the user's own materials
  char ownName[41] = "";
  std::string coloursOf;  // the layer and its texture whose colours they are
  struct Shade {
    float color[3], share;
  };
  std::vector<Shade> colours;
  char materialSearch[64] = "", mapSearch[64] = "";
  bool mapMenu = true, settings = false, tries = false;  // (open: the list of maps, the settings, "Try in game")

  // the brush
  int shape = 0;
  float radius = 36, height = 12, effect = 0.5f, grain = 0.5f;
  int paint = -1;  // the layer painted
  float paintRadius = 24, paintShare = 1, softEdge = 0.45f, ragged = 0.35f;
  bool steepOnly = false;
  bool stroke = false, strokeSent = false, strokeBusy = false, strokeLast = false, strokeTurned = false;
  float strokeTime = 0, strokeUp = 0;
  std::vector<std::pair<float, float>> points;
  size_t pointsSent = 0;
  bool grownSent = false;  // (at its full height)
  bool Painting() const { return tool == kToolPaint; }
  bool Scattering() const { return tool == kToolPlace && placeWhat == kNature && placeHow == kScatter; }
  float& Radius() { return Painting() ? paintRadius : Scattering() ? placeRadius : radius; }

  // the Unit page
  UnitTool unitTool = kUnitChoose;
  EffectTool effectTool = kEffectUnit;
  char unitSearch[64] = "";
  int unitFaction = 0;
  std::string unitAsked;  // the last one asked for
  float unitTurn = 0, unitSize[3] = {};
  bool unitOurs = false, unitBeside = false, unitTurned = false, beams = true, lightAlone = false;
  JsonValue lights;
  std::string lightsOf;  // the unit they are of
  int light = 0;         // the chosen one's number, 0: none
  int lightsHow = 0;     // Lights, Movement, Files
  int lightsUndo = 0, lightsRedo = 0;  // the steps there were when they were last heard
  unsigned lightsNumber = 0;
  bool addLight = false, holdLight = false, aimLight = false;  // the next click on the unit sets one; the chosen one is being moved, or aimed
  ImVec2 holdAt;
  struct {
    float turn = 0, tilt = 0, opening = 0, reach = 1, strength = 1, glow = 0, blink = 0, color[3] = {};
    bool all = false;  // it shines to all sides
  } lamp;  // the chosen one, on the sliders
  float poseTurn = 0, poseTilt = 0;
  bool poseNew = false;
  char copyFrom[24] = "";

  // props
  struct Prop {
    maptool::PropKind kind;
    std::string label;
  };
  std::vector<Prop> props;
  bool propsAsked = false;
  enum PlaceHow { kScatter, kOne, kChange, kColour };
  enum PlaceWhat { kNature, kBuildings, kUnits, kMarkers };
  int placeWhat = kNature;
  // what stands on a map of our own, and its points
  std::string standUnit[2] = {"ueb1101", "uel0201"};  // the building and the unit set down
  char standSearch[64] = "";
  int standFaction = 1, standArmy = 0, standPlayer = 1, mirror = 0;  // standArmy: neutral, hostile, a player's
  float standTurn = 0;
  bool standWreck = false, moreMarkers = false;
  float moreMass = 6;
  bool PointShown(const std::string& kind) const { return !maptool::IsPath(kind) || kind == pointKind; }  // (of the four path nets the chosen one)
  uint32_t stood = 0, point = 0;  // the chosen one's number
  bool stoodDrag = false, pointDrag = false;
  std::string pointKind = "mass";
  int placeHow = kScatter, placeKind = 0, seed = 1, colourOf = 0;
  render::PropLook propLook;
  std::set<std::string> chosen;  // what the brush sets; "One" takes the last chosen
  std::string chosenLast;
  char propSearch[64] = "";
  float placeRadius = 20, spacing = 2, clumps = 0.3f, sizeFrom = 0.8f, sizeTo = 1.2f, steepest = 35, oneSize = 1;
  int placeKeep = 0;  // paths, bases, nothing
  bool inWater = false, eraseAll = false;
  uint32_t held = 0;  // the number of the one being changed
  float heldX = 0, heldZ = 0, heldTurn = 0, heldSize = 1;
  bool heldDrag = false;

  // the whole map's picture
  std::vector<uint32_t> overview;
  int overviewWidth = 0, overviewHeight = 0;
  bool overviewNew = false, overviewOdd = false;
  float overviewWait = 0;
  render::gfx::Texture overviewTexture;

  static Impl* one;
  static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) { return one->Message(hwnd, msg, wp, lp); }

  LRESULT Message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // (a yes is for one close: when the program stays open after all, the next one asks again)
    const bool sure = msg == WM_CLOSE && std::exchange(closing, false);
    if (msg == WM_CLOSE && RockUnkept() && !sure) {  // (a rock not kept is nowhere but here; what else is not saved is asked for after it)
      ask = kAskRock;
      return 0;
    }
    const bool given = msg == WM_CLOSE && std::exchange(triesGiven, false);  // (the map's question comes after it in the same close: `sure` then)
    if (msg == WM_CLOSE && !sure && !given && !commands->TriesUnsaved().empty()) {
      ask = kAskTries;
      return 0;
    }
    const bool sent = msg == WM_CLOSE && !dragCommand.empty();  // (a slider's value on its way)
    if (sent) EndDrag();
    if (msg == WM_CLOSE && (sent || commands->Unsaved() || PaintUnsaved() || PartsUnsaved()) && !sure) {
      ask = kAskClose;
      return 0;
    }
    if (msg == WM_MOUSELEAVE && script.Messages()) return 0;
    if (!script.Running() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    const ImGuiIO& io = ImGui::GetIO();
    switch (msg) {
      case WM_LBUTTONDOWN:
      case WM_RBUTTONDOWN:
      case WM_MBUTTONDOWN:
      case WM_MOUSEWHEEL:
        if (io.WantCaptureMouse || ask != kAskNothing) return 0;
        if ((Textures() || Parts()) && (msg == WM_MBUTTONDOWN || msg == WM_MOUSEWHEEL)) return 0;  // (TexturesView)
        break;
      case WM_KEYDOWN:
        if (io.WantTextInput || ask != kAskNothing || (GetKeyState(VK_CONTROL) & 0x8000)) return 0;
        break;
      default: break;
    }
    return CallWindowProcW(before, hwnd, msg, wp, lp);
  }

  // --- commands ---

  void Run(const std::string& name, const std::string& values, std::function<void(const JsonValue&)> then = {}, std::function<void()> bad = {}) {
    JsonValue v;
    std::string why;
    render::ReadJson(values, &v, &why);
    const uint32_t number = ++asked;
    mine.push_back({number, name});
    commands->Run(name, v, [this, number, then, bad](bool ok, const std::string& json) {
      std::erase_if(mine, [number](const auto& m) { return m.first == number; });  // (one refused at once is answered before those that wait)
      JsonValue answer;
      std::string wrong;
      render::ReadJson(json, &answer, &wrong);
      if (ok && then) then(answer);
      if (ok) return;
      // ("sculpt: why": without the command's name)
      const size_t at = answer.text.find(": ");
      std::string why = at != std::string::npos && answer.text.find(' ') > at ? answer.text.substr(at + 2) : answer.text;
      if (why.find("too narrow for inset") != std::string::npos) {  // (a contour along the edge: in the window's words, not world units)
        char far[96];
        std::snprintf(far, sizeof(far), "That plate is too narrow to run %.1f cm from its edge. Lower \"From the edge\"", static_cast<double>(inks[kPaintContour].inside * PaintSize() * 100));
        why = far;
      }
      Say(Sentence(why), true);
      if (bad) bad();
    });
  }
  static std::string Sentence(std::string text) {  // (a command's words: begun with a capital, ended with a full stop)
    if (text.empty()) return text;
    if (text.starts_with("a wire needs two places apart")) return "Its two ends are too near each other for a wire that thick.";
    if (text.starts_with("that plate is too small or too narrow")) return "No lines fit there: it is too small or too narrow.";
    text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    const char last = text.back();
    return last == '.' || last == '?' || last == '!' ? text : text + ".";
  }
  std::string refused;  // why a slider's last value was not taken, as Save was pressed: said with every answer of that save
  void Say(std::string text, bool bad = false) {
    if (!refused.empty() && !bad) text = (text == "Saved" ? "Saved, but without the last change: " : text + " The last change is not in it: ") + refused, bad = true;
    if (script.Running()) std::printf("takumi test: notice: %s\n", text.c_str());
    notice = text;
    noticeBad = bad;
    noticeLeft = bad ? 7.0f : 2.5f;
  }
  // rest: what takes long waits until the slider has been still for so many seconds, or is let go.
  void Send(const char* command, const std::string& values, const Slid& s, double rest = 0) {
    if (s.changed) {
      // (a value of the slider before that still waits for the command under way is sent first, never written over)
      const std::string kind = std::string(command) + " " + Names(values);
      if (dragging && (dragEnds || kind.substr(0, kind.find(' ')) != dragKind.substr(0, dragKind.find(' ')) ||
                       (kind != dragKind && (!ImGui::IsMouseDown(0) || ImGui::IsMouseClicked(0)))))
        EndDrag();
      if (!dragging) dragging = true, ++dragId, dragKind = kind, dragSteps = commands->UndoPlace(), dragNumber = commands->LastChange().number;
      dragEnds = false;
      dragCommand = command;
      dragValues = "{" + values + "}";
      dragMoved = ImGui::GetTime(), dragRest = rest;
    }
    if (s.done) dragEnds = true;
  }
  double dragMoved = 0, dragRest = 0;
  static std::string Names(const std::string& values) {  // the names in "a":1,"b":"x"
    std::string names;
    for (size_t at = 0; (at = values.find('"', at)) != std::string::npos;) {
      size_t end = at + 1;
      while (end < values.size() && values[end] != '"') end += values[end] == '\\' ? 2 : 1;
      if (end + 1 < values.size() && values[end + 1] == ':') names += values.substr(at + 1, end - at - 1) + ",";
      at = std::min(end + 1, values.size());
    }
    return names;
  }
  // The value that waits is sent now, behind what is under way, and the next change is a new step.
  // then: once it is done (at once when none waits). bad: in its place when the value was refused.
  void EndDrag(std::function<void()> then = {}, std::function<void()> bad = {}) {
    if (!dragCommand.empty()) SendDragged(std::move(then), std::move(bad));
    else if (then) then();
    dragging = dragEnds = false;
  }
  void SendDragged(std::function<void()> then = {}, std::function<void()> bad = {}) {
    // (only its own last value is taken back: not when something else came between, or when it changed nothing; behind a
    // command under way nothing is: that one's step is not known yet)
    const bool lamp = dragCommand == "lights_set";
    const bool again = lamp || dragCommand == "play_part" || dragCommand == "point_set" || dragCommand == "stand_set" || dragCommand == "paint_set" || dragCommand == "paint_layer" || dragCommand == "part_set" || dragCommand == "part_section" || dragCommand == "part_turret" || dragCommand == "part_fitting" || dragCommand == "part_tread" || dragCommand == "part_wheel" || dragCommand == "part_light" || dragCommand == "part_thruster" || dragCommand == "part_thruster_section" || dragCommand == "part_flame" || dragCommand == "part_wing" || dragCommand == "lines_wipe" || dragCommand == "lines_generate";
    if (commands->Busy() || commands->UndoPlace() != dragSteps + 1 || commands->LastChange().number != dragNumber) dragSteps = commands->UndoPlace();
    else if (again) dragValues.insert(1, "\"again\":true,");
    else Run("undo", "{}");
    // (none waits any more before it is run: one refused at once answers in here, and what follows asks for what waits)
    const std::string command = std::exchange(dragCommand, {}), values = dragValues;
    Run(command, values, [this, lamp, id = dragId, then](const JsonValue& v) {
      if (id == dragId) dragNumber = commands->LastChange().number;
      if (lamp && (id == dragId || !dragging)) TakeLights(v);
      if (then) then();
    }, std::move(bad));
  }
  void Drag() {
    if (mine.empty()) refused.clear();  // (that save is through)
    if (!dragging || commands->Busy()) return;
    if (!dragEnds && ImGui::IsMouseDown(0) && ImGui::GetTime() < dragMoved + dragRest) return;
    if (!dragCommand.empty()) {
      SendDragged();
    } else if (dragEnds || !ImGui::IsMouseDown(0)) {
      dragging = dragEnds = false;
      stale = true;
    }
  }

  void Save(std::function<void()> then = {}) {
    EndDrag();
    Run("overlay_save", "{}", [this, then](const JsonValue& v) {
      std::string kept;  // (props of a map's own that this map had and does not use any more: <work>/props_removed)
      for (const JsonValue& one : v["other_props_kept"].items) kept += (kept.empty() ? "" : ", ") + one.text;
      Say(kept.empty() ? "Saved" : "Saved. Its props before are kept in " + kept + ".");
      if (then) then();
    });
  }
  bool UnitUnsaved() const { return PaintUnsaved() || PartsUnsaved(); }
  bool UnsavedHere() const {
    if (!dragCommand.empty()) return true;  // (a slider's value on its way)
    return page == kPageTextures ? UnitUnsaved() : commands->Unsaved() || (page == kPageUnit && UnitUnsaved());
  }
  // On the two pages of a unit its paint and its parts both, whichever page they were made on.
  void SaveHere() {
    if (!dragCommand.empty())  // (what there is to save is known after it; that value refused, the rest is saved all the same)
      return EndDrag([this] { SaveHere(); }, [this] {
        if (!UnsavedHere()) return;  // (nothing else: the reason stays)
        refused = notice;
        SaveHere();
      });
    const bool unit = page == kPageUnit;
    if ((!unit && page != kPageTextures) || !UnitUnsaved()) return Save();
    const std::string shown = commands->UnitShown();
    auto land = [this, unit] {
      if (unit && commands->Unsaved()) Save();
    };
    auto parts = [this, unit, shown, land] {  // (the paint of another unit is saved with that one open)
      if (!shown.empty() && commands->UnitShown() != shown) Run(unit ? "unit_show" : "paint_open", "{\"unit\":" + maptool::Quoted(shown) + "}");
      SaveParts(land);
    };
    if (PaintUnsaved()) SavePaint(parts);
    else SaveParts(land);
  }
  TryGame game;
  void TryIt(bool opponent) {
    auto start = [this, opponent] {
      const render::Camera& c = commands->camera;
      std::vector<std::string> options, words = {"/map", map, "/startView", Number(c.target.x), Number(c.target.y), Number(c.target.z), Number(c.distance * 2 * std::tan(c.fovY / 2) * Window().x / Window().y)};
      if (!ownLight) options = {"--day", Number(hour), "--day-length", "0", "--weather", weather <= 0 ? "clear" : kWeather[weather].name};
      if (opponent) words.insert(words.end(), {"/oneAi", "/victory", "demoralization"});
      else words.insert(words.end(), {"/noAi", "/nofog"});
      std::string why;
      if (game.Start(map, commands->Own(), options, words, &why)) Say("The game is starting.");
      else Say(why, true);
    };
    if (commands->Unsaved() || !dragCommand.empty()) Save(start);
    else start();
  }
  void Open(const std::string& id, bool anyway = false) {
    mapMenu = false;
    const bool sent = !dragCommand.empty();  // (a slider's value on its way)
    EndDrag();
    if ((commands->Unsaved() || sent) && !anyway) {
      ask = kAskOpen;
      askMap = id;
      return;
    }
    Run("map_open", "{\"map\":" + maptool::Quoted(id) + "}", {}, [this] { mapMenu = commands->MapName().empty(); });
  }
  void TakeLayers(const JsonValue& v) {
    layers = v;
    blend = v["blend"].StringOr("own");
    for (const JsonValue& l : v["layers"].items) {
      const size_t i = static_cast<size_t>(l["layer"].NumberOr(0));
      if (i >= 10) continue;
      render::LayerLook& k = layerLooks[i];
      const std::string material = l["material"].StringOr("own");
      k.material = material == "own" ? "" : material;
      for (size_t c = 0; c < 3 && c < l["tint"].items.size(); ++c) k.tint[c] = static_cast<float>(l["tint"].items[c].number);
      k.brightness = static_cast<float>(l["brightness"].NumberOr(1));
      k.contrast = static_cast<float>(l["contrast"].NumberOr(1));
      k.saturation = static_cast<float>(l["saturation"].NumberOr(1));
      k.repeat = static_cast<float>(l["repeat_drawn"].NumberOr(0));
      k.relief = static_cast<float>(l["relief"].NumberOr(1));
      k.roughness = static_cast<float>(l["roughness"].NumberOr(0));
      const JsonValue& e = l["edit"];
      auto colour = [&e](const char* name, float out[3]) {
        for (size_t c = 0; c < 3; ++c) out[c] = e[name].items.size() == 3 ? static_cast<float>(e[name].items[c].number) : -1.0f;
      };
      colour("pick", k.pick);
      colour("to", k.to);
      k.reach = static_cast<float>(e["reach"].NumberOr(0.3));
      k.toStrength = static_cast<float>(e["strength"].NumberOr(1));
      k.toBrightness = static_cast<float>(e["brightness"].NumberOr(1));
      k.hue = static_cast<float>(e["hue"].NumberOr(0));
      const std::string mix = e["mix"].StringOr("none");
      k.mix = mix == "none" ? "" : mix;
      k.share = static_cast<float>(e["share"].NumberOr(0.5));
      k.where = e["where"].StringOr("patches");
      k.patches = static_cast<float>(e["patches"].NumberOr(16));
      k.mixRepeat = static_cast<float>(e["mix_repeat"].NumberOr(1));
    }
  }
  void Refresh() {
    stale = false;
    Run("layer_get", "{}", [this](const JsonValue& v) { TakeLayers(v); });
    Run("status", "{}", [this](const JsonValue& v) {
      const JsonValue& light = v["light"];
      ownLight = light.kind != JsonValue::Object;
      if (!ownLight) {
        hour = static_cast<float>(light["hour"].NumberOr(12));
        strength = static_cast<float>(light["strength"].NumberOr(0.5));
        weather = -1;
        for (int i = 0; i < kWeathers; ++i)
          if (light["weather"].text == kWeather[i].name) weather = i;
      }
      const char* names[5] = {"atmosphere", "soft_shadows", "ray_tracing", "weather_effects", "ground_detail"};
      for (int i = 0; i < 5; ++i) looks[i] = v["looks"][names[i]].boolean;
    });
    planet = commands->Planet();
    if (keepStale) {
      keepStale = false;
      Run("protect_set", "{}", [this](const JsonValue& v) {
        keep = v["keep"].StringOr("walked");
        showKept = v["show"].boolean;
      });
    }
    if (materials.empty())
      Run("material_list", "{}", [this](const JsonValue& v) {
        for (const JsonValue& m : v["materials"].items)
          if (m.text.rfind("tarmac", 0) != 0) materials.push_back(m.text);
        std::sort(materials.begin(), materials.end(), [](const std::string& a, const std::string& b) { return Friendly(a) < Friendly(b); });
        TakeOwns(v);
      });
  }
  void ReadOwns() {
    Run("material_list", "{}", [this](const JsonValue& v) { TakeOwns(v); });
  }
  static std::string OwnName(std::string s) {
    std::replace(s.begin(), s.end(), '_', ' ');
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
  }
  void SendLight() {
    ownLight = false;
    Run("light_set", "{\"hour\":" + Number(hour) + ",\"weather\":\"" + kWeather[std::max(weather, 0)].name + "\",\"strength\":" + Number(strength) + "}");
  }

  // Night for looking at lamps; the same again, or leaving the page, brings back the light of before.
  void Night(bool on) {
    if (on == night.on) return;
    night.on = on;
    if (on) {
      night.own = ownLight, night.hour = hour, night.weather = weather;
      hour = 23, weather = 0;
      SendLight();
    } else if (!ownLight && hour == 23 && weather == 0) {  // else it was changed by hand since
      hour = night.hour, weather = night.weather;
      if (night.own) ownLight = true, Run("light_set", "{\"own\":true}");
      else SendLight();
    }
  }

  // --- the settings' file ---

  void ReadSettings() {
    std::ifstream in(work + "/takumi.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue v;
    std::string why;
    if (text.empty() || !render::ReadJson(text, &v, &why)) return;
    for (int i = 0; i < kThemeCount; ++i)
      if (v["theme"].text == kThemes[i].id) theme = i;
    size = static_cast<int>(std::clamp(v["size"].NumberOr(0), 0.0, 300.0));
  }
  void WriteSettings() const {
    std::ofstream out(work + "/takumi.json", std::ios::binary);
    out << "{\"theme\": \"" << kThemes[theme].id << "\", \"size\": " << size << "}\n";
  }

  // --- names and pictures ---

  // name = "Seton's Clutch", the first in the file; a text's number <LOC ...> left out
  static std::string ScenarioName(const std::string& file) {
    size_t at = file.find("name");
    if (at != std::string::npos) at = file.find_first_of("'\"", at);
    if (at == std::string::npos) return "";
    std::string name;
    for (size_t i = at + 1; i < file.size() && file[i] != file[at] && name.size() < 80; ++i) {
      if (file[i] == '\\' && i + 1 < file.size()) ++i;
      name += file[i];
    }
    if (name.rfind("<LOC", 0) == 0) name = name.substr(std::min(name.find('>'), name.size() - 1) + 1);
    return name;
  }
  void ReadMaps() {
    mapsAsked = true;
    Run("map_list", "{}", [this](const JsonValue& v) {
      maps.clear();
      // (one entry a name, the first, which map_open takes. FAF's co-op missions on a map of the game hold a file of some letters
      // in the map's place: left out)
      std::set<std::string> known, left;
      for (const std::string& path : vfs->FindFiles("/maps", "*.scmap")) {
        const std::string file = path.substr(path.rfind('/') + 1), id = file.substr(0, file.rfind('.'));
        if (!known.insert(Lower(id)).second) continue;
        const auto info = vfs->GetFileInfo(path);
        if (info && info->size >= 1024) continue;
        left.insert(Lower(id));
      }
      known.clear();
      for (const JsonValue& m : v["maps"].items)
        if (!left.count(Lower(m.text)) && known.insert(Lower(m.text)).second) maps.push_back({m.text, m.text});
      for (const std::string& path : vfs->FindFiles("/maps", "*_scenario.lua")) {
        const auto file = vfs->ReadFile(path);
        if (!file) continue;
        std::string id = path.substr(path.rfind('/') + 1);
        id.resize(id.size() - std::strlen("_scenario.lua"));
        const std::string name = ScenarioName(*file);
        for (MapEntry& m : maps)
          if (!name.empty() && Same(m.id, id)) m.name = name;
      }
      // (the campaign's missions are named by their files)
      const char* missions[] = {"Black Day", "Dawn", "Red Flag", "Meltdown", "Mind Games", "Overlord"};
      for (MapEntry& m : maps) {
        const std::string id = Lower(m.id);
        if (id.size() == 8 && id.rfind("x1ca_00", 0) == 0 && id[7] >= '1' && id[7] <= '6') m.name = std::string("Mission ") + id[7] + ": " + missions[id[7] - '1'];
      }
      for (const JsonValue& m : v["own"].items) {
        std::ifstream in(work + "/maps/" + m.text + "/" + m.text + "_scenario.lua", std::ios::binary);
        const std::string name = ScenarioName(std::string(std::istreambuf_iterator<char>(in), {}));
        maps.push_back({m.text, name.empty() ? m.text : name, true});
      }
      std::sort(maps.begin(), maps.end(), [](const MapEntry& a, const MapEntry& b) { return a.own != b.own ? a.own : Lower(a.name) < Lower(b.name); });
    });
  }
  std::string NameOf(const std::string& id) const {
    if (Same(id, map) && commands->Own() && !commands->OnStage()->title.empty()) return commands->OnStage()->title;
    for (const MapEntry& m : maps)
      if (Same(m.id, id)) return m.name;
    return id;
  }
  void ReadProps() {
    propsAsked = true;
    props.clear();
    for (const maptool::PropKind& p : commands->PropsThere()) props.push_back({p, Friendly(p.name)});
    auto rank = [](const Prop& p) { return p.kind.kind == "tree" ? 0 : p.kind.kind == "bush" ? 1 : p.kind.kind == "rock" ? 2 : 3; };
    std::stable_sort(props.begin(), props.end(), [&](const Prop& a, const Prop& b) { return rank(a) < rank(b); });
  }
  void LetGo() { held = stood = point = 0, heldDrag = stoodDrag = pointDrag = false; }
  const render::OverlayProp* Held() const { return held ? commands->Props().Find(held) : nullptr; }
  ImTextureID MaterialPicture(const std::string& name) {
    if (materialFiles.empty()) {
      materialFiles[""];
      JsonValue remap;
      std::string why;
      const auto file = vfs->ReadFile(std::string(render::kRemasteredTerrain) + "/remap.json");
      if (file && render::ReadJson(*file, &remap, &why))
        for (const auto& m : remap["materials"].members) materialFiles[m.first] = render::kRemasteredTerrain + m.second["dir"].StringOr("") + "/" + m.first + "_albedo_4k.dds";
    }
    const auto at = materialFiles.find(name);
    return at == materialFiles.end() ? ImTextureID{0} : pictures->Of(at->second);
  }
  const std::string& LayerFile(int i) const { return picture->world()->map.albedo[static_cast<size_t>(i)].texture; }
  std::string LayerName(int i) const { return Friendly(layerLooks[i].material.empty() ? LayerFile(i) : layerLooks[i].material); }
  ImTextureID LayerPicture(int i) { return layerLooks[i].material.empty() ? pictures->Of(LayerFile(i)) : MaterialPicture(layerLooks[i].material); }

  // --- the panels ---

  static ImVec2 Window() { return ImGui::GetIO().DisplaySize; }
  static float Room() { return ImGui::GetContentRegionAvail().x; }

  bool CanUndo() const { return page == kPageSound ? sound->CanUndo() : commands->UndoSteps() > 0; }
  bool CanRedo() const { return page == kPageSound ? sound->CanRedo() : commands->RedoSteps() > 0; }
  void Undo() {
    if (page == kPageSound) sound->Undo();
    else Run("undo", "{}", [this](const JsonValue& v) { Undone(v); });
  }
  void Undone(const JsonValue& v) {
    if (rocking && v["rock"].kind == JsonValue::Object) rockKept = false, TakeRock(v);
  }
  void Redo() {
    if (page == kPageSound) sound->Redo();
    else Run("redo", "{}", [this](const JsonValue& v) { Undone(v); });
  }
  void Top() {
    const float w = Window().x;
    const bool paints = page == kPageTextures && !map.empty(), sounds = page == kPageSound && !map.empty(), units = paints || sounds;
    const maptool::UnitKind* unit = units ? UnitOf(commands->UnitShown()) : nullptr;
    const std::string name = map.empty() ? "Choose a map" : units ? unit ? UnitName(*unit) : "Choose a unit" : NameOf(map);
    const float wide = std::min(std::ceil(TextSize(name, kText, true).x / look.scale) + 1, 300.0f);
    BeginPanel("##map", ImVec2(S(kEdge), S(kEdge)), 44 + wide + 10 + 16 + 14, kTopHeight);
    {
      const ImVec2 at = ImGui::GetWindowPos(), is = ImGui::GetWindowSize();
      if (ImGui::InvisibleButton("##open", is)) {
        bool& pick = sounds ? soundPick : paintPick;
        if (units) pick = !side || settings || tries || !pick, side = true, settings = tries = false;
        else mapMenu = !mapMenu;
      }
      if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      ImDrawList* list = ImGui::GetWindowDrawList();
      const float y = at.y + is.y / 2;
      PutIcon(list, ImVec2(at.x + S(24), y), units ? icon::kUnits : icon::kSculpt, 20, look.theme->accent);
      PutText(list, ImVec2(at.x + S(44), y), name, kText, look.theme->text, true, kLeft, S(wide));
      PutIcon(list, ImVec2(at.x + is.x - S(22), y), icon::kDown, 16, look.theme->quiet);
    }
    EndPanel();

    const char* pages[] = {"Map", "Unit", "Effects", "Foliage", "Rocks", "Textures", "Sound"};
    float width = 12 + 2 * 6;
    for (const char* p : pages) width += TextSize(p, kText).x / look.scale + 32;
    if (w > S(2 * (kEdge + 330) + width)) {
      BeginPanel("##pages", ImVec2(w / 2, S(kEdge)), width, kTopHeight, 6, ImVec2(0.5f, 0));
      for (int i = 0; i < IM_ARRAYSIZE(pages); ++i) {
        if (i) ImGui::SameLine(0, S(2));
        const ImVec2 at = ImGui::GetCursorScreenPos(), is(TextSize(pages[i], kText).x + S(32), S(32));
        const bool built = i <= kPageEffects || i >= kPageRocks, on = i == (Rocking() || rockOpening ? kPageRocks : page);
        const bool turned = ImGui::InvisibleButton(pages[i], is);
        Known(pages[i]);
        if (turned && built && !on && !map.empty()) {
          if (Rocking()) CloseRock();
          if (i == kPageRocks) ToRocks();
          else Turn(static_cast<Page>(i));
        }
        if (built && ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (!built) Tip("Not built yet");
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (on) list->AddRectFilled(at, ImVec2(at.x + is.x, at.y + is.y), Ink(0.078f), S(kRoundInside));
        PutText(list, ImVec2(at.x + is.x / 2, at.y + is.y / 2), pages[i], kText, on ? look.theme->text : Faded(look.theme->quiet, built ? 1.0f : 0.55f), false, kMiddle);
      }
      EndPanel();
    }

    BeginPanel("##do", ImVec2(w - S(kEdge), S(kEdge)), 0, 0, 6, ImVec2(1, 0));
    if (IconButton("##settings", icon::kSettings, "Settings", true, settings)) settings = !settings, tries = false;
    ImGui::SameLine(0, S(4));
    if (IconButton("##undo", icon::kUndo, "Undo (Ctrl+Z)", CanUndo())) Undo();
    ImGui::SameLine(0, S(4));
    if (IconButton("##redo", icon::kRedo, "Redo (Ctrl+Y)", CanRedo())) Redo();
    ImGui::SameLine(0, S(4));
    const bool parts = Parts();
    const bool original = sounds ? !sound->After() : paints ? !commands->PaintShown() : parts ? !commands->PartsShown() : commands->ShownAs() != "ours";
    if (Button("Compare", {.icon = icon::kCompare, .on = original, .enabled = paints ? Textures() : !map.empty()})) {
      if (sounds) sound->SetAfter(original);
      else if (paints || parts) Run(paints ? "paint_show" : "part_show", original ? "{\"on\":true}" : "{\"on\":false}");
      else Run("overlay_show", original ? "{\"show\":\"ours\"}" : "{\"show\":\"map\"}");
    }
    if (sounds) Tip(original ? "You hear the game's own sounds. Click to hear yours again." : "Lets you hear the game's own sound (B)");
    else if (paints) Tip(original ? "This is the unit without your paint. Click to see it again." : "Shows the unit without your paint");
    else if (parts) Tip(original ? "This is the unit without your parts. Click to see them again." : "Shows the unit without your parts");
    else Tip(original ? "This is the map without your changes. Click to see them again." : "Shows the map without your changes");
    ImGui::SameLine(0, S(4));
    if (game.Has()) {
      const bool running = game.Running();
      if (Button("Try", {.icon = icon::kPlay, .on = tries, .enabled = !map.empty() && !running})) tries = !tries, settings = false;
      if (!tries) Tip(running ? "The game is running" : "Starts the game on this map, at this place");
      ImGui::SameLine(0, S(4));
    }
    const bool unsaved = UnsavedHere(), elsewhere = !unsaved && (commands->Unsaved() || UnitUnsaved());
    if (Button("Save", {.primary = true, .enabled = unsaved, .width = 60})) SaveHere();
    Tip(unsaved ? "There are changes that are not saved (Ctrl+S)" : !elsewhere ? "Everything is saved" : paints ? "The unit is saved. The map has changes that are not: Save on the Map page" : "The map is saved. A unit has changes that are not: Save on the Unit page");
    EndPanel();
  }

  bool newMap = false, newFocus = false;
  char newTitle[81] = "", newText[201] = "";
  std::shared_ptr<const maptool::Stage> titleOf;  // whose name and description the fields hold
  char newName[41] = "";
  int newSize = 1, newGround = 0, newWater = 0;
  float newPlayers = 2;
  void NewMapPanel() {
    Title("New map", "Level ground to shape, paint and fill. The game can play it as soon as it is made.");
    Gap(14);
    if (newFocus) newFocus = false, ImGui::SetKeyboardFocusHere();
    Search("##newname", newName, sizeof newName, "Its name", false);
    Heading("Size");
    const char* sizes[] = {"5 km", "10 km", "20 km", "40 km"};
    Choice("##newsize", sizes, 4, &newSize);
    Heading("Ground");
    const char* grounds[] = {"Grass", "Desert", "Snow", "Red", "Lava", "Crystal"};
    Choice("##newground", grounds, 6, &newGround);
    Heading("Water");
    const char* waters[] = {"None", "Where you dig", "Everywhere"};
    const char* what[] = {"Dry land. It stays dry, however deep you dig.", "Land that lies 2.5 m lower than the rest is under water.", "Sea 12 m deep. Raise islands out of it with Sculpt, the start places first."};
    Choice("##newwater", waters, 3, &newWater);
    Gap(6);
    Hint(what[newWater]);
    Heading("Players");
    Slider("Start places", &newPlayers, 1, 16, {.plain = 2});
    newPlayers = std::round(newPlayers);
    Hint("They stand in a ring, each with mass and hydrocarbon. Place, Markers moves them.");
    Gap(14);
    std::string name;
    for (const char c : Lower(newName))
      if (std::isalnum(static_cast<unsigned char>(c))) name += c;
      else if (!name.empty() && name.back() != '_') name += '_';
    while (!name.empty() && name.back() == '_') name.pop_back();
    // (the map's folder is named from the name's English letters and digits: say so, so a name of other letters does not
    // leave "Make it" grey without a word; Astra's idea, 2026-12-14, our words)
    // (Windows keeps these names for its devices: no folder can have one; map_new refuses them, and four letters from com or lpt too)
    const bool device = name == "con" || name == "prn" || name == "aux" || name == "nul" ||
                        (name.size() == 4 && (name.starts_with("com") || name.starts_with("lpt")));  // (as GoodName, src/sim/new_map.cpp)
    if (*newName && name.empty()) Hint("The name needs at least one English letter or digit: the map's folder is named after them.");
    else if (device) Hint(("\"" + name + "\" is refused as a map's name, as Windows keeps con, prn, aux, nul and names like com1 and lpt1 for itself: give the map another name.").c_str());
    else if (!name.empty()) Hint(("Its folder: " + name).c_str());
    if (Button("Make it", {.primary = true, .enabled = !name.empty() && !device && !commands->Busy(), .width = 170})) {
      newValues = "{\"name\":" + maptool::Quoted(name) + ",\"title\":" + maptool::Quoted(newName) + ",\"size\":" + std::to_string(256 << newSize) + ",\"ground\":\"" + Lower(grounds[newGround]) +
                  "\",\"players\":" + Number(newPlayers) + (newWater == 0 ? "}" : newWater == 1 ? ",\"height\":20,\"water\":17.5}" : ",\"height\":13,\"water\":25}");
      if (commands->Unsaved()) ask = kAskNew;
      else MakeNew();
    }
    ImGui::SameLine(0, S(8));
    if (Button("Cancel", {.width = 170}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) newMap = false;
  }
  std::string newValues;
  void MakeNew() {
    Run("map_new", newValues, [this](const JsonValue&) {
      newMap = mapMenu = false;
      *newName = 0;
      ReadMaps();
    });
  }
  void MapMenu() {
    if (!mapMenu && (!map.empty() || commands->Busy())) return;  // (there is nothing else to do without a map)
    const float most = Window().y / look.scale - kRailTop - kEdge;
    const bool first = map.empty();
    BeginPanel("##maps", first ? ImVec2(Window().x / 2, S(kRailTop)) : ImVec2(S(kEdge), S(kEdge + kTopHeight + 8)), 380, std::min(560.0f, most), 14, ImVec2(first ? 0.5f : 0.0f, 0));
    if (ImGui::IsWindowAppearing()) ImGui::SetWindowFocus(), newMap = false;
    if (newMap) {
      NewMapPanel();
      EndPanel();
      return;
    }
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    Search("##search", mapSearch, sizeof mapSearch, "Search maps");
    Gap(8);
    if (Button("New map", {.icon = icon::kPlus, .width = -1})) newMap = newFocus = true;
    if (!first && commands->Own()) {
      Heading("This map's name and description");
      const auto stage = commands->OnStage();
      if (titleOf != stage) titleOf = stage, std::snprintf(newTitle, sizeof newTitle, "%s", stage->title.c_str()), std::snprintf(newText, sizeof newText, "%s", stage->description.c_str());
      Search("##title", newTitle, sizeof newTitle, "Its name", false);
      const bool titled = ImGui::IsItemDeactivatedAfterEdit() && *newTitle;
      Gap(6);
      Search("##text", newText, sizeof newText, "What the lobby says about it", false);
      const bool told = ImGui::IsItemDeactivatedAfterEdit();
      // (only what was written: the other may be longer than its field here)
      if (titled) Run("map_set", "{\"title\":" + maptool::Quoted(newTitle) + "}");
      if (told) Run("map_set", "{\"description\":" + maptool::Quoted(newText) + "}");
      Heading("Maps");
    } else {
      Gap(8);
    }
    ImGui::BeginChild("##list", ImVec2(0, 0), 0, ImGuiWindowFlags_NoNav);
    const std::string wanted = Lower(mapSearch);
    for (const MapEntry& m : maps) {
      if (Lower(m.name).find(wanted) == std::string::npos && Lower(m.id).find(wanted) == std::string::npos) continue;
      if (Row(m.id.c_str(), m.name, m.own ? "yours" : m.name == m.id ? "" : m.id, Same(m.id, map))) Open(m.id);
    }
    ImGui::EndChild();
    const bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (!first && !inside && ImGui::IsMouseClicked(0) && ImGui::GetIO().MousePos.y > S(kEdge + kTopHeight)) mapMenu = false;
    EndPanel();
  }

  void Tries() {
    if (!tries || map.empty()) return;
    BeginPanel("##tries", ImVec2(Window().x - S(kEdge), S(kRailTop)), kSideWidth, 0, kSidePad, ImVec2(1, 0));
    Title("Try in game", commands->Unsaved() ? "Saves your changes, then starts the game on this map, at this place." : "Starts the game on this map, at this place.");
    Gap(14);
    if (Button("Look around", {.primary = true, .width = -1})) tries = false, TryIt(false);
    Gap(8);
    Hint("No fog and no opponent.");
    Gap(14);
    if (Button("Play against one AI", {.width = -1})) tries = false, TryIt(true);
    EndPanel();
  }
  void Settings() {
    if (!settings) return;
    BeginPanel("##settingspanel", ImVec2(Window().x - S(kEdge), S(kRailTop)), kSideWidth, 0, kSidePad, ImVec2(1, 0), Window().y - S(kRailTop + kEdge));
    Title("Settings", nullptr);
    Heading("Theme");
    const float each = (Room() - S(16)) / 3;
    for (int i = 0; i < kThemeCount; ++i) {
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      const ImVec2 at = ImGui::GetCursorScreenPos(), is(each, S(58));
      const Theme& t = kThemes[i];
      if (ImGui::InvisibleButton(t.id, is)) theme = i, WriteSettings();
      if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      ImDrawList* list = ImGui::GetWindowDrawList();
      const ImVec2 b(at.x + is.x, at.y + is.y);
      list->AddRectFilled(at, b, t.panel | IM_COL32_A_MASK, S(kRoundInside));
      list->AddRect(at, b, i == theme ? look.theme->accent : Ink(0.16f), S(kRoundInside), S(i == theme ? 2.0f : 1.0f));
      list->AddRectFilled(ImVec2(at.x + S(12), at.y + S(16)), ImVec2(b.x - S(12), at.y + S(20)), t.accent, S(2));
      PutText(list, ImVec2((at.x + b.x) / 2, at.y + S(39)), t.name, kSmall, t.text, false, kMiddle);
    }
    Heading("Size of the panels");
    const char* sizes[] = {"Auto", "100", "125", "150", "175", "200"};
    const int percent[] = {0, 100, 125, 150, 175, 200};
    int chosen = 0;
    for (int i = 0; i < 6; ++i)
      if (percent[i] == size) chosen = i;
    if (Choice("##size", sizes, 6, &chosen)) size = percent[chosen], WriteSettings();
    Heading("Picture");
    const char* names[5] = {"Sky, clouds and air", "Soft shadows", "Ray tracing", "Rain, waves and surf", "Grass and fine detail"};
    const char* values[5] = {"atmosphere", "soft_shadows", "ray_tracing", "weather_effects", "ground_detail"};
    for (int i = 0; i < 5; ++i) {
      if (i) Gap(6);
      if (SwitchCard(names[i], nullptr, &looks[i])) Run("looks_set", std::string("{\"") + values[i] + "\":" + (looks[i] ? "true}" : "false}"));
    }
    EndPanel();
  }

  void Turn(Page to) {
    const Page from = page;
    page = to;
    side = true;
    mapMenu = settings = tries = false;
    stroke = false;
    LetGo();
    EndDraw();
    commands->lift = 0;
    if (from == kPageSound) sound->Leave();
    if (from == kPageUnit) {
      if (!commands->UnitShown().empty()) Run("lights_show", "{\"show\":false}");
      lightsOf.clear();
      Night(false);
    }
    if (to == kPageMap) {
      if (!commands->UnitShown().empty()) Run("unit_show", "{}");
      return;
    }
    if (to == kPageTextures) {
      paintPick = unitAsked.empty();
      if (!unitAsked.empty()) ShowUnit(unitAsked);
      return;
    }
    if (to == kPageSound) {
      if (!sound) {
        sound = std::make_unique<SoundPage>(vfs, work, &commands->UnitsThere(), !script.Running());
        sound->say = [this](const std::string& text) { Say(text); };
      }
      sound->Open(unitAsked);
      soundPick = false;
      if (!unitAsked.empty() && (commands->UnitShown() != unitAsked || unitSize[0] <= 0)) ShowUnit(unitAsked);
      return;
    }
    unitTool = kUnitChoose;
    effectTool = unitAsked.empty() ? kEffectUnit : kEffectWeapons;
    if (!unitAsked.empty() && (commands->UnitShown() != unitAsked || unitSize[0] <= 0)) ShowUnit(unitAsked);
    else NearAgain();
  }
  void EffectRail() {
    BeginPanel("##effecttools", ImVec2(S(kEdge), S(kRailTop)), kRailWidth, 0, 6);
    const struct {
      const char* name;
      const char* icon;
      const char* tip;
    } tools[kEffectTools] = {{"Unit", icon::kUnits, "Choose the unit"}, {"Weapons", icon::kWeapons, "What the unit fires, and its death"}, {"Single", icon::kDeath, "Any effect or shot by itself"}};
    for (int i = 0; i < kEffectTools; ++i) {
      if (i) Gap(2);
      const bool on = effectTool == i && side && !settings && !tries;
      if (ToolButton(tools[i].name, tools[i].icon, on, true)) {
        side = !on;
        if (i == kEffectAlone && effectTool != i && !commands->UnitShown().empty()) {  // (the unit out of the way, the view as it is)
          const auto view = commands->camera;
          Run("unit_show", "{}", [this, view](const JsonValue&) { commands->camera = view; });
        } else if (i != kEffectAlone && commands->UnitShown().empty() && !unitAsked.empty()) {
          ShowUnit(unitAsked);
        } else if (i == kEffectUnit) {
          NearAgain();
        }
        effectTool = static_cast<EffectTool>(i);
        settings = tries = false;
      }
      Tip(tools[i].tip);
    }
    EndPanel();
  }
  void UnitRail() {
    BeginPanel("##unittools", ImVec2(S(kEdge), S(kRailTop)), kRailWidth, 0, 6);
    const struct {
      const char* name;
      const char* icon;
      bool built;
    } tools[kUnitTools] = {{"Unit", icon::kUnits, true}, {"Materials", icon::kMaterials, true}, {"Parts", icon::kParts, true}, {"Lights", icon::kLights, true}, {"Death", icon::kDeath, true}};
    for (int i = 0; i < kUnitTools; ++i) {
      if (i) Gap(2);
      const bool on = unitTool == i && side && !settings && !tries;
      if (ToolButton(tools[i].name, tools[i].icon, on, tools[i].built)) {
        side = !on;
        unitTool = static_cast<UnitTool>(i);
        settings = tries = false;
      }
      if (!tools[i].built) Tip("Not built yet");
    }
    EndPanel();
  }
  void Rail() {
    if (page == kPageTextures) return LayersPanel();
    if (page == kPageSound) return sound->List(Window().y - S(kRailTop + kEdge));
    if (page == kPageUnit) return UnitRail();
    if (page == kPageEffects) return EffectRail();
    BeginPanel("##tools", ImVec2(S(kEdge), S(kRailTop)), kRailWidth, 0, 6);
    const struct {
      const char* name;
      const char* icon;
      bool built;
    } tools[kTools] = {{"Look", icon::kLook, true},   {"Sculpt", icon::kSculpt, true}, {"Paint", icon::kPaint, true}, {"Materials", icon::kMaterials, true},
                       {"Water", icon::kWater, true}, {"Place", icon::kPlace, true}};
    for (int i = 0; i < kTools; ++i) {
      if (i == kToolPlace) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x + S(8), at.y + S(6)), ImVec2(at.x + S(kRailWidth - 20), at.y + S(6)), look.theme->line, S(1));
        Gap(12);
      } else if (i) {
        Gap(2);
      }
      const bool on = tool == i && side && !settings && !tries;
      if (ToolButton(tools[i].name, tools[i].icon, on, tools[i].built)) {
        side = !on;  // (a second click puts the panel away)
        tool = static_cast<Tool>(i);
        settings = tries = pickMaterial = false;
      }
      if (!tools[i].built) Tip("Not built yet");
    }
    EndPanel();
  }

  // (the planet's values show under our day's light alone)
  void NeedsOurLight() {
    if (!ownLight) return;
    Gap(16);
    Hint("The map's own light is on. The values below show in our daylight.");
    Gap(10);
    if (Button("Show our daylight", {.width = -1})) SendLight();
  }
  void PlanetColour(const char* label, const char* value, float* rgb) {
    const Slid s = Tint(label, rgb);
    Send("planet_set", "\"" + std::string(value) + "\":" + Triple(rgb), s);
  }
  void PlanetSlider(const char* label, const char* value, float* v, float low, float high, const SliderLook& how) {
    const Slid s = Slider(label, v, low, high, how);
    Send("planet_set", "\"" + std::string(value) + "\":" + Number(*v), s);
  }

  // --- the Look panel's Check: the map looked over by the engine (sim/map_check.h) ---
  // Of the ground the game walks on: a map of our own as it is now; of another its file, whatever is shaped here for the eye.

  int lookHow = 0, checkWho = 0;  // lookHow: Light, Check
  std::shared_ptr<const maptool::MapCommands::Checked> check;  // (null: not done yet)
  std::vector<uint32_t> checkPixels;  // for the small map
  int checkShown = -1;                // whom they are of, and of which check
  unsigned checkNumber = 0;
  bool checkNew = false;
  render::gfx::Texture checkTexture;
  static constexpr uint8_t kWho[] = {moho::kWayLand, moho::kWayAmphibious, moho::kWayHover, moho::kWayNaval};

  bool Checking() const { return page == kPageMap && tool == kToolLook && lookHow == 1 && side && !settings && !tries && !map.empty(); }
  void TakeCheck() {
    const bool links = Placing(kMarkers) && commands->Own() && !commands->OnStage()->links.empty();
    check = Checking() || links ? commands->CheckNow() : nullptr;
    if (!Checking() || !check || check->found.ways.empty() || (checkShown == checkWho && checkNumber == check->number)) return;
    checkShown = checkWho;
    checkNumber = check->number;
    checkPixels.resize(check->found.ways.size());
    for (size_t i = 0; i < checkPixels.size(); ++i) checkPixels[i] = check->found.ways[i] & kWho[checkWho] ? 0 : 0x8cff3b30u;
    checkWidth = check->found.width, checkHeight = check->found.height;
    checkNew = true;
  }
  int checkWidth = 0, checkHeight = 0;
  // Over the land in the window: red where they cannot go.
  void DrawCheck() {
    if (!Checking() || !check || check->found.ways.empty()) return;
    const moho::MapCheck& checked = check->found;
    const render::Camera& c = commands->camera;
    const float half = std::clamp(c.distance * 1.6f, 24.0f, static_cast<float>(std::max(checked.width, checked.height)));
    int step = 1;
    while (2 * half / static_cast<float>(step) > 140) step *= 2;
    auto from = [&](float middle) { return std::max(0, static_cast<int>(middle - half) / step * step); };
    const int x0 = from(c.target.x), z0 = from(c.target.z), x1 = std::min(checked.width, static_cast<int>(c.target.x + half)), z1 = std::min(checked.height, static_cast<int>(c.target.z + half));
    const int across = std::max(0, (x1 - x0) / step) + 1;
    struct Corner {
      ImVec2 at;
      bool seen = false;
    };
    std::vector<Corner> before(static_cast<size_t>(across)), now(static_cast<size_t>(across));
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    const ImDrawFlags flags = list->Flags;
    list->Flags &= ~ImDrawFlags_AAFill;  // (soft edges would draw a grid)
    for (int z = z0; z <= z1; z += step) {
      for (int i = 0; i < across; ++i) {
        Corner& k = now[static_cast<size_t>(i)];
        const float x = static_cast<float>(x0 + i * step);
        k.seen = picture->Project({x, picture->GroundHeight(x, static_cast<float>(z)) + 0.05f, static_cast<float>(z)}, &k.at.x, &k.at.y);
      }
      for (int i = 0; z > z0 && i + 1 < across; ++i) {
        const size_t cell = static_cast<size_t>(z - step / 2 - 1) * static_cast<size_t>(checked.width) + static_cast<size_t>(x0 + i * step + step / 2);
        if (checked.ways[cell] & kWho[checkWho]) continue;
        const Corner &a = before[static_cast<size_t>(i)], &b = before[static_cast<size_t>(i) + 1], &d = now[static_cast<size_t>(i)], &e = now[static_cast<size_t>(i) + 1];
        if (!a.seen || !b.seen || !d.seen || !e.seen) continue;
        if ((e.at.x - a.at.x) * (d.at.y - b.at.y) - (e.at.y - a.at.y) * (d.at.x - b.at.x) <= 0) continue;  // (a slope that looks away)
        list->AddQuadFilled(a.at, b.at, e.at, d.at, IM_COL32(255, 59, 48, 80));
      }
      std::swap(before, now);
    }
    for (const auto& f : checked.findings) {
      ImVec2 at;
      if (!picture->Project({f.x, picture->GroundHeight(f.x, f.z), f.z}, &at.x, &at.y)) continue;
      list->AddCircleFilled(at, S(5), f.fault ? IM_COL32(255, 59, 48, 255) : IM_COL32(255, 190, 60, 255));
      list->AddCircle(at, S(5), IM_COL32_WHITE, 0, S(1.5f));
    }
    list->Flags = flags;
  }
  void CheckPanel() {
    if (!check) return Hint("Looking the map over\xE2\x80\xA6");
    const moho::MapCheck& checked = check->found;
    if (checked.ways.empty()) return Hint("This map's file cannot be read.");
    Heading("Red: they cannot go there");
    const char* who[] = {"Tanks", "Walkers", "Hover", "Ships"};
    Choice("##who", who, 4, &checkWho);
    Gap(4);
    const char* what[] = {"Tanks and everything else that drives on land.", "The commander and all that walks on the sea bed.", "Hover units and engineers.", "Ships of a frigate's size and more."};
    Hint(what[checkWho]);
    const auto faults = std::count_if(checked.findings.begin(), checked.findings.end(), [](const auto& f) { return f.fault; });
    Heading("Found");
    if (checked.findings.empty()) Hint("Nothing wrong with its starts, mass and AI markers.");
    else Hint(((faults ? std::to_string(faults) + (faults == 1 ? " fault" : " faults") : std::string("No faults")) + ". Click a line to go there.").c_str());
    Gap(4);
    ImGui::BeginChild("##found", ImVec2(0, S(std::max(1.0f, 34.0f * static_cast<float>(std::min<size_t>(checked.findings.size(), 12))))));  // (0 would be all there is)
    int i = 0;
    for (const auto& f : checked.findings) {
      if (Row(("##f" + std::to_string(i++)).c_str(), f.text, f.fault ? "fault" : "", false)) {
        commands->camera.target = {f.x, picture->GroundHeight(f.x, f.z), f.z};
        commands->camera.distance = std::min(commands->camera.distance, 60.0f);
        commands->Settle();
      }
      Tip(f.text);
    }
    ImGui::EndChild();
    Gap(6);
    Hint(commands->Own() ? "It follows what you shape and place." : "This is the ground the game uses. Land shaped here on a finished map is for the eye only.");
  }

  void LookPanel() {
    Title("Look", "The right button turns, the middle button moves, the wheel zooms.");
    Gap(12);
    const char* hows[] = {"Light", "Check"};
    Choice("##lookhow", hows, 2, &lookHow);
    if (lookHow == 1) return CheckPanel();
    Heading("View");
    const float half = (Room() / look.scale - 8) / 2;
    if (Button("Whole map", {.width = half})) Run("view_whole", "{}");
    Tip("Home");
    ImGui::SameLine(0, S(8));
    if (Button("As in a game", {.width = half})) Run("view_set", "{\"distance\":90,\"pitch\":50}");
    NeedsOurLight();
    Heading("This planet's light");
    PlanetColour("Sunlight", "sun", planet.sun);
    PlanetColour("Sky and shadows", "sky", planet.sky);
    PlanetColour("Moonlight", "night", planet.night);
    PlanetColour("Clouds", "clouds", planet.clouds);
    Gap(6);
    PlanetSlider("Day", "brightness", &planet.brightness, 0, 2, {.unit = "%", .as = 100, .plain = 1});
    PlanetSlider("Night", "night_brightness", &planet.nightBrightness, 0, 4, {.unit = "%", .as = 100, .plain = 1});
    PlanetSlider("Cloudy days", "cloudy_brightness", &planet.cloudyBrightness, 0.25f, 4, {.unit = "%", .as = 100, .plain = 1});
    PlanetSlider("Sun at noon", "sun_height", &planet.sunHeight, 18, 90, {.unit = "degrees", .plain = 55});
    Heading("This planet's weather");
    const SliderLook share{.unit = "%", .as = 100};
    PlanetSlider("Mist at dawn", "mist", &planet.mist, 0, 1, share);
    PlanetSlider("Steam after rain", "steam", &planet.steam, 0, 1, share);
    PlanetSlider("Ash", "ash", &planet.ash, 0, 1, share);
    PlanetSlider("Crystal dust", "crystal_dust", &planet.crystalDust, 0, 1, share);
    PlanetSlider("Smoke", "smoke", &planet.smoke, 0, 1, share);
    PlanetSlider("Dry lightning", "dry_lightning", &planet.dryLightning, 0, 1, share);
    PlanetSlider("Aurora", "aurora", &planet.aurora, 0, 1, share);
    Gap(4);
    if (Button("Back to our own sky", {.width = -1})) Run("planet_set", "{\"own\":true}");
  }

  float waterHeight = 0;
  bool waterHeld = false;
  void WaterPanel() {
    Title("Water", "The sea's own colour on this planet, and the sky it mirrors.");
    if (commands->Own() && picture->world()) {
      Heading("Height");
      if (!waterHeld && !commands->Busy()) waterHeight = picture->world()->map.water.present ? picture->world()->map.water.elevation : 0;
      const Slid s = Slider("Water", &waterHeight, 0, 100, {.unit = "m", .digits = 1, .bySquare = true, .plain = 17.5f});
      waterHeld = (waterHeld || s.changed) && !s.done;
      if (s.done) Run("map_set", "{\"water\":" + Number(waterHeight) + "}");
      Hint("Land that lies lower is under water. 0: none.");
    }
    NeedsOurLight();
    Heading("Colour");
    PlanetColour("Water", "water", planet.water);
  }

  void SculptPanel() {
    const Shape& s = kShapes[shape];
    Title("Sculpt", std::strcmp(s.tool, s.turned) ? "Drag to shape the land. Hold Shift for the opposite." : "Drag over the land.");
    Heading("Shape");
    const float each = (Room() - S(16)) / 3;
    for (int i = 0; i < IM_ARRAYSIZE(kShapes); ++i) {
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (ShapeButton(kShapes[i].name, kShapes[i].icon, shape == i, each)) shape = i;
    }
    Heading("Brush");
    Slider("Size", &radius, 2, 300, {.unit = "m", .bySquare = true, .plain = 36});
    if (s.height) Slider("Height", &height, 0.5f, 100, {.unit = "m", .digits = 1, .bySquare = true, .plain = 12});
    else Slider("Strength", &effect, 0.05f, 1, {.unit = "%", .as = 100, .plain = 0.5f});
    if (!std::strcmp(s.tool, "ridges") || !std::strcmp(s.tool, "noise")) Slider("Roughness", &grain, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f});
    Heading("Keep as it is");
    const char* names[] = {"Paths", "Bases", "Water", "Nothing"};
    const char* kinds[] = {"walked", "places", "water", "nothing"};
    const char* what[] = {"Ground that units can walk on, bases, water and shores stay as they are.", "Bases, mass points, water and shores stay. Trees and rocks move with the ground.",
                          "Only water and shores stay. Units follow the new ground in a game.", "The brush changes everything."};
    int chosen = 0;
    for (int i = 0; i < 4; ++i)
      if (keep == kinds[i]) chosen = i;
    if (Choice("##keep", names, 4, &chosen)) keep = kinds[chosen], Run("protect_set", "{\"keep\":\"" + keep + "\"}");
    Gap(8);
    Hint(what[chosen]);
    Gap(10);
    if (SwitchCard("Show it in red", nullptr, &showKept)) Run("protect_set", showKept ? "{\"show\":true}" : "{\"show\":false}");
  }

  void PaintPanel() {
    Title("Paint", "Pick a material, then drag over the ground. Hold Shift to bring back the map's own.");
    if (!picture->world()) return;
    Heading("Material");
    const float each = (Room() - S(24)) / 4;
    int n = 0;
    bool there = false;
    for (const JsonValue& l : layers["layers"].items) {
      const int i = static_cast<int>(l["layer"].NumberOr(0));
      if (i < 0 || i > 8 || (i > 4 && picture->world()->map.shader != "TTerrainXP")) continue;  // (9 is no paint; a map of the first game has four masks)
      if (paint < 0) paint = i;
      if (n % 4) ImGui::SameLine(0, S(8));
      else if (n) Gap(10);
      ++n;
      if (Tile(std::to_string(i).c_str(), LayerName(i), LayerPicture(i), paint == i, each)) paint = i;
      Tip(LayerName(i) + (i ? "" : ", the ground under all others"));
      there = there || paint == i;
    }
    if (!there) paint = -1;
    Heading("Brush");
    Slider("Size", &paintRadius, 1, 300, {.unit = "m", .digits = 1, .bySquare = true, .plain = 24});
    Slider("Strength", &paintShare, 0.05f, 1, {.unit = "%", .as = 100, .plain = 1});
    Slider("Soft edge", &softEdge, 0, 1, {.unit = "%", .as = 100, .plain = 0.45f});
    Slider("Torn edge", &ragged, 0, 1, {.unit = "%", .as = 100, .plain = 0.35f});
    Gap(6);
    SwitchCard("Steep ground only", "Flat ground keeps what it has.", &steepOnly);
  }

  // One colour of the layer's texture given another: the grass, not the stones in it.
  void OneColour(const std::string& number, render::LayerLook& k) {
    auto send = [&](const char* value, const std::string& to, const Slid& s) { Send("layer_edit", "\"layer\":" + number + ",\"" + value + "\":" + to, s); };
    if (const std::string of = number + (k.material.empty() ? LayerFile(layer) : k.material); coloursOf != of && !commands->Busy() && mine.empty()) {
      coloursOf = of;
      colours.clear();
      Run("layer_colors", "{\"layer\":" + number + "}", [this](const JsonValue& v) {
        for (const JsonValue& c : v["colors"].items)
          if (c["color"].items.size() == 3) colours.push_back({{static_cast<float>(c["color"].items[0].number), static_cast<float>(c["color"].items[1].number), static_cast<float>(c["color"].items[2].number)}, static_cast<float>(c["share"].NumberOr(0))});
      });
    }
    Heading("Which of its colours");
    const int most = std::min<int>(static_cast<int>(colours.size()), 8);
    const float wide = most ? (Room() - S(6) * static_cast<float>(most - 1)) / static_cast<float>(most) : 0;
    ImDrawList* list = ImGui::GetWindowDrawList();
    for (int i = 0; i < most; ++i) {
      const Shade& c = colours[static_cast<size_t>(i)];
      if (i) ImGui::SameLine(0, S(6));
      ImGui::PushID(i);
      const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + wide, a.y + S(34));
      if (ImGui::InvisibleButton("##shade", ImVec2(wide, S(34))) && !commands->Busy()) Run("layer_edit", "{\"layer\":" + number + ",\"pick\":" + Triple(c.color) + "}");
      if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      const bool on = k.pick[0] >= 0 && std::fabs(c.color[0] - k.pick[0]) + std::fabs(c.color[1] - k.pick[1]) + std::fabs(c.color[2] - k.pick[2]) < 0.004f;
      list->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(c.color[0], c.color[1], c.color[2], 1)), S(6));
      list->AddRect(a, b, on ? look.theme->accent : Ink(ImGui::IsItemHovered() ? 0.5f : 0.15f), S(6), S(on ? 2.5f : 1));
      Tip("About " + std::to_string(static_cast<int>(c.share * 100 + 0.5f)) + " % of it");
      ImGui::PopID();
    }
    if (!most) Hint("Reading its colours\xE2\x80\xA6");
    Gap(8);
    if (Button(pickColour ? "Click on the ground" : "Take it from the ground", {.on = pickColour, .width = -1})) pickColour = !pickColour;
    if (k.pick[0] < 0) return;
    Gap(12);
    const Slid to = Colour("Becomes", k.to, k.pick);
    send("to", Triple(k.to), to);
    auto slider = [&](const char* label, const char* value, float* v, float low, float high, float plain) {
      const Slid s = Slider(label, v, low, high, {.unit = "%", .as = 100, .plain = plain});
      send(value, Number(*v), s);
    };
    slider("Colours like it too", "reach", &k.reach, 0, 1, 0.3f);
    slider("Strength", "strength", &k.toStrength, 0, 1, 1);
    slider("Its brightness", "brightness", &k.toBrightness, 0, 4, 1);
    if (Button("Its own colour again", {.width = -1})) Run("layer_edit", "{\"layer\":" + number + ",\"pick\":null,\"to\":null}");
  }
  // A second material laid into it.
  void Mixed(const std::string& number, render::LayerLook& k) {
    Gap(12);
    if (Button(k.mix.empty() ? "Choose a second material" : "Another second material", {.width = -1})) pickMaterial = pickMix = true;
    if (k.mix.empty()) return Hint("It is laid into this one: moss between the stones, gravel in the sand.");
    Heading(("With " + Friendly(k.mix)).c_str());
    const char* words[] = {"Patches", "Hollows", "Tops"};
    const char* names[] = {"patches", "hollows", "tops"};
    int where = k.where == "hollows" ? 1 : k.where == "tops" ? 2 : 0;
    if (Choice("##where", words, 3, &where)) Run("layer_edit", "{\"layer\":" + number + ",\"where\":\"" + names[where] + "\"}");
    Gap(10);
    auto slider = [&](const char* label, const char* value, float* v, float low, float high, const SliderLook& how) {
      const Slid s = Slider(label, v, low, high, how);
      Send("layer_edit", "\"layer\":" + number + ",\"" + value + "\":" + Number(*v), s);
    };
    slider("How much of it", "share", &k.share, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f});
    if (where == 0) slider("Number of patches", "patches", &k.patches, 4, 64, {.plain = 16});
    slider("Finer pattern", "mix_repeat", &k.mixRepeat, 1, 8, {.unit = "x", .digits = 1, .plain = 1});
    if (Button("Without it", {.width = -1})) Run("layer_edit", "{\"layer\":" + number + ",\"mix\":\"none\"}");
  }
  // The layer as it is now, as a material of one's own.
  void KeepMaterial(const std::string& number, const render::LayerLook& k) {
    Heading("Keep it as a new material");
    if (k.material.empty() && layers["layers"].items.size() > 0) {
      bool ours = false;
      for (const JsonValue& l : layers["layers"].items) ours = ours || (static_cast<int>(l["layer"].NumberOr(-1)) == layer && l["from"].kind == JsonValue::String);
      if (!ours) return Hint("The game's own texture cannot be kept as a new one. Choose one of our materials first.");
    }
    Search("##ownname", ownName, sizeof ownName, "Its name", false);
    Gap(8);
    std::string name;
    for (const char c : Lower(ownName)) name += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    if (Button("Keep", {.primary = true, .enabled = !name.empty(), .width = -1}))
      Run("material_save", "{\"layer\":" + number + ",\"name\":" + maptool::Quoted(name) + "}", [this](const JsonValue&) { *ownName = 0, ReadOwns(), Say("Kept. It is under Yours when you choose a material."); });
  }
  void PickMouse() {
    if (page != kPageMap || tool != kToolMaterials || groundHow != 1 || pickMaterial || !side || settings || tries || ask != kAskNothing || map.empty()) pickColour = false;
    const ImGuiIO& io = ImGui::GetIO();
    if (!pickColour || io.WantCaptureMouse || !ImGui::IsMousePosValid()) return;
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    Vec3 at;
    if (!ImGui::IsMouseClicked(0) || commands->Busy() || !commands->LandAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, &at)) return;
    for (const auto& l : commands->LayersAt(at.x, at.z))
      if (l.layer == layer && l.share > 0.02f && l.color[0] >= 0) {
        pickColour = false;
        return Run("layer_edit", "{\"layer\":" + std::to_string(layer) + ",\"pick\":" + Triple(l.color) + "}");
      }
    Say("This material does not lie there.");
  }

  void MaterialsPanel() {
    Title("Materials", pickMaterial ? pickMix ? "Choose what is mixed in." : "Choose what lies here instead." : "The ground is made of these. Choose one to change it.");
    if (!picture->world()) return;
    const float each = (Room() - S(24)) / 4;
    const std::string number = std::to_string(layer);
    int n = 0;
    auto next = [&n] {  // four in a row
      if (n % 4) ImGui::SameLine(0, S(8));
      else if (n) Gap(10);
      ++n;
    };
    if (pickMaterial) {
      Gap(14);
      Search("##materials", materialSearch, sizeof materialSearch, "Search materials");
      Gap(14);
      auto tile = [&](const std::string& name, const std::string& label, ImTextureID image) {
        next();
        if (Tile(name.c_str(), label, image, (pickMix ? layerLooks[layer].mix : layerLooks[layer].material) == (name == "own" ? "" : name), each, true)) {
          Run(pickMix ? "layer_edit" : "layer_set", "{\"layer\":" + number + (pickMix ? ",\"mix\":" : ",\"material\":") + maptool::Quoted(name) + "}");
          pickMaterial = pickMix = false;
        }
        Tip(name == "own" ? "The map's own texture" : name);
      };
      const std::string wanted = Lower(materialSearch);
      if (wanted.empty() && !pickMix) tile("own", "The map's", pictures->Of(LayerFile(layer)));
      if (!owns.empty() && !pickMix) {
        bool any = false;
        for (const Own& o : owns) {
          if (OwnName(o.name).find(wanted) == std::string::npos && o.name.find(wanted) == std::string::npos) continue;
          if (!any) Heading("Yours"), n = 0;
          any = true;
          tile(o.name, OwnName(o.name), MaterialPicture(o.from));
          const bool out = ImGui::IsItemClicked(1);
          Dot(o.to, ImGui::GetItemRectMin(), each);
          if (out) {
            Run("material_remove", "{\"name\":" + maptool::Quoted(o.name) + "}", [this](const JsonValue&) { ReadOwns(), Say("Taken out of the list. Maps that use it keep their look."); });
            break;
          }
        }
        if (any) Gap(4), Hint("The right button takes one of yours out of the list.");
      }
      const struct {
        const char* name;
        const char* first;
        const char* second;
      } kinds[] = {{"Grass and forest", "Grass", "Forest"}, {"Soil", "Soil", "Mud"}, {"Rock", "Rock", "Scree"}, {"Sand", "Sand", "Sand"}, {"Snow", "Snow", "Snow"}, {"More", "", ""}};
      std::set<std::string> done;
      for (const auto& kind : kinds) {
        bool any = false;
        for (const std::string& m : materials) {
          const std::string label = Friendly(m);
          if (done.count(m) || (label.rfind(kind.first, 0) != 0 && label.rfind(kind.second, 0) != 0)) continue;
          done.insert(m);
          if (m.find(wanted) == std::string::npos && Lower(label).find(wanted) == std::string::npos) continue;
          if (!any) Heading(kind.name), n = 0;
          any = true;
          tile(m, label, MaterialPicture(m));
        }
      }
      Gap(14);
      if (Button("Back", {.width = -1})) pickMaterial = pickMix = false;
      return;
    }
    Heading("Layers");
    bool there = false;
    for (const JsonValue& l : layers["layers"].items) {
      const int i = std::clamp(static_cast<int>(l["layer"].NumberOr(0)), 0, 9);
      next();
      if (Tile(std::to_string(i).c_str(), i == 9 ? "Wide tint" : LayerName(i), LayerPicture(i), layer == i, each)) layer = i;
      if (layerLooks[i].pick[0] >= 0) Dot(layerLooks[i].to, ImGui::GetItemRectMin(), each);
      Tip((i == 0 ? "Under all others: " : i == 9 ? "Over all others: " : "Layer " + std::to_string(i) + ": ") + LayerName(i));
      there = there || layer == i;
    }
    if (!there) {
      if (!layers["layers"].items.empty()) layer = static_cast<int>(layers["layers"].items[0]["layer"].NumberOr(0));
      return;
    }
    render::LayerLook& k = layerLooks[layer];
    Heading(layer == 9 ? "Wide tint" : LayerName(layer).c_str());
    ImGui::PushID(layer);
    if (Button("Another material", {.width = -1})) pickMaterial = true, pickMix = false;
    Gap(10);
    if (layer != 9) {
      const char* hows[] = {"All of it", "One colour", "Mix"};
      Choice("##groundhow", hows, 3, &groundHow);
    }
    if (layer != 9 && groundHow) {
      if (groundHow == 1) OneColour(number, k);
      else Mixed(number, k);
      KeepMaterial(number, k);
      ImGui::PopID();
      return;
    }
    Gap(10);
    auto send = [&](const char* value, const std::string& to, const Slid& s) { Send("layer_set", "\"layer\":" + number + ",\"" + value + "\":" + to, s); };
    auto slider = [&](const char* label, const char* value, float* v, float low, float high, const SliderLook& how) {
      const Slid s = Slider(label, v, low, high, how);
      send(value, Number(*v), s);
    };
    const Slid colour = Tint("Colour", k.tint);
    send("tint", Triple(k.tint), colour);
    slider("Brightness", "brightness", &k.brightness, 0, 2, {.unit = "%", .as = 100, .plain = 1});
    slider("Contrast", "contrast", &k.contrast, 0, 2, {.unit = "%", .as = 100, .plain = 1});
    slider("Saturation", "saturation", &k.saturation, 0, 2, {.unit = "%", .as = 100, .plain = 1});
    if (layer != 9) {
      const Slid hue = Slider("Colours turned", &k.hue, -180, 180, {.unit = "degrees", .plain = 0});
      Send("layer_edit", "\"layer\":" + number + ",\"hue\":" + Number(k.hue), hue);
    }
    slider("Pattern size", "repeat", &k.repeat, 1, layer == 9 ? 1024.0f : 200.0f, {.unit = "m", .digits = 1, .bySquare = true, .plain = 0});
    slider("Relief", "relief", &k.relief, 0, 3, {.unit = "%", .as = 100, .plain = 1});
    slider("Dullness", "roughness", &k.roughness, -0.5f, 0.5f, {.unit = "%", .as = 100, .plain = 0});
    if (Button("Back to the map's own", {.width = -1})) Run("layer_reset", "{\"layer\":" + number + "}");
    if (layer != 9) KeepMaterial(number, k);
    ImGui::PopID();
    Heading("How layers meet");
    const char* names[] = {"As the map", "Soft", "By height"};
    const char* kinds[] = {"own", "soft", "height"};
    int chosen = blend == "soft" ? 1 : blend == "height" ? 2 : 0;
    if (Choice("##blend", names, 3, &chosen)) Run("layer_blend", std::string("{\"blend\":\"") + kinds[chosen] + "\"}");
  }

  void PropList() {
    Heading(placeHow == kScatter ? "What to place, one or more" : placeHow == kColour ? "Which" : "What to place");
    const char* kinds[] = {"This map", "Trees", "Rocks", "Yours", "All"};
    Choice("##kinds", kinds, 5, &placeKind);
    Gap(10);
    Search("##props", propSearch, sizeof propSearch, "Search");
    Gap(8);
    const std::string wanted = Lower(propSearch);
    int shown = 0, more = 0;
    ImGui::BeginChild("##library", ImVec2(0, S(250)));
    Gap(4);
    const float each = (Room() - S(30)) / 4;
    for (const Prop& p : props) {
      const maptool::PropKind& k = p.kind;
      const bool kind = placeKind == 0 ? k.here : placeKind == 1 ? k.kind == "tree" || k.kind == "bush" : placeKind == 2 ? k.kind == "rock" : placeKind == 3 ? k.from == "yours" : true;
      if (!kind || (!wanted.empty() && k.name.find(wanted) == std::string::npos && Lower(p.label).find(wanted) == std::string::npos)) continue;
      if (shown >= 400 && ++more) continue;
      if (shown % 4) ImGui::SameLine(0, S(8));
      else ImGui::SetCursorPosX(S(4));
      ++shown;
      const bool on = placeHow == kScatter ? chosen.count(k.name) != 0 : chosenLast == k.name;
      const ImVec2 at = ImGui::GetCursorScreenPos();
      if (Tile(k.name.c_str(), p.label, 0, on, each, true)) {
        if (placeHow != kScatter) chosen = {k.name};
        else if (on) chosen.erase(k.name);
        else chosen.insert(k.name);
        if (chosen.count(k.name)) chosenLast = k.name;
        else if (chosenLast == k.name) chosenLast = chosen.empty() ? "" : *chosen.begin();
      }
      if (ImGui::IsItemVisible()) ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + each, at.y + each), Ink(0.14f), S(kRoundInside)), pictures->DrawProp(ImGui::GetWindowDrawList(), k.blueprint, ImVec2(at.x + S(4), at.y + S(4)), each - S(8));
      Tip(k.from == "yours" ? p.label : k.name);
    }
    if (!shown) Hint(placeKind == 3 && wanted.empty() ? "None yet. Make a rock below, and it is here." : "Nothing by that name here.");
    if (more) Hint(("And " + std::to_string(more) + " more: search for them.").c_str());
    ImGui::EndChild();
    if (placeHow == kColour) return;
    Gap(10);
    if (Button("Make a rock", {.icon = icon::kPlus, .enabled = !commands->Busy(), .width = -1})) OpenRock("");
    Tip("A rock of your own from a few sliders, to place on any map");
    if (!Yours(chosenLast)) return;
    Gap(8);
    const float half = (Room() / look.scale - 8) / 2;
    if (Button("Change it", {.enabled = !commands->Busy(), .width = half})) OpenRock(RockName(chosenLast));
    Tip(Friendly(chosenLast) + ": its sliders again");
    ImGui::SameLine(0, S(8));
    if (Button("Remove it", {.enabled = !commands->Busy(), .width = half})) RemoveRock(chosenLast);
    Tip("Takes " + Friendly(chosenLast) + " out of the list. Maps that have it keep it.");
  }

  // --- a rock of one's own ---

  bool rocking = false;                          // one is being made
  std::string* rockPick = nullptr;               // rock.material or rock.ground: that one is being chosen
  bool rockNew = false, rockEnds = false, rockBusy = false;  // a value is to be sent; the slider was let go; one is at work
  bool rockOpening = false;                      // the first one is on its way
  bool rockCoarse = false, rockWhole = false;    // a coarse one stands there; the whole one (0.4 to 1.1 s, beside the pictures) is still to be asked for
  std::string rockStone, rockSoil;               // the materials that are read: only with them is a coarse one quick
  bool rockKept = false;
  maptool::RockValues rock;
  std::optional<maptool::RockValues> rockLeft;   // not kept when the panel was left: the next one begins with it
  std::string rockPlain;                         // the rock as it was opened or kept last: another one is the player's own work
  static std::string RockText(const maptool::RockValues& r) { return r.kind + RockValuesText(r); }
  std::vector<maptool::RockValues> rocksOlder;   // left and not kept before that one: each comes back after the one after it
  bool rockLeftOwn = false;                      // rockLeft was worked on, not only opened
  bool RockOwn() const { return rocking && !rockKept && RockText(rock) != rockPlain; }
  void LeaveRock() {  // (the panel is left: a rock not kept is there the next time)
    const bool own = RockOwn();
    if (rockKept || (rockLeft && rockLeftOwn && !own)) return;
    if (rockLeft && rockLeftOwn) rocksOlder.push_back(*rockLeft);
    rockLeft = rock, rockLeftOwn = own;
  }
  bool RockUnkept() const { return RockOwn() || (rockLeft && rockLeftOwn) || !rocksOlder.empty(); }
  std::string rockFacts, rockSeen;               // the kind the view was set for, and how far off it needs to be
  float rockNeeds = 0;
  std::vector<std::string> rockMaterials, rockSet;  // rockSet: what was kept of this one
  char rockName[33] = "", rockSearch[64] = "";
  float rockMore = 5;

  static std::string RockName(const std::string& prop) { return prop.substr(prop.rfind('/') + 1); }
  static std::string RockProp(const std::string& name) { return std::string(render::kOwnProps).substr(1) + name + "/" + name; }
  bool Yours(const std::string& prop) const {
    return std::any_of(props.begin(), props.end(), [&prop](const Prop& p) { return p.kind.name == prop && p.kind.from == "yours"; });
  }
  bool Rocking() const { return rocking && page == kPageMap && tool == kToolPlace && placeWhat == kNature && side && !map.empty(); }
  bool RockRead(const maptool::RockValues& v) const { return v.material == rockStone && (v.soil <= 0 || v.ground == rockSoil); }
  static std::string RockValuesText(const maptool::RockValues& rock) {
    return "\"seed\":" + std::to_string(rock.seed) + ",\"width\":" + Number(rock.width) + ",\"height\":" + Number(rock.height) + ",\"roughness\":" + Number(rock.roughness) + ",\"cracks\":" + Number(rock.cracks) +
           ",\"flat\":" + Number(rock.flat) + ",\"moss\":" + Number(rock.moss) + ",\"snow\":" + Number(rock.snow) + ",\"soil\":" + Number(rock.soil) + ",\"glow\":" + Number(rock.glow) + ",\"material\":" + maptool::Quoted(rock.material) + ",\"ground\":" + maptool::Quoted(rock.ground);
  }
  void TakeRock(const JsonValue& v) {
    const JsonValue& r = v["rock"];
    if (r.kind != JsonValue::Object) return;
    rockStone = r["material"].text;
    if (r["soil"].number > 0) rockSoil = r["ground"].text;
    if (!rockNew) {
      rock.kind = r["kind"].text, rock.material = r["material"].text, rock.ground = r["ground"].text;
      rock.seed = static_cast<int>(r["seed"].number);
      const std::pair<const char*, float*> values[] = {{"width", &rock.width}, {"height", &rock.height}, {"roughness", &rock.roughness}, {"cracks", &rock.cracks}, {"flat", &rock.flat}, {"moss", &rock.moss}, {"snow", &rock.snow}, {"soil", &rock.soil}, {"glow", &rock.glow}};
      for (const auto& [name, to] : values) *to = static_cast<float>(r[name].number);
    }
    // (one that grew out of the picture, or another kind: the view goes along)
    if (const auto& is = v["size"].items; is.size() == 3) {
      const float needs = 3.2f * static_cast<float>(std::max({is[0].number, 1.3 * is[1].number, is[2].number}));
      float& far = commands->camera.distance;
      if (r["kind"].text != rockSeen) far = needs;
      else if (needs > rockNeeds * 1.02f) far = std::max(far, 0.85f * needs);
      rockSeen = r["kind"].text, rockNeeds = needs;
    }
    const auto& t = v["triangles"].items;
    if (!t.empty()) rockFacts = Number(static_cast<float>(t.front().number)) + " triangles near, " + Number(static_cast<float>(t.back().number)) + " far away. Units walk through it; a wall that stops them is sculpted land on a map of your own.";
  }
  // Coarse first where its stone is read already: it stands there at once, the whole one follows.
  void OpenRock(const std::string& name) {
    LetGo();
    if (name.empty() && !rockLeft && !rocksOlder.empty()) rockLeft = rocksOlder.back(), rockLeftOwn = true, rocksOlder.pop_back();
    const std::string which = !name.empty() ? "\"name\":" + maptool::Quoted(name) : "\"kind\":" + maptool::Quoted(rockLeft ? rockLeft->kind : "boulder") + (rockLeft ? "," + RockValuesText(*rockLeft) : "");
    const bool draft = name.empty() && rockLeft && RockRead(*rockLeft);
    rockOpening = true;
    Run("rock_open", "{" + which + (draft ? ",\"draft\":true}" : "}"), [this, name, draft](const JsonValue& v) {
      rocking = true, rockOpening = false;
      rockPick = nullptr;
      rockNew = rockEnds = rockBusy = false;
      rockCoarse = rockWhole = draft;
      rockKept = !name.empty();
      rockSet.clear();
      rockSeen.clear();
      if (rockKept) rockSet = {name};
      std::snprintf(rockName, sizeof rockName, "%s", name.c_str());
      TakeRock(v);
      rockPlain = name.empty() && rockLeft && rockLeftOwn ? std::string() : RockText(rock);
      if (name.empty()) rockLeft.reset();
    }, [this, name] {
      rockOpening = false;
      if (name.empty() && rockLeft) rockLeft.reset(), OpenRock("");  // (its material is gone: a new one)
    });
    if (rockMaterials.empty())
      Run("material_list", "{\"for\":\"rock\"}", [this](const JsonValue& v) {
        for (const JsonValue& m : v["materials"].items) rockMaterials.push_back(m.text);
        std::sort(rockMaterials.begin(), rockMaterials.end(), [](const std::string& a, const std::string& b) { return Friendly(a) < Friendly(b); });
      });
  }
  void ToRocks() {
    if (page != kPageMap) Turn(kPageMap);
    tool = kToolPlace, placeWhat = kNature;
    side = true, mapMenu = settings = tries = false;
    OpenRock("");
  }
  // Away from the panel: the rock goes, its values stay for the next time.
  void CloseRock() {
    LeaveRock();
    rocking = rockNew = rockWhole = false;
    Run("rock_close", "{}");
  }
  void RemoveRock(const std::string& prop) {
    Run("rock_remove", "{\"name\":" + maptool::Quoted(RockName(prop)) + "}", [this, prop](const JsonValue&) {
      chosen.erase(prop);
      if (chosenLast == prop) chosenLast = chosen.empty() ? "" : *chosen.begin();
      Say("Taken out of the list. Maps that use it keep it.");
    });
  }
  // Once a frame: the newest values, one at a time; coarse while a slider moves and at a click, then the whole one.
  void StepRock() {
    if (!rocking) return;
    if (!Rocking() || ask == kAskNew) return CloseRock();
    if (!(rockNew || rockWhole) || rockBusy || commands->Busy()) return;
    if (rockNew && !rockEnds && ImGui::IsMouseReleased(0)) return;  // (its slider says so later in this frame: one whole rock, not two)
    const bool last = rockEnds || !ImGui::IsMouseDown(0);
    if (!rockNew) return rockWhole = false, SetRock("", false);
    rockNew = rockEnds = false;
    const bool draft = !last || (!rockCoarse && RockRead(rock));
    rockWhole = last && draft;
    SetRock(RockValuesText(rock), draft);
  }
  void SetRock(const std::string& values, bool draft) {
    rockBusy = true;
    Run("rock_set", "{" + values + (draft ? ",\"draft\":true}" : "}"), [this, draft](const JsonValue& v) { rockBusy = false, rockCoarse = draft, TakeRock(v); }, [this] { rockBusy = false; });
  }
  void KeepRock(const std::string& name) {
    Run("rock_save", "{\"name\":" + maptool::Quoted(name) + "}", [this, name, asked = RockText(rock)](const JsonValue&) {
      rockKept = asked == RockText(rock);  // (a slider moved while it was written: that rock is not kept yet)
      rockSet = {name};
      rockPlain = asked;
      Say("Kept. It is in Place under Yours, for every map.");
    });
  }
  void RockSlider(const char* label, float* v, float low, float high, const SliderLook& how, const char* tip) {
    const Slid s = Slider(label, v, low, high, how);
    Tip(tip);
    if (s.changed) rockNew = true, rockEnds = rockKept = false;
    if (s.done) rockNew = rockEnds = true;  // (once more, fine)
  }
  void RockSurface(const char* id, const char* tip, std::string* which) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(S(34), S(34)));
    if (const ImTextureID p = MaterialPicture(*which)) ImGui::GetWindowDrawList()->AddImageRounded(p, at, ImVec2(at.x + S(34), at.y + S(34)), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRoundInside));
    ImGui::SameLine(0, S(8));
    ImGui::PushID(id);
    if (Button(Friendly(*which).c_str(), {.width = Room() / look.scale})) rockPick = which, rockSearch[0] = 0;
    ImGui::PopID();
    Tip(tip);
    Gap(8);
  }
  void RockPanel() {
    if (rockPick) {
      Title("Rock", rockPick == &rock.ground ? "Choose the ground it stands in." : "Choose what it is made of.");
      Gap(14);
      Search("##rocksurface", rockSearch, sizeof rockSearch, "Search");
      const std::string wanted = Lower(rockSearch);
      const float each = (Room() - S(24)) / 4;
      const bool foot = rockPick == &rock.ground;
      for (const bool stone : {!foot, foot}) {
        int n = 0;
        for (const std::string& m : rockMaterials) {
          const std::string label = Friendly(m);
          if ((label.rfind("Rock", 0) == 0 || label.rfind("Scree", 0) == 0) != stone || (m.find(wanted) == std::string::npos && Lower(label).find(wanted) == std::string::npos)) continue;
          if (!n) Heading(stone ? "Rock" : foot ? "Ground" : "Other ground");
          if (n % 4) ImGui::SameLine(0, S(8));
          else if (n) Gap(10);
          ++n;
          if (Tile(m.c_str(), label, MaterialPicture(m), rockPick && *rockPick == m, each, true) && rockPick) *rockPick = m, rockPick = nullptr, rockNew = rockEnds = true, rockKept = false;
          Tip(m);
        }
      }
      Gap(14);
      if (Button("Back", {.width = -1})) rockPick = nullptr;
      return;
    }
    Title("Rock", "Make it from the sliders, then keep it to place.");
    Gap(14);
    const char* words[] = {"Boulder", "Slab", "Spire", "Cliff", "Pebbles", "Outcrop", "Group", "Scree", "Columns", "Crystal"};
    for (const int first : {0, 5}) {
      int kind = -1;
      for (int i = 0; i < 5; ++i)
        if (rock.kind == Lower(words[first + i])) kind = i;
      if (first) Gap(8);
      if (Choice(first ? "##rockkind2" : "##rockkind", words + first, 5, &kind) && !rockBusy) {
        rockKept = rockNew = false, rockWhole = true;
        SetRock("\"kind\":\"" + Lower(words[first + kind]) + "\"", true);
      }
    }
    Gap(10);
    if (Button("Another one like this", {.icon = icon::kLoop, .width = -1})) rock.seed = (rock.seed * 73 + 41) % 99991, rockNew = rockEnds = true, rockKept = false;
    Tip("The same sliders, another stone");
    Heading("Shape");
    const SliderLook share{.unit = "%", .as = 100}, metres{.unit = "m", .digits = 1, .bySquare = true, .plain = 2};
    RockSlider("Width", &rock.width, 0.2f, 60, metres, "A tank is about 1 m wide here");
    RockSlider("Height", &rock.height, 0.05f, 60, metres, "Above the ground");
    RockSlider("Weathered", &rock.roughness, 0, 1, share, "Low: smooth and sharply cut");
    RockSlider("Cracks", &rock.cracks, 0, 1, share, "How far it is split");
    RockSlider("Flat top", &rock.flat, 0, 1, share, "How much of its top is cut level");
    Heading("Surface");
    RockSurface("##rockmaterial", "What it is made of: click for another", &rock.material);
    RockSlider("Moss", &rock.moss, 0, 1, share, "On what faces up");
    RockSlider("Snow", &rock.snow, 0, 1, share, "On what faces up");
    RockSlider("Glow", &rock.glow, 0, 1, share, "A crystal shines all over, other rocks in their cracks");
    RockSlider("Ground at its foot", &rock.soil, 0, 1, share, "How far up the ground lies on it, so that it sits in the ground");
    if (rock.soil > 0) RockSurface("##rockground", "The ground at its foot: click for another", &rock.ground);
    Heading("Keep it");
    Search("##rockname", rockName, sizeof rockName, "Its name", false);
    std::string name;
    for (const char c : Lower(rockName))
      if (std::isalnum(static_cast<unsigned char>(c)) && (!name.empty() || std::isalpha(static_cast<unsigned char>(c)))) name += c;
      else if (!name.empty() && name.back() != '_') name += '_';
    while (!name.empty() && name.back() == '_') name.pop_back();
    Gap(8);
    const bool still = !rockNew && !rockWhole && !rockBusy && !commands->Busy();
    const bool there = Yours(RockProp(name)) && (rockSet.empty() || rockSet.front() != name);
    const float room = Room() / look.scale;
    if (Button(there ? "Replace it" : "Keep", {.primary = !rockKept, .enabled = still && !name.empty() && !rockKept, .width = (room - 8) / 2})) KeepRock(name);
    Tip(there ? "There is one of that name already. Maps saved with it keep the old one until you save them again." : "In Place under Yours, for every map");
    ImGui::SameLine(0, S(8));
    if (Button(rockKept ? "Place it" : "Back", {.primary = rockKept, .width = (room - 8) / 2})) {
      if (rockKept) {
        chosen.clear();
        for (const std::string& n : rockSet) chosen.insert(RockProp(n));
        if (!rockSet.empty()) chosenLast = RockProp(rockSet.front());
        placeKind = 3;
      }
      CloseRock();
    }
    Tip(rockKept ? "Back to the brush, with this rock and those made with it chosen" : "Not kept, but here again when you come back");
    if (rockKept) {
      Gap(10);
      Slider("How many more", &rockMore, 1, 12, {.plain = 5});
      rockMore = std::round(rockMore);
      if (Button(("Make " + Number(rockMore) + " more like it").c_str(), {.enabled = still, .width = -1})) {
        Say("Making them...");
        Run("rock_more", "{\"count\":" + Number(rockMore) + "}", [this](const JsonValue& v) {
          for (const JsonValue& n : v["saved"].items)
            if (std::find(rockSet.begin(), rockSet.end(), n.text) == rockSet.end()) rockSet.push_back(n.text);
          Say(std::to_string(rockSet.size()) + " rocks are ready to place together.");
        });
      }
      Tip("Each another stone, a little larger or smaller, so that a slope is not the same one ten times");
    }
    Gap(10);
    Hint(rockFacts.c_str());
  }

  // The colours of what grows and lies on this map, the map's own too.
  void ColourPanel() {
    Heading("What to colour");
    const char* words[] = {"Trees", "Bushes", "Rocks", "Grass", "One kind"};
    const char* kinds[] = {"tree", "bush", "rock", "grass"};
    Choice("##colourof", words, 5, &colourOf);
    if (colourOf == 4) PropList();
    const std::string name = colourOf < 4 ? kinds[colourOf] : chosenLast;
    if (name.empty()) return;
    const auto& by = commands->PropColours().by;
    const auto set = by.find(colourOf < 4 ? name : "/" + name);
    if (!dragging && !commands->Busy()) {
      propLook = set == by.end() ? render::PropLook() : set->second;
      if (set == by.end() && colourOf == 2) propLook.all = true;
    }
    Gap(16);
    const std::string props = "\"props\":" + maptool::Quoted(name);
    const float green[3] = {0.30f, 0.45f, 0.14f}, grey[3] = {0.50f, 0.47f, 0.43f};
    const Slid colour = Colour("Colour", propLook.color, colourOf == 2 ? grey : green);
    Send("prop_color", props + ",\"color\":" + Triple(propLook.color), colour);
    if (colourOf != 3) {  // (grass has one)
      const float autumn[3] = {0.62f, 0.33f, 0.10f}, dark[3] = {0.33f, 0.28f, 0.24f};
      const Slid second = Colour("Second colour", propLook.also, colourOf == 2 ? dark : autumn, "None");
      Send("prop_color", props + ",\"also\":" + Triple(propLook.also), second);
      if (propLook.also[0] >= 0) {  // (each slider before its value is read: an argument may be read first)
        const Slid share = Slider("How many have it", &propLook.alsoShare, 0, 1, {.unit = "%", .as = 100, .plain = 0.3f});
        Send("prop_color", props + ",\"also_share\":" + Number(propLook.alsoShare), share);
      }
    }
    if (propLook.color[0] >= 0 || propLook.also[0] >= 0) {
      const Slid strength = Slider("Strength", &propLook.strength, 0, 1, {.unit = "%", .as = 100, .plain = 1});
      Send("prop_color", props + ",\"strength\":" + Number(propLook.strength), strength);
    }
    const Slid brightness = Slider("Brightness", &propLook.brightness, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
    Send("prop_color", props + ",\"brightness\":" + Number(propLook.brightness), brightness);
    if (colourOf != 2) {
      Gap(6);
      if (SwitchCard("Not only the green", "Trunks and flowers too.", &propLook.all)) Run("prop_color", "{" + props + ",\"part\":\"" + (propLook.all ? "all" : "green") + "\"}");
    }
    Gap(10);
    if (Button("Its own colours again", {.enabled = set != by.end(), .width = -1})) Run("prop_color", "{" + props + ",\"own\":true}");
  }

  bool Placing(int what) const { return page == kPageMap && tool == kToolPlace && placeWhat == what && side && !settings && !tries && !map.empty(); }
  void PlacePanel() {
    if (props.size() != commands->PropsThere().size()) propsAsked = false;  // (a rock more or less, by a command too)
    if (Rocking()) {
      if (!propsAsked) ReadProps();
      return RockPanel();
    }
    if (rockOpening && placeWhat == kNature) {
      Title("Rock", "Make it from the sliders, then keep it to place.");
      Gap(14);
      return Hint("Making the first one...");
    }
    const char* titles[] = {"Nature", "Buildings", "Units", "Markers"};
    auto choose = [&](const char* hint) {
      Title("Place", hint);
      Gap(14);
      if (Choice("##placewhat", titles, 4, &placeWhat)) LetGo();
    };
    if (placeWhat == kMarkers) {
      choose(commands->Own() ? "Click to set one down, or click one to drag it." : "Where players start, the mass, and what AIs read.");
      return MarkersPanel();
    }
    if (placeWhat != kNature) {
      choose(commands->Own() ? "Click to set one down, or drag one. Shift turns it." : "Click on the map to see how large it is there. It is not saved.");
      return StandPanel();
    }
    const char* hints[] = {"Drag over the ground to scatter. Hold Shift to take away.", "Click to set one down. Keep the button held to turn it.", "Click something you placed, then drag it.",
                           "Colour the plants and rocks of the whole map."};
    choose(hints[placeHow]);
    if (!propsAsked) ReadProps();
    Gap(8);
    const char* ways[] = {"Scatter", "One", "Change", "Colour"};
    if (Choice("##how", ways, 4, &placeHow)) LetGo();
    if (placeHow == kColour) return ColourPanel();
    if (placeHow == kChange) {
      const render::OverlayProp* p = Held();
      if (!p) return;
      const std::string& bp = commands->Props().kinds[p->kind];
      Heading(Friendly(bp.substr(0, bp.size() - std::min(bp.size(), std::strlen("_prop.bp")))).c_str());
      if (!dragging) heldTurn = std::fmod(p->heading * 57.29578f + 720, 360.0f), heldSize = p->size;
      const std::string number = "\"number\":" + std::to_string(held);
      const Slid turn = Slider("Turn", &heldTurn, 0, 360, {.unit = "degrees", .plain = 0});
      Send("prop_change", number + ",\"heading\":" + Number(heldTurn), turn);
      const Slid size = Slider("Size", &heldSize, 0.2f, 5, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      Send("prop_change", number + ",\"size\":" + Number(heldSize), size);
      Gap(6);
      if (Button("Take it away", {.width = -1})) Run("prop_remove", "{" + number + "}"), LetGo();
      return;
    }
    PropList();
    if (placeHow == kScatter) {
      Heading("Brush");
      Slider("Size", &placeRadius, 1, 300, {.unit = "m", .digits = 1, .bySquare = true, .plain = 20});
      Slider("Space between", &spacing, 0.4f, 60, {.unit = "m", .digits = 1, .bySquare = true, .plain = 2});
      Slider("In groups", &clumps, 0, 1, {.unit = "%", .as = 100, .plain = 0.3f});
      Slider("Smallest", &sizeFrom, 0.2f, 5, {.unit = "%", .as = 100, .bySquare = true, .plain = 0.8f});
      Slider("Largest", &sizeTo, 0.2f, 5, {.unit = "%", .as = 100, .bySquare = true, .plain = 1.2f});
      Slider("Steepest ground", &steepest, 5, 90, {.unit = "degrees", .plain = 35});
      Heading("Keep clear");
      const char* names[] = {"Paths", "Bases", "Nothing"};
      const char* what[] = {"Trees and rocks stay off ground where units walk. Bushes only keep off bases and mass.", "Only bases, mass and hydrocarbon stay clear.", "Everywhere under the brush."};
      Choice("##clear", names, 3, &placeKeep);
      Gap(8);
      Hint(what[placeKeep]);
      Gap(10);
      SwitchCard("In water too", nullptr, &inWater);
      Gap(8);
      SwitchCard("Take away the map's own too", "With Shift. They are hidden, not deleted.", &eraseAll);
    } else {
      Heading("Size");
      Slider("Size", &oneSize, 0.2f, 5, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
    }
    Gap(10);
    Hint(commands->Own() ? "The game's own trees and rocks are real in a game: they block and can be reclaimed. Ours are for the eye." : "For the eye only: units walk through them and cannot reclaim them.");
  }

  // --- the Unit page ---

  void ShowUnit(const std::string& id) {
    if (id != commands->UnitShown()) armSeen = false;
    unitAsked = id;
    unitTurned = false;
    if (page == kPageSound) sound->Open(id);
    const bool paints = page == kPageTextures;
    if (paints) EndDraw(), painted.insert(id);
    if (paints && id != commands->PaintOpen()) paintChosen = paintLast = paintLayer = 0, linesGuide = joinPick = false, dotDrag = -1, ForgetSet(), gen.inset = 0, genSized = false;
    Run(paints ? "paint_open" : "unit_show", "{\"unit\":" + maptool::Quoted(id) + ",\"heading\":" + Number(unitTurn) + (unitBeside ? ",\"beside\":true}" : "}"), [this](const JsonValue& v) {
      unitOurs = v["ours"].boolean;
      const char* sides[] = {"wide", "high", "long"};
      for (int i = 0; i < 3; ++i) unitSize[i] = static_cast<float>(v["size"][sides[i]].NumberOr(0));
      if (v["sheet"]["height"].NumberOr(0) > 0) sheetWide = static_cast<float>(v["sheet"]["width"].NumberOr(1) / v["sheet"]["height"].NumberOr(1));
    });
  }
  // A unit a language model or a script opened: the window goes on with it, and its paint and its parts count when the window closes.
  void FollowUnit() {
    if (!commands->PaintOpen().empty()) painted.insert(commands->PaintOpen());
    const std::string shown = commands->UnitShown();
    if (!shown.empty() && commands->PartsUnsaved(shown)) parted.insert(shown);
    if (shown == unitSeen) return;
    if (!mine.empty()) return;  // (the window's own are not all done: the unit it asked for may be the next one shown)
    unitSeen = shown;
    if (shown.empty() || shown == unitAsked) return;
    if (page == kPageMap) unitAsked = shown;
    else ShowUnit(shown);
  }
  std::string unitSeen;
  const maptool::UnitKind* UnitOf(const std::string& id) const {
    for (const maptool::UnitKind& u : commands->UnitsThere())
      if (u.id == id) return &u;
    return nullptr;
  }
  static std::string UnitName(const maptool::UnitKind& u) { return u.name.empty() ? u.what.empty() ? u.id : u.what : u.what.empty() ? u.name : u.name + ", " + u.what; }
  void Fact(const char* label, const std::string& value) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float room = Room();
    ImGui::Dummy(ImVec2(room, S(24)));
    PutText(ImGui::GetWindowDrawList(), ImVec2(at.x, at.y + S(12)), label, kText, look.theme->quiet);
    PutText(ImGui::GetWindowDrawList(), ImVec2(at.x + room, at.y + S(12)), value, kText, look.theme->text, false, kRight, room * 0.6f);
  }
  static std::string Tenths(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", v);
    return text;
  }

  // Each word of `wanted` somewhere in it.
  static bool Fits(const std::string& all, const std::string& wanted) {
    for (size_t at = 0; at < wanted.size();) {
      const size_t end = std::min(wanted.find(' ', at), wanted.size());
      if (all.find(wanted.substr(at, end - at)) == std::string::npos) return false;
      at = end + 1;
    }
    return true;
  }

  // Search, faction and the list; which one was clicked. buildings: 1 only those, 0 none, -1 both.
  std::string UnitRows(char* search, size_t size, int* faction, int buildings, float tall, const std::string& on) {
    std::string clicked;
    Search("##allunits", search, size, "Name, kind or id");
    Gap(10);
    const char* factions[] = {"All", "UEF", "Cybran", "Aeon", "Seraphim"};
    const char* names[] = {"", "uef", "cybran", "aeon", "seraphim"};
    Choice("##factions", factions, 5, faction);
    Gap(8);
    const std::string wanted = Lower(search);
    ImGui::BeginChild("##units", ImVec2(0, S(tall)));
    int n = 0, more = 0;
    for (const maptool::UnitKind& u : commands->UnitsThere()) {
      if ((*faction && u.faction != names[*faction]) || (buildings >= 0 && (u.kind == "structure") != (buildings == 1))) continue;
      const std::string all = Lower(u.id + " " + u.name + " " + u.what + " " + u.kind + " " + u.faction + (u.tech ? " t" + std::to_string(u.tech) : "") + (u.ours ? " ours" : ""));
      if (!Fits(all, wanted) || (n >= 150 && ++more)) continue;
      ++n;
      if (Row(u.id.c_str(), UnitName(u), u.id, u.id == on)) clicked = u.id;
      Tip(UnitName(u) + (u.ours ? " (remastered)" : u.mod ? " (from a mod)" : ""));
    }
    if (!n) Hint("No unit by that name.");
    if (more) Hint(("And " + std::to_string(more) + " more: search for them.").c_str());
    ImGui::EndChild();
    return clicked;
  }

  void UnitPanel() {
    Title("Unit", "Choose a unit or structure to see it by itself. The right button turns the view.");
    Gap(14);
    const std::string& shown = commands->UnitShown();
    if (const std::string id = UnitRows(unitSearch, sizeof unitSearch, &unitFaction, -1, shown.empty() ? 420.0f : 250.0f, shown); !id.empty()) ShowUnit(id);
    const maptool::UnitKind* u = shown.empty() ? nullptr : UnitOf(shown);
    if (!u) return;
    Heading(UnitName(*u).c_str());
    Fact("Wide, long, high", Tenths(unitSize[0]) + ", " + Tenths(unitSize[2]) + ", " + Tenths(unitSize[1]) + " m");
    if (Slider("Turn", &unitTurn, 0, 360, {.unit = "degrees", .plain = 0}).changed) unitTurned = true;
    if (unitTurned && !commands->Busy()) ShowUnit(shown);
    Gap(6);
    if (unitOurs) {
      if (SwitchCard("Beside the original", "Ours left, the game's own right.", &unitBeside)) ShowUnit(shown);
    } else {
      Hint("Not remastered yet: this is the original.");
    }
    if (page == kPageSound) {
      Gap(10);
      if (Button("Hear it", {.primary = true, .width = -1})) soundPick = false;
    }
    if (page != kPageTextures) return;
    Gap(10);
    if (Button("Paint on it", {.primary = true, .enabled = Textures(), .width = -1})) paintPick = false;
  }

  // What lies on a unit: tried on it, never part of it.
  render::UnitLook coats;
  int coat = -1;  // the one whose place, size and colour are shown
  std::string coatsOf;
  static std::string CoatValues(int kind, const render::UnitLook::Layer& l) {
    return "\"layer\":\"" + std::string(render::UnitLook::kNames[kind]) + "\",\"strength\":" + Number(l.strength) + ",\"size\":" + Number(l.size) + ",\"where\":\"" + render::UnitLook::kWheres[l.where] +
           "\"" + (l.color[0] >= 0 ? ",\"color\":" + Triple(l.color) : ",\"color\":null");
  }
  // Metals on the unit's parts, kept as a recipe for whoever bakes its textures.
  int unitHow = 0;  // Metals, Dirt and weather
  std::string part = render::UnitLook::kWhole;
  std::vector<render::UnitPart> unitParts;
  std::vector<render::UnitMaterial> metals;
  void MetalsPanel() {
    using Look = render::UnitLook;
    const bool army = part == "Army colour";
    auto laid = [this](const std::string& name) {
      const auto at = coats.parts.find(name);
      return at == coats.parts.end() || at->second == Look::Part() ? std::string() : at->second.material.empty() ? std::string("changed") : Friendly(at->second.material + ".");
    };
    Heading("Part");
    if (!unitParts.empty()) {
      ImGui::BeginChild("##parts", ImVec2(0, S(170)));
      if (Row("whole", "Whole unit", laid(Look::kWhole), part == Look::kWhole)) part = Look::kWhole;
      for (const render::UnitPart& u : unitParts)
        if (u.name != "Lamps" && u.name != "Glass" && Row(u.name.c_str(), u.name, laid(u.name), part == u.name)) part = u.name;  // (those two stay as they are)
      ImGui::EndChild();
    } else {
      Hint("The whole unit. Its parts are not mapped yet.");
    }
    Look::Part& m = coats.parts.try_emplace(part).first->second;
    const std::string of = "\"part\":" + maptool::Quoted(part);
    auto slider = [&](const char* label, const char* value, float* v, float low, float high, const SliderLook& how) {
      const Slid slid = Slider(label, v, low, high, how);
      Send("unit_material_set", of + ",\"" + value + "\":" + Number(*v), slid);
    };
    if (army) {
      Gap(10);
      Hint("It keeps the player's colour: only its surface changes.");
    } else {
      Heading("Metal");
      const float each = (Room() - S(24)) / 4;
      if (Tile("own", "Its own", 0, m.material.empty(), each, true)) Run("unit_material_set", "{" + of + ",\"material\":\"own\"}");
      int n = 1;
      for (const render::UnitMaterial& u : metals) {
        if (n % 4) ImGui::SameLine(0, S(8));
        else Gap(6);
        ++n;
        if (Tile(u.name.c_str(), Friendly(u.name + "."), pictures->Of(u.files + "albedo.dds"), m.material == u.name, each, true)) Run("unit_material_set", "{" + of + ",\"material\":" + maptool::Quoted(u.name) + "}");
        Tip(u.what);
      }
      Gap(12);
      if (!m.material.empty()) slider("Size", "size", &m.size, 0.05f, 20, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      if (!m.material.empty() || m.color[0] >= 0) slider("Strength", "strength", &m.strength, 0, 1, {.unit = "%", .as = 100, .plain = 1});
      const float grey[3] = {0.6f, 0.6f, 0.6f};
      const Slid tint = Colour("Tint", m.color, grey);  // (before its value is read)
      Send("unit_material_set", of + ",\"color\":" + Triple(m.color), tint);
      if (m.color[0] >= 0 && Button("No tint", {.width = -1})) m.color[0] = -1, Run("unit_material_set", "{" + of + ",\"color\":null}");
    }
    Heading("Surface");
    slider("Roughness", "roughness", &m.roughness, -1, 1, {.unit = "%", .as = 100, .plain = 0});
    if (!army) slider("Metal", "metal", &m.metal, -1, 1, {.unit = "%", .as = 100, .plain = 0});
    if (!m.material.empty() || army) slider("Relief", "relief", &m.relief, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
    slider("Worn edges", "wear", &m.wear, 0, 1, {.unit = "%", .as = 100, .plain = 0});
    slider("Dirt in the gaps", "dirt", &m.dirt, 0, 1, {.unit = "%", .as = 100, .plain = 0});
    Gap(10);
    const Look now = commands->UnitLookOf(coatsOf);
    if (Button("This part as it was", {.enabled = now.parts.count(part) != 0, .width = -1})) Run("unit_material_set", "{" + of + ",\"clear\":true}");
    Gap(8);
    if (Button("Keep as a recipe", {.primary = true, .enabled = now.Any(), .width = -1})) Run("unit_look_save", "{}", [this](const JsonValue&) { Say("Kept as a recipe for the bake."); });
    Tip("For Blender: the unit's textures are then made with it");
  }
  void UnitMaterialsPanel() {
    using Look = render::UnitLook;
    Title("Materials", "Try metals, dirt, snow or burns. The unit's own files stay as they are.");
    const std::string& shown = commands->UnitShown();
    if (shown.empty()) {
      Gap(14);
      if (Button("Choose a unit", {.width = -1})) unitTool = kUnitChoose;
      return;
    }
    if (coatsOf != shown && picture->world()) {
      coatsOf = shown, coat = -1, part = Look::kWhole;
      unitParts = picture->world()->models.UnitParts(shown);
      metals = picture->world()->models.UnitMaterials();
    }
    if (!dragging && !commands->Busy()) coats = commands->UnitLookOf(shown);  // (after an undo too)
    Gap(14);
    const char* ways[] = {"Metals", "Dirt and weather"};
    Choice("##unithow", ways, 2, &unitHow);
    if (unitHow == 0) return MetalsPanel();
    Heading("On the unit");
    const struct {
      const char* name;
      Look::Kind kind;
      float first[3];
    } kinds[Look::Kinds] = {{"Dirt", Look::Dirt, {0.30f, 0.22f, 0.15f}}, {"Dust", Look::Dust, {0.62f, 0.54f, 0.42f}}, {"Snow", Look::Snow, {0.92f, 0.94f, 0.97f}},
                            {"Wet", Look::Wet, {0.55f, 0.60f, 0.62f}},   {"Rust", Look::Rust, {0.45f, 0.22f, 0.10f}}, {"Scorch", Look::Scorch, {0.06f, 0.055f, 0.05f}}};
    bool any = false;
    for (const auto& k : kinds) {
      Look::Layer& l = coats.layers[k.kind];
      const Slid slid = Slider(k.name, &l.strength, 0, 1, {.unit = "%", .as = 100, .plain = 0});
      if (slid.changed) coat = k.kind;
      Send("unit_layer_set", "\"layer\":\"" + std::string(Look::kNames[k.kind]) + "\",\"strength\":" + Number(l.strength), slid);
      any = any || l.strength > 0;
    }
    for (const auto& k : kinds) {
      Look::Layer& l = coats.layers[k.kind];
      if (coat != k.kind || l.strength <= 0) continue;
      Heading(k.name);
      const char* places[Look::Wheres] = {"All over", "On top", "Gaps", "Edges", "Low"};
      if (Choice("##where", places, Look::Wheres, &l.where)) Run("unit_layer_set", "{" + CoatValues(k.kind, l) + "}");
      Gap(8);
      const Slid size = Slider("Size of the patches", &l.size, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      Send("unit_layer_set", CoatValues(k.kind, l), size);
      const Slid colour = Colour("Colour", l.color, k.first);
      Send("unit_layer_set", CoatValues(k.kind, l), colour);
      if (l.color[0] >= 0 && Button("Its own colour again", {.width = -1})) l.color[0] = -1, Run("unit_layer_set", "{" + CoatValues(k.kind, l) + "}");
    }
    Gap(10);
    if (Button("Clean again", {.enabled = any, .width = -1})) Run("unit_layer_set", "{\"clear\":true}");
  }

  void SendBeams() {
    if (commands->UnitShown().empty()) return;
    const bool alone = lightAlone && light > 0;
    Run("lights_show", std::string("{\"show\":") + (beams ? "true" : "false") + ",\"light\":" + std::to_string(alone ? light : 0) + ",\"alone\":" + (alone ? "true}" : "false}"));
  }
  // What the commands answered of the unit's lights.
  void TakeLights(const JsonValue& v) {
    lights = v;
    lightsUndo = commands->UndoPlace(), lightsRedo = commands->RedoSteps(), lightsNumber = commands->LastChange().number;
    if (light > static_cast<int>(lights["lights"].items.size())) light = 0;
  }
  void ChangeLights(const char* command, const std::string& values, int choose = 0, const char* say = nullptr) {
    Run(command, "{\"unit\":" + maptool::Quoted(lightsOf) + values + "}", [this, choose, say](const JsonValue& v) {
      TakeLights(v);
      if (choose) light = choose < 0 ? static_cast<int>(lights["lights"].items.size()) : choose;
      SendBeams();
      if (say) Say(say);
    });
  }
  const JsonValue* Chosen() const {
    for (const JsonValue& l : lights["lights"].items)
      if (light && static_cast<int>(l["light"].NumberOr(0)) == light) return &l;
    return nullptr;
  }
  static float Shown(float linear) { return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(std::min(linear, 1.0f), 1 / 2.4f) - 0.055f; }
  static float Linear(float shown) { return shown <= 0.04045f ? shown / 12.92f : std::pow((shown + 0.055f) / 1.055f, 2.4f); }

  void OneLight(const JsonValue& l) {
    if (!dragging && !commands->Busy()) {
      lamp.all = l["opening"].kind != JsonValue::Number;
      lamp.turn = static_cast<float>(l["turn"].NumberOr(0)), lamp.tilt = static_cast<float>(l["tilt"].NumberOr(0));
      lamp.opening = static_cast<float>(l["opening"].NumberOr(0)), lamp.reach = static_cast<float>(l["reach"].NumberOr(1));
      lamp.strength = static_cast<float>(l["strength"].NumberOr(1));
      lamp.glow = static_cast<float>(l["glow"].NumberOr(0)), lamp.blink = static_cast<float>(l["blink"].NumberOr(0));
      for (size_t i = 0; i < 3 && i < l["color"].items.size(); ++i) lamp.color[i] = Shown(static_cast<float>(l["color"].items[i].NumberOr(1)));
    }
    Heading(("Light " + std::to_string(light)).c_str());
    for (const JsonValue& w : l["warnings"].items) {
      const std::string& text = w.text;
      Hint(("! " + (text.empty() ? text : static_cast<char>(std::toupper(static_cast<unsigned char>(text[0]))) + text.substr(1)) + ".").c_str());
      Gap(6);
    }
    const std::string number = "\"unit\":" + maptool::Quoted(lightsOf) + ",\"light\":" + std::to_string(light);
    auto slider = [&](const char* label, const char* value, float* v, float low, float high, const SliderLook& how) {
      const Slid slid = Slider(label, v, low, high, how);
      Send("lights_set", number + ",\"" + value + "\":" + Number(*v), slid);
    };
    if (!lamp.all) {
      slider("Turn, + right", "turn", &lamp.turn, -180, 180, {.unit = "degrees", .plain = 0});
      slider("Tilt, + up", "tilt", &lamp.tilt, -90, 90, {.unit = "degrees", .plain = 0});
      slider("Opening", "opening", &lamp.opening, 1, 178, {.unit = "degrees", .plain = 70});
    }
    slider("Reach", "reach", &lamp.reach, 0.05f, 60, {.unit = "m", .digits = 1, .bySquare = true, .plain = 4});
    slider("Strength", "strength", &lamp.strength, 0, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 0.6f});
    const Slid colour = Colour("Colour", lamp.color, lamp.color);
    const float linear[3] = {Linear(lamp.color[0]), Linear(lamp.color[1]), Linear(lamp.color[2])};
    Send("lights_set", number + ",\"color\":" + Triple(linear), colour);
    if (!lamp.all) slider("Glow around it", "glow", &lamp.glow, 0, 1, {.unit = "%", .as = 100, .plain = 0});
    slider("Blinks every", "blink", &lamp.blink, 0, 10, {.unit = "s", .digits = 1, .bySquare = true, .plain = 0});
    Gap(6);
    bool all = lamp.all;
    if (SwitchCard("To all sides", "A bare lamp, not a beam.", &all)) ChangeLights("lights_set", ",\"light\":" + std::to_string(light) + ",\"opening\":" + (all ? "0" : "70"));
    Gap(8);
    if (SwitchCard("Only this one", "The others go dark.", &lightAlone)) SendBeams();
    Gap(10);
    const float half = (Room() - S(8)) / 2 / look.scale;
    if (Button("Twin on the other side", {.width = half + 14})) ChangeLights("lights_mirror", ",\"light\":" + std::to_string(light), light + 1);
    ImGui::SameLine(0, S(8));
    if (Button("Take it away", {.width = -1})) ChangeLights("lights_remove", ",\"light\":" + std::to_string(light)), light = 0;
    Gap(8);
    const std::string bone = l["bone"].StringOr("");
    if (Button("Straight with its part", {.enabled = !bone.empty() && !lamp.all, .width = -1})) ChangeLights("lights_set", ",\"light\":" + std::to_string(light) + ",\"along\":" + maptool::Quoted(bone));
    Tip("It points where its turret or barrel points");
    Heading("Measured");
    auto metres = [](const JsonValue& v) { return Tenths(v.NumberOr(0)) + " m"; };
    Fact("Rides on", bone.empty() || Same(bone, lightsOf) ? "the unit itself" : bone);
    Fact("Height", metres(l["height"]));
    if (l["lands"].kind == JsonValue::Object) Fact("Lands ahead at", metres(l["lands"]["over_the_ground"]));
    if (l["pool_width"].kind == JsonValue::Number) Fact("Lit patch, wide", metres(l["pool_width"]));
    if (l["note"].kind == JsonValue::String) Gap(6), Hint(("Note: " + l["note"].text + ".").c_str());
  }
  void MovementPanel() {
    Heading("Turrets and barrels");
    const bool turned = Slider("Turn, + right", &poseTurn, -180, 180, {.unit = "degrees", .plain = 0}).changed;
    const bool tilted = Slider("Raise", &poseTilt, -30, 90, {.unit = "degrees", .plain = 0}).changed;
    poseNew = poseNew || turned || tilted;
    const std::string unit = "{\"unit\":" + maptool::Quoted(lightsOf);
    if (poseNew && !commands->Busy()) {
      poseNew = false;
      Run("unit_pose", unit + ",\"turn\":" + Number(poseTurn) + "}");
      if (poseTilt != 0 || tilted || commands->PoseOf(lightsOf).size()) Run("unit_pose", unit + ",\"tilt\":" + Number(poseTilt) + "}");
    }
    Gap(6);
    if (Button("Back to rest", {.enabled = !commands->PoseOf(lightsOf).empty(), .width = -1})) poseTurn = poseTilt = 0, Run("unit_pose", unit + ",\"rest\":true}");
    Gap(10);
    Hint("The lights go along. This is only for looking: it is never saved.");
  }
  void LightFilesPanel() {
    const bool trial = lights["from"].StringOr("") == "trial";
    Heading("Your trial");
    if (Button("Keep these lights", {.primary = true, .enabled = !lights["lights"].items.empty() || trial, .width = -1}))  // (every light taken away is a trial too)
      Run("lights_save", "{\"unit\":" + maptool::Quoted(lightsOf) + "}", [this](const JsonValue&) { Say("Kept as a trial. The game's own file is unchanged."); });
    Gap(8);
    if (Button("Open the kept ones", {.width = -1})) ChangeLights("lights_reload", ",\"trial\":true", 0, "Your kept lights are shown.");
    Gap(8);
    if (Button("The unit's own again", {.width = -1})) ChangeLights("lights_reload", "", 0, "The unit's own lights are shown.");
    Gap(8);
    Hint(trial ? "Shown now: changed lights." : "Shown now: the unit's own lights.");
    Heading("Take another unit's lights");
    Search("##copyfrom", copyFrom, sizeof copyFrom, "Its id, like uel0201");
    Gap(8);
    if (Button("Take them over", {.enabled = copyFrom[0] != 0, .width = -1})) ChangeLights("lights_copy", ",\"from\":" + maptool::Quoted(Lower(copyFrom)), 0, "Fitted to this unit's size.");
  }
  void LightsPanel() {
    Title("Lights", "Click a light on the unit to choose it and drag it to move it. Hold Shift and drag to aim it at the ground.");
    const std::string& shown = commands->UnitShown();
    if (shown.empty()) {
      Gap(14);
      if (Button("Choose a unit", {.width = -1})) unitTool = kUnitChoose;
      return;
    }
    const bool fresh = lightsOf != shown;
    if (fresh) lightsOf = shown, light = 0, lights = JsonValue(), addLight = holdLight = false, poseTurn = poseTilt = 0;
    // (an undo, a redo, or a change over the channel: they are asked for again)
    if (fresh || (!dragging && !commands->Busy() && (lightsUndo != commands->UndoPlace() || lightsRedo != commands->RedoSteps() || lightsNumber != commands->LastChange().number))) {
      lightsUndo = commands->UndoPlace(), lightsRedo = commands->RedoSteps(), lightsNumber = commands->LastChange().number;
      Run("lights_get", "{\"unit\":" + maptool::Quoted(shown) + "}", [this](const JsonValue& v) { TakeLights(v); });
      if (fresh) SendBeams();
    }
    Gap(14);
    if (night.on && (ownLight || hour != 23 || weather != 0)) night.on = false;  // changed by hand
    if (Button(night.on ? "Back to day" : "Night", {.icon = icon::kLights, .width = (Room() - S(8)) / 2 / look.scale})) Night(!night.on);
    ImGui::SameLine(0, S(8));
    if (Button(beams ? "Hide the beams" : "Show the beams", {.width = -1})) beams = !beams, SendBeams();
    Gap(10);
    const char* ways[] = {"Lights", "Movement", "Files"};
    Choice("##lightshow", ways, 3, &lightsHow);
    if (lightsHow != 0) addLight = false;
    if (lightsHow == 1) return MovementPanel();
    if (lightsHow == 2) return LightFilesPanel();
    Gap(12);
    if (Button(addLight ? "Click on the unit\xE2\x80\xA6" : "Add a light", {.icon = icon::kPlus, .on = addLight, .width = -1})) addLight = !addLight;
    Gap(10);
    const std::vector<JsonValue>& all = lights["lights"].items;
    if (all.empty()) return Hint("This unit has no lights.");
    if (all.size() > 5) ImGui::BeginChild("##lightlist", ImVec2(0, S(180)));
    for (const JsonValue& l : all) {
      const int number = static_cast<int>(l["light"].NumberOr(0));
      const std::string name = "Light " + std::to_string(number);
      if (Row(name.c_str(), (l["warnings"].items.empty() ? "" : "! ") + name + ", " + l["drawn"].StringOr(""), Same(l["bone"].StringOr(""), lightsOf) ? "" : l["bone"].StringOr(""), number == light)) {
        light = number == light ? 0 : number;
        SendBeams();
      }
    }
    if (all.size() > 5) ImGui::EndChild();
    if (const JsonValue* l = Chosen()) OneLight(JsonValue(*l));
  }
  // The mouse on the unit: a light set, chosen, moved along the surface, or aimed at the ground.
  void LightMouse() {
    const ImGuiIO& io = ImGui::GetIO();
    if (map.empty() || page != kPageUnit || unitTool != kUnitLights || lightsHow != 0 || !side || settings || tries || ask != kAskNothing || lightsOf.empty() || lightsOf != commands->UnitShown()) {
      addLight = holdLight = false;
      return;
    }
    if (!ImGui::IsMousePosValid()) return;
    maptool::MapCommands::HullPoint hull;
    auto onHull = [&] { return commands->HullAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, &hull) && hull.unit == lightsOf; };
    auto sits = [&] { return ",\"position\":" + Triple(&hull.position.x) + ",\"bone\":" + maptool::Quoted(hull.bone.empty() ? "unit" : hull.bone); };
    if (!io.WantCaptureMouse && ImGui::IsMouseClicked(0) && !commands->Busy()) {
      if (addLight) {
        if (!onHull()) return Say("Click on the unit itself.");
        addLight = false;
        return ChangeLights("lights_add", sits() + ",\"turn\":" + Number(hull.turn) + ",\"tilt\":" + Number(hull.tilt), -1);
      }
      std::string of;
      const int under = beams ? commands->LightAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, &of) : 0;
      if (under && of == lightsOf) light = under, SendBeams();
      aimLight = io.KeyShift;
      holdLight = light && ((under && of == lightsOf) || aimLight);
      holdAt = io.MousePos;
      return;
    }
    if (!holdLight) return;
    if (light < 1) {  // (taken out meanwhile, by an undo or a chat)
      holdLight = false;
      return;
    }
    if (!ImGui::IsMouseDown(0)) {
      holdLight = false;
      dragEnds = dragging;
      return;
    }
    if (!ImGui::IsMouseDragging(0, S(5)) || std::hypot(io.MousePos.x - holdAt.x, io.MousePos.y - holdAt.y) < 1) return;
    holdAt = io.MousePos;
    const std::string number = "\"unit\":" + maptool::Quoted(lightsOf) + ",\"light\":" + std::to_string(light);
    if (!aimLight) {
      if (onHull()) Send("lights_set", number + sits(), {true, false});
      return;
    }
    Vec3 ground;
    if (!picture->world() || !picture->GroundAt(io.MousePos.x, io.MousePos.y, &ground)) return;
    for (const render::World::Figure& f : picture->world()->figures) {
      if (f.original || f.unit != lightsOf) continue;
      const std::vector<render::World::FigureLight> all = picture->world()->FigureLights(f);
      if (light > static_cast<int>(all.size())) return;
      const render::World::FigureLight& l = all[static_cast<size_t>(light) - 1];
      if (l.cone <= 0) return;
      // (as far as it has to turn in the world, its numbers turn; + is to the right, which is against atan2's way)
      const Vec3 to = {ground.x - l.at.x, ground.y - l.at.y, ground.z - l.at.z};
      auto way = [](const Vec3& v) { return std::atan2(v.x, v.z) * 57.29578f; };
      auto up = [](const Vec3& v) { return std::atan2(v.y, std::hypot(v.x, v.z)) * 57.29578f; };
      const float turn = std::remainder(l.turn - (way(to) - way(l.along)), 360.0f), tilt = std::clamp(l.tilt + up(to) - up(l.along), -90.0f, 90.0f);
      return Send("lights_set", number + ",\"turn\":" + Number(turn) + ",\"tilt\":" + Number(tilt), {true, false});
    }
  }

  // --- what plays: a unit's death, its weapons, an effect by itself ---

  bool playMine = false;  // begun here, not over the channel
  float playTo = -1;  // the moment asked for and not shown yet
  std::string playPart;
  render::Particles::Try tried;
  bool blownApart = false;
  float deathSeconds = 12;
  bool loops[2] = {false, true};  // again and again: a death, the rest
  std::string Loops(int which) const { return std::string(",\"loop\":") + (loops[which] ? "true" : "false"); }

  void PlaySet(const std::string& values) { Run("play_set", "{" + values + "}"); }
  // Back, play or hold, on, again and again; the moment; the speed.
  void TimeBar() {
    const maptool::Player& play = commands->Play();
    const bool ready = !commands->Busy() && !play.Seeking();
    if (IconButton("##back", icon::kStepBack, "One picture back", play.On()) && ready) PlaySet("\"step\":-0.0333");
    ImGui::SameLine(0, S(8));
    if (IconButton("##play", play.paused ? icon::kPlay : icon::kPause, play.paused ? "Play" : "Hold", play.On()) && ready) PlaySet(play.paused ? "\"paused\":false" : "\"paused\":true");
    ImGui::SameLine(0, S(8));
    if (IconButton("##on", icon::kStepOn, "One picture on", play.On()) && ready) PlaySet("\"step\":0.0333");
    ImGui::SameLine(0, S(8));
    if (IconButton("##loop", icon::kLoop, play.loop ? "It starts again at its end" : "Start again at its end", play.On(), play.loop) && ready) {
      loops[play.What().kind != maptool::Player::Wanted::Death] = !play.loop;
      PlaySet(play.loop ? "\"loop\":false" : "\"loop\":true");
    }
    Gap(10);
    float time = playTo >= 0 ? playTo : static_cast<float>(play.Time());
    if (Slider("Moment", &time, 0, play.Seconds(), {.unit = "s", .digits = 2, .plain = 0}).changed) playTo = time;
    if (playTo >= 0 && ready) {
      if (std::fabs(play.Time() - playTo) > 0.01) PlaySet("\"time\":" + Number(playTo));
      else if (!ImGui::IsMouseDown(0)) playTo = -1;
    }
    const char* words[] = {"Full speed", "Half", "Quarter", "Tenth"};
    const float speeds[] = {1, 0.5f, 0.25f, 0.1f};
    int speed = 0;
    while (speed < 3 && play.speed < speeds[speed] * 0.99f) ++speed;
    if (Choice("##speed", words, 4, &speed)) PlaySet("\"speed\":" + Number(speeds[speed]));
  }
  static std::string PartName(std::string s) {
    s = s.substr(s.rfind('/') + 1);
    std::replace(s.begin(), s.end(), '_', ' ');
    // (ConcussionRing01: Concussion Ring 01)
    auto is = [&s](size_t i, int (*kind)(int)) { return kind(static_cast<unsigned char>(s[i])) != 0; };
    for (size_t i = s.size(); i-- > 1;)
      if ((is(i, std::isupper) && is(i - 1, std::islower)) || (is(i, std::isdigit) && is(i - 1, std::isalpha))) s.insert(i, 1, ' ');
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
  }
  // What it is made of, each to be switched off and changed.
  void PlayParts() {
    const maptool::Player& play = commands->Play();
    const maptool::EffectTries tries = commands->TriesOf(play.Key());
    Heading("Made of");
    ImGui::BeginChild("##parts", ImVec2(0, S(230)));
    auto row = [&](const std::string& name, const std::string& kind, const std::string& tip) {
      const auto t = tries.find(name);
      const std::string small = t == tries.end() || t->second.Plain() ? kind : t->second.on ? "changed" : "off";
      if (Row(name.c_str(), PartName(name), small, name == playPart)) playPart = name == playPart ? "" : name;
      Tip(tip);
    };
    bool there = false, emitter = false;
    std::string kind;
    for (const auto& [name, what] : maptool::Player::Pieces()) {
      if (!play.Has(name)) continue;
      row(name, "", what.substr(0, what.rfind(" (")));
      there = there || name == playPart;
    }
    for (const maptool::Player::Part& p : play.Parts()) {
      if (p.kind == "piece") continue;
      row(p.name, p.covered ? "in the fireball" : p.kind, p.name + (p.ours ? ", ours" : ", the game's") + ", first at " + Tenths(p.first) + " s");
      if (p.name == playPart) there = emitter = true, kind = p.kind;
    }
    ImGui::EndChild();
    if (there) {
      const auto t = tries.find(playPart);
      if (!dragging && !commands->Busy()) {
        tried = t == tries.end() ? render::Particles::Try() : t->second;
        if (!tried.colored) tried.color.x = -1;
        else tried.color = {Shown(tried.color.x), Shown(tried.color.y), Shown(tried.color.z)};
      }
      Heading(PartName(playPart).c_str());
      const std::string part = "\"part\":" + maptool::Quoted(playPart);
      bool on = tried.on;
      if (SwitchCard("Shown", nullptr, &on)) Run("play_part", "{" + part + ",\"on\":" + (on ? "true}" : "false}"));
      Gap(10);
      auto slider = [&](const char* label, const char* value, float* v, float low, float high) {
        const Slid slid = Slider(label, v, low, high, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
        Send("play_part", part + ",\"" + value + "\":" + Number(*v), slid);
      };
      if (emitter || playPart == "fireball" || playPart == "scorch" || playPart == "shot") slider(kind == "beam" || kind == "trail" ? "Width" : "Size", "size", &tried.size, 0.05f, 5);
      if (emitter) {
        if (kind != "beam") slider("How long", "time", &tried.time, 0.1f, 5);
        slider("Strength", "strength", &tried.strength, 0, 5);
        if (kind != "beam" && kind != "trail") {
          slider("How many", "count", &tried.count, 0, 5);
          slider("Thrown", "throw", &tried.speed, 0, 5);
        }
        const float first[3] = {1, 0.6f, 0.25f};
        const Slid colour = Colour("Colour", &tried.color.x, first);
        const float linear[3] = {Linear(tried.color.x), Linear(tried.color.y), Linear(tried.color.z)};
        Send("play_part", part + ",\"color\":" + Triple(linear), colour);
      }
      Gap(6);
      const float half = (Room() - S(8)) / 2 / look.scale;
      if (Button("Only this", {.width = half})) Run("play_part", "{" + part + ",\"alone\":true}");
      ImGui::SameLine(0, S(8));
      if (Button("As it was", {.enabled = t != tries.end(), .width = -1})) Run("play_part", "{" + part + ",\"reset\":true}");
    }
    Heading("Your trial");
    if (Button("All as it was", {.enabled = !tries.empty(), .width = -1})) Run("play_part", "{\"part\":\"all\",\"reset\":true}");
    Gap(8);
    if (Button("Keep it", {.primary = true, .enabled = !tries.empty(), .width = (Room() - S(8)) / 2 / look.scale})) Run("play_save", "{}", [this](const JsonValue&) { Say("Kept as a trial. The game's effects are unchanged."); });
    ImGui::SameLine(0, S(8));
    if (Button("Open the kept one", {.width = -1})) Run("play_load", "{}");
  }
  void PlayDeath(const std::string& unit) {
    playTo = -1, playMine = true;
    Run("death_play", "{\"unit\":" + maptool::Quoted(unit) + ",\"beside\":" + (unitBeside && unitOurs ? "true" : "false") + ",\"overkill\":" + (blownApart ? "2" : "0.2") + ",\"seconds\":" + Number(deathSeconds) + Loops(0) + "}");
  }
  void DeathPanel() {
    Title("Death", "Watch this unit die, and try changes to it.");
    const std::string& shown = commands->UnitShown();
    Gap(14);
    if (shown.empty()) {
      if (Button("Choose a unit", {.width = -1})) unitTool = kUnitChoose;
      return;
    }
    const bool on = commands->Play().On();
    if (Button(on ? "From the start" : "Play its death", {.icon = icon::kPlay, .primary = !on, .width = on ? (Room() - S(8)) / 2 / look.scale : -1}) && !commands->Busy()) PlayDeath(shown);
    if (on) {
      ImGui::SameLine(0, S(8));
      if (Button("Alive again", {.width = -1})) Run("play_stop", "{}");
    }
    Gap(10);
    if (SwitchCard("Blown apart", "Hit so hard that no wreck stays.", &blownApart) && on) PlayDeath(shown);
    if (unitOurs) {
      Gap(8);
      if (SwitchCard("Beside the original", "Ours left, the game's own right.", &unitBeside)) {
        ShowUnit(shown);
        if (on) PlayDeath(shown);
      }
    }
    Gap(10);
    const Slid length = Slider("Length", &deathSeconds, 3, 90, {.unit = "s", .bySquare = true, .plain = 12});
    if (length.done && on) PlayDeath(shown);
    if (!on) return;
    Gap(6);
    TimeBar();
    PlayParts();
  }

  // --- the Effects page ---

  std::string armsOf, arm;  // the unit the weapons are of; the one played last ("all": every one that shoots at the ground)
  std::vector<maptool::MapCommands::WeaponKind> arms;
  bool armSeen = false;  // the view is on it
  int armTarget = 0, effectsHow = 0;  // effectsHow: Parts, Settings
  float armFar = -1, armTurn = 999, armSeconds = -1;  // (not chosen: what suits it)
  char effectSearch[64] = "";
  int effectKind = 0, effectHit = 0, effectFaction = 0;
  std::string effectName, effectSort;
  bool effectBeside = false;
  float effectFar = 12, effectHigh = 0, effectSeconds = -1;

  struct Target {
    const char* name;
    const char* unit;
  };
  // What a weapon can be given to fire at; the first is what it takes by itself.
  static std::vector<Target> TargetsOf(const std::string& at) {
    auto can = [&at](const char* what) { return at.find(what) != std::string::npos; };
    if (can("land")) return {{"Ground", ""}, {"Tank", "url0202"}, {"Building", "urb1101"}, {"Giant", "url0402"}};
    if (can("underwater")) return {{"Submarine", ""}, {"Ship", "urs0201"}};
    if (can("water")) return {{"Water", ""}, {"Ship", "urs0201"}};
    if (can("air")) return {{"Fighter", ""}, {"Gunship", "ura0203"}, {"Giant", "ura0401"}};
    return {};
  }
  float Hidden() const { return std::min(S(kSideWidth + kEdge) / std::max(Window().x, 1.0f), 0.6f); }  // of the window's width, by the side panel
  // From the middle of what the panel leaves free to the view's own middle.
  render::Vec3 Aside() const {
    const render::Camera& c = commands->camera;
    const float half = c.distance * std::tan(c.fovY * 0.5f) * Window().x / std::max(Window().y, 1.0f);
    return render::Vec3{std::cos(c.heading), 0, -std::sin(c.heading)} * (half * Hidden());
  }
  // The view moved and drawn back, so that the side panel hides nothing of what it was set on.
  void MakeRoom() {
    commands->camera.distance /= 1 - Hidden();
    commands->camera.target = commands->camera.target + Aside();
  }
  // The view on the unit by itself again, after a weapon's.
  void NearAgain() {
    if (!armSeen || commands->UnitShown().empty()) return;
    armSeen = false;
    const std::string unit = commands->UnitShown();
    Run("unit_show", "{}");
    ShowUnit(unit);
  }
  void Fire(const char* see = nullptr) {
    if (!see) see = armSeen ? "stay" : "all";
    armSeen = true;
    playTo = -1, playMine = true;
    std::string at = "land";
    for (const auto& a : arms)
      if (a.label == arm) at = a.at;
    const std::vector<Target> targets = TargetsOf(at);
    std::string v = "{\"unit\":" + maptool::Quoted(armsOf) + ",\"weapon\":" + maptool::Quoted(arm) + ",\"beside\":" + (unitBeside && unitOurs ? "true" : "false") + Loops(1);
    if (armTarget > 0 && armTarget < static_cast<int>(targets.size())) v += ",\"target\":" + maptool::Quoted(targets[static_cast<size_t>(armTarget)].unit);
    if (armFar >= 0) v += ",\"distance\":" + Number(armFar);
    if (armTurn < 900) v += ",\"turn\":" + Number(armTurn);
    if (armSeconds >= 0) v += ",\"seconds\":" + Number(armSeconds);
    const bool moved = std::strcmp(see, "stay") != 0;
    Run("weapon_play", v + ",\"look\":\"" + see + "\"}", [this, moved](const JsonValue&) {
      if (moved) MakeRoom();
    });
  }
  void PlayAlone() {
    playTo = -1, playMine = true;
    const char* hits[] = {"land", "unit", "water", "shield", "air"};
    const char* factions[] = {"", "uef", "cybran", "aeon", "seraphim"};
    const bool shot = effectSort == "shot", big = effectSort == "entity";
    if (const float most = big ? 300.0f : 35.0f; commands->camera.distance > most) commands->camera.distance = big ? 150.0f : 18.0f, commands->camera.pitch = 0.55f;
    const render::Vec3 at = commands->camera.target - Aside();
    std::string v = "{\"effect\":" + maptool::Quoted(effectName) + ",\"kind\":" + maptool::Quoted(effectSort) + ",\"beside\":" + (effectBeside ? "true" : "false") + Loops(1);
    if (shot) v += ",\"distance\":" + Number(effectFar) + ",\"hit\":\"" + hits[effectHit] + "\"";
    v += ",\"x\":" + Number(at.x) + ",\"z\":" + Number(at.z);
    if (effectHigh > 0) v += ",\"height\":" + Number(effectHigh);
    if (effectFaction) v += std::string(",\"faction\":\"") + factions[effectFaction] + "\"";
    if (big && effectBeside) v += ",\"apart\":60";
    if (effectSeconds >= 0) v += ",\"seconds\":" + Number(effectSeconds);
    Run("effect_play", v + "}");
  }
  // Again, or no more.
  bool AgainOrStop(const char* stop) {
    const bool again = Button("From the start", {.icon = icon::kPlay, .width = (Room() - S(8)) / 2 / look.scale}) && !commands->Busy();
    ImGui::SameLine(0, S(8));
    if (Button(stop, {.width = -1})) Run("play_stop", "{}"), NearAgain();
    return again;
  }
  bool PartsOrSettings() {
    const char* words[] = {"Parts", "Settings"};
    Gap(12);
    Choice("##how", words, 2, &effectsHow);
    Gap(4);
    return effectsHow == 0;
  }

  void WeaponsPanel() {
    Title("Weapons", "Let this unit fire, and try changes to it.");
    const std::string shown = commands->UnitShown();
    Gap(14);
    if (shown.empty()) {
      if (Button("Choose a unit", {.width = -1})) effectTool = kEffectUnit;
      return;
    }
    if (armsOf != shown) armsOf = shown, arms = commands->WeaponsOf(shown), arm.clear();
    using Wanted = maptool::Player::Wanted;
    const maptool::Player& play = commands->Play();
    const bool on = play.On() && play.Unit() == shown && play.What().kind != Wanted::Effect, dies = on && play.What().kind == Wanted::Death;
    auto choose = [&](const std::string& label) {
      arm = label;
      armSeen = false;
      armTarget = 0, armFar = -1, armTurn = 999, armSeconds = -1;
      Fire();
    };
    int rows = 1, ground = 0;
    for (const auto& a : arms) rows += a.plays, ground += a.plays && !a.order && a.at.find("land") != std::string::npos;
    if (ground > 1) ++rows;
    ImGui::BeginChild("##arms", ImVec2(0, S(34.0f * static_cast<float>(std::min(rows, 6)))));
    if (ground > 1 && Row("all", "Everything at the ground", "", on && !dies && arm == "all")) choose("all");
    if (Row("##death", "Its death", "", dies)) NearAgain(), PlayDeath(shown);
    const maptool::MapCommands::WeaponKind* held = nullptr;
    for (const auto& a : arms) {
      if (!a.plays) continue;
      const bool now = on && !dies && arm == a.label;
      if (now) held = &a;
      const auto same = std::count_if(arms.begin(), arms.end(), [&a](const auto& b) { return b.plays && b.name == a.name; });
      if (Row(a.label.c_str(), a.name.empty() ? PartName(a.label) : a.name, same > 1 && !a.name.empty() ? PartName(a.label) : a.order ? "by order" : a.shoots == "beam" ? "beam" : TargetsOf(a.at).empty() ? "" : a.at.substr(0, a.at.find(',')), now)) choose(a.label);
      Tip(a.label + (a.shoots.empty() || a.shoots == "beam" ? "" : ", shoots " + a.shoots) + ", reaches " + Tenths(a.reach));
    }
    ImGui::EndChild();
    if (!on) {
      if (rows == 1) Hint("It has no weapon that can fire here.");
      return;
    }
    Gap(10);
    if (AgainOrStop(dies ? "Alive again" : "Stop")) {
      if (dies) PlayDeath(shown);
      else Fire();
    }
    Gap(6);
    TimeBar();
    if (PartsOrSettings()) return PlayParts();
    Gap(6);
    if (unitOurs) {
      if (SwitchCard("Beside the original", "Ours left, the game's own right.", &unitBeside)) {
        ShowUnit(shown);
        if (dies) PlayDeath(shown);
        else Fire("all");
      }
      Gap(8);
    }
    if (dies) {
      if (SwitchCard("Blown apart", "Hit so hard that no wreck stays.", &blownApart)) PlayDeath(shown);
      Gap(10);
      if (Slider("Length", &deathSeconds, 3, 90, {.unit = "s", .bySquare = true, .plain = 12}).done) PlayDeath(shown);
      return;
    }
    Heading("See");
    const float third = (Room() - S(16)) / 3 / look.scale;
    if (Button("All", {.width = third})) Fire("all");
    ImGui::SameLine(0, S(8));
    if (Button("The unit", {.width = third})) Fire("unit");
    ImGui::SameLine(0, S(8));
    if (Button("The hit", {.width = -1})) Fire("hit");
    const std::vector<Target> targets = TargetsOf(held ? held->at : "land");
    if (targets.size() > 1) {
      Heading("Fires at");
      std::vector<const char*> words;
      for (const Target& t : targets) words.push_back(t.name);
      if (Choice("##target", words.data(), static_cast<int>(words.size()), &armTarget)) Fire();
    }
    Gap(12);
    const render::Vec3 to = play.What().to;
    float far_ = armFar >= 0 ? armFar : std::hypot(to.x, to.z), turn = armTurn < 900 ? armTurn : held ? held->turn : 0, seconds = armSeconds >= 0 ? armSeconds : play.Seconds();
    float reach = 1e9f, nearest = 1;
    for (const auto& a : arms)
      if (a.plays && (held ? &a == held : !a.order && a.at.find("land") != std::string::npos)) reach = std::min(reach, a.reach), nearest = std::max(nearest, a.nearest);
    const Slid far2 = Slider("How far", &far_, nearest, std::clamp(reach, nearest + 1, 500.0f), {.unit = "m", .digits = 1, .bySquare = true, .plain = far_});
    if (far2.changed) armFar = far_;
    const Slid turned = Slider("To its right", &turn, -180, 180, {.unit = "degrees", .plain = held ? held->turn : 0});
    if (turned.changed) armTurn = turn;
    const Slid length = Slider("Length", &seconds, 3, 90, {.unit = "s", .bySquare = true, .plain = 10});
    if (length.changed) armSeconds = seconds;
    if (far2.done || turned.done || length.done) Fire();
  }

  void AlonePanel() {
    Title("Single effect", "It plays where you look. Choose one from the list.");
    Gap(14);
    Search("##alleffects", effectSearch, sizeof effectSearch, "Name, or ours");
    Gap(10);
    const char* words[] = {"All", "Sets", "Parts", "Shots", "Others"};
    const char* kinds[] = {"", "group", "emitter", "shot", "entity"};
    const char* small[] = {"", "set", "part", "shot", "other"};
    Choice("##kinds", words, 5, &effectKind);
    Gap(8);
    const maptool::Player& play = commands->Play();
    const bool on = play.On() && play.What().kind == maptool::Player::Wanted::Effect;
    const std::string wanted = Lower(effectSearch);
    ImGui::BeginChild("##effects", ImVec2(0, S(on ? 210.0f : 420.0f)));
    int n = 0, more = 0;
    for (const auto& e : commands->EffectsThere()) {
      if (effectKind && e.kind != kinds[effectKind]) continue;
      if (!Fits(Lower(e.name + " " + PartName(e.name) + (e.ours ? " ours" : "")), wanted) || (n >= 150 && ++more)) continue;
      ++n;
      int sort = 4;
      while (sort > 0 && e.kind != kinds[sort]) --sort;
      if (Row((e.kind + e.name).c_str(), PartName(e.name), small[sort], on && effectName == e.name && effectSort == e.kind)) {
        effectName = e.name, effectSort = e.kind;
        effectSeconds = -1;
        PlayAlone();
      }
      Tip(e.name + (e.ours ? " (ours)" : ""));
    }
    if (!n) Hint("No effect by that name.");
    if (more) Hint(("And " + std::to_string(more) + " more: search for them.").c_str());
    ImGui::EndChild();
    if (!on || effectName.empty()) return;
    Heading(PartName(effectName).c_str());
    if (AgainOrStop("Stop")) PlayAlone();
    Gap(6);
    TimeBar();
    if (PartsOrSettings()) return PlayParts();
    Gap(6);
    if (SwitchCard("Beside the original", "Ours left, the game's own right.", &effectBeside)) PlayAlone();
    if (effectSort == "shot") {
      Heading("Hits");
      const char* hits[] = {"Land", "Unit", "Water", "Shield", "Air"};
      if (Choice("##hits", hits, 5, &effectHit)) PlayAlone();
    }
    Heading("As played by");
    const char* factions[] = {"Any", "UEF", "Cybran", "Aeon", "Seraphim"};
    if (Choice("##by", factions, 5, &effectFaction)) PlayAlone();
    Gap(12);
    bool again = false;
    if (effectSort == "shot") again = Slider("Flies", &effectFar, 1, 200, {.unit = "m", .digits = 1, .bySquare = true, .plain = 12}).done;
    again = Slider("Height", &effectHigh, 0, 100, {.unit = "m", .digits = 1, .bySquare = true, .plain = 0}).done || again;
    float seconds = effectSeconds >= 0 ? effectSeconds : play.Seconds();
    const Slid length = Slider("Length", &seconds, 2, 90, {.unit = "s", .bySquare = true, .plain = effectSort == "entity" ? 30.0f : 6.0f});
    if (length.changed) effectSeconds = seconds;
    if (again || length.done) PlayAlone();
  }
  // Whether what plays belongs to the panel that is open (begun here and left: it stops, and the unit stands there again).
  bool PlaysHere() const {
    const auto kind = commands->Play().What().kind;
    using Wanted = maptool::Player::Wanted;
    if (page == kPageUnit) return unitTool == kUnitDeath && kind == Wanted::Death;
    if (page == kPageEffects) return effectTool == kEffectWeapons ? kind != Wanted::Effect : effectTool == kEffectAlone && kind == Wanted::Effect;
    return false;
  }

  // --- what stands on a map of our own: buildings, units, start places, resources, AI markers ---

  const char* MirrorValue() const {
    const char* ways[] = {"", ",\"mirror\":\"turn\"", ",\"mirror\":\"left_right\"", ",\"mirror\":\"top_bottom\"", ",\"mirror\":\"four\""};
    return ways[mirror];
  }
  void MirrorChoice() {
    Heading("Twins");
    const char* words[] = {"Off", "Turned", "Across", "Down", "Four"};
    const char* what[] = {"Each one by itself.", "Another on the other side, half a turn about the middle.", "Another, mirrored left to right.", "Another, mirrored top to bottom.", "Three more, one in each quarter."};
    Choice("##mirror", words, 5, &mirror);
    Gap(6);
    Hint(what[mirror]);
  }
  std::string ArmyValue() const { return standArmy == 0 ? "\"neutral\"" : standArmy == 1 ? "\"hostile\"" : "\"" + std::to_string(standPlayer) + "\""; }
  // Whose it is; true when that changed.
  bool ArmyChoice(int players) {
    const char* words[] = {"Neutral", "Hostile", "A player's"};
    bool changed = Choice("##army", words, 3, &standArmy);
    standPlayer = std::clamp(standPlayer, 1, std::max(players, 1));
    if (standArmy == 2 && players > 1) {
      Gap(6);
      float p = static_cast<float>(standPlayer);
      Slider("Player", &p, 1, static_cast<float>(players), {.plain = 1});
      const int now = static_cast<int>(std::lround(p));
      changed = changed || now != standPlayer;
      standPlayer = now;
    }
    return changed;
  }
  void StandPanel() {
    const int buildings = placeWhat == kBuildings;
    std::string& unit = standUnit[buildings ? 0 : 1];
    const bool own = commands->Own();
    const auto stage = commands->OnStage();
    const maptool::Stage::Unit* u = own && stood ? stage->FindUnit(stood) : nullptr;
    if (!u) stood = 0;
    Gap(10);
    ImGui::PushID(buildings);
    if (const std::string id = UnitRows(standSearch, sizeof standSearch, &standFaction, buildings, u ? 170.0f : own ? 240.0f : 420.0f, unit); !id.empty()) unit = id, stood = 0;
    ImGui::PopID();
    if (!own) {
      Gap(10);
      if (Button("Take them all away", {.width = -1})) Run("unit_clear", "{}");
      Gap(8);
      return Hint("On a map of your own they stay, and stand there in the game. The map's name, top left, has \"New map\".");
    }
    if (u) {
      const maptool::UnitKind* kind = UnitOf(u->is.blueprint);
      Heading(kind ? UnitName(*kind).c_str() : u->is.blueprint.c_str());
      if (!dragging && !commands->Busy()) {
        standTurn = std::fmod(u->is.turn * 57.29578f + 720, 360.0f);
        standArmy = u->is.army > 0 ? 2 : u->is.army < 0 ? 1 : 0;
        if (u->is.army > 0) standPlayer = u->is.army;
        standWreck = u->is.wreck;
      }
    } else {
      const maptool::UnitKind* kind = UnitOf(unit);
      Heading(("Next: " + (kind ? UnitName(*kind) : unit)).c_str());
    }
    const std::string number = "\"number\":" + std::to_string(stood);
    const Slid turn = Slider("Turn", &standTurn, 0, 360, {.unit = "degrees", .plain = 0});
    if (u) Send("stand_set", number + ",\"heading\":" + Number(standTurn), turn);
    Gap(6);
    if (!standWreck && ArmyChoice(stage->Players()) && u) Run("stand_set", "{" + number + ",\"army\":" + ArmyValue() + "}");
    Gap(8);
    if (SwitchCard("As a wreck", nullptr, &standWreck) && u) Run("stand_set", "{" + number + ",\"wreck\":" + (standWreck ? "true}" : "false}"));
    if (u) {
      Gap(8);
      if (Button("Take it away", {.width = -1})) Run("stand_remove", "{" + number + "}"), stood = 0;
      return;
    }
    MirrorChoice();
    if (standArmy < 2 && !standWreck) Gap(6), Hint("The lobby's Civilians setting decides whether neutral and hostile ones are there.");
  }

  static ImU32 PointColour(const std::string& kind) {
    if (kind == "start") return IM_COL32(255, 255, 255, 255);
    if (kind == "mass") return IM_COL32(80, 220, 110, 255);
    if (kind == "hydrocarbon") return IM_COL32(255, 170, 50, 255);
    for (const moho::AiMarkerType& t : moho::AiMarkerTypes())
      if (kind == t.type) {
        const unsigned long c = std::strtoul(t.color, nullptr, 16);
        // (the editor's colours, the dark ones lighter: they lie on dark ground)
        auto part = [c](int shift) { return static_cast<int>(80 + (c >> shift & 255) * 175 / 255); };
        return IM_COL32(part(16), part(8), part(0), 255);
      }
    return IM_COL32(200, 200, 200, 255);
  }
  static std::string PointName(const std::string& kind) {
    return kind == "start" ? "Start place" : kind == "mass" ? "Mass" : kind == "hydrocarbon" ? "Hydrocarbon" : kind == "Protected Experimental Construction" ? "Experimental" : kind;
  }
  static int PlayerOf(const maptool::Stage& stage, uint32_t number) {
    int player = 0;
    for (const maptool::Stage::Point& p : stage.points) {
      player += p.kind == "start";
      if (p.number == number) return player;
    }
    return 0;
  }
  void MarkersPanel() {
    const bool own = commands->Own();
    const auto stage = commands->OnStage();
    std::map<std::string, int> count;
    for (const maptool::Stage::Point& p : stage->points) ++count[p.kind];
    auto row = [&](const std::string& kind) {
      const int n = count[kind];
      if (!own && !n) return;
      const ImVec2 at = ImGui::GetCursorScreenPos();
      if (Row(("##" + kind).c_str(), "      " + PointName(kind), std::to_string(n), pointKind == kind)) pointKind = kind, point = 0;
      if (!ImGui::IsItemVisible()) return;
      const ImVec2 c(at.x + S(17), at.y + S(17));
      ImGui::GetWindowDrawList()->AddCircleFilled(c, S(5), PointColour(kind));
      ImGui::GetWindowDrawList()->AddCircle(c, S(5), Ink(0.4f), 0, S(1));
    };
    Heading("Every map needs");
    for (const char* kind : {"start", "mass", "hydrocarbon"}) row(kind);
    if (own && !point) {
      Gap(8);
      Slider("More mass for each player", &moreMass, 1, 32, {.plain = 6});
      moreMass = std::round(moreMass);
      if (Button("Spread it over the map", {.enabled = !commands->Busy(), .width = -1}))
        Run("point_fill", "{\"what\":\"mass\",\"count\":" + Number(moreMass) + "}", [this](const JsonValue& v) {
          const int n = static_cast<int>(v["mass_added"].NumberOr(0));
          Say(n ? std::to_string(n) + " mass points added. Undo takes them away again." : "There is no room for more mass.");
        });
    }
    Heading("For the game's own AIs");
    Hint(own ? "M28 finds its way without these. Choose a path to see it." : "Choose a path to see its points."), Gap(4);
    bool path = false;
    for (const moho::AiMarkerType& t : moho::AiMarkerTypes()) {
      const std::string type = t.type;
      path = path || (t.graph && pointKind == type);
      const bool often = t.graph || type == "Expansion Area" || type == "Large Expansion Area" || type == "Naval Area" || type == "Defensive Point" || type == "Rally Point";
      if (often || moreMarkers || !own) row(type);
    }
    if (!own) {
      Gap(8);
      return Hint("A finished map keeps its markers as they are. On a map of your own you place them here.");
    }
    Gap(4);
    const float half = (Room() / look.scale - 8) / 2;
    if (Button(moreMarkers ? "Fewer kinds" : "More kinds", {.width = half})) moreMarkers = !moreMarkers;
    ImGui::SameLine(0, S(8));
    if (Button("Fill in for me", {.enabled = !commands->Busy(), .width = half}))
      Run("point_fill", "{\"what\":\"markers\"}", [this](const JsonValue& v) {
        double n = 0;
        for (const auto& kind : v["added"].members) n += kind.second.number;
        Say(n > 0 ? Number(n) + " markers added. Undo takes them away again." : "Every kind that fits this map is there already.");
      });
    Tip("Sets every kind the map has none of yet");
    if (const maptool::Stage::Point* p = point ? stage->FindPoint(point) : nullptr) {
      Heading(p->kind == "start" ? ("Start place of player " + std::to_string(PlayerOf(*stage, point))).c_str() : PointName(p->kind).c_str());
      if (maptool::IsPath(p->kind)) Hint("The next one you set down is joined to it. Shift and a click on another joins the two, or parts them. Esc begins a new path."), Gap(8);
      if (Button("Take it away", {.width = -1})) Run("point_remove", "{\"number\":" + std::to_string(point) + "}"), point = 0;
      if (p->kind == "start") Gap(6), Hint("Its player's buildings and units go with it.");
    } else {
      point = 0;
      MirrorChoice();
      if (path) Gap(6), Hint("Click along the way: each is joined to the one before. A red line: there is no way between the two.");
    }
  }
  // The points and their links, over the land; which one is under the mouse.
  uint32_t DrawPoints() {
    if (!Placing(kMarkers)) return 0;
    const auto stage = commands->OnStage();
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    auto on = [this](float x, float z, ImVec2* at) { return picture->Project({x, picture->GroundHeight(x, z) + 0.1f, z}, &at->x, &at->y); };
    for (const auto& link : stage->links) {
      const maptool::Stage::Point *a = stage->FindPoint(link.first), *b = stage->FindPoint(link.second);
      if (!a || !b || !PointShown(a->kind)) continue;
      const bool bad = check && std::find(check->badLinks.begin(), check->badLinks.end(), link) != check->badLinks.end();
      const ImU32 colour = bad ? IM_COL32(255, 59, 48, 255) : Faded(PointColour(a->kind), 0.75f);
      const int pieces = std::clamp(static_cast<int>(std::hypot(b->x - a->x, b->z - a->z) / 8), 1, 24);
      ImVec2 last, at;
      bool had = on(a->x, a->z, &last);
      for (int i = 1; i <= pieces; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(pieces);
        const bool seen = on(a->x + (b->x - a->x) * t, a->z + (b->z - a->z) * t, &at);
        if (seen && had) list->AddLine(last, at, colour, S(bad ? 3.0f : 2.0f));
        last = at, had = seen;
      }
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    uint32_t under = 0;
    float best = S(13);
    for (const bool starts : {false, true}) {  // (the start places last: on a large map they lie among their mass)
      int player = 0;
      for (const maptool::Stage::Point& p : stage->points) {
        const bool start = p.kind == "start";
        player += start;
        ImVec2 at;
        if (start != starts || !PointShown(p.kind) || !on(p.x, p.z, &at) || at.x < -50 || at.y < -50 || at.x > Window().x + 50 || at.y > Window().y + 50) continue;
        const float r = S(start ? 12.0f : 7.0f);
        list->AddCircleFilled(at, r, PointColour(p.kind));
        list->AddCircle(at, r, IM_COL32(0, 0, 0, 170), 0, S(1.5f));
        if (p.number == point) list->AddCircle(at, r + S(4), IM_COL32_WHITE, 0, S(2));
        if (start) PutText(list, at, std::to_string(player), kSmall, IM_COL32(20, 24, 30, 255), true, kMiddle);
        const float far = std::hypot(at.x - mouse.x, at.y - mouse.y);
        if (far < best || (start && far < r)) best = far, under = p.number;
      }
    }
    if (under && !ImGui::GetIO().WantCaptureMouse && !pointDrag)
      if (const maptool::Stage::Point* p = stage->FindPoint(under)) {
        const std::string text = PointName(p->kind);
        const ImVec2 at(mouse.x + S(18), mouse.y - S(36)), is(TextSize(text, kText).x + S(20), S(28));
        list->AddRectFilled(at, ImVec2(at.x + is.x, at.y + is.y), look.theme->panel, S(kRoundInside));
        PutText(list, ImVec2(at.x + S(10), at.y + is.y / 2), text, kText, look.theme->text);
      }
    return under;
  }
  void PointMouse(uint32_t under, bool over, const Vec3& hit) {
    if (!commands->Own()) {
      if (over && !under && ImGui::IsMouseClicked(0)) Say("This map keeps its markers. On a map of your own you place them.");
      return;
    }
    const auto stage = commands->OnStage();
    const std::string at = ",\"x\":" + Number(hit.x) + ",\"z\":" + Number(hit.z);
    if (over && ImGui::IsMouseClicked(0) && !commands->Busy()) {
      const maptool::Stage::Point *from = point ? stage->FindPoint(point) : nullptr, *to = under ? stage->FindPoint(under) : nullptr;
      if (to && from && to != from && ImGui::GetIO().KeyShift && to->kind == from->kind && maptool::IsPath(to->kind)) {
        const bool joined = std::any_of(stage->links.begin(), stage->links.end(), [&](const auto& l) { return (l.first == point && l.second == under) || (l.first == under && l.second == point); });
        return Run("point_link", "{\"from\":" + std::to_string(point) + ",\"to\":" + std::to_string(under) + (joined ? ",\"off\":true}" : "}"));
      }
      if (to) {
        point = under, pointKind = to->kind, pointDrag = true;
        return;
      }
      const bool join = from && from->kind == pointKind && maptool::IsPath(pointKind);
      return Run("point_add", "{\"kind\":" + maptool::Quoted(pointKind) + at + (join ? ",\"from\":" + std::to_string(point) : "") + MirrorValue() + "}", [this](const JsonValue& v) {
        // (a path goes on from it)
        if (!v["numbers"].items.empty() && maptool::IsPath(pointKind)) point = static_cast<uint32_t>(v["numbers"].items[0].number);
        else point = 0;
      });
    }
    if (!pointDrag) return;
    if (!ImGui::IsMouseDown(0)) pointDrag = false, dragEnds = true;
    else if (over && ImGui::IsMouseDragging(0, S(5))) Send("point_set", "\"number\":" + std::to_string(point) + at, {true, false});
  }
  void StandMouse(bool over, const Vec3& hit) {
    const std::string& unit = standUnit[placeWhat == kBuildings ? 0 : 1];
    const std::string at = ",\"x\":" + Number(hit.x) + ",\"z\":" + Number(hit.z);
    const ImGuiIO& io = ImGui::GetIO();
    if (!commands->Own()) {
      if (over && ImGui::IsMouseClicked(0)) Run("unit_place", "{\"unit\":" + maptool::Quoted(unit) + at + "}");
      return;
    }
    if (over && ImGui::IsMouseClicked(0) && !commands->Busy()) {
      uint32_t under = commands->StandAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y);
      float best = under ? 0 : S(12);  // (a small one: the nearest to the mouse)
      for (const maptool::Stage::Unit& u : commands->OnStage()->units) {
        ImVec2 p;
        if (best <= 0 || std::hypot(u.is.at.x - hit.x, u.is.at.z - hit.z) > 60 || !picture->Project({u.is.at.x, hit.y, u.is.at.z}, &p.x, &p.y)) continue;
        if (const float far = std::hypot(p.x - io.MousePos.x, p.y - io.MousePos.y); far < best) best = far, under = u.number;
      }
      if (under) {
        stood = under, stoodDrag = true;
        if (const maptool::Stage::Unit* u = commands->OnStage()->FindUnit(stood)) heldX = u->is.at.x - hit.x, heldZ = u->is.at.z - hit.z;  // (it does not jump to the mouse)
        return;
      }
      stood = 0;
      if (io.KeyShift) return;
      return Run("stand_add", "{\"unit\":" + maptool::Quoted(unit) + at + ",\"heading\":" + Number(standTurn) + (standWreck ? ",\"wreck\":true" : ",\"army\":" + ArmyValue()) + MirrorValue() + "}");
    }
    if (!stoodDrag) return;
    if (!ImGui::IsMouseDown(0)) {
      stoodDrag = false, dragEnds = true;
    } else if (over && ImGui::IsMouseDragging(0, S(5)) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
      const std::string number = "\"number\":" + std::to_string(stood);
      const maptool::Stage::Unit* u = commands->OnStage()->FindUnit(stood);
      if (u && io.KeyShift) Send("stand_set", number + ",\"heading\":" + Number(std::fmod(std::atan2(hit.x - u->is.at.x, hit.z - u->is.at.z) * 57.29578f + 360, 360.0f)), {true, false});
      else if (u) Send("stand_set", number + ",\"x\":" + Number(std::max(0.0f, hit.x + heldX)) + ",\"z\":" + Number(std::max(0.0f, hit.z + heldZ)), {true, false});
    }
  }

  // --- the Textures page: lines, bolts, vents and paint on a unit, in layers over its own ---

  enum PaintTool { kPaintChoose, kPaintLine, kPaintBolts, kPaintVent, kPaintColour, kPaintFinish, kPaintMark, kPaintContour, kPaintPlating, kPaintTools };
  struct Stroke {  // sizes as shares of the unit's own size
    float size = 0.05f, spacing = 0.03f, height = 0.045f, depth = 1, edge = 0.5f, turn = 0, slats = 5, softness = 0.3f, strength = 1, color[3] = {-1, -1, -1}, roughness = 0.35f, metal = 1;
    int army = 0;  // the colour brush's: a colour, the army's, none of the army's
    bool mirror = false;
    int field = 0, byCount = 0;  // colour and finish: a brush, a field with sharp corners; bolts and vents in a row: how far apart, how many
    float count = 4, sharp = 0;  // sharp: a field's softness
    float lines = 1, plain = 0, inside = 0.008f;  // a line: so many side by side; a field: the old relief that goes; how far in from the plate's edge
    int corners = 0, round = 0;  // corners: free, 45, 90; round: all round the plate under the mouse (a field: that plate)
    bool alike = false;          // on all plates like it
    int places = 0;              // a drawn one's (0: to be drawn)
    int markShape = 0;           // a marking's: text, stripes, chevrons, band, arrow, ring
    float markHigh[6] = {0.04f, 0.06f, 0.06f, 0.06f, 0.08f, 0.2f};  // each shape's own height while drawing (letters are small, a ring is as high as wide)
    char text[33] = "UEF 01";
    float color2[3] = {-1, -1, -1}, wear_ = 0.35f, stripes = 5;
    bool stencil = true;
    bool slopeUp = true;  // a marking's tops point up a sloping face (one kept before 2026-12-09: at the nose)
    float amount = 0.5f;  // a wear brush's: -1 clean .. 1 worn
    bool wear = false;    // a drawn one is a wear brush
    bool heat = false;    // a drawn one is a heat stain
    float heatSize = 0.06f, heatSoft = 0.7f, heatAmount = 0.6f;  // a heat stain's width, edge and how hot (the renderer's)
    int snap = 0, ends = 0;  // a contour's: free, 45, along the plate's edge; stop, run on (both ends), only the first, only the last
    float raiseLeft = 0.003f, raiseRight = 0.003f, ribs = 1;  // a contour's sides (0: that side stays low, a step); so many side by side
    float smallest = 0.012f, largest = 0.035f, raise = 0.002f, uneven = 0.5f, seed = 1;  // small plating (size: the gap between its plates)
    int style = -1;  // plating: uef, cybran (-1: by the unit's faction)
  };
  static constexpr const char* kEnds[4] = {"stop", "run", "run_first", "run_last"};
  static constexpr const char* kMarkShapes[6] = {"text", "stripes", "chevrons", "band", "arrow", "ring"};
  static Stroke First(PaintTool t) {
    Stroke k;
    if (t == kPaintVent) k.spacing = 0.105f;
    if (t == kPaintLine) k.spacing = 0.012f;
    if (t == kPaintColour || t == kPaintFinish) k.depth = 0;  // (a field's)
    const float sizes[kPaintTools] = {0.005f, 0.005f, 0.01f, 0.07f, 0.05f, 0.05f, 0.2f, 0.004f, 0.002f};
    k.size = sizes[t];
    if (t == kPaintColour) k.color[0] = 0.75f, k.color[1] = 0.60f, k.color[2] = 0.08f;
    if (t == kPaintLine || t == kPaintContour) k.color[0] = k.color[1] = k.color[2] = 0.07f;  // (as the painted ones are)
    if (t == kPaintContour) k.inside = 0.016f, k.spacing = 0.048f;  // (four and twelve times its gap, as the renderer's)
    if (t == kPaintMark) k.height = 0.04f, k.color[0] = 0.85f, k.color[1] = 0.83f, k.color[2] = 0.76f;  // (pale worn paint)
    return k;
  }
  Stroke inks[kPaintTools] = {First(kPaintChoose), First(kPaintLine), First(kPaintBolts), First(kPaintVent), First(kPaintColour), First(kPaintFinish), First(kPaintMark), First(kPaintContour), First(kPaintPlating)};
  Stroke paintEdit;  // the chosen stroke's
  PaintTool paintTool = kPaintLine;
  bool paintPick = true;  // the panel with the units
  // Armour lines (the renderer's [lines], request 86): the original's own lines as a guide, where a drawn line snaps, a chosen line's dots
  float wipeNear = 0;  // (the slider's, while it is dragged)
  bool linesGuide = false, guideMore = false, guideTuned = false, joinPick = false;  // (tuned: its values are sent; else the renderer's own, by the texture's size)
  int lineSnap = 0;                                   // all, lines, guide, none
  float guideContrast = 0.05f, guideWidth = 2, guideLeast = 8;
  // Generate (the renderer's [generate], request 88), the Contour tool's second way: a faction's lines on plates, kept as sets
  bool genOn = false, genMore = false, genSized = false, genMirror = true;  // (sized: its gap and raise were set; else by the unit's size)
  enum { kGenPlates, kGenCell, kGenSection, kGenWhole };
  int genWhere = kGenPlates;
  maptool::LineRule gen;                              // the chosen set's values, or the next one's
  float genLeast = 0.025f, genBend = 20;
  uint32_t genSet = 0;                                // the chosen set
  std::string genFor;                                 // the unit whose own faction gen started with
  bool GenUef() const { return gen.faction == "uef"; }
  bool GenAeon() const { return gen.faction == "aeon"; }
  bool GenSera() const { return gen.faction == "seraphim"; }
  bool GenRound() const { return GenAeon() || GenSera(); }  // (their hulls are)
  float GenAngle() const { return gen.faction == "cybran" ? 30.0f : 45.0f; }  // (the renderer's own, and the next two)
  float GenBend() const { return GenRound() ? 45.0f : 20.0f; }
  float GenLeast() const { return GenSera() ? 0.014f : 0.025f; }
  float GenRaise() const { return GenGap() * (GenRound() ? 0.25f : 0.5f); }  // (the renderer's usual share, by faction)
  float GenGap() const {
    if (const float size = PaintSize(); GenSera()) return size * std::clamp(0.0075f * std::pow(2 / std::max(size, 0.1f), 0.45f), 0.003f, 0.0075f);
    return PaintSize() * (GenAeon() ? 0.0035f : GenUef() ? 0.003f : 0.004f);
  }
  // Another faction's: its own first values where the old one's were not changed (as the renderer does it for a set).
  void GenFaction(const char* faction) {
    if (gen.faction == faction) return;
    const bool angle = std::fabs(gen.angle - GenAngle()) < 1e-3f, bend = std::fabs(genBend - GenBend()) < 1e-3f, gap = std::fabs(gen.gap - GenGap()) < GenGap() * 1e-2f, least = std::fabs(genLeast - GenLeast()) < 1e-4f;
    gen.faction = faction;
    if (gen.pattern != "border") gen.pattern = "full";
    if (angle) gen.angle = GenAngle();
    if (bend) genBend = GenBend();
    if (least) genLeast = GenLeast();
    if (gap) genSized = false;
  }
  std::vector<Vec3> genOnModel, genAt;                // the section's corners so far: on the model, in the world
  bool Generates() const { return paintTool == kPaintContour && genOn; }
  void ForgetSet() { genSet = 0, genOnModel.clear(), genAt.clear(); }
  int dotDrag = -1, dotMenu = -1;                     // the chosen line's dot being dragged; the one the menu is of
  bool dotSent = false;
  uint64_t dotNumber = 0;
  uint32_t paintChosen = 0, paintLast = 0, paintLayer = 0, paintNamed = 0;  // a stroke; the last one drawn; the layer drawn on (0: the top one); the one being renamed
  char paintName[41] = "";
  bool paintNameNew = false;
  float layerStrength = 1;
  std::set<std::string> painted;  // the units opened here
  float sheetWide = 1;            // the texture's width by its height
  struct {
    bool on = false, path = false, sent = false, waits = false, dirty = false, ends = false;  // path: click by click
    std::vector<std::pair<float, float>> pixels;
    render::Camera view;
    Vec3 last;
    uint32_t id = 0, layer = 0;  // layer: as it was asked for (the first stroke of all makes one)
    unsigned number = 0;
    ImVec2 pressed;
  } draw;
  std::vector<std::vector<Vec3>> paintPreview;
  std::string paintPreviewOf;

  bool Textures() const { return page == kPageTextures && !map.empty() && !commands->PaintOpen().empty() && commands->UnitShown() == commands->PaintOpen(); }
  float PaintSize() const { return std::max({unitSize[0], unitSize[1], unitSize[2], 0.1f}); }
  static bool SameView(const render::Camera& a, const render::Camera& b) {
    return a.heading == b.heading && a.pitch == b.pitch && a.distance == b.distance && a.target.x == b.target.x && a.target.y == b.target.y && a.target.z == b.target.z;
  }
  static PaintTool ToolOf(const maptool::UnitStroke& s) {
    if (s.kind == "line") return kPaintLine;
    if (s.kind == "bolts") return kPaintBolts;
    if (s.kind == "vent") return kPaintVent;
    if (s.kind == "mark") return kPaintMark;
    if (s.kind == "contour") return kPaintContour;
    if (s.kind == "heat" || s.kind == "wear") return kPaintFinish;
    if (s.kind == "plating") return kPaintPlating;
    return s.color[0] < 0 && s.army < 0 ? kPaintFinish : kPaintColour;
  }
  Stroke InkOf(const maptool::UnitStroke& s) const {
    const float by = 1 / PaintSize();
    Stroke k;
    k.places = static_cast<int>(s.points.size()), k.field = s.kind == "fill", k.sharp = s.softness, k.lines = static_cast<float>(s.lines), k.plain = s.plain;
    k.byCount = s.count > 0, k.count = s.count > 0 ? static_cast<float>(s.count) : 4;
    k.size = s.size * by, k.spacing = (s.spacing > 0 ? s.spacing : s.size * (s.kind == "vent" ? 1.5f : 3.0f)) * by, k.height = s.height * by;
    k.depth = s.depth, k.edge = s.edge, k.turn = s.turn, k.slats = static_cast<float>(s.slats), k.softness = s.softness, k.strength = s.strength;
    std::copy(s.color, s.color + 3, k.color);
    k.army = s.color[0] >= 0 || s.army < 0 ? 0 : s.army ? 1 : 2;
    k.roughness = std::max(s.roughness, 0.0f), k.metal = std::max(s.metal, 0.0f), k.mirror = s.mirror;
    k.wear = s.kind == "wear", k.amount = s.amount;
    k.heat = s.kind == "heat";
    if (k.heat) k.heatSize = s.size * by, k.heatSoft = s.softness, k.heatAmount = s.amount;
    for (int i = 1; i < 4; ++i)
      if (s.ends == kEnds[i]) k.ends = i;
    if (s.kind == "mark") {
      for (int i = 0; i < 6; ++i)
        if (s.shape == kMarkShapes[i]) k.markShape = i;
      std::snprintf(k.text, sizeof(k.text), "%s", s.text.c_str());
      std::copy(s.color2, s.color2 + 3, k.color2);
      k.wear_ = s.wear, k.stripes = static_cast<float>(s.stripes), k.stencil = s.stencil, k.army = s.army == 1 ? 1 : 0, k.slopeUp = s.slopeUp;
    }
    if (s.kind == "contour")
      k.raiseLeft = s.raise[0] * by, k.raiseRight = s.raise[1] * by, k.ribs = static_cast<float>(s.lines), k.spacing = (s.spacing > 0 ? s.spacing : s.size * 12) * by;
    if (s.kind == "plating")
      k.size = s.gap * by, k.raise = s.raise[0] * by, k.smallest = s.smallest * by, k.largest = s.largest * by, k.uneven = s.uneven, k.seed = static_cast<float>(s.seed), k.style = s.style == "uef" ? 0 : 1;
    return k;
  }
  std::string InkValues(PaintTool t, const Stroke& k) const {
    const float by = PaintSize();
    const auto far = [by](float share) { return Number(std::clamp(share * by, 0.0005f, 100.0f)); };
    std::string out = "\"size\":" + far(k.size) + ",\"strength\":" + Number(k.strength) + ",\"mirror\":" + (k.mirror ? "true" : "false");
    if (t == kPaintMark) {
      const std::string text = k.text;
      out = (k.markShape ? out : "\"strength\":" + Number(k.strength) + ",\"mirror\":" + (k.mirror ? "true" : "false")) + ",\"shape\":\"" + kMarkShapes[std::clamp(k.markShape, 0, 5)] + "\"";
      if (text.find_first_not_of(' ') != std::string::npos) out += ",\"text\":" + maptool::Quoted(text);
      return out + ",\"height\":" + far(k.height) + ",\"turn\":" + Number(k.turn) + ",\"color\":" + (k.army || k.color[0] < 0 ? "null" : Triple(k.color)) + ",\"color2\":" + (k.color2[0] < 0 ? "null" : Triple(k.color2)) +
             ",\"army\":" + (k.army ? "\"on\"" : "\"keep\"") + ",\"wear\":" + Number(k.wear_) + ",\"stripes\":" + Number(std::round(k.stripes)) + ",\"stencil\":" + (k.stencil ? "true" : "false") + (k.places ? std::string(",\"slope_up\":") + (k.slopeUp ? "true" : "false") : "");
    }
    const std::string sides = ",\"strength\":" + Number(k.strength) + ",\"mirror\":" + (k.mirror ? "true" : "false");
    const auto low = [by](float share) { return Number(std::clamp(share * by, 0.0f, 10.0f)); };  // (may be 0)
    if (t == kPaintContour) {
      std::string drawn;  // (how its path is laid: only when it is drawn)
      if (!k.places) drawn = std::string(k.snap == 1 ? ",\"snap\":45" : "") + (k.snap == 2 ? ",\"outline\":true,\"inset\":" + low(k.inside) : "") + ",\"ends\":\"" + kEnds[std::clamp(k.ends, 0, 3)] + "\"";
      return "\"gap\":" + far(k.size) + ",\"depth\":" + Number(k.depth) + ",\"edge\":" + Number(k.edge) + ",\"raise_left\":" + low(k.raiseLeft) + ",\"raise_right\":" + low(k.raiseRight) +
             ",\"repeat\":" + Number(std::clamp(std::round(k.ribs), 1.0f, 5.0f)) + (k.ribs > 1.5f ? ",\"spacing\":" + far(k.spacing) : "") + ",\"color\":" + (k.color[0] < 0 ? "null" : Triple(k.color)) + drawn + sides;
    }
    if (t == kPaintPlating)
      return "\"smallest\":" + far(k.smallest) + ",\"largest\":" + far(std::max(k.largest, k.smallest)) + ",\"gap\":" + low(k.size) + ",\"raise\":" + low(k.raise) + ",\"uneven\":" + Number(k.uneven) +
             ",\"seed\":" + Number(k.seed) + (k.style < 0 ? std::string() : std::string(",\"style\":\"") + (k.style ? "cybran" : "uef") + "\"") + sides;
    const bool brush = t == kPaintColour || t == kPaintFinish;
    if (t == kPaintFinish && (k.places ? k.heat : Heat())) return "\"size\":" + far(k.heatSize) + ",\"softness\":" + Number(k.heatSoft) + ",\"amount\":" + Number(k.heatAmount) + sides;
    if (t == kPaintFinish && (k.places ? k.wear : Wear())) return out + ",\"softness\":" + Number(k.softness) + ",\"amount\":" + Number(k.amount);
    if (brush) out += ",\"softness\":" + Number(k.field ? k.sharp : k.softness);
    if (!brush || k.field) out += ",\"depth\":" + Number(k.depth) + ",\"edge\":" + Number(k.edge);
    if (t == kPaintVent || (brush && k.field)) out += ",\"height\":" + far(k.height) + ",\"turn\":" + Number(k.turn);
    if (brush && k.field) out += ",\"plain\":" + Number(k.plain);
    if (t == kPaintFinish) return out + ",\"roughness\":" + Number(k.roughness) + ",\"metal\":" + Number(k.metal);
    const bool none = k.color[0] < 0 || (t == kPaintColour && k.army);
    out += std::string(",\"color\":") + (none ? "null" : Triple(k.color));
    if (t == kPaintColour) return out + ",\"army\":" + (k.army == 1 ? "\"on\"" : k.army ? "\"off\"" : "\"keep\"");
    if (t == kPaintBolts || t == kPaintVent) out += k.byCount ? ",\"count\":" + Number(std::round(k.count)) : ",\"count\":null,\"spacing\":" + far(k.spacing);
    if (t == kPaintLine) out += ",\"lines\":" + Number(std::round(k.lines)) + (k.lines > 1.5f ? ",\"spacing\":" + far(k.spacing) : "");
    if (t == kPaintVent) out += ",\"slats\":" + Number(std::round(k.slats));
    return out;
  }
  bool Field() const { return (paintTool == kPaintColour || paintTool == kPaintFinish) && inks[paintTool].field; }
  bool Shaped() const { return Field() || paintTool == kPaintPlating; }  // (drawn as an area: a box dragged, or clicked round)
  bool RoundPlate() const { return inks[paintTool].round && (paintTool == kPaintLine || paintTool == kPaintBolts || Field()); }
  // Where a new one goes, beside its values (a drawn one stays where it is).
  std::string PlaceValues() const {
    const Stroke& k = inks[paintTool];
    std::string out;
    if (RoundPlate()) out += ",\"inside\":" + Number(std::clamp(k.inside * PaintSize(), 0.0f, 100.0f));
    else if (paintTool == kPaintLine && k.corners) out += k.corners == 1 ? ",\"snap\":45" : ",\"snap\":90";
    if ((paintTool == kPaintLine || paintTool == kPaintContour) && lineSnap) {
      const char* snaps[] = {"all", "lines", "guide", "none"};
      out += std::string(",\"snap_to\":\"") + snaps[lineSnap] + "\"";
    }
    return out + (k.alike ? ",\"alike\":true" : "");
  }
  const char* PaintKind() const {
    const char* kinds[kPaintTools] = {"", "line", "bolts", "vent", "brush", "brush", "mark", "contour", "plating"};
    return Heat() ? "heat" : Wear() ? "wear" : Field() ? "fill" : kinds[paintTool];
  }

  // --- the metal finish: a metal's fine look on the whole unit, a part or a plate in one go (paint_finish) ---

  bool metalOn = false;  // of the Finish tool: this, in place of a brush or a field
  bool Metal() const { return paintTool == kPaintFinish && metalOn; }
  uint32_t metalId = 0;  // the one being changed (0: a new one)
  maptool::MetalFinish metal, metalSeen;
  float metalStrength = 1, metalStrengthSeen = 1;
  bool metalMirror = false, metalAlike = false;
  std::string metalPreset, metalUnit;  // the faction's; the unit they are for
  int metalTab = 0;
  std::string MetalValues() const {
    const maptool::MetalFinish& f = metal;
    std::string out = "\"preset\":" + maptool::Quoted(metalPreset);
    const std::pair<const char*, float> all[] = {{"blotches", f.blotches}, {"hue", f.hue}, {"grain", f.grain}, {"chips", f.chips}, {"width", f.width}, {"grime", f.grime}, {"scratches", f.scratches}, {"shine", f.shine}, {"relief", f.relief}, {"sharpen", f.sharpen}, {"scale", f.scale}, {"seed", static_cast<float>(f.seed)}, {"strength", metalStrength}};
    for (const auto& [name, v] : all) out += ",\"" + std::string(name) + "\":" + Number(v);
    return out + ",\"steel\":" + Triple(f.steel);
  }
  void NewMetal(const std::string& where) {
    EndDraw();
    Run("paint_finish", "{" + MetalValues() + where + "}", [this](const JsonValue& v) { metalId = static_cast<uint32_t>(v["id"].NumberOr(0)); });
  }
  void MetalPanel() {
    const std::string unit = commands->PaintOpen();
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(unit);
    const maptool::UnitStroke* s = unit == metalUnit ? now->Stroke(metalId) : nullptr;
    if (s && s->kind != "finish") s = nullptr;
    if (unit != metalUnit) {
      metalUnit = unit, metalStrength = 1, metal = {};
      const maptool::UnitKind* u = UnitOf(unit);
      metalPreset = u && maptool::FinishPreset(u->faction, &metal) ? u->faction : "uef";
      for (const maptool::UnitStroke& k : now->strokes)
        if (k.kind == "finish") s = &k;  // (the newest)
      metalSeen = {}, metalSeen.seed = 0;
    }
    metalId = s && !commands->Busy() ? s->id : metalId;
    if (!s && !commands->Busy()) metalId = 0;
    const struct {
      const char *preset, *name;
    } kinds[] = {{"uef", "UEF"}, {"cybran", "Cybran"}, {"aeon", "Aeon"}, {"seraphim", "Seraphim"}};
    if (s && (!(s->finish == metalSeen) || s->strength != metalStrengthSeen)) {  // (chosen, undone)
      metal = metalSeen = s->finish, metalStrength = metalStrengthSeen = s->strength;
      for (const auto& k : kinds)
        if (maptool::MetalFinish f; maptool::FinishPreset(k.preset, &f) && std::equal(f.cast, f.cast + 3, metal.cast)) metalPreset = k.preset;
    }
    int there = 0;
    for (const maptool::UnitStroke& k : now->strokes) {
      if (k.kind != "finish") continue;
      if (!there++) Heading("On this unit");
      const char* names[] = {"The whole unit", "A part", "Plates"};
      if (Row(("##metal" + std::to_string(k.id)).c_str(), names[std::clamp(k.finish.on, 0, 2)], "", s && s->id == k.id)) metalId = k.id, metalSeen.seed = 0;
    }
    if (there && Row("##metalnew", "A new one", "", !s) && s) metalId = 0, s = nullptr;
    if (!s) {
      Heading("Where");
      const char* wheres[] = {"Whole unit", "A part", "A plate"};
      Choice("##where", wheres, 3, &metal.on);
    }
    Heading("Metal");
    bool done = false;
    const char* names[4];
    int kind = -1;
    for (int i = 0; i < 4; ++i) {
      names[i] = kinds[i].name;
      if (metalPreset == kinds[i].preset) kind = i;
    }
    if (Choice("##preset", names, 4, &kind)) metalPreset = kinds[kind].preset, maptool::FinishPreset(metalPreset, &metal), done = true;
    Gap(10);
    if (!s && metal.on == 0) {
      if (Button("Lay it on the unit", {.primary = true, .width = -1})) NewMetal(",\"on\":\"unit\"");
      Gap(12);
    } else if (!s) {
      Hint(metal.on == 1 ? "Click on a part of the unit." : "Click on a flat plate of the unit.");
      Gap(10);
    }
    maptool::MetalFinish usual;
    maptool::FinishPreset(metalPreset, &usual);
    auto share = [&](const char* label, float maptool::MetalFinish::*v) { done = Slider(label, &(metal.*v), 0, 3, {.unit = "%", .as = 100, .plain = usual.*v}).done || done; };
    const char* tabs[] = {"Surface", "Wear"};
    Choice("##metaltab", tabs, 2, &metalTab);
    Gap(10);
    if (metalTab == 0) {
      share("Patches", &maptool::MetalFinish::blotches);
      share("Colour in them", &maptool::MetalFinish::hue);
      share("Brushed grain", &maptool::MetalFinish::grain);
      share("Depth of the grain", &maptool::MetalFinish::relief);
      share("Uneven shine", &maptool::MetalFinish::shine);
      share("Sharper own paint", &maptool::MetalFinish::sharpen);
      Tip("Makes the unit's own old paint crisper");
      done = Slider("Size of it all", &metal.scale, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}).done || done;
    } else {
      share("Worn edges", &maptool::MetalFinish::chips);
      share("Their width", &maptool::MetalFinish::width);
      share("Dirt", &maptool::MetalFinish::grime);
      share("Scratches", &maptool::MetalFinish::scratches);
      done = Colour("Bare metal", metal.steel, usual.steel).done || done;
    }
    done = Slider("Strength", &metalStrength, 0, 1, {.unit = "%", .as = 100, .plain = 1}).done || done;
    Gap(6);
    if (Button("Another pattern", {.width = -1})) metal.seed = metal.seed % 9999 + 1, done = true;
    if (s) {
      if (done) Run("paint_finish", "{\"id\":" + std::to_string(s->id) + "," + MetalValues() + "}");  // (a second on a big unit: not while a slider moves)
      Gap(8);
      if (Button("Remove it", {.width = -1})) Run("paint_remove", "{\"id\":" + std::to_string(s->id) + "}"), metalId = 0;
      return;
    }
    if (metal.on == 0) return;
    Gap(8);
    SwitchCard("Mirror", "The same on the unit's other side.", &metalMirror);
    if (metal.on == 1) return;
    Gap(8);
    SwitchCard("All plates like it", "The same on every flat plate of that shape.", &metalAlike);
  }
  // A click lays a new one on the part, or the plate, under the mouse.
  void MetalMouse(ImVec2 m, bool over, bool clicked) {
    const maptool::UnitStroke* s = commands->PaintOf(commands->PaintOpen())->Stroke(metalId);
    if (s || metal.on == 0 || (!over && !clicked)) return;
    if (!over) return Say("Click on the unit itself.");
    const std::string sides = std::string(",\"mirror\":") + (metalMirror ? "true" : "false") + (metal.on == 2 && metalAlike ? ",\"alike\":true" : "");
    if (clicked) return NewMetal(std::string(",\"on\":\"") + (metal.on == 1 ? "part" : "face") + "\",\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow() + sides);
    if (metal.on == 2) {
      JsonValue v;
      std::string why;
      const std::string values = "{\"kind\":\"fill\",\"inside\":0,\"metal\":1" + sides + "}";
      if (render::ReadJson(values, &v, &why)) DrawLines(commands->PaintPreview(v, {{m.x, m.y}}, Window().x, Window().y), IM_COL32(255, 255, 255, 220));
    }
    ImGui::GetBackgroundDrawList()->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
  }

  // --- panel seams and rivets on the whole unit, a part or a plate in one go (paint_seams) ---

  bool seamsOn = false;  // of the Finish tool, as metalOn
  bool Seams() const { return paintTool == kPaintFinish && seamsOn; }
  bool wearOn = false;  // of the Finish tool: a brush that makes the metal finish more or less worn
  bool Wear() const { return paintTool == kPaintFinish && wearOn; }
  bool heatOn = false;  // of the Finish tool: metal stained by heat, from a nozzle to where the stain ends
  bool Heat() const { return paintTool == kPaintFinish && heatOn; }
  bool HasFinish() const {
    for (const maptool::UnitStroke& k : commands->PaintOf(commands->PaintOpen())->strokes)
      if (k.kind == "finish") return true;
    return false;
  }
  uint32_t seamsId = 0;
  maptool::PanelSeams seams, seamsSeen;
  float seamsStrength = 1, seamsStrengthSeen = 1;
  bool seamsMirror = true, seamsAlike = false;
  std::string seamsPreset, seamsUnit;
  int seamsTab = 0;
  std::string SeamsValues() const {
    const maptool::PanelSeams& f = seams;
    std::string out = "\"preset\":" + maptool::Quoted(seamsPreset) + ",\"pattern\":" + maptool::Quoted(f.pattern) + ",\"rivets\":" + maptool::Quoted(f.rivets);
    const std::pair<const char*, float> all[] = {{"row", f.row}, {"length", f.length}, {"vary", f.vary}, {"skip", f.skip}, {"slant", f.slant}, {"turn", f.turn}, {"width", f.width}, {"dark", f.dark}, {"relief", f.relief}, {"rivet", f.rivet}, {"pitch", f.pitch}, {"inset", f.inset}, {"least", f.least}, {"scale", f.scale}, {"seed", f.seed}, {"strength", seamsStrength}};
    for (const auto& [name, v] : all) out += ",\"" + std::string(name) + "\":" + Number(v);
    return out;
  }
  void NewSeams(const std::string& where) {
    EndDraw();
    Run("paint_seams", "{" + SeamsValues() + where + "}", [this](const JsonValue& v) { seamsId = static_cast<uint32_t>(v["id"].NumberOr(0)); });
  }
  void SeamsPanel() {
    const std::string unit = commands->PaintOpen();
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(unit);
    const maptool::UnitStroke* s = unit == seamsUnit ? now->Stroke(seamsId) : nullptr;
    if (s && s->kind != "seams") s = nullptr;
    const struct {
      const char *preset, *name;
    } kinds[] = {{"uef", "UEF"}, {"cybran", "Cybran"}, {"aeon", "Aeon"}, {"seraphim", "Seraphim"}};
    if (unit != seamsUnit) {
      seamsUnit = unit, seamsStrength = 1, seams = {};
      const maptool::UnitKind* u = UnitOf(unit);
      seamsPreset = u && maptool::SeamsPreset(u->faction, &seams) ? u->faction : "uef";
      if (seamsPreset == "uef") maptool::SeamsPreset("uef", &seams);
      for (const maptool::UnitStroke& k : now->strokes)
        if (k.kind == "seams") s = &k;  // (the newest)
      seamsSeen = {}, seamsSeen.seed = 0;
    }
    seamsId = s && !commands->Busy() ? s->id : seamsId;
    if (!s && !commands->Busy()) seamsId = 0;
    if (s && (!(s->seams == seamsSeen) || s->strength != seamsStrengthSeen)) {  // (chosen, undone)
      seams = seamsSeen = s->seams, seamsStrength = seamsStrengthSeen = s->strength;
      for (const auto& k : kinds)
        if (maptool::PanelSeams f; maptool::SeamsPreset(k.preset, &f) && f.pattern == seams.pattern && f.rivets == seams.rivets && f.slant == seams.slant) seamsPreset = k.preset;
    }
    int there = 0;
    for (const maptool::UnitStroke& k : now->strokes) {
      if (k.kind != "seams") continue;
      if (!there++) Heading("On this unit");
      const char* names[] = {"The whole unit", "A part", "Plates"};
      if (Row(("##seams" + std::to_string(k.id)).c_str(), names[std::clamp(k.seams.on, 0, 2)], "", s && s->id == k.id)) seamsId = k.id, seamsSeen.seed = 0;
    }
    if (there && Row("##seamsnew", "A new one", "", !s) && s) seamsId = 0, s = nullptr;
    if (!s) {
      Heading("Where");
      const char* wheres[] = {"Whole unit", "A part", "A plate"};
      Choice("##seamswhere", wheres, 3, &seams.on);
    }
    Heading("Style");
    bool done = false;
    const char* names[4];
    int kind = -1;
    for (int i = 0; i < 4; ++i) {
      names[i] = kinds[i].name;
      if (seamsPreset == kinds[i].preset) kind = i;
    }
    if (Choice("##seamspreset", names, 4, &kind)) {
      const int on = seams.on;
      seamsPreset = kinds[kind].preset, maptool::SeamsPreset(seamsPreset, &seams), seams.on = on, done = true;
    }
    Gap(10);
    if (!s && seams.on == 0) {
      if (Button("Lay them on the unit", {.primary = true, .width = -1})) NewSeams(",\"on\":\"unit\",\"mirror\":" + std::string(seamsMirror ? "true" : "false"));
      Gap(12);
    } else if (!s) {
      Hint(seams.on == 1 ? "Click on a part of the unit." : "Click on a flat plate of the unit.");
      Gap(10);
    }
    maptool::PanelSeams usual;
    maptool::SeamsPreset(seamsPreset, &usual);
    auto words = [&](const char* id, const std::vector<std::pair<const char*, const char*>>& all, std::string* v) {
      std::vector<const char*> titles;
      int at = 0;
      for (size_t i = 0; i < all.size(); ++i) {
        titles.push_back(all[i].second);
        if (*v == all[i].first) at = static_cast<int>(i);
      }
      if (Choice(id, titles.data(), static_cast<int>(titles.size()), &at)) *v = all[static_cast<size_t>(at)].first, done = true;
      Gap(10);
    };
    auto times = [&](const char* label, float maptool::PanelSeams::*v, float low, float high, const char* tip = nullptr) {
      done = Slider(label, &(seams.*v), low, high, {.unit = "%", .as = 100, .bySquare = true, .plain = usual.*v}).done || done;
      if (tip) Tip(tip);
    };
    auto share = [&](const char* label, float maptool::PanelSeams::*v, const char* tip = nullptr) {
      done = Slider(label, &(seams.*v), 0, 1, {.unit = "%", .as = 100, .plain = usual.*v}).done || done;
      if (tip) Tip(tip);
    };
    auto degrees = [&](const char* label, float maptool::PanelSeams::*v, float most) { done = Slider(label, &(seams.*v), -most, most, {.unit = "\xC2\xB0", .plain = usual.*v}).done || done; };
    const char* tabs[] = {"Seams", "Rivets"};
    Choice("##seamstab", tabs, 2, &seamsTab);
    Gap(10);
    if (seamsTab == 0) {
      Heading("Pattern");
      words("##pattern", {{"bricks", "Bricks"}, {"grid", "Grid"}, {"rows", "Rows"}, {"edge", "Edge"}, {"none", "None"}}, &seams.pattern);
      Tip("Bricks: joints staggered. Edge: one line inside the plate's edge");
      if (seams.pattern != "none") {
        times(seams.pattern == "edge" ? "From the edge" : "Rows apart", &maptool::PanelSeams::row, 0.2f, 10);
        if (seams.pattern == "bricks" || seams.pattern == "grid") {
          times("Joints apart", &maptool::PanelSeams::length, 0.2f, 10);
          share("Joints left out", &maptool::PanelSeams::skip);
          degrees("Joints lean", &maptool::PanelSeams::slant, 60);
        }
        if (seams.pattern != "edge") {
          share("Uneven", &maptool::PanelSeams::vary);
          degrees("Turn", &maptool::PanelSeams::turn, 180);
        }
        times("Width", &maptool::PanelSeams::width, 0.2f, 10);
        done = Slider("Dark", &seams.dark, 0, 1.8f, {.unit = "%", .as = 100, .plain = usual.dark}).done || done;
        done = Slider("Depth", &seams.relief, 0, 3, {.unit = "%", .as = 100, .plain = usual.relief}).done || done;
        Tip("How deep they look to the light");
      }
    } else {
      Heading("Rivets");
      words("##rivets", {{"edge", "Edges"}, {"seams", "Seams"}, {"both", "Both"}, {"none", "None"}}, &seams.rivets);
      if (seams.rivets != "none") {
        times("Size", &maptool::PanelSeams::rivet, 0.2f, 10);
        times("Apart", &maptool::PanelSeams::pitch, 0.3f, 10);
        times("From the edge", &maptool::PanelSeams::inset, 0.2f, 10);
      }
      times("Smallest plate", &maptool::PanelSeams::least, 0.1f, 20, "Plates smaller than this get none");
    }
    done = Slider("Size of it all", &seams.scale, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}).done || done;
    done = Slider("Strength", &seamsStrength, 0, 1, {.unit = "%", .as = 100, .plain = 1}).done || done;
    Gap(6);
    if (Button("Lay them otherwise", {.width = -1})) seams.seed = std::fmod(seams.seed, 9999.0f) + 1, done = true;
    if (s) {
      if (done) Run("paint_seams", "{\"id\":" + std::to_string(s->id) + "," + SeamsValues() + "}");  // (a second on a big unit: when the slider is let go)
      Gap(8);
      if (Button("Remove them", {.width = -1})) Run("paint_remove", "{\"id\":" + std::to_string(s->id) + "}"), seamsId = 0;
      return;
    }
    Gap(8);
    SwitchCard("Mirror", "The same on the unit's other side.", &seamsMirror);
    if (seams.on != 2) return;
    Gap(8);
    SwitchCard("All plates like it", "The same on every flat plate of that shape.", &seamsAlike);
  }
  void SeamsMouse(ImVec2 m, bool over, bool clicked) {
    const maptool::UnitStroke* s = commands->PaintOf(commands->PaintOpen())->Stroke(seamsId);
    if (s || seams.on == 0 || (!over && !clicked)) return;
    if (!over) return Say("Click on the unit itself.");
    const std::string sides = std::string(",\"mirror\":") + (seamsMirror ? "true" : "false") + (seams.on == 2 && seamsAlike ? ",\"alike\":true" : "");
    if (clicked) return NewSeams(std::string(",\"on\":\"") + (seams.on == 1 ? "part" : "face") + "\",\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow() + sides);
    if (seams.on == 2) {
      JsonValue v;
      std::string why;
      if (render::ReadJson("{\"kind\":\"fill\",\"inside\":0,\"metal\":1" + sides + "}", &v, &why)) DrawLines(commands->PaintPreview(v, {{m.x, m.y}}, Window().x, Window().y), IM_COL32(255, 255, 255, 220));
    }
    ImGui::GetBackgroundDrawList()->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
  }

  // A stroke's values; whether one was changed, and let go of.
  Slid InkPanel(PaintTool t, Stroke& k) {
    Slid all;
    auto slid = [&all](const Slid& s) { all.changed = all.changed || s.changed, all.done = all.done || s.done; };
    auto size = [&](const char* label, float* share, float low, float high, float plain) {
      const float by = PaintSize() * 100;
      float shown = *share * by;
      const Slid s = Slider(label, &shown, low * by, high * by, {.unit = "cm", .digits = by * plain < 10 ? 1 : 0, .bySquare = true, .plain = plain * by});
      if (s.changed) *share = shown / by;
      slid(s);
    };
    const SliderLook percent{.unit = "%", .as = 100, .plain = 1};
    const bool brush = t == kPaintColour || t == kPaintFinish;
    if (brush && !k.places) {
      int shape = Heat() ? 5 : Wear() ? 4 : Seams() ? 3 : Metal() ? 2 : k.field;
      bool picked = false;
      if (t == kPaintFinish) {  // (six: in two rows)
        const char* first[] = {"Brush", "Field", "Metal"};
        const char* second[] = {"Seams", "Wear", "Heat"};
        int a = shape < 3 ? shape : -1, b = shape >= 3 ? shape - 3 : -1;
        if (Choice("##shape", first, 3, &a)) shape = a, picked = true;
        Tip("A field has sharp corners. Metal: patches, grain, worn edges and dirt in one go");
        Gap(6);
        if (Choice("##shape2", second, 3, &b)) shape = 3 + b, picked = true;
        Tip("Seams: panel seams and rivets in one go. Wear: more or less of the metal's wear by hand. Heat: metal stained by heat behind a nozzle");
      } else {
        const char* shapes[] = {"Brush", "Field"};
        picked = Choice("##shape", shapes, 2, &shape);
        Tip("A field has sharp corners");
      }
      if (picked) {
        EndDraw();
        if (t == kPaintFinish) metalOn = shape == 2, seamsOn = shape == 3, wearOn = shape == 4, heatOn = shape == 5;
        if (shape < 2) k.field = shape;
        if (shape >= 4) k.field = 0;
        if (shape == 4) k.softness = k.softness == 0.3f ? 0.6f : k.softness;  // (the wear brush's own edge)
        else if (k.softness == 0.6f) k.softness = 0.3f;
      }
      if (Metal()) return MetalPanel(), all;
      if (Seams()) return SeamsPanel(), all;
      if (Wear() && !HasFinish()) {
        Gap(4);
        Hint("The wear brush changes the metal finish's chips, scratches and dirt. Lay a finish first with Metal.");
        Gap(8);
        if (Button("Metal", {.primary = true, .width = -1})) metalOn = true, wearOn = false;
        return all;
      }
      Gap(8);
    }
    if (t == kPaintFinish && (k.places ? k.wear : Wear())) {  // the wear brush
      const Slid amount = Slider("Wear", &k.amount, -1, 1, {.unit = "%", .as = 100, .plain = 0.5f});
      Tip("Below 0 it cleans the metal, above 0 it wears it more");
      slid(amount);
      size("Size", &k.size, 0.003f, 0.4f, 0.05f);
      slid(Slider("Soft edge", &k.softness, 0, 1, {.unit = "%", .as = 100, .plain = 0.6f}));
      slid(Slider("Strength", &k.strength, 0, 1, percent));
      Gap(6);
      if (SwitchCard("Mirror", "The same on the unit's other side.", &k.mirror)) slid({true, true});
      return all;
    }
    if (t == kPaintFinish && (k.places ? k.heat : Heat())) {  // a heat stain: soot at the nozzle, then blue, purple, straw, fading out
      slid(Slider("How hot", &k.heatAmount, 0, 1, {.unit = "%", .as = 100, .plain = 0.6f}));
      size("Width", &k.heatSize, 0.005f, 0.4f, 0.06f);
      slid(Slider("Soft edge", &k.heatSoft, 0, 1, {.unit = "%", .as = 100, .plain = 0.7f}));
      slid(Slider("Strength", &k.strength, 0, 1, percent));
      Gap(6);
      if (SwitchCard("Mirror", "The same on the unit's other side.", &k.mirror)) slid({true, true});
      return all;
    }
    if (t == kPaintMark) {  // a marking: letters, stripes, chevrons, a band, an arrow or a ring
      const char* first[] = {"Text", "Stripes", "Chevrons"};
      const char* second[] = {"Band", "Arrow", "Ring"};
      int a = k.markShape < 3 ? k.markShape : -1, b = k.markShape >= 3 ? k.markShape - 3 : -1;
      const int shapeWas = k.markShape;
      if (Choice("##markshape1", first, 3, &a)) k.markShape = a, slid({true, true});
      Gap(6);
      if (Choice("##markshape2", second, 3, &b)) k.markShape = 3 + b, slid({true, true});
      if (k.markShape != shapeWas && !k.places) k.markHigh[shapeWas] = k.height, k.height = k.markHigh[k.markShape];  // (a drawn one keeps its height)
      Gap(10);
      if (k.markShape == 0) {
        if (Search("##marktext", k.text, sizeof(k.text), "Letters, like UEF 401", false)) {
          std::string kept;
          for (const char* c = k.text; *c; ++c) {
            const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
            if ((u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == ' ' || u == '-' || u == '.' || u == '/') kept += u;
          }
          std::snprintf(k.text, sizeof(k.text), "%s", kept.c_str());
          if (kept.find_first_not_of(' ') != std::string::npos) slid({true, true});
        }
        Tip("A to Z, 0 to 9, space and - . /");
        Gap(8);
        size("Letters' height", &k.height, 0.005f, 0.3f, 0.04f);
        Gap(4);
        if (SwitchCard("Stencil", "A gap through the letters' middle, as stencilled paint has.", &k.stencil)) slid({true, true});
        Gap(8);
      } else {
        size("Wide", &k.size, 0.01f, 1, 0.2f);
        size("High", &k.height, 0.005f, 0.5f, 0.06f);
        if (k.markShape == 1 || k.markShape == 2) slid(Slider(k.markShape == 1 ? "Stripes" : "Chevrons", &k.stripes, 1, 20, {.plain = 5}));
      }
      slid(Slider("Turn", &k.turn, -180, 180, {.unit = "\xC2\xB0", .plain = 0}));
      Tip("On a sloping plate its tops point up the slope, on a level one at the unit's nose");
      if (k.places && !k.slopeUp) {  // (one made before the rule)
        Gap(4);
        if (SwitchCard("Upright on a slope", "Its tops point up a sloping plate, not at the nose.", &k.slopeUp)) slid({true, true});
      }
      Heading("Colour");
      const char* ways[] = {"A colour", "Army's"};
      int way = k.army == 1 ? 1 : 0;
      if (Choice("##markarmy", ways, 2, &way)) k.army = way, slid({true, true});
      Gap(8);
      const float pale[3] = {0.85f, 0.83f, 0.76f}, dark[3] = {0.08f, 0.08f, 0.09f};
      if (!k.army) slid(Colour("Colour", k.color, pale));
      if (k.markShape == 1 || k.markShape == 2 || k.markShape == 5) {
        slid(Colour(k.markShape == 5 ? "Its middle" : "Second colour", k.color2, dark, "None"));
        Tip("None: the unit's own paint shows between them");
      }
      slid(Slider("Worn", &k.wear_, 0, 1, {.unit = "%", .as = 100, .plain = 0.35f}));
      slid(Slider("Strength", &k.strength, 0, 1, percent));
      Gap(6);
      if (SwitchCard("Mirror", "The same on the unit's other side. Letters read the right way there too.", &k.mirror)) slid({true, true});
      return all;
    }
    if (t == kPaintContour) {  // an armour contour: a joint along a bent line, the plate raised on either side
      if (!k.places) {  // (how its path is laid: when it is drawn)
        const char* snaps[] = {"Free", "45\xC2\xB0", "Along the edge"};
        if (Choice("##csnap", snaps, 3, &k.snap)) EndDraw();
        Tip("Along the edge: from your first click to your last along the plate's outline, the way your middle clicks go");
        Gap(8);
        if (k.snap == 2) size("From the edge", &k.inside, 0, 0.1f, 0.016f);
        Heading("Its ends");
        const char* ends[] = {"Stop", "Run on", "First", "Last"};
        if (Choice("##cends", ends, 4, &k.ends)) EndDraw();
        Tip(k.snap == 2 ? "Run on: all round the plate" : "Run on: on to the plate's edge. First or Last: only that end runs on");
      } else {  // (a drawn one: run anew from its own first and last place)
        Heading("Its ends");
        const char* ends[] = {"Stop", "Run on", "First", "Last"};
        if (Choice("##cends", ends, 4, &k.ends) && paintChosen && !commands->Busy()) Run("paint_set", "{\"id\":" + std::to_string(paintChosen) + ",\"ends\":\"" + kEnds[std::clamp(k.ends, 0, 3)] + "\"}");
        Tip("Run on: on to the plate's edge. First or Last: only that end runs on. One drawn along the edge keeps its way");
      }
      Heading("The joint");
      size("Gap", &k.size, 0.0008f, 0.03f, 0.004f);
      slid(Slider("Depth", &k.depth, 0, 3, percent));
      slid(Slider("Pale edge", &k.edge, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
      size("Raise left", &k.raiseLeft, 0, 0.02f, 0.003f);
      size("Raise right", &k.raiseRight, 0, 0.02f, 0.003f);
      Tip("Left and right seen from outside, the way you clicked. 0 on one side: a step, not a groove");
      slid(Slider("Side by side", &k.ribs, 1, 5, {.plain = 1}));
      Tip("More than one: joints side by side along the path, like ribs");
      if (k.ribs > 1.5f) size("Apart", &k.spacing, 0.003f, 0.1f, 0.048f);
      slid(Slider("Strength", &k.strength, 0, 1, percent));
      const float dark[3] = {0.07f, 0.07f, 0.07f};
      slid(Colour("Joint's colour", k.color, dark));
      Gap(6);
      if (SwitchCard("Mirror", "The same on the unit's other side.", &k.mirror)) slid({true, true});
      return all;
    }
    if (t == kPaintPlating) {  // small raised plates on a dark bed, along the area's long way
      const char* styles[] = {"UEF", "Cybran"};
      const std::string& unit = commands->PaintOpen();
      int style = k.style >= 0 ? k.style : unit.size() > 1 && (unit[1] == 'e' || unit[1] == 'E') ? 0 : 1;  // (by the unit's faction, as the renderer's)
      if (Choice("##pstyle", styles, 2, &style)) k.style = style, slid({true, true});
      Tip("UEF: rectangles in rows with rivet lines. Cybran: chamfered corners, some L-shaped and stepped plates");
      Gap(8);
      size("Smallest", &k.smallest, 0.002f, 0.2f, 0.012f);
      size("Largest", &k.largest, 0.003f, 0.4f, 0.035f);
      if (k.largest < k.smallest) k.largest = k.smallest;
      size("Gap", &k.size, 0, 0.02f, 0.002f);
      size("Raise", &k.raise, 0, 0.02f, 0.002f);
      slid(Slider("Uneven", &k.uneven, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
      slid(Slider("Strength", &k.strength, 0, 1, percent));
      Gap(6);
      if (Button("Lay them otherwise", {.width = -1})) k.seed = std::fmod(k.seed, 9999.0f) + 1, slid({true, true});
      Gap(6);
      if (SwitchCard("Mirror", "The same on the unit's other side.", &k.mirror)) slid({true, true});
      return all;
    }
    if (!k.places && (t == kPaintLine || t == kPaintBolts || (brush && k.field))) {
      const char* ways[] = {"As you draw it", brush ? "The whole plate" : "Round a plate"};
      if (Choice("##round", ways, 2, &k.round)) EndDraw();
      Tip("One click on a flat plate of the unit does all of it");
      Gap(8);
      if (k.round) size("From its edge", &k.inside, 0, 0.06f, 0.008f);
      else if (t == kPaintLine) {
        const char* corners[] = {"Free", "45\xC2\xB0", "90\xC2\xB0"};
        if (Choice("##corners", corners, 3, &k.corners)) EndDraw();
        Tip("How its corners turn");
        Gap(8);
      }
    }
    if (t == kPaintColour) {
      const char* ways[] = {"A colour", "Army's", "Not army's"};
      if (Choice("##army", ways, 3, &k.army)) {
        if (!k.army && k.color[0] < 0) std::copy(inks[kPaintColour].color, inks[kPaintColour].color + 3, k.color);
        slid({true, true});
      }
      Gap(8);
    }
    if (t == kPaintFinish) {
      const struct {
        const char* name;
        float roughness, metal;
      } ways[] = {{"Bare metal", 0.35f, 1}, {"Gloss", 0.15f, 0}, {"Matt", 0.85f, 0}};
      const char* names[] = {ways[0].name, ways[1].name, ways[2].name};
      int way = -1;
      for (int i = 0; i < 3; ++i)
        if (std::fabs(k.roughness - ways[i].roughness) < 0.005f && std::fabs(k.metal - ways[i].metal) < 0.005f) way = i;
      if (Choice("##finish", names, 3, &way)) k.roughness = ways[way].roughness, k.metal = ways[way].metal, slid({true, true});
      Gap(8);
      slid(Slider("Rough", &k.roughness, 0, 1, {.unit = "%", .as = 100, .plain = 0.35f}));
      slid(Slider("Metal", &k.metal, 0, 1, percent));
    }
    if (t == kPaintLine) {
      size("Width", &k.size, 0.0008f, 0.03f, 0.005f);
      slid(Slider("Side by side", &k.lines, 1, 5, {.plain = 1}));
      if (k.lines > 1.5f) size("Apart", &k.spacing, 0.002f, 0.06f, 0.012f);
    }
    if (t == kPaintBolts) size("Size", &k.size, 0.002f, 0.05f, 0.01f);
    if (t == kPaintVent || (brush && k.field && k.places == 1)) {
      const float was = k.size;
      size("Wide", &k.size, 0.01f, 0.4f, 0.07f);
      if (t == kPaintVent) k.spacing = std::min(k.spacing * k.size / was, 0.8f);  // (a row keeps its gaps)
      size("High", &k.height, 0.01f, 0.4f, 0.045f);
    }
    if (t == kPaintVent) slid(Slider("Slats", &k.slats, 1, 20, {.plain = 5}));
    if (t == kPaintVent || (brush && k.field && !k.round && k.places < 3)) slid(Slider("Turn", &k.turn, -90, 90, {.unit = "degrees", .plain = 0}));
    if ((t == kPaintBolts || t == kPaintVent) && k.places != 1) {
      if (t == kPaintVent) Heading("In a row");
      else Gap(4);
      const char* ways[] = {"How far apart", "How many"};
      if (Choice("##row", ways, 2, &k.byCount)) slid({true, true});
      Gap(8);
      if (k.byCount) slid(Slider("Count", &k.count, 2, 40, {.plain = 4}));
      else size("Apart", &k.spacing, t == kPaintVent ? 0.01f : 0.005f, t == kPaintVent ? 0.8f : 0.3f, t == kPaintVent ? 0.105f : 0.03f);
      if (t == kPaintVent) Gap(8);
    }
    if (brush && !k.field) size("Size", &k.size, 0.003f, 0.4f, 0.05f);
    if (brush) slid(Slider("Soft edge", k.field ? &k.sharp : &k.softness, 0, 1, {.unit = "%", .as = 100, .plain = k.field ? 0 : 0.3f}));
    if (brush && k.field) {
      slid(Slider("Depth", &k.depth, -3, 3, {.unit = "%", .as = 100, .plain = 0}));
      Tip("0: only paint. Above 0 it is sunk in, below 0 it is a raised plate");
      slid(Slider("Flatten what is under it", &k.plain, 0, 1, {.unit = "%", .as = 100, .plain = 0}));
      Tip("The plate's old lines and bolts go");
      if (k.depth != 0) slid(Slider("Pale edge", &k.edge, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
    } else if (!brush) {
      slid(Slider("Depth", &k.depth, -3, 3, percent));
      Tip(t == kPaintLine ? "Below 0 the line stands out, like a weld" : t == kPaintBolts ? "Below 0 they are holes" : "Below 0 it stands out");
      slid(Slider("Pale edge", &k.edge, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
    }
    slid(Slider("Strength", &k.strength, 0, 1, percent));
    if (t != kPaintFinish && !(t == kPaintColour && k.army)) {
      const float grey[3] = {0.35f, 0.36f, 0.38f};
      slid(Colour("Colour", k.color, grey));
      if (!brush && k.color[0] >= 0 && Button("The unit's own again", {.width = -1})) k.color[0] = k.color[1] = k.color[2] = -1, slid({true, true});
    }
    Gap(6);
    if (SwitchCard("Mirror", "The same on the unit's other side.", &k.mirror)) slid({true, true});
    if (!k.places) {
      Gap(8);
      if (SwitchCard("All plates like it", "The same on every flat plate of that shape.", &k.alike)) EndDraw();
    }
    return all;
  }

  void TexturesPanel() {
    const struct {
      const char* name;
      const char* icon;
      const char* hint;
    } tools[kPaintTools] = {{"Change", icon::kChoose, "Click on something you drew to change it."},
                            {"Panel line", icon::kPanelLine, "Click along a plate, or drag. A double click ends the line."},
                            {"Bolts", icon::kBolts, "Click along a plate, or drag. A double click ends the row."},
                            {"Vent", icon::kVent, "Click where it should sit, or drag for a row."},
                            {"Colour", icon::kDrop, "Drag over the unit to paint it."},
                            {"Finish", icon::kFinish, "Drag to make it bare metal, glossy or matt."},
                            {"Marking", icon::kMark, "Click where it should sit, or drag for a row of them."},
                            {"Contour", icon::kContour, "Click along a plate; a double click ends it. Drag for a straight one."},
                            {"Plating", icon::kPlating, "Drag a box, or click round a shape."}};
    Title(tools[paintTool].name, Metal() ? "A metal's fine look in one go. Your colours stay." : Seams() ? "Hair-thin seams and rivets on its flat plates. None runs across a line you drew." : Heat() ? "Drag from the nozzle to where the stain ends, or click along its way; a double click ends it." : Generates() ? "Lines by a faction's own rules, to build on." : RoundPlate() ? "Click on a flat plate of the unit." : Field() ? "Drag a rectangle, or click round a shape." : tools[paintTool].hint);
    Heading("Detail");
    const float each = (Room() - S(16)) / 3;
    for (int i = 0; i < kPaintTools; ++i) {
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (ShapeButton(tools[i].name, tools[i].icon, paintTool == i, each) && paintTool != i) nextTool = i;
    }
    if (paintTool != kPaintChoose) {
      Heading(tools[paintTool].name);
      if (paintTool == kPaintContour) {
        const char* ways[] = {"By hand", "Generate"};
        int way = genOn ? 1 : 0;
        if (Choice("##genway", ways, 2, &way)) EndDraw(), ForgetSet(), genOn = way == 1;
        Tip("Generate: a faction's kind of lines made on the plates you choose, to build on by hand");
        Gap(8);
        if (genOn) return GeneratePanel();
      }
      if (InkPanel(paintTool, inks[paintTool]).changed && draw.on && draw.sent) draw.dirty = true;  // (the line being drawn takes them)
      if (paintTool == kPaintLine || paintTool == kPaintContour) LinesPanel(true);
      return;
    }
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(commands->PaintOpen());
    const maptool::UnitStroke* s = now->Stroke(paintChosen);
    if (!s) {
      Gap(14);
      return Hint(now->strokes.empty() ? "Nothing is drawn on this unit yet." : "Nothing is chosen.");
    }
    if (s->Over()) {  // a finish or seams laid by values: changed in their own panel
      const bool seamsOf = s->kind == "seams";
      nextTool = kPaintFinish, metalOn = !seamsOf, seamsOn = seamsOf, wearOn = heatOn = false;
      if (seamsOf) seamsUnit = commands->PaintOpen(), seamsId = s->id, seamsSeen.seed = 0;
      else metalUnit = commands->PaintOpen(), metalId = s->id, metalSeen.seed = 0;
      return;
    }
    const PaintTool kind = ToolOf(*s);
    Heading(tools[kind].name);
    ImGui::PushID(static_cast<int>(s->id));
    if (!dragging && !commands->Busy()) paintEdit = InkOf(*s);  // (after an undo too)
    const std::string id = "\"id\":" + std::to_string(s->id);
    const Slid slid = InkPanel(kind, paintEdit);
    Send("paint_set", id + "," + InkValues(kind, paintEdit), slid);
    if (now->layers.size() > 1) {
      Heading("On the layer");
      for (size_t i = now->layers.size(); i-- > 0;) {
        const maptool::PaintLayer& l = now->layers[i];
        if (Row(("##to" + std::to_string(l.id)).c_str(), l.name, "", l.id == s->layer) && l.id != s->layer) Run("paint_set", "{" + id + ",\"layer\":" + std::to_string(l.id) + "}");
      }
    }
    if (s->Lined()) {
      Gap(10);
      if (Button(joinPick ? "Click the line to join it to" : "Join with another line", {.width = -1})) joinPick = !joinPick;
      Tip("Makes the two lines one. Click here again to leave it");
      Gap(6);
      Hint("Drag its dots to move its places. Right-click a dot to put one more after it, take it away, or split the line there.");
      if (s->set) {
        Gap(8);
        if (Button("Change the whole set", {.width = -1})) nextTool = kPaintContour, genOn = true, ForgetSet(), genSet = s->set;
        Tip("This line was generated. Changed by hand it leaves its set and stays as it is");
      }
      LinesPanel(false);
    }
    Gap(10);
    if (Button("Remove", {.width = -1})) RemoveStroke();
    Tip("Delete");
    ImGui::PopID();
  }
  // The guide, the snap, the import (Panel line, Contour, and a chosen line).
  void LinesPanel(bool drawing) {
    Heading("Armour lines");
    bool on = linesGuide;
    if (SwitchCard("Guide", "The original's own lines, in green over the unit.", &on)) Guide(on);
    if (linesGuide) {
      Gap(6);
      if (Row("##guidemore", "Its values", guideMore ? "Hide" : "Show", false)) guideMore = !guideMore;
      if (guideMore) {
        Slid all;
        for (const Slid& d : {Slider("Contrast", &guideContrast, 0.01f, 0.3f, {.unit = "%", .as = 100, .plain = 0.05f}), Slider("Line width", &guideWidth, 1, 8, {.unit = "px", .digits = 0, .plain = 2}),
                              Slider("Shortest", &guideLeast, 2, 40, {.unit = "px", .digits = 0, .plain = 8})})
          all.done = all.done || d.done;
        Tip("Lines shorter than this are left out");
        if (all.done) guideTuned = true, Guide(true);
      }
    }
    if (drawing) {
      Gap(8);
      const char* snaps[] = {"Snap: all", "Lines", "Guide", "None"};
      Choice("##snap", snaps, 4, &lineSnap);
      Tip("Where a line snaps as it is drawn: its ends onto another line's end or side, the rest onto the guide. Lines: only onto other lines. Guide: only onto the guide");
    }
    Gap(8);
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(commands->PaintOpen());
    const bool again = std::any_of(now->strokes.begin(), now->strokes.end(), [](const maptool::UnitStroke& k) { return k.origin == "import"; });
    if (Button(again ? "Import the lines again" : "Import the lines", {.width = -1}) && !commands->Busy()) {
      Run("lines_import", std::string("{\"from\":\"") + (linesGuide ? "shown" : "original") + "\"" + (again ? ",\"replace\":true}" : "}"), [this](const JsonValue& v) {
        paintLayer = static_cast<uint32_t>(v["layer"].NumberOr(paintLayer));
        Say(std::to_string(static_cast<int>(v["strokes"].NumberOr(0))) + " lines, on the layer Lines");
      });
    }
    Tip(again ? "Makes the layer Lines anew from the guide: what was imported before goes" : "The guide's lines as contours on a layer of their own, Lines");
    if (!unitOurs) WipePanel(*now);
  }
  static std::string PlacesText(const std::vector<Vec3>& places) {
    std::string out = "\"places\":[";
    for (size_t i = 0; i < places.size(); ++i) out += (i ? ",[" : "[") + Number(places[i].x) + "," + Number(places[i].y) + "," + Number(places[i].z) + "]";
    return out + "]";
  }
  // A new set with the panel's values, or (`set`) that one on these plates.
  void Generate(const std::string& where, uint32_t set = 0) {
    std::string values = set ? "\"set\":" + std::to_string(set) : "\"faction\":" + maptool::Quoted(gen.faction) + ",\"pattern\":" + maptool::Quoted(gen.pattern) + ",\"density\":" + Number(gen.density) + ",\"angle\":" + Number(gen.angle) +
                                                                    ",\"cut\":" + Number(gen.cut) + ",\"corners\":" + Number(gen.corners) + ",\"border\":" + std::to_string(gen.border) + ",\"bands\":" + std::to_string(gen.bands) +
                                                                    ",\"open\":" + Number(gen.open) + ",\"slots\":" + std::to_string(gen.slots) + ",\"grilles\":" + std::to_string(gen.grilles) +
                                                                    ",\"inset\":" + Number(gen.inset) + ",\"bend\":" + Number(genBend) + ",\"mirror\":" + (genMirror ? "true" : "false") +
                                                                    (genSized ? ",\"gap\":" + Number(gen.gap) + ",\"raise\":" + Number(gen.raise) : "");
    Run("lines_generate", "{" + values + "," + where + "}", [this](const JsonValue& v) {
      genSet = static_cast<uint32_t>(v["set"].NumberOr(0));
      const int lines = static_cast<int>(v["lines"].NumberOr(0)), plates = static_cast<int>(v["plates"].NumberOr(0)), small = static_cast<int>(v["too_small"].NumberOr(0));
      const bool cells = genWhere == kGenCell;
      Say(std::to_string(lines) + (lines == 1 ? " line " : " lines ") + (cells ? "in " : "on ") + std::to_string(plates) + (cells ? " cell" : " plate") + (plates == 1 ? "" : "s") + (small ? "; " + std::to_string(small) + " too small for any" : ""));
    });
  }
  void GeneratePanel() {
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(commands->PaintOpen());
    const auto at = std::find_if(now->sets.begin(), now->sets.end(), [this](const maptool::LineSet& k) { return k.id == genSet; });
    const maptool::LineSet* set = at == now->sets.end() ? nullptr : &*at;
    if (!set && !commands->Busy()) genSet = 0;  // (undone)
    if (set && !dragging && !commands->Busy() && !ImGui::IsAnyItemActive()) gen = set->rule, genBend = set->bend, genLeast = set->least, genMirror = set->mirror, genSized = true;
    if (const std::string open = commands->PaintOpen(); genFor != open) {
      genFor = open;
      const char of = open.size() > 1 ? static_cast<char>(std::tolower(static_cast<unsigned char>(open[1]))) : ' ';
      if (!set) GenFaction(of == 'e' ? "uef" : of == 'a' ? "aeon" : of == 's' && std::tolower(static_cast<unsigned char>(open[0])) == 'x' ? "seraphim" : "cybran");  // (UEL0201: the UEF's)
    }
    const std::string id = "\"set\":" + std::to_string(genSet);
    if (set) genWhere = set->whole ? kGenWhole : set->cell ? kGenCell : set->section.empty() ? kGenPlates : kGenSection;
    const char* places[] = {"Plates", "Cells", "Section", "Whole unit"};
    if (Choice("##genwhere", places, 4, &genWhere)) ForgetSet(), set = nullptr;  // (another way: a new set)
    Tip("Cells: the closed parts between the lines that are there. Section: corners you click yourself");
    Gap(6);
    if (genWhere == kGenPlates) Hint("Click a plate. Shift and a click: one more plate with the same values.");
    else if (genWhere == kGenCell) Hint("Click between the lines that are there: only that closed part gets lines. Shift and a click: one more.");
    else if (genWhere == kGenSection) Hint("Click three corners or more on one plate; a double click ends it.");
    // (a chosen set takes each change as it is dragged; one of the whole unit, 0.15 to 0.5 s each time, when the slider rests; a very large one, 1 s, when it is let go)
    const auto lines = std::count_if(now->strokes.begin(), now->strokes.end(), [this](const maptool::UnitStroke& k) { return genSet && k.set == genSet; });
    auto take = [&](const char* name, const std::string& value, Slid d) {
      if (!set) return;
      Send("lines_generate", id + ",\"" + name + "\":" + value, d, !set->whole ? 0 : lines > 500 ? 1e9 : 0.15);
    };
    // (by reference: the value is read after its slider has moved it, whichever argument the compiler takes first)
    auto slide = [&](const char* name, const float& value, Slid d) { take(name, Number(value), d); };
    if (genWhere == kGenWhole) {
      const Slid d = Slider("Smallest plate", &genLeast, 0.005f, 0.2f, {.unit = "%", .as = 100, .digits = 1, .bySquare = true, .plain = GenLeast()});
      Tip("Narrower plates get none. As a share of the unit's size");
      slide("least", genLeast, d);
    }
    if (!set && genWhere == kGenWhole) {
      Gap(6);
      if (Button("Generate on the whole unit", {.width = -1}) && !commands->Busy()) Generate("\"whole\":true,\"least\":" + Number(genLeast));
    }
    Heading("The lines");
    const char *factions[] = {"Cybran", "UEF", "Aeon", "Seraphim"}, *ids[] = {"cybran", "uef", "aeon", "seraphim"};
    if (int faction = GenUef() ? 1 : GenAeon() ? 2 : GenSera() ? 3 : 0; Choice("##genfaction", factions, 4, &faction)) GenFaction(ids[faction]), take("faction", maptool::Quoted(gen.faction), {true, true});
    Tip("Whose kind of lines. It starts with the unit's own");
    Gap(8);
    const bool uef = GenUef(), aeon = GenAeon(), sera = GenSera(), cybran = !uef && !aeon && !sera;
    struct Pattern {
      const char *id, *name;
    };
    static constexpr Pattern cybrans[] = {{"full", "All"}, {"traces", "Traces"}, {"cuts", "Cuts"}, {"border", "Border"}, {"web", "Web"}},
                             uefs[] = {{"full", "All"}, {"panels", "Panels"}, {"ribs", "Ribs"}, {"border", "Border"}},
                             aeons[] = {{"full", "All"}, {"flow", "Flow"}, {"brackets", "Brackets"}, {"sweeps", "Sweeps"}, {"circuit", "Circuit"}, {"border", "Border"}},
                             seras[] = {{"full", "All"}, {"rings", "Rings"}, {"ovals", "Ovals"}, {"veins", "Veins"}, {"border", "Border"}};
    const Pattern* patterns = uef ? uefs : aeon ? aeons : sera ? seras : cybrans;
    const int count = uef ? 4 : aeon ? 6 : 5;
    const char* names[6] = {};
    int pattern = 0;
    for (int i = 0; i < count; ++i) {
      names[i] = patterns[i].name;
      if (gen.pattern == patterns[i].id) pattern = i;
    }
    if (Choice(uef ? "##genpatternuef" : aeon ? "##genpatternaeon" : sera ? "##genpatternsera" : "##genpattern", names, count, &pattern)) gen.pattern = patterns[pattern].id, take("pattern", maptool::Quoted(gen.pattern), {true, true});
    Tip(uef    ? "Panels: nothing in them. Ribs: more of them ribbed. Border: only the line inside the plate's edge"
        : aeon ? "Flow: only the long lines along the sides. Sweeps: long curves. Circuit: a close maze, for dark floors. Border: only the line inside the plate's edge"
        : sera ? "Rings: one inside the other. Ovals: pointed ones. Veins: only the lines that step and fork. Border: only the line inside the plate's edge"
               : "Traces run along the plate, cuts stand across it. Border: only the line inside its edge. Web: cells of five and six sides");
    Gap(6);
    auto whole = [&](const char* label, const char* name, int* value, int high, int plain) {
      float shown = static_cast<float>(*value);
      const Slid d = Slider(label, &shown, 0, static_cast<float>(high), {.digits = 0, .plain = static_cast<float>(plain)});
      if (d.changed) *value = static_cast<int>(std::lround(shown));
      take(name, std::to_string(*value), d);
    };
    slide("density", gen.density, Slider("How many", &gen.density, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
    if (cybran ? gen.pattern == "full" || gen.pattern == "traces" : sera ? gen.pattern == "full" || gen.pattern == "veins" : gen.pattern != "border") slide("angle", gen.angle, Slider("Steps at", &gen.angle, 10, 80, {.unit = "degrees", .digits = 0, .plain = GenAngle()})), Tip("The angle a line steps sideways at");
    if (cybran && (gen.pattern == "full" || gen.pattern == "cuts")) slide("cut", gen.cut, Slider("Cuts at", &gen.cut, 20, 90, {.unit = "degrees", .digits = 0, .plain = 60}));
    whole("Border lines", "border", &gen.border, 2, 1);
    if (gen.border) slide("corners", gen.corners, Slider("Cut corners", &gen.corners, 0, 2, {.unit = "%", .as = 100, .plain = 1})), Tip("How much of the border's sharp corners is cut off");
    if (gen.border) slide("open", gen.open, Slider("Borders left open", &gen.open, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f})), Tip(aeon ? "How often a border is missing or open on a side. From the middle on no plate has one, as on most Aeon hulls. 0: every plate" : "How often a border is missing, open on a side or keeps its corners. 0: every plate alike");
    if (uef && gen.pattern == "full") {
      whole("Ribbed panels", "slots", &gen.slots, 4, 1);
      Tip("How many of a plate's panels get ribs");
      whole("Broad slots", "bands", &gen.bands, 6, 1);
      Tip("Panels with a few broad slots, at most so many on a plate");
      whole("Vents", "grilles", &gen.grilles, 4, 1);
      Tip("Framed ones, at most so many on a plate");
    } else if (aeon && gen.pattern == "full") {
      whole("Short marks", "slots", &gen.slots, 4, 1);
      Tip("Groups of two to four, at most so many on a plate");
    } else if (sera && (gen.pattern == "full" || gen.pattern == "veins")) {
      whole("Small rings", "slots", &gen.slots, 4, 1);
      Tip("How many of the lines end in one");
    } else if (cybran && gen.pattern == "full") {
      whole("Broad bands", "bands", &gen.bands, 6, 1);
      whole("Slot rows", "slots", &gen.slots, 4, 1);
      Tip("Rows of short bars, at most so many on a plate");
      whole("Grilles", "grilles", &gen.grilles, 4, 1);
      Tip("At most so many on a plate, on large ones only");
    }
    if (Row("##genmore", "More values", genMore ? "Hide" : "Show", false)) genMore = !genMore;
    if (genMore) {
      const float size = PaintSize();
      if (!set && !genSized) gen.gap = GenGap(), gen.raise = GenRaise();
      const SliderLook cm{.unit = "cm", .as = 100, .digits = 1, .bySquare = true};
      auto look = [cm](float plain) {
        SliderLook l = cm;
        l.plain = plain;
        return l;
      };
      slide("inset", gen.inset, Slider("From the edge", &gen.inset, 0, size * 0.04f, look(0)));
      Tip("How far the border lies inside the plate's edge. 0: by the plate's width");
      const Slid gap = Slider("Gap", &gen.gap, size * 0.0008f, size * 0.03f, look(GenGap())), raise = Slider("Raised", &gen.raise, 0, size * 0.02f, look(GenRaise()));
      genSized = genSized || gap.changed || raise.changed;
      slide("gap", gen.gap, gap), slide("raise", gen.raise, raise);
      slide("bend", genBend, Slider("One plate up to", &genBend, 1, 60, {.unit = "degrees", .digits = 0, .plain = GenBend()}));
      Tip("Surfaces that turn no more than this count as one plate");
    }
    Gap(6);
    if (SwitchCard("Mirror", "The same on the unit's other side.", &genMirror)) take("mirror", genMirror ? "true" : "false", {true, true});
    if (set) {
      Gap(8);
      if (Button("Another layout", {.width = -1}) && !commands->Busy()) Run("lines_generate", "{" + id + ",\"next\":true}");
      Tip("The same values, laid otherwise");
      Gap(6);
      if (Button("Keep as my own lines", {.width = -1}) && !commands->Busy()) Run("lines_generate", "{" + id + ",\"keep\":true}", [this](const JsonValue&) { ForgetSet(), Say("They are your own lines now, each changed by hand."); });
      Tip("Its lines stay, and no longer change together");
      Gap(6);
      if (Button("Remove them", {.width = -1}) && !commands->Busy()) Run("lines_generate", "{" + id + ",\"remove\":true}", [this](const JsonValue&) { ForgetSet(); });
    }
    if (!now->sets.empty()) {
      Heading("Made so far");
      for (const maptool::LineSet& k : now->sets) {
        const auto lines = std::count_if(now->strokes.begin(), now->strokes.end(), [&k](const maptool::UnitStroke& t) { return t.set == k.id; });
        const std::string where = k.whole ? "Whole unit" : k.cell ? (k.plates.size() == 1 ? "A cell" : std::to_string(k.plates.size()) + " cells") : !k.section.empty() ? "A section" : k.plates.size() == 1 ? "A plate" : std::to_string(k.plates.size()) + " plates";
        if (Row(("##set" + std::to_string(k.id)).c_str(), where, std::to_string(lines) + (lines == 1 ? " line" : " lines"), k.id == genSet)) {
          const uint32_t to = k.id == genSet ? 0 : k.id;
          ForgetSet(), genSet = to;
        }
      }
    }
    if (!unitOurs) WipePanel(*now);
  }
  // Generate on the unit: a click names a plate (on a set's line: chooses that set), a section's corners are clicked one by one.
  void GenerateMouse(const maptool::UnitPaint& now, ImVec2 m, bool over, bool clicked) {
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    std::vector<ImVec2> seen;
    for (const Vec3& p : genAt)
      if (ImVec2 q; picture->Project(p, &q.x, &q.y)) seen.push_back(q);
    const bool closes = seen.size() > 2 && std::hypot(m.x - seen[0].x, m.y - seen[0].y) < S(10);
    for (size_t i = 0; i < seen.size(); ++i) {
      if (i) list->AddLine(seen[i - 1], seen[i], IM_COL32_WHITE, S(2));
      list->AddCircleFilled(seen[i], S(3), IM_COL32_WHITE);
    }
    if (!seen.empty()) list->AddLine(seen.back(), m, IM_COL32(255, 255, 255, 150), S(1.5f));
    if (closes) list->AddCircle(seen[0], S(9), IM_COL32_WHITE, 0, S(1.8f));
    if (over) list->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE), list->AddCircle(m, S(9), IM_COL32_WHITE, 0, S(1.8f));
    if (!clicked || dragging || commands->Busy()) return;
    const bool section = genWhere == kGenSection;
    const std::string cell = genWhere == kGenCell ? ",\"cell\":true" : "";
    if (section && genOnModel.size() > 2 && (closes || ImGui::IsMouseDoubleClicked(0))) {
      const std::vector<Vec3> corners = std::exchange(genOnModel, {});
      genAt.clear();
      return Generate(PlacesText(corners) + ",\"section\":true");
    }
    if (!over) return Say("Click on the unit itself.");
    if (section) return genOnModel.push_back(paintSpot.on), genAt.push_back(paintSpot.at);
    const auto chosen = std::find_if(now.sets.begin(), now.sets.end(), [this](const maptool::LineSet& k) { return k.id == genSet; });
    if (ImGui::GetIO().KeyShift && chosen != now.sets.end() && !chosen->whole && chosen->section.empty()) {
      std::vector<Vec3> places;
      for (const maptool::PaintPoint& q : chosen->plates) places.push_back(q.at);
      places.push_back(paintSpot.on);
      return Generate(PlacesText(places) + cell, genSet);
    }
    const maptool::UnitStroke* under = now.Stroke(paintSpot.stroke);
    const auto its = std::find_if(now.sets.begin(), now.sets.end(), [under](const maptool::LineSet& k) { return under && under->set && k.id == under->set; });
    if (its != now.sets.end() && (genWhere != kGenCell || its->cell)) return ForgetSet(), void(genSet = its->id);  // (a cell is clicked close to the lines round it: those choose nothing)
    if (genWhere != kGenWhole) Generate(PlacesText({paintSpot.on}) + cell);
    else Say("The whole unit: the button does it. Choose Plates to click one.");
  }
  // The original's own painted lines wiped (not on a remastered unit: its textures are ours). The paint keeps the values, so an undo shows here too.
  void WipePanel(const maptool::UnitPaint& now) {
    Gap(8);
    const bool on = now.wipe > 0;
    bool wanted = on;
    if (SwitchCard("Wipe the old lines", "The lines painted on the original go; yours stay.", &wanted) && !commands->Busy())
      Run("lines_wipe", wanted ? "{\"strength\":1}" : "{\"strength\":0}", [this, wanted](const JsonValue& v) {
        if (wanted && v["line_pixels"].NumberOr(0) == 0) Say("The original has no painted lines to wipe here", true);
      });
    if (!on) return;
    Gap(6);
    const char* where[] = {"Under yours", "All of them"};
    int all = now.wipeAll ? 1 : 0;
    if (Choice("##wipewhere", where, 2, &all) && !commands->Busy()) Run("lines_wipe", std::string("{\"strength\":") + Number(now.wipe) + ",\"where\":\"" + (all ? "all" : "under") + "\"}");
    Tip("Under yours: only the old lines beneath a line or contour you drew");
    if (now.wipeAll) return;
    Gap(6);
    if (!dragging && !commands->Busy()) wipeNear = static_cast<float>(now.wipeNear);
    const Slid near = Slider("Reach", &wipeNear, 0, 32, {.unit = "px", .digits = 0, .plain = 0});
    Tip("How far from your line an old one still goes. 0: as wide as the old lines are");
    Send("lines_wipe", "\"strength\":" + Number(now.wipe) + ",\"near\":" + Number(std::round(wipeNear)), near);
  }
  void Guide(bool on) {
    const std::string values = !on ? std::string("{\"show\":false}")
                               : guideTuned ? "{\"show\":true,\"contrast\":" + Number(guideContrast) + ",\"width\":" + Number(std::round(guideWidth)) + ",\"least\":" + Number(std::round(guideLeast)) + "}"
                                            : std::string("{\"show\":true}");
    Run("lines_trace", values, [this, on](const JsonValue& v) {
      linesGuide = v["shown"].boolean;
      if (on && !linesGuide) Say("The original has no lines of its own to show here", true);
      else if (on) Say(std::to_string(static_cast<int>(v["lines"].NumberOr(0))) + " lines of the original");
    });
  }
  // The chosen line's places as dots: drag one to move it (one undo), right-click it for its menu. True: the mouse is the dots'.
  bool LineDots(const maptool::UnitPaint& now, bool free) {
    const ImGuiIO& io = ImGui::GetIO();
    const maptool::UnitStroke* s = now.Stroke(paintChosen);
    if (!s || !s->Lined()) return dotDrag = -1, false;
    const std::vector<Vec3> places = commands->PaintPointsOf(s->id);
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    int near = -1;
    float best = S(9) * S(9);
    std::vector<ImVec2> at(places.size());
    std::vector<bool> seen(places.size());
    for (size_t i = 0; i < places.size(); ++i) {
      seen[i] = picture->Project(places[i], &at[i].x, &at[i].y);
      const float dx = at[i].x - io.MousePos.x, dy = at[i].y - io.MousePos.y;
      if (seen[i] && free && dx * dx + dy * dy < best) best = dx * dx + dy * dy, near = static_cast<int>(i);
    }
    for (size_t i = 0; i < places.size(); ++i) {
      if (!seen[i]) continue;
      const bool lit = static_cast<int>(i) == (dotDrag >= 0 ? dotDrag : near);
      KnownAt("dot", i + 1, at[i]);
      list->AddCircleFilled(at[i], S(lit ? 6.0f : 4.5f), IM_COL32(16, 22, 30, 200));
      list->AddCircleFilled(at[i], S(lit ? 4.5f : 3.0f), lit ? look.theme->accent : IM_COL32_WHITE);
    }
    if (dotDrag >= 0) {
      if (!ImGui::IsMouseDown(0)) return dotDrag = -1, true;
      if ((io.MouseDelta.x != 0 || io.MouseDelta.y != 0) && !commands->Busy()) {
        const bool again = dotSent && commands->LastChange().number == dotNumber;
        Run("paint_point", "{\"id\":" + std::to_string(s->id) + ",\"point\":" + std::to_string(dotDrag + 1) + ",\"pixels\":[[" + Number(io.MousePos.x) + "," + Number(io.MousePos.y) + "]],\"window\":[" +
                               Number(Window().x) + "," + Number(Window().y) + ",0]" + PlaceValues() + (again ? ",\"again\":true}" : "}"),
            [this](const JsonValue&) { dotSent = true, dotNumber = commands->LastChange().number; });
      }
      return true;
    }
    if (near < 0) return false;
    if (ImGui::IsMouseClicked(0)) dotDrag = near, dotSent = false;
    else if (ImGui::IsMouseReleased(1) && io.MouseDragMaxDistanceSqr[1] < S(4) * S(4)) dotMenu = near, ImGui::OpenPopup("##dot");
    return ImGui::IsMouseClicked(0);
  }
  void DotMenu() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6), S(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(kRoundInside));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, look.theme->panel | IM_COL32_A_MASK);
    ImGui::PushStyleColor(ImGuiCol_Border, look.theme->line);
    ImGui::SetNextWindowSize(ImVec2(S(200), 0));
    if (ImGui::BeginPopup("##dot")) {
      const maptool::UnitStroke* s = commands->PaintOf(commands->PaintOpen())->Stroke(paintChosen);
      const int count = s ? static_cast<int>(commands->PaintPointsOf(s->id).size()) : 0;
      if (!s || dotMenu < 0 || dotMenu >= count) ImGui::CloseCurrentPopup();
      else {
        const std::string of = "{\"id\":" + std::to_string(s->id) + ",\"point\":" + std::to_string(dotMenu + 1);
        if (Row("##insert", "Put one more after it", "", false)) InsertDot(*s, dotMenu), ImGui::CloseCurrentPopup();
        if (Row("##remove", "Take it away", "", false)) Run("paint_point", of + ",\"do\":\"remove\"}"), ImGui::CloseCurrentPopup();
        if (dotMenu > 0 && dotMenu + 1 < count && Row("##split", "Split the line here", "", false))
          Run("paint_point", of + ",\"do\":\"split\"}", [](const JsonValue&) {}), ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    } else dotMenu = -1;
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
  }
  // One more place after dot i: halfway to the next one on the picture (after the last: as far on again as the one before it).
  void InsertDot(const maptool::UnitStroke& s, int i) {
    const std::vector<Vec3> places = commands->PaintPointsOf(s.id);
    if (places.size() < 2) return;
    const size_t a = static_cast<size_t>(i), b = a + 1 < places.size() ? a + 1 : a - 1;
    ImVec2 pa, pb;
    if (!picture->Project(places[a], &pa.x, &pa.y) || !picture->Project(places[b], &pb.x, &pb.y)) return Say("That place is not in view", true);
    const ImVec2 to = b > a ? ImVec2((pa.x + pb.x) / 2, (pa.y + pb.y) / 2) : ImVec2(pa.x + (pa.x - pb.x) / 2, pa.y + (pa.y - pb.y) / 2);
    Run("paint_point", "{\"id\":" + std::to_string(s.id) + ",\"point\":" + std::to_string(i + 1) + ",\"do\":\"insert\",\"pixels\":[[" + Number(to.x) + "," + Number(to.y) + "]],\"window\":[" +
                           Number(Window().x) + "," + Number(Window().y) + ",0]}");
  }
  int nextTool = -1;  // (what is being drawn ends first)
  void RemoveStroke() {
    if (paintChosen && !dragging) Run("paint_remove", "{\"id\":" + std::to_string(paintChosen) + "}");
    paintChosen = 0;
  }

  void LayerIcon(ImVec2 at, float is, const maptool::UnitStroke* s) const {
    ImDrawList* list = ImGui::GetWindowDrawList();
    const PaintTool kind = s ? ToolOf(*s) : kPaintChoose;
    const bool colour = s && s->color[0] >= 0;
    list->AddRectFilled(at, ImVec2(at.x + is, at.y + is), colour ? ImGui::ColorConvertFloat4ToU32(ImVec4(s->color[0], s->color[1], s->color[2], 1)) : Ink(0.08f), S(6));
    const char* icons[kPaintTools] = {nullptr, icon::kPanelLine, icon::kBolts, icon::kVent, icon::kDrop, icon::kFinish, icon::kMark, icon::kContour, icon::kPlating};
    if (icons[kind] && !(colour && kind == kPaintColour)) DrawPath(list, icons[kind], ImVec2(at.x + is / 2 - S(17), at.y + is / 2 - S(8.5f)), S(0.85f), look.theme->text, 1.6f);
  }

  // The layers, the top one first; the unit's own paint at the bottom.
  void LayersPanel() {
    if (!Textures() || paintPick) return;
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(commands->PaintOpen());
    if (!now->Layer(paintLayer)) paintLayer = now->layers.empty() ? 0 : now->layers.back().id;
    BeginPanel("##layers", ImVec2(S(kEdge), S(kRailTop)), 264, 0, 14, ImVec2(0, 0), Window().y - S(kRailTop + kEdge + kMapSize + 12));
    const ImVec2 top = ImGui::GetCursorScreenPos();
    PutText(ImGui::GetWindowDrawList(), ImVec2(top.x + S(4), top.y + S(8)), "Layers", kSmall, look.theme->quiet);
    Gap(24);
    auto row = [&](const char* id, const std::string& name, const std::string& small, bool on, bool eye, const maptool::UnitStroke* s) {
      const ImVec2 at = ImGui::GetCursorScreenPos(), is(ImGui::GetContentRegionAvail().x - (eye ? S(34) : 0), S(46));
      const bool pressed = ImGui::InvisibleButton(id, is);
      Known(id);
      ImDrawList* list = ImGui::GetWindowDrawList();
      if (on || (eye && ImGui::IsItemHovered())) list->AddRectFilled(at, ImVec2(at.x + is.x, at.y + is.y), on ? look.theme->soft : Ink(0.05f), S(kRoundInside));
      LayerIcon(ImVec2(at.x + S(7), at.y + S(7)), S(32), s);
      PutText(list, ImVec2(at.x + S(49), at.y + S(16)), name, kText, on ? look.theme->chosen : look.theme->text, false, kLeft, is.x - S(54));
      PutText(list, ImVec2(at.x + S(49), at.y + S(32)), small, kTiny, look.theme->quiet, false, kLeft, is.x - S(54));
      return pressed;
    };
    const size_t count = now->layers.size();
    for (size_t i = count; i-- > 0;) {
      const maptool::PaintLayer& l = now->layers[i];
      const std::string number = "\"layer\":" + std::to_string(l.id);
      ImGui::PushID(static_cast<int>(l.id));
      int strokes = 0;
      const maptool::UnitStroke* newest = nullptr;
      for (const maptool::UnitStroke& s : now->strokes)
        if (s.layer == l.id) ++strokes, newest = &s;
      if (paintNamed == l.id) {
        if (paintNameNew) ImGui::SetKeyboardFocusHere();
        Search("##name", paintName, sizeof paintName, "Name", false);
        if (!paintNameNew && ImGui::IsItemDeactivated()) {
          if (*paintName && paintName != l.name) Run("paint_layer", "{" + number + ",\"name\":" + maptool::Quoted(paintName) + "}");
          paintNamed = 0;
        }
        paintNameNew = false;
      } else {
        const float y = ImGui::GetCursorPosY();
        if (row("##layer", l.name, !strokes ? "Empty" : strokes == 1 ? "1 stroke" : std::to_string(strokes) + " strokes", paintLayer == l.id, true, newest) && paintLayer != l.id) EndDraw(), paintLayer = l.id;
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) paintNamed = l.id, paintNameNew = true, std::snprintf(paintName, sizeof paintName, "%s", l.name.c_str());
        Tip("A double click renames it");
        ImGui::SameLine(0, S(2));
        ImGui::SetCursorPosY(y + S(7));
        if (IconButton("##eye", l.show ? icon::kLook : icon::kHidden, l.show ? "Hide it" : "Show it", true, l.show)) EndDraw(), Run("paint_layer", "{" + number + ",\"show\":" + (l.show ? "false}" : "true}"));
        ImGui::SetCursorPosY(y + S(46));
      }
      if (paintLayer == l.id) {
        Gap(4);
        if (!dragging && !commands->Busy()) layerStrength = l.strength;
        const float y = ImGui::GetCursorPosY();
        auto next = [y](float gap) {
          ImGui::SameLine(0, S(gap));
          ImGui::SetCursorPosY(y);
        };
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + S(8), y + S(7)));
        Send("paint_layer", number + ",\"strength\":" + Number(layerStrength), StrengthTrack());
        Tip("How strong it is");
        next(12);
        if (IconButton("##up", icon::kUp, "Over the next one", i + 1 < count)) EndDraw(), Run("paint_layer", "{" + number + ",\"order\":" + std::to_string(i + 2) + "}");
        next(2);
        if (IconButton("##down", icon::kDown, "Under the next one", i > 0)) EndDraw(), Run("paint_layer", "{" + number + ",\"order\":" + std::to_string(i) + "}");
        next(2);
        if (IconButton("##away", icon::kClose, "Remove it with all that is on it")) EndDraw(), Run("paint_layer", "{" + number + ",\"remove\":true}");
      }
      Gap(4);
      ImGui::PopID();
    }
    const ImVec2 own = ImGui::GetCursorScreenPos();
    row("##own", "The unit's own paint", "Locked", false, false, nullptr);
    if (const render::gfx::Texture t = commands->PaintedSheet()) ImGui::GetWindowDrawList()->AddImageRounded(ImTextureID{t.id} + kNoAlpha, ImVec2(own.x + S(7), own.y + S(7)), ImVec2(own.x + S(39), own.y + S(39)), ImVec2(0.3f, 0.3f), ImVec2(0.5f, 0.5f), IM_COL32_WHITE, S(6));
    Gap(8);
    if (Button("Add a layer", {.icon = icon::kPlus, .width = -1})) {
      EndDraw();
      Run("paint_layer", "{\"add\":true}", [this](const JsonValue&) {
        if (const auto p = commands->PaintOf(commands->PaintOpen()); !p->layers.empty()) paintLayer = p->layers.back().id;
      });
    }
    EndPanel();
  }
  Slid StrengthTrack() { return Track("##strength", &layerStrength, 0, 1, S(112), {.as = 100, .plain = 1}); }

  // The unit's texture laid flat, as it is worn, with the place under the mouse.
  bool FlatView() {
    if (page == kPageSound) return true;
    if (page != kPageTextures) return false;
    const render::gfx::Texture sheet = Textures() && !paintPick ? commands->PaintedSheet() : render::gfx::Texture();
    if (!sheet) return true;
    BeginPanel("##flat", ImVec2(S(kEdge), Window().y - S(kEdge)), kMapSize * std::min(1.0f, sheetWide), kMapSize / std::max(1.0f, sheetWide), 0, ImVec2(0, 1));
    const ImVec2 at = ImGui::GetWindowPos(), is = ImGui::GetWindowSize(), b(at.x + is.x, at.y + is.y);
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddImageRounded(ImTextureID{sheet.id} + kNoAlpha, at, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRound));
    list->AddRectFilled(ImVec2(at.x + S(8), at.y + S(8)), ImVec2(at.x + S(24) + TextSize("Flat view", kTiny).x, at.y + S(30)), look.theme->panel, S(6));
    PutText(list, ImVec2(at.x + S(16), at.y + S(19)), "Flat view", kTiny, look.theme->text);
    if (paintOver) {
      const ImVec2 p(at.x + paintSpot.u * is.x, at.y + paintSpot.v * is.y);
      list->AddCircle(p, S(5), IM_COL32(0, 0, 0, 160), 0, S(3.5f));
      list->AddCircle(p, S(5), IM_COL32_WHITE, 0, S(1.5f));
    }
    list->AddRect(at, b, look.theme->line, S(kRound), S(1));
    EndPanel();
    return true;
  }
  maptool::MapCommands::PaintSpot paintSpot;  // under the mouse
  bool paintOver = false;

  bool PaintUnsaved() const {
    return std::any_of(painted.begin(), painted.end(), [this](const std::string& u) { return commands->PaintUnsaved(u); });
  }
  // The paint of each unit that has some not saved, the open one first.
  void SavePaint(std::function<void()> then = {}) {
    std::string unit = commands->PaintOpen();
    if (!painted.contains(unit) || !commands->PaintUnsaved(unit)) unit.clear();
    for (const std::string& u : painted)
      if (unit.empty() && commands->PaintUnsaved(u)) unit = u;
    if (unit.empty()) {
      Say("Saved");
      if (then) then();
      return;
    }
    if (unit != commands->PaintOpen() || commands->UnitShown() != unit) Run("paint_open", "{\"unit\":" + maptool::Quoted(unit) + "}");
    Run("paint_save", "{}", [this, then](const JsonValue&) { SavePaint(then); });
  }

  void DrawLines(const std::vector<std::vector<Vec3>>& lines, ImU32 colour) const {
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    for (const std::vector<Vec3>& line : lines) {
      ImVec2 from, to;
      bool there = false;
      for (const Vec3& p : line) {
        const bool seen = picture->Project(p, &to.x, &to.y);
        if (seen && there) list->AddLine(from, to, colour, S(1.6f));
        from = to, there = seen;
      }
    }
  }

  // What is drawn stands; what is not sent yet goes first.
  void EndDraw() {
    if (!draw.on) return;
    draw.ends = true;
    if (!draw.dirty && !draw.waits) draw.on = false;
  }
  void SendDraw() {
    if (!draw.on || !draw.dirty || draw.waits || commands->Busy()) return;
    draw.dirty = false;
    if (draw.pixels.size() < (RoundPlate() ? 1u : Shaped() ? draw.ends ? 2u : 3u : paintTool == kPaintLine || paintTool == kPaintContour || Heat() ? 2u : 1u)) {  // (a line of one place is none yet)
      if (draw.ends) draw.on = false;
      return;
    }
    const bool again = draw.sent && commands->LastChange().number == draw.number;
    std::string places;
    for (const auto& [x, y] : draw.pixels) places += (places.empty() ? "[" : ",[") + Number(x) + "," + Number(y) + "]";
    draw.waits = true;
    Run("paint_add",
        std::string("{\"kind\":\"") + PaintKind() + "\",\"pixels\":[" + places + "],\"window\":[" + Number(Window().x) + "," + Number(Window().y) + ",0]," +
            (draw.layer ? "\"layer\":" + std::to_string(draw.layer) + "," : "") + InkValues(paintTool, inks[paintTool]) + PlaceValues() + (again ? ",\"again\":true}" : "}"),
        [this](const JsonValue& v) {
          draw.waits = false, draw.sent = true;
          draw.number = commands->LastChange().number;
          draw.id = paintLast = static_cast<uint32_t>(v["id"].NumberOr(0));
          paintLayer = static_cast<uint32_t>(v["layer"].NumberOr(0));
          if (v["note"].kind == JsonValue::String && !v["note"].text.empty()) {  // (shared texture, hanging over the face's edges, folded: as a sentence)
            Say(Sentence(v["note"].text), true);
          } else if (v["snapped"].kind == JsonValue::String && !v["snapped"].text.empty()) {  // (joined to another line's side, on the guide: quietly)
            Say(Sentence(v["snapped"].text));
          }
          if (draw.ends && !draw.dirty) draw.on = false;
        },
        [this] { draw.waits = draw.on = false; });
  }
  void BeginDraw(const Vec3& place, ImVec2 at) {
    draw = {};
    draw.on = draw.dirty = true;
    draw.path = paintTool == kPaintLine || paintTool == kPaintBolts || paintTool == kPaintVent || paintTool == kPaintMark || paintTool == kPaintContour || Heat() || Shaped();
    draw.pixels = {{at.x, at.y}};
    draw.view = commands->camera;
    draw.last = place;
    draw.layer = paintLayer;
    draw.pressed = at;
  }

  // The wheel goes to the place on the unit under the mouse; the middle button moves the view up and down too.
  void TexturesView() {
    const ImGuiIO& io = ImGui::GetIO();
    if ((!Textures() && !Parts()) || ask != kAskNothing || io.WantCaptureMouse || !ImGui::IsMousePosValid()) return;
    render::Camera& c = commands->camera;
    const bool moves = ImGui::IsMouseDown(2) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0);
    if (io.MouseWheel == 0 && !moves) return;
    if (io.MouseWheel != 0) {
      maptool::MapCommands::PaintSpot spot;
      maptool::MapCommands::HullPoint hull;
      const bool over = Parts() ? commands->HullAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, &hull) : commands->PaintAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, 0, &spot);
      const Vec3 hit = !over ? c.target : Parts() ? hull.at : spot.at;
      const float by = std::clamp(c.distance * std::pow(0.85f, io.MouseWheel), 0.15f, std::max(PaintSize() * 8, 20.0f)) / c.distance;
      c.target = hit + (c.target - hit) * by;
      c.distance *= by;
    }
    if (moves) {
      const float by = c.distance * 2 * std::tan(c.fovY * 0.5f) / Window().y, right = -io.MouseDelta.x * by, up = io.MouseDelta.y * by;
      const float s = std::sin(c.heading), k = std::cos(c.heading), ahead = up * std::sin(c.pitch);
      c.target = c.target + Vec3{right * k - ahead * s, up * std::cos(c.pitch), -right * s - ahead * k};
    }
    commands->lift = std::clamp(commands->HeightOver(c), 0.0f, PaintSize() * 1.5f);
    commands->Settle();
  }

  void TexturesMouse() {
    const ImGuiIO& io = ImGui::GetIO();
    paintOver = false;
    FollowUnit();
    TexturesView();
    DotMenu();
    if (nextTool >= 0) {
      EndDraw();
      if (!draw.on) {
        paintChosen = nextTool == kPaintChoose ? paintLast : 0;
        paintTool = static_cast<PaintTool>(nextTool);
        genOnModel.clear(), genAt.clear();
        nextTool = -1;
      }
    }
    if (!Textures() || paintPick || !side || settings || tries || ask != kAskNothing) {
      EndDraw();
      if (Textures()) SendDraw();
      else draw.on = draw.on && draw.waits;
      return;
    }
    const std::shared_ptr<const maptool::UnitPaint> now = commands->PaintOf(commands->PaintOpen());
    if (paintTool == kPaintChoose && paintChosen) DrawLines(commands->PaintLinesOf(paintChosen), IM_COL32_WHITE);
    if (draw.on && draw.sent && !draw.waits && !now->Stroke(draw.id)) draw.on = false;  // (undone)
    if (draw.on && !SameView(draw.view, commands->camera)) {
      // (its pixels are another view's: what is drawn stands, a line goes on from its last place)
      ImVec2 p;
      maptool::MapCommands::PaintSpot spot;
      if (draw.waits) draw.ends = true, draw.dirty = false;
      else if (paintTool == kPaintLine && !draw.ends && picture->Project(draw.last, &p.x, &p.y) && commands->PaintAt(p.x, p.y, Window().x, Window().y, 0, &spot) && Length(spot.at - draw.last) < PaintSize() * 0.02f)
        BeginDraw(Vec3(draw.last), p), draw.pressed = ImVec2(-1e4f, -1e4f);
      else draw.on = false;
    }
    const render::Camera& c = commands->camera;
    const float pixel = c.distance * 2 * std::tan(c.fovY * 0.5f) / std::max(Window().y, 1.0f);
    const bool free = !io.WantCaptureMouse && ImGui::IsMousePosValid() && !ImGui::IsMouseDown(1) && !ImGui::IsMouseDown(2), clicked = free && ImGui::IsMouseClicked(0);
    const bool over = paintOver = free && commands->PaintAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, paintTool == kPaintChoose || Generates() ? S(5) * pixel : 0, &paintSpot);
    if (clicked && !commands->PaintShown()) {  // (Compare is on: the paint first)
      Run("paint_show", "{\"on\":true}");
      Say("Your paint is shown again.");
      return;
    }
    if (paintTool == kPaintChoose) {
      if (!joinPick && LineDots(*now, free)) return;
      const uint32_t under = over ? paintSpot.stroke : 0;
      if (clicked && !dragging && joinPick) {  // (Join: the second line)
        joinPick = false;
        if (under && under != paintChosen) Run("paint_join", "{\"id\":" + std::to_string(paintChosen) + ",\"with\":" + std::to_string(under) + "}", [](const JsonValue&) {});
        return;
      }
      if (clicked && !dragging) paintChosen = under;
      if (under && under != paintChosen) DrawLines(commands->PaintLinesOf(under), IM_COL32(255, 255, 255, 130));
      return;
    }
    const ImVec2 m = io.MousePos;
    if (Generates() && !draw.on) return GenerateMouse(*now, m, over, clicked);
    if (Metal() && !draw.on) return MetalMouse(m, over, clicked);
    if (Seams() && !draw.on) return SeamsMouse(m, over, clicked);
    const bool field = Shaped() && !RoundPlate(), snaps = (paintTool == kPaintLine && !RoundPlate() && inks[kPaintLine].corners) || paintTool == kPaintContour, closes = field && draw.on && draw.pixels.size() > 2 && std::hypot(m.x - draw.pixels[0].first, m.y - draw.pixels[0].second) < S(9);
    if (clicked && draw.on && draw.path && !draw.ends) {  // one more place of the line
      if (ImGui::IsMouseDoubleClicked(0) || closes) EndDraw();
      else if (over && draw.pixels.size() < (field ? 64 : 200)) draw.pixels.emplace_back(m.x, m.y), draw.dirty = true, draw.last = paintSpot.at, draw.pressed = m;
    } else if (clicked && !draw.on) {
      const maptool::PaintLayer* l = now->Layer(paintLayer);
      if (!over) Say("Click on the unit itself.");
      else if (l && !l->show) Say("That layer is hidden. Click on its eye first.");
      else if (Wear() && !HasFinish()) Say("Lay a metal finish first.");
      else {
        BeginDraw(paintSpot.at, m);
        if (RoundPlate()) EndDraw();
      }
    } else if (draw.on && draw.path && !draw.ends) {  // pressed, dragged and let go of: a straight one
      const bool far = draw.pressed.x > -1e3f && std::hypot(m.x - draw.pressed.x, m.y - draw.pressed.y) > S(8);
      if (ImGui::IsMouseReleased(0) && (far ? !field || draw.pixels.size() == 1 : paintTool == kPaintVent || paintTool == kPaintMark)) {
        if (over && far) draw.pixels.emplace_back(m.x, m.y), draw.dirty = true, draw.last = paintSpot.at;
        EndDraw();
      }
    } else if (draw.on && !draw.ends) {
      if (free && std::hypot(m.x - draw.pixels.back().first, m.y - draw.pixels.back().second) > S(5)) {
        if (draw.pixels.size() >= 190)  // (the command takes 200: every second one left out)
          for (size_t i = 1; i < draw.pixels.size() - 1; ++i) draw.pixels.erase(draw.pixels.begin() + static_cast<std::ptrdiff_t>(i));
        draw.pixels.emplace_back(m.x, m.y), draw.dirty = true;
      }
      if (!ImGui::IsMouseDown(0)) EndDraw();
    }
    SendDraw();
    if (!over) return;
    // what a click would draw
    const bool goes = draw.on && draw.path && !draw.ends;
    const std::string values = std::string("{\"kind\":\"") + PaintKind() + "\"," + InkValues(paintTool, inks[paintTool]) + PlaceValues() + "}";
    std::vector<std::pair<float, float>> pixels;
    if (goes && (paintTool != kPaintLine || snaps)) pixels = draw.pixels;
    if (!closes) pixels.emplace_back(m.x, m.y);
    const bool shown = !field || pixels.size() > 2 || (pixels.size() == 2 && ImGui::IsMouseDown(0));  // (a field: dragged, or from its third corner)
    std::string of = values + (shown ? " " : "-") + std::to_string(pixels.size());
    for (const float f : {m.x, m.y, c.heading, c.pitch, c.distance, c.target.x, c.target.y, c.target.z}) of += " " + Number(f);
    if (of != paintPreviewOf) {
      paintPreviewOf = of;
      JsonValue v;
      std::string why;
      paintPreview.clear();
      if (shown && render::ReadJson(values, &v, &why)) paintPreview = commands->PaintPreview(v, pixels, Window().x, Window().y);
    }
    DrawLines(paintPreview, IM_COL32(255, 255, 255, 220));
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    if (goes && !snaps && (!field || !shown)) list->AddLine(ImVec2(draw.pixels.back().first, draw.pixels.back().second), m, IM_COL32_WHITE, S(2));  // (the path is straight on the picture)
    if (goes && field && draw.pixels.size() > 2) list->AddCircle(ImVec2(draw.pixels[0].first, draw.pixels[0].second), S(closes ? 9 : 5), IM_COL32_WHITE, 0, S(1.8f));  // (a click there closes it)
    list->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
    if (paintTool == kPaintLine || paintTool == kPaintBolts || paintTool == kPaintContour || field) list->AddCircle(m, S(9), IM_COL32_WHITE, 0, S(1.8f));
  }

  // --- parts on a unit: plates, pieces, wires (the part_ commands) ---

  int partHow = 0;               // Add, Change, Check, Old
  std::string partsOf, partKit, partPiece;
  maptool::UnitPart partInks[11], partEdit;  // what is added next, by its kind; the chosen one
  uint32_t partChosen = 0;
  std::vector<std::pair<float, float>> partPixels;  // the first place of the one being set
  Vec3 partFirst;                                   // that place in the world
  render::Camera partView;
  bool partPressed = false, partMoves = false, pickBone = false;
  int partPoint = -1;  // which of its places the mouse holds
  std::set<std::string> parted;
  std::map<std::string, std::unique_ptr<ImTextureData>> partPictures;
  std::vector<std::vector<Vec3>> partPreview;
  std::string partPreviewOf;
  JsonValue partCheck;
  uint64_t partCheckOf = 0;
  int partTrouble = -1;
  int partTabs[3] = {0, 0, 0};  // of a plate's, a piece's, a wire's values
  std::string partStyle;        // the kept look chosen last
  char styleName[40] = "";

  bool Parts() const { return page == kPageUnit && unitTool == kUnitParts && side && !settings && !tries && !map.empty() && !commands->UnitShown().empty() && partsOf == commands->UnitShown(); }
  bool PartsUnsaved() const {
    return std::any_of(parted.begin(), parted.end(), [this](const std::string& u) { return commands->PartsUnsaved(u); });
  }
  void SaveParts(std::function<void()> then = {}) {
    for (const std::string& u : parted)
      if (commands->PartsUnsaved(u)) return Run("part_save", "{\"unit\":" + maptool::Quoted(u) + "}", [this, then](const JsonValue&) { SaveParts(then); });
    Say("Saved");
    if (then) then();
  }
  const maptool::Kit* KitNamed(const std::string& name) const {
    for (const maptool::Kit& k : commands->Kits())
      if (k.name == name) return &k;
    return nullptr;
  }
  enum { kPlate, kPiece, kWire, kArmor, kBarrel, kTurret, kTread, kWheel, kLight, kThruster, kWing };
  static int KindOf(const maptool::KitPiece& p) { return p.kind == "plate" ? kPlate : p.kind == "wire" ? kWire : p.kind == "armor" ? kArmor : p.kind == "barrel" ? kBarrel : p.kind == "turret" ? kTurret : p.kind == "tread" ? kTread : p.kind == "wheel" ? kWheel : p.kind == "light" ? kLight : p.kind == "thruster" ? kThruster : p.kind == "wing" ? kWing : kPiece; }
  ImTextureID PartPicture(const maptool::Kit& kit, const maptool::KitPiece& piece) {
    std::unique_ptr<ImTextureData>& t = partPictures[kit.name + "/" + piece.name];
    if (!t) {
      constexpr int kEach = 160;
      const float army[3] = {0.15f, 0.35f, 0.9f};
      const std::vector<uint8_t> pixels = maptool::PiecePicture(kit, piece, kEach, kEach, army);
      t = std::make_unique<ImTextureData>();
      t->Create(ImTextureFormat_RGBA32, kEach, kEach);
      std::copy(pixels.begin(), pixels.end(), t->Pixels);
      ImGui::RegisterUserTexture(t.get());
    }
    return t->TexID;
  }
  // The pieces of a kit that `wanted` takes, with their pictures. True: one was clicked.
  template <class F>
  bool Pieces(const maptool::Kit& kit, const char* heading, std::string* chosen, const F& wanted) {
    const float each = (Room() - S(32)) / 5;
    bool clicked = false;
    int n = 0;
    ImGui::PushID(heading);
    for (const maptool::KitPiece& p : kit.pieces) {
      if (!wanted(p)) continue;
      if (!n) Heading(heading);
      if (n % 5) ImGui::SameLine(0, S(8));
      else if (n) Gap(8);
      ++n;
      const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + each, at.y + each);
      if (ImGui::InvisibleButton(p.name.c_str(), ImVec2(each, each))) *chosen = p.name, clicked = true;
      Known(p.title.c_str());
      const bool over = ImGui::IsItemHovered();
      Tip(p.title);
      ImDrawList* list = ImGui::GetWindowDrawList();
      list->AddRectFilled(at, end, Ink(over ? 0.1f : 0.063f), S(kRoundInside));
      if (const ImTextureID image = PartPicture(kit, p)) list->AddImage(image, ImVec2(at.x + S(3), at.y + S(3)), ImVec2(end.x - S(3), end.y - S(3)));
      if (*chosen == p.name) list->AddRect(ImVec2(at.x - S(2), at.y - S(2)), ImVec2(end.x + S(2), end.y + S(2)), look.theme->accent, S(kRoundInside + 2), S(2));
    }
    ImGui::PopID();
    return clicked;
  }
  static std::string PartValues(const maptool::UnitPart& p, int kind) {
    auto own = [](const char* name, float v, bool there) { return ",\"" + std::string(name) + "\":" + (there ? Number(v) : "null"); };
    auto word = [](const char* name, const std::string& v) { return ",\"" + std::string(name) + "\":" + (v.empty() ? "null" : maptool::Quoted(v)); };
    const std::string out = "\"size\":" + Number(p.size) + own("width", p.width, p.width > 0) + word("tone", p.tone) + word("glow", p.glow) + own("strength", p.strength, p.strength >= 0) + ",\"mirror\":" + (p.mirror ? "true" : "false");
    if (kind == kWire)
      return out + own("slack", p.slack, p.slack >= 0) + own("stiff", p.stiff, p.stiff >= 0) + own("sag", p.sag, p.sag >= 0) + ",\"strands\":" + std::to_string(p.strands) + ",\"twist\":" + Number(p.twist) + word("socket", p.socket) +
             ",\"socket_size\":" + Number(p.socketSize) + word("armor", p.armor) + ",\"armor_size\":" + Number(p.armorSize) + ",\"armor_length\":" + Number(p.armorLength) + own("armor_gap", p.armorGap, p.armorGap > -1) +
             ",\"armor_turn\":" + Number(p.armorTurn) + word("armor_tone", p.armorTone);
    if (kind == kBarrel)
      return out + own("thickness", p.thickness, p.thickness > 0) + own("length", p.length, p.length > 0) + ",\"turn\":" + Number(p.turn) + ",\"lift\":" + Number(p.lift) + own("count", static_cast<float>(p.count), p.count > 1) + own("spacing", p.spacing, p.spacing > 0) +
             word("layout", p.layout) + (p.weapon ? ",\"keep_old\":" + std::string(p.keepOld ? "true" : "false") + own("clear", p.clear, p.clear > 0) : word("aim", p.aim)) + own("bore", p.bore, p.bore >= 0) + word("bore_tone", p.boreTone) + own("detail", p.detail, p.detail > 0) + (p.weapon ? p.alike ? ",\"alike\":true" : ",\"alike\":false" : "");
    return out + own("height", p.height, p.height > 0) + own("thickness", p.thickness, p.thickness > 0) + ",\"turn\":" + Number(p.turn) + ",\"lift\":" + Number(p.lift) + own("count", static_cast<float>(p.count), p.count > 0) +
           own("gap", p.gap, p.gap >= 0) + (kind == kPlate ? word("fill", p.fill) + ",\"columns\":" + std::to_string(p.columns) + ",\"rows\":" + std::to_string(p.rows) : "");
  }
  static bool HexColour(const std::string& text, float* rgb) {
    unsigned v = 0;
    if (text.size() != 7 || std::sscanf(text.c_str(), "#%6x", &v) != 1) return false;
    for (int i = 0; i < 3; ++i) rgb[i] = static_cast<float>(v >> (16 - 8 * i) & 255) / 255;
    return true;
  }
  static std::string Hex(const float* rgb) {
    char text[8];
    const auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    std::snprintf(text, sizeof text, "#%02x%02x%02x", byte(rgb[0]), byte(rgb[1]), byte(rgb[2]));
    return text;
  }
  static void Both(Slid* all, const Slid& s) { all->changed = all->changed || s.changed, all->done = all->done || s.done; }
  // One of the kit's tones, or any colour.
  Slid ToneOf(const maptool::Kit& kit, const char* heading, std::string* tone) {
    Slid all;
    Heading(heading);
    ImGui::PushID(heading);
    const float third = (Room() / look.scale - 16) / 3;
    const struct {
      const char* role;
      const char* name;
    } words[] = {{"", "Its own"}, {"armor", "Armour"}, {"armor2", "Lighter"}, {"frame", "Steel"}, {"dark", "Dark"}, {"team", "Army"}, {"glow", "Glowing"}};
    for (size_t i = 0; i <= kit.roles.size(); ++i) {
      const std::string role = i ? kit.roles[i - 1].name : "";
      std::string name = role;
      for (const auto& w : words)
        if (role == w.role) name = w.name;
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (Button((name + "##" + role).c_str(), {.on = *tone == role, .width = third})) *tone = role, all = {true, true};
    }
    Gap(10);
    float rgb[3] = {-1, -1, -1};
    HexColour(*tone, rgb);
    const float first[3] = {0.45f, 0.47f, 0.52f};
    const Slid slid = Colour("Any colour", rgb, first, "Off");
    if (slid.changed) *tone = rgb[0] < 0 ? "" : Hex(rgb);
    Both(&all, slid);
    ImGui::PopID();
    return all;
  }
  Slid LightOf(maptool::UnitPart* p) {
    Slid all;
    Heading("Its light");
    const char* ways[] = {"Its own", "Colour", "Army", "Off"};
    float rgb[3] = {-1, -1, -1};
    int way = p->glow == "army" ? 2 : p->glow == "off" ? 3 : HexColour(p->glow, rgb) ? 1 : 0;
    if (Choice("##light", ways, 4, &way)) p->glow = way == 0 ? "" : way == 1 ? "#2080ff" : way == 2 ? "army" : "off", all = {true, true};
    if (way == 1 && HexColour(p->glow, rgb)) {
      Gap(8);
      const Slid slid = Colour("Colour", rgb, rgb, "Own");
      if (slid.changed) p->glow = rgb[0] < 0 ? "" : Hex(rgb);
      Both(&all, slid);
    }
    if (way == 3) return all;
    Gap(8);
    float strength = p->strength >= 0 ? p->strength : 1;
    const Slid slid = Slider("Brightness", &strength, 0, 1, {.unit = "%", .as = 100, .plain = 1});
    if (slid.changed) p->strength = strength > 0.995f ? -1 : strength;
    Both(&all, slid);
    return all;
  }
  static bool Shines(const maptool::Kit& kit, const maptool::KitPiece& piece, const std::string& tone) {
    const auto lit = [&kit](int role) { return role >= 0 && role < static_cast<int>(kit.roles.size()) && kit.roles[static_cast<size_t>(role)].glow > 0; };
    return KindOf(piece) == kWire || lit(tone.empty() ? piece.role : kit.Role(tone)) || std::any_of(piece.mesh.roles.begin(), piece.mesh.roles.end(), lit);
  }
  // Its values. `row`: it has several places, or may get them; `slack`: a wire's, when none is set.
  Slid PartSliders(const maptool::Kit& kit, const maptool::KitPiece& piece, maptool::UnitPart* p, bool row, float slack) {
    Slid all;
    auto took = [&all](const Slid& s) { return Both(&all, s), s.changed; };
    const int kind = KindOf(piece);
    int& tab = partTabs[std::min<int>(kind, kWire)];
    const char* wires[] = {"Wire", "Armour", "Light", "Ends"};
    const char* others[] = {"Shape", "Colour"};
    Choice("##values", kind == kWire ? wires : others, kind == kWire ? 4 : 2, &tab);
    Gap(10);
    const SliderLook share{.unit = "%", .as = 100, .bySquare = true, .plain = 1};
    auto measure = [&](const char* label, float* v, int which) {
      const float plain = piece.size[which] * p->size;
      float by = *v > 0 && plain > 0 ? *v / plain : 1;
      if (plain > 0 && took(Slider(label, &by, 0.2f, 5, share))) *v = std::fabs(by - 1) < 0.005f ? 0 : by * plain;
    };
    auto size = [&](const char* label) {
      const float before = p->size;
      if (took(Slider(label, &p->size, 0.1f, 10, share)))
        for (float* v : {&p->width, &p->height, &p->thickness}) *v *= p->size / before;  // (each keeps its share of it)
    };
    auto whole = [&](const char* label, int* v, int low, int high) {
      float is = static_cast<float>(*v);
      if (took(Slider(label, &is, static_cast<float>(low), static_cast<float>(high), {.plain = static_cast<float>(low)}))) *v = static_cast<int>(std::lround(is));
    };
    auto orNot = [&](const char* none, const char* own, std::string* v) {  // the kit's, or none of them
      Gap(8);
      const float half = (Room() - S(8)) / 2 / look.scale;
      if (Button(own, {.on = v->empty(), .width = half})) v->clear(), all = {true, true};
      ImGui::SameLine(0, S(8));
      if (Button(none, {.on = *v == "none", .width = -1})) *v = "none", all = {true, true};
    };
    if (kind != kWire && tab == 1) {
      Both(&all, ToneOf(kit, "Tone", &p->tone));
      if (Shines(kit, piece, p->tone)) Both(&all, LightOf(p));
    } else if (kind != kWire) {
      if (kind == kPlate) {
        const char* fills[] = {"Own shape", "This face", "All like it"};
        const char* words[] = {"", "face", "alike"};
        int fill = p->fill == "face" ? 1 : p->fill == "alike" ? 2 : 0;
        if (Choice("##fill", fills, 3, &fill)) p->fill = words[fill], all = {true, true};
        Tip("This face: the plate takes the shape of the unit's flat face under the mouse. All like it: on every face like that one too.");
        Gap(10);
      }
      const bool fills = kind == kPlate && !p->fill.empty();
      const float gapPlain = piece.gap * p->size;
      auto gap = [&](const char* label) {
        float is = p->gap >= 0 ? p->gap : gapPlain;
        if (took(Slider(label, &is, 0, std::max(piece.size[0] * p->size, 0.02f), {.digits = 3, .bySquare = true, .plain = gapPlain}))) p->gap = is == gapPlain ? -1 : is;
      };
      size(fills ? "Edge and bevel" : "Size");
      if (!fills) measure("Wider", &p->width, 0), measure("Longer", &p->height, 1);
      measure("Thicker", &p->thickness, 2);
      took(Slider("Turn", &p->turn, -180, 180, {.unit = "\xC2\xB0"}));
      const float most = std::max(0.02f, piece.size[2] * p->size * 4);
      took(Slider("Farther out", &p->lift, -most, most, {.digits = 3}));
      if (fills) {
        gap("Gap");
        whole("Side by side", &p->columns, 1, 24);
        whole("Above each other", &p->rows, 1, 24);
      } else if (row) {
        whole("How many in a row", &p->count, 0, 40);
        Tip("0: as many as fit");
        gap("Gap in a row");
      }
    } else if (tab == 0) {
      size("Size");
      measure("Thickness", &p->width, 0);
      auto given = [&](const char* label, float* v, float plain, const char* tip) {
        float is = *v >= 0 ? *v : plain;
        if (took(Slider(label, &is, 0, 1, {.unit = "%", .as = 100, .plain = plain}))) *v = std::fabs(is - plain) < 0.003f ? -1 : is;
        Tip(tip);
      };
      given("Slack", &p->slack, slack, "How much longer it is than its shortest way");
      given("Stiff", &p->stiff, piece.stiff, "0 is limp, 100 bends in wide bows");
      given("Hangs", &p->sag, piece.sag, "100 hangs down by its weight, 0 bows outward");
      whole("Strands", &p->strands, 1, 7);
      if (p->strands > 1) took(Slider("Twisted", &p->twist, 0, 12, {.digits = 1}));
      Both(&all, ToneOf(kit, "Tone", &p->tone));
    } else if (tab == 1) {
      std::string armor = p->armor.empty() ? piece.armor : p->armor;
      if (Pieces(kit, "Over the wire", &armor, [](const maptool::KitPiece& k) { return KindOf(k) == kArmor; })) p->armor = armor, all = {true, true};
      orNot("None", "The wire's own", &p->armor);
      if (armor.empty() || armor == "none") {
        Gap(10);
        Hint(std::any_of(kit.pieces.begin(), kit.pieces.end(), [](const maptool::KitPiece& k) { return KindOf(k) == kArmor; }) ? "This wire wears none. Choose one above." : "This set has no armour for wires yet.");
      } else {
        Gap(10);
        took(Slider("Stands out", &p->armorSize, 0.3f, 5, share));
        took(Slider("Length of one", &p->armorLength, 0.1f, 10, share));
        float gap = p->armorGap > -1 ? p->armorGap : 0;
        if (took(Slider("Gap between two", &gap, -0.8f, 5, {.unit = "%", .as = 100}))) p->armorGap = gap;
        Tip("Below 0 they overlap. More of the light shows with more gap.");
        took(Slider("Turned round the wire", &p->armorTurn, -180, 180, {.unit = "\xC2\xB0"}));
        Both(&all, ToneOf(kit, "Tone of the armour", &p->armorTone));
      }
    } else if (tab == 2) {
      Both(&all, LightOf(p));
    } else {
      std::string socket = p->socket.empty() ? piece.socket : p->socket;
      if (Pieces(kit, "At both ends", &socket, [](const maptool::KitPiece& k) { return KindOf(k) == kPiece && k.mouth > 0; })) p->socket = socket, all = {true, true};
      orNot("None", "The wire's own", &p->socket);
      Gap(10);
      if (socket != "none") took(Slider("Size of the ends", &p->socketSize, 0.1f, 10, share));
    }
    Gap(10);
    if (SwitchCard("On both sides", "The same on the unit's other side", &p->mirror)) all = {true, true};
    return all;
  }
  void RemovePart() {
    if (partChosen) Run("part_remove", "{\"id\":" + std::to_string(partChosen) + "}");
    partChosen = 0;
  }
  // The triangles there are, against what its class may have (visuals/BUDGETS.md).
  void PartsRoom() {
    size_t parts = 0;
    for (const maptool::UnitPart& p : commands->PartsOf(partsOf)->parts)
      if (const auto made = commands->MadeOf(partsOf, p.id)) parts += made->triangles.size();
    const auto surface = picture->world()->models.Surface(partsOf);
    const size_t all = parts + (surface ? surface->corners.size() / 3 : 0);
    const maptool::UnitKind* u = UnitOf(partsOf);
    size_t most = 0;
    if (u && u->kind == "commander") most = 120000;
    else if (u && u->kind == "experimental") most = 90000;
    else if (u && u->tech >= 1 && u->tech <= 3) {
      const size_t moves[] = {25000, 35000, 60000}, stands[] = {10000, 15000, 20000};
      most = (u->kind == "structure" && Lower(u->what).find("factory") == std::string::npos ? stands : moves)[u->tech - 1];
    }
    auto thousands = [](size_t n) { return n < 1000 ? std::to_string(n) : Tenths(static_cast<float>(n) / 1000) + "k"; };
    Heading("Triangles");
    Fact("Your parts", thousands(parts));
    Fact("The whole unit", thousands(all) + (most ? " of " + thousands(most) : ""));
    if (most && all > most) Hint("That is more than a unit of its class should have.");
  }
  // The looks he kept, to be set again on any unit.
  void OwnStyles(int kind) {
    const std::map<std::string, maptool::UnitPart>& all = commands->PartStyles();
    int n = 0;
    for (const auto& [name, p] : all) {
      const maptool::Kit* kit = KitNamed(p.kit);
      const maptool::KitPiece* piece = kit ? kit->Piece(p.piece) : nullptr;
      if (!piece || p.kit != partKit || KindOf(*piece) != kind) continue;
      if (!n) Heading("Your own");
      if (n % 2) ImGui::SameLine(0, S(8));
      else if (n) Gap(8);
      ++n;
      if (Button((name + "##style").c_str(), {.on = partStyle == name, .width = (Room() / look.scale - (n % 2 ? 8 : 0)) / (n % 2 ? 2 : 1)})) {
        partStyle = name, partPiece = p.piece;
        partInks[KindOf(*piece)] = p;
        partInks[KindOf(*piece)].points.clear();
        partPixels.clear();
      }
    }
    if (all.count(partStyle)) {
      Gap(8);
      if (Button("Forget this one", {.width = -1})) Run("part_style", "{\"name\":" + maptool::Quoted(partStyle) + ",\"remove\":true}"), partStyle.clear();
    }
  }
  // --- barrels: rows of sections, in place of a weapon's old ones or put there by hand ---

  struct OldGun {  // a weapon's old barrels (part_barrels), world units
    int number = 0;
    std::string name;
    size_t count = 0;
    float length = 0, thick = 0;
  };
  std::vector<OldGun> partWeapons;
  std::string weaponsOf;
  int barrelTab = 0, section = 0, sectionHeld = -1;  // the chosen one; the one being dragged along the row
  uint32_t sectionOf = 0;
  maptool::BarrelSection sectionEdit;
  const OldGun* OldOf(int weapon) {
    if (weaponsOf != partsOf) {
      weaponsOf = partsOf, partWeapons.clear();
      Run("part_barrels", "{\"unit\":" + maptool::Quoted(partsOf) + "}", [this](const JsonValue& v) {
        for (const JsonValue& w : v["weapons"].items)
          if (const std::vector<JsonValue>& all = w["barrels"].items; !all.empty() && all[0]["long"].NumberOr(0) > 0)
            partWeapons.push_back({static_cast<int>(w["weapon"].NumberOr(0)), w["name"].StringOr(""), all.size(), static_cast<float>(all[0]["long"].number), static_cast<float>(all[0]["thick"].NumberOr(0))});
      });
    }
    for (const OldGun& w : partWeapons)
      if (w.number == weapon) return &w;
    return nullptr;
  }
  void OldGunsPanel() {
    OldOf(0);
    if (partWeapons.empty()) return Gap(12), Hint("Click on the unit to set one.");
    Heading("Put it in place of");
    maptool::UnitPart as = partInks[kBarrel];
    as.size = 1, as.length = as.thickness = as.spacing = 0;  // (the old one's)
    for (const OldGun& w : partWeapons)
      if (Row(("##weapon" + std::to_string(w.number)).c_str(), w.name, w.count > 1 ? std::to_string(w.count) + " barrels" : "1 barrel", false))
        Run("part_add", "{\"kit\":" + maptool::Quoted(partKit) + ",\"piece\":" + maptool::Quoted(partPiece) + ",\"weapon\":" + std::to_string(w.number) + "," + PartValues(as, kBarrel) + "}",
            [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1; });
    Gap(6);
    Hint("Or click on the unit to set one by hand.");
  }
  // The barrel as a whole.
  Slid BarrelSliders(const maptool::Kit& kit, const maptool::KitPiece& piece, maptool::UnitPart* p) {
    Slid all;
    const OldGun* old = p->weapon ? OldOf(p->weapon) : nullptr;
    auto times = [&](const char* label, float* v, float plain, float low, float high) {
      float by = *v > 0 && plain > 0 ? *v / plain : 1;
      const Slid s = Slider(label, &by, low, high, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      if (s.changed) *v = std::fabs(by - 1) < 0.005f ? 0 : by * plain;
      Both(&all, s);
    };
    if (!p->weapon) {
      const char* names[] = {"Out of it", "Ahead", "Up"};
      const char* words[] = {"", "ahead", "up"};
      int aim = p->aim == "ahead" ? 1 : p->aim == "up" ? 2 : 0;
      if (Choice("##aim", names, 3, &aim)) p->aim = words[aim], all = {true, true};
      Tip("Where it points");
      Gap(10);
      Both(&all, Slider("Size", &p->size, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}));
    }
    times("Length", &p->length, old ? old->length : piece.size[1] * p->size, 0.2f, 4);
    if (!p->inTurret) times("Thickness", &p->thickness, old ? old->thick : piece.size[0] * p->size, 0.2f, 4);
    float bore = p->bore >= 0 ? p->bore : piece.bore;
    const Slid opening = Slider("Opening", &bore, 0, 0.95f, {.unit = "%", .as = 100, .plain = piece.bore});
    if (opening.changed) p->bore = std::fabs(bore - piece.bore) < 0.003f ? -1 : bore;
    Both(&all, opening);
    float many = static_cast<float>(std::max(p->count, 1));
    const Slid counted = Slider("How many", &many, 1, 9, {.plain = 1});
    if (counted.changed) p->count = many < 1.5f ? 0 : static_cast<int>(std::lround(many));
    Both(&all, counted);
    if (p->count > 1) {
      const char* names[] = {"Side by side", "Stacked", "In a ring"};
      const char* words[] = {"", "stack", "ring"};
      int layout = p->layout == "stack" ? 1 : p->layout == "ring" ? 2 : 0;
      if (Choice("##layout", names, 3, &layout)) p->layout = words[layout], all = {true, true};
      Gap(8);
      const float thick = p->thickness > 0 ? p->thickness : old ? old->thick : piece.size[0] * p->size;
      times("Apart", &p->spacing, thick * 1.2f, 0.3f, 4);
    }
    Both(&all, Slider("Turn", &p->turn, -180, 180, {.unit = "\xC2\xB0"}));
    Both(&all, DetailOf(&p->detail));
    Gap(10);
    if (old && !p->inTurret) {
      times("Old parts cleared", &p->clear, std::max(old->thick, 0.001f), 0.5f, 8);
      Tip("More takes away what sits beside the old barrel too");
      Gap(6);
      if (SwitchCard("All guns like it", "On every weapon with the same barrels", &p->alike)) all = {true, true};
      Gap(8);
      if (SwitchCard("Keep the old barrel", "It stays to be seen too", &p->keepOld)) all = {true, true};
    }
    Heading("Inside it");
    const char* names[] = {"Dark", "Glowing", "Colour"};
    float rgb[3] = {-1, -1, -1};
    const std::string is = p->boreTone.empty() ? piece.boreTone : p->boreTone;
    int inside = HexColour(is, rgb) ? 2 : is == "glow" ? 1 : 0;
    if (Choice("##inside", names, 3, &inside)) p->boreTone = inside == 2 ? "#2080ff" : inside ? "glow" : "dark", all = {true, true};
    if (inside == 2 && HexColour(p->boreTone, rgb)) {
      Gap(8);
      const Slid s = Colour("Colour", rgb, rgb, "Dark");
      if (s.changed) p->boreTone = rgb[0] < 0 ? "dark" : Hex(rgb);
      Both(&all, s);
    }
    Both(&all, ToneOf(kit, "Tone", &p->tone));
    return all;
  }
  // Its sections as a row, the muzzle's on the right: a click chooses one, a drag moves it.
  void SectionsPanel(const maptool::Kit& kit, const maptool::KitPiece& piece, const maptool::UnitPart& p) {
    const std::vector<maptool::BarrelSection>& all = p.sections.empty() ? piece.sections : p.sections;
    const int count = static_cast<int>(all.size());
    if (!count) return;
    if (sectionOf != p.id) sectionOf = p.id, section = count - 1, sectionHeld = -1;
    section = std::clamp(section, 0, count - 1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wide = Room(), high = S(64), gap = S(3);
    float sum = 0, most = 0.1f;
    for (const maptool::BarrelSection& s : all) sum += std::sqrt(std::max(s.length, 0.05f)), most = std::max({most, s.thick, s.thickEnd});
    ImGui::InvisibleButton("##sections", ImVec2(wide, high));
    Known("##sections");
    const bool held = ImGui::IsItemActive(), over = ImGui::IsItemHovered();
    const float mouse = ImGui::GetIO().MousePos.x;
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, ImVec2(at.x + wide, at.y + high), Ink(0.05f), S(kRoundInside));
    const float room = wide - S(16) - gap * static_cast<float>(count - 1), least = std::min(S(9), room / static_cast<float>(count)), share = (room - least * static_cast<float>(count)) / sum;
    float x = at.x + S(8);
    int under = -1;
    for (int i = 0; i < count; ++i) {
      const maptool::BarrelSection& s = all[static_cast<size_t>(i)];
      const float w = least + share * std::sqrt(std::max(s.length, 0.05f)), middle = at.y + high / 2, end = s.thickEnd > 0 ? s.thickEnd : s.shape == "cone" ? s.thick * 0.75f : s.thick;
      if (mouse < x + w + gap / 2 && under < 0) under = i;
      const float a = std::max(s.thick / most, 0.12f) * (high / 2 - S(8)), b = std::max(end / most, 0.12f) * (high / 2 - S(8));
      const ImU32 fill = s.shape == "light" ? look.theme->accent : Ink(i == under && over ? 0.4f : 0.25f);
      list->AddQuadFilled(ImVec2(x, middle - a), ImVec2(x + w, middle - b), ImVec2(x + w, middle + b), ImVec2(x, middle + a), fill);
      KnownAt("section", static_cast<size_t>(i) + 1, ImVec2(x + w / 2, middle));
      if (i == section) list->AddRect(ImVec2(x - S(2), at.y + S(3)), ImVec2(x + w + S(2), at.y + high - S(3)), look.theme->accent, S(4), S(2));
      x += w + gap;
    }
    if (under < 0) under = count - 1;
    const std::string id = "\"id\":" + std::to_string(p.id);
    auto one = [&](const char* more) { Run("part_section", "{" + id + ",\"section\":" + std::to_string(section + 1) + more + "}"); };
    if (ImGui::IsItemActivated()) section = sectionHeld = under;
    if (!held && sectionHeld >= 0) {
      if (under != sectionHeld) one((",\"to\":" + std::to_string(under + 1)).c_str()), section = under;
      sectionHeld = -1;
    }
    Tip("From its foot to its muzzle. Drag one to another place");
    Gap(8);
    const float third = (Room() / look.scale - 16) / 3;
    if (Button("Add", {.enabled = count < 40, .width = third})) one(",\"insert\":true,\"shape\":\"collar\""), ++section;
    ImGui::SameLine(0, S(8));
    if (Button("Copy", {.enabled = count < 40, .width = third})) one(",\"copy\":true"), ++section;
    ImGui::SameLine(0, S(8));
    if (Button("Drop", {.enabled = count > 1, .width = -1})) one(",\"drop\":true"), section = std::max(section - 1, 0);
    if (section >= count) return;
    if (!dragging && !commands->Busy()) sectionEdit = all[static_cast<size_t>(section)];
    maptool::BarrelSection& s = sectionEdit;
    Slid slid;
    Heading("This section");
    const struct {
      const char *shape, *name;
    } shapes[] = {{"tube", "Tube"}, {"jacket", "Jacket"}, {"cone", "Cone"}, {"collar", "Collar"}, {"ribs", "Ribs"}, {"light", "Light"}, {"vents", "Vents"}, {"brake", "Brake"}};
    const float fourth = (Room() / look.scale - 24) / 4;
    for (int i = 0; i < 8; ++i) {
      if (i % 4) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (Button(shapes[i].name, {.on = s.shape == shapes[i].shape, .width = fourth}) && s.shape != shapes[i].shape) s.shape = shapes[i].shape, s.tone.clear(), s.count = s.sides = 0, s.bevel = -1, slid = {true, true};
    }
    Gap(10);
    const SliderLook share2{.unit = "%", .as = 100, .bySquare = true, .plain = 1};
    Both(&slid, Slider("Length", &s.length, 0.05f, 20, share2));
    Both(&slid, Slider("Thick", &s.thick, 0.1f, 4, share2));
    float end = s.thickEnd > 0 ? s.thickEnd : s.shape == "cone" ? s.thick * 0.75f : s.thick;
    if (const Slid e = Slider("Thick at its end", &end, 0.1f, 4, share2); e.changed || e.done) s.thickEnd = e.changed ? end : s.thickEnd, Both(&slid, e);
    auto whole = [&](const char* label, int* v, int high2, const char* tip) {
      float is = static_cast<float>(*v);
      const Slid w = Slider(label, &is, 0, static_cast<float>(high2), {.plain = 0});
      if (w.changed) *v = static_cast<int>(std::lround(is));
      Tip(tip);
      Both(&slid, w);
    };
    if (s.shape == "ribs" || s.shape == "light" || s.shape == "vents" || s.shape == "brake") whole("How many", &s.count, 24, "0: as many as usual");
    whole("Sides", &s.sides, 32, "0: round, or a jacket's eight. 4 is square");
    if (s.sides > 0 && s.sides < 4) s.sides = 4;
    Gap(6);
    if (SwitchCard("Slides with the recoil", "It moves back when the gun fires", &s.moves)) slid = {true, true};
    if (s.shape == "light") {
      Heading("Its light");
      const char* ways[] = {"Its own", "Colour", "Army", "Off"};
      float rgb[3] = {-1, -1, -1};
      int way = s.tone == "army" ? 2 : s.tone == "off" ? 3 : HexColour(s.tone, rgb) ? 1 : 0;
      if (Choice("##sectionlight", ways, 4, &way)) s.tone = way == 0 ? "" : way == 1 ? "#2080ff" : way == 2 ? "army" : "off", slid = {true, true};
      if (way == 1 && HexColour(s.tone, rgb)) {
        Gap(8);
        const Slid c = Colour("Colour", rgb, rgb, "Own");
        if (c.changed) s.tone = rgb[0] < 0 ? "" : Hex(rgb);
        Both(&slid, c);
      }
    } else {
      Both(&slid, ToneOf(kit, "Tone of this section", &s.tone));
    }
    Send("part_section",
         id + ",\"section\":" + std::to_string(section + 1) + ",\"shape\":" + maptool::Quoted(s.shape) + ",\"length\":" + Number(s.length) + ",\"thick\":" + Number(s.thick) + ",\"thick_end\":" + Number(s.thickEnd) + ",\"tone\":" + (s.tone.empty() ? "null" : maptool::Quoted(s.tone)) +
             ",\"sides\":" + std::to_string(s.sides) + ",\"count\":" + std::to_string(s.count) + ",\"moves\":" + (s.moves ? "true" : "false") + (s.bevel >= 0 ? ",\"bevel\":" + Number(s.bevel) : ""),
         slid);
  }

  // --- engines: rows of sections from an intake to a nozzle, at the unit's exhaust bones or set by hand ---

  struct Exhaust {  // one of the unit's exhaust bones (part_thrusters)
    std::string bone;
    bool ahead = false;   // it points at the nose
    uint32_t engine = 0;  // the engine put on it
  };
  std::vector<Exhaust> exhausts;
  std::string exhaustsOf, exhaustsDrawn;  // the unit they were asked for; the unit whose marks are drawn
  uint64_t exhaustsAt = 0;               // the change they were asked after
  int engineTab = 0, engineSection = 0;
  uint32_t engineSectionOf = 0;
  maptool::ThrusterSection engineEdit;
  bool AddsEngine() const {
    const maptool::Kit* kit = KitNamed(partKit);
    const maptool::KitPiece* piece = kit ? kit->Piece(partPiece) : nullptr;
    return Parts() && partHow == 0 && piece && KindOf(*piece) == kThruster && !partsOf.empty() && commands->UnitShown() == partsOf;
  }
  // The exhausts' marks and the arrow of flight are drawn while an engine is being added; asked again after every change.
  void ExhaustsKeep() {
    const std::string wanted = AddsEngine() ? partsOf : "";
    if (commands->Busy() || dragging) return;
    if (exhaustsDrawn != wanted && wanted.empty()) {
      const std::string was = std::exchange(exhaustsDrawn, "");
      if (commands->UnitShown() == was) Run("part_thrusters", "{\"show\":false,\"unit\":" + maptool::Quoted(was) + "}");
      return;
    }
    if (wanted.empty() || (exhaustsDrawn == wanted && exhaustsOf == wanted && exhaustsAt == commands->LastChange().number)) return;
    exhaustsDrawn = exhaustsOf = wanted, exhaustsAt = commands->LastChange().number;
    Run("part_thrusters", "{\"show\":true,\"unit\":" + maptool::Quoted(wanted) + "}", [this](const JsonValue& v) {
      exhausts.clear();
      for (const JsonValue& e : v["exhausts"].items) exhausts.push_back({e["bone"].StringOr(""), e["points_ahead"].kind == JsonValue::Bool && e["points_ahead"].boolean, static_cast<uint32_t>(e["thruster"].NumberOr(0))});
      exhaustsAt = commands->LastChange().number;  // (asked once for this state, whatever the command counts as)
    });
  }
  // What part_thruster takes of an engine. fresh: one not yet set (its heat and what lies at its place are the preset's and the tool's own).
  static std::string EngineValues(const maptool::UnitPart& p, bool fresh) {
    // (a new one without a width of its own sends none: at several exhausts the renderer fits it to the room between them)
    return "\"size\":" + Number(p.size) + (fresh && p.thickness <= 0 ? std::string() : ",\"thickness\":" + Number(std::max(p.thickness, 0.0f))) + ",\"length\":" + Number(std::max(p.length, 0.0f)) + ",\"aim\":" + maptool::Quoted(p.aim.empty() ? "back" : p.aim) +
           ",\"turn\":" + Number(p.turn) + ",\"lift\":" + Number(p.lift) + ",\"count\":" + std::to_string(std::max(p.count, 0)) + ",\"layout\":" + maptool::Quoted(p.layout == "stack" ? "stack" : "side") +
           ",\"spacing\":" + Number(std::max(p.spacing, 0.0f)) + ",\"detail\":" + Number(std::max(p.detail, 0.0f)) + ",\"mirror\":" + (p.mirror ? "true" : "false") +
           (fresh ? std::string() : ",\"heat\":" + Number(p.thruster.heat) + ",\"anchor\":" + maptool::Quoted(p.thruster.anchor.empty() ? "nozzle" : p.thruster.anchor));
  }
  // The engine as a whole.
  Slid EngineSliders(const maptool::KitPiece& piece, maptool::UnitPart* p, bool fresh, float madeThick = 0) {
    Slid all;
    Heading("Its flame goes");
    const char* first[] = {"Back", "Down", "Out of it"};
    const char* second[] = {"As its bone", "Ahead", "Up"};
    const char* words[] = {"", "down", "out", "bone", "ahead", "up"};
    int aim = 0;
    for (int i = 1; i < 6; ++i)
      if (p->aim == words[i]) aim = i;
    int a = aim < 3 ? aim : -1, b = aim >= 3 ? aim - 3 : -1;
    if (Choice("##engineaim", first, 3, &a)) p->aim = words[a], all = {true, true};
    Gap(6);
    if (Choice("##engineaim2", second, 3, &b)) p->aim = words[3 + b], all = {true, true};
    Tip("Out of it: straight out of the hull where it sits. As its bone: the way the unit's own exhaust points");
    Gap(10);
    Both(&all, Slider("Size", &p->size, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}));
    // (its body's width where none is given: as the tool made it, else as it takes it of a unit's size, unit_thrusters.cpp)
    const float times = std::max(p->size, 0.05f), byUnit = madeThick > 0 && p->thickness <= 0 ? madeThick / times : std::clamp(PaintSize() * 0.045f, 0.03f, 0.8f);
    const float thick = (p->thickness > 0 ? p->thickness : byUnit) * times;
    if (!fresh) {
      float is = p->thickness > 0 ? p->thickness : byUnit;
      const Slid wider = Slider("Thickness", &is, 0.01f, 3, {.unit = "cm", .as = 100, .digits = 1, .bySquare = true, .plain = byUnit});
      if (wider.changed) p->thickness = is;
      Tip("How wide its body is");
      Both(&all, wider);
      const maptool::ThrusterShape& shape = p->thruster.sections.empty() ? piece.thruster : p->thruster;
      const float own = std::max(maptool::ThrusterLength(shape) * thick, 0.001f);
      float by = p->length > 0 ? p->length / own : 1;
      const Slid longer = Slider("Length", &by, 0.3f, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      if (longer.changed) p->length = std::fabs(by - 1) < 0.005f ? 0 : by * own;
      Tip("Its casings take up what the other sections leave");
      Both(&all, longer);
    }
    float many = static_cast<float>(std::max(p->count, 1));
    const Slid counted = Slider("How many", &many, 1, 8, {.plain = 1});
    if (counted.changed) p->count = many < 1.5f ? 0 : static_cast<int>(std::lround(many));
    Both(&all, counted);
    if (p->count > 1) {
      const char* names[] = {"Side by side", "Stacked"};
      int layout = p->layout == "stack" ? 1 : 0;
      if (Choice("##enginelayout", names, 2, &layout)) p->layout = layout ? "stack" : "", all = {true, true};
      Gap(8);
      if (!fresh) {
        float by = p->spacing > 0 ? p->spacing / (thick * 1.2f) : 1;
        const Slid apart = Slider("Apart", &by, 0.3f, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
        if (apart.changed) p->spacing = std::fabs(by - 1) < 0.005f ? 0 : by * thick * 1.2f;
        Both(&all, apart);
      }
    }
    if (!fresh) {
      Both(&all, Slider("Turn", &p->turn, -180, 180, {.unit = "\xC2\xB0"}));
      Both(&all, Slider("Lift", &p->lift, -thick * 4, thick * 4, {.unit = "cm", .as = 100, .digits = 1, .plain = 0}));
      Tip("Up from its bone, or out of the hull");
      Both(&all, Slider("Heat", &p->thruster.heat, 0, 1, {.unit = "%", .as = 100, .plain = 0.3f}));
      Tip("How dark and blue its nozzle's metal has gone");
      Heading("At its place lies");
      const char* names[] = {"Its nozzle", "Its middle", "Its intake"};
      int anchor = p->thruster.anchor == "middle" ? 1 : p->thruster.anchor == "intake" ? 2 : 0;
      if (Choice("##engineanchor", names, 3, &anchor)) p->thruster.anchor = anchor == 1 ? "middle" : anchor == 2 ? "intake" : "", all = {true, true};
      Gap(10);
    }
    Both(&all, DetailOf(&p->detail));
    Gap(10);
    if (SwitchCard("Mirror", "The same on the unit's other side.", &p->mirror)) all = {true, true};
    return all;
  }
  // The unit's old engine where this one is: taken away (what hangs together there), or back.
  void OldEngine(const maptool::UnitPart& p, float thick) {
    const render::Model* model = picture->world()->models.Unit(partsOf);
    const int on = p.points.empty() ? -1 : p.points.front().bone;
    if (!model || on < 0 || on >= static_cast<int>(model->bones.size()) || Same(model->bones[static_cast<size_t>(on)].name, partsOf)) return;  // (set on the hull by hand: what is there is no engine)
    uint32_t away = 0;
    for (const maptool::UnitPart& q : commands->PartsOf(partsOf)->parts) {
      if (!q.old || q.piece != "none" || q.points.size() != p.points.size()) continue;
      bool here = true;
      for (size_t i = 0; i < p.points.size(); ++i) {
        const Vec3 d = q.points[i].at - p.points[i].at;
        here = here && std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) * model->scale < std::max(thick, 0.01f) * 1.5f;
      }
      if (here) away = q.id;
    }
    if (Button(away ? "Old engine back" : "Take the old engine away", {.enabled = !commands->Busy(), .width = -1})) {
      std::vector<Vec3> places;
      for (const maptool::PaintPoint& q : p.points) places.push_back(q.at);
      if (away) Run("part_remove", "{\"id\":" + std::to_string(away) + "}");
      else Run("part_replace", "{\"piece\":\"none\",\"from\":\"nearest\",\"mirror\":" + std::string(p.mirror ? "true" : "false") + "," + PlacesText(places) + "}");
    }
    Tip(away ? "The part of the unit that was here before" : "The unit's own part here goes, with what sits on it, so that the new one shows. Look at the result: on some units more hangs on it");
    Gap(10);
  }
  // Adding one: at an exhaust of the unit (its nozzle's end there), at all that have none, or by a click on the hull.
  void EnginesPanel(const maptool::KitPiece& piece) {
    const std::string start = "{\"kit\":" + maptool::Quoted(partKit) + ",\"preset\":" + maptool::Quoted(partPiece) + "," + EngineValues(partInks[kThruster], true);
    const auto chosen = [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1, engineTab = 0; };
    if (exhaustsOf == partsOf && !exhausts.empty()) {
      Heading("Put it at");
      std::string free;
      for (const Exhaust& e : exhausts) {
        if (!e.engine) free += (free.empty() ? "" : ",") + maptool::Quoted(e.bone);
        if (!Row(("##exhaust" + e.bone).c_str(), PartName(e.bone), e.engine ? "Has one" : e.ahead ? "Points ahead" : "", false) || commands->Busy()) continue;
        if (e.engine) partChosen = e.engine, partHow = 1, engineTab = 0;
        else Run("part_thruster", start + ",\"exhaust\":" + maptool::Quoted(e.bone) + "}", chosen);
      }
      Gap(8);
      if (Button("At every exhaust without one", {.enabled = !free.empty() && !commands->Busy(), .width = -1})) Run("part_thruster", start + ",\"exhaust\":[" + free + "]}", chosen);
      Gap(6);
      Hint("Or click on the unit to set one by hand. The marks show its exhausts, the arrow the way it flies.");
    } else {
      Gap(12);
      Hint("Click on the unit to set one.");
    }
    Heading(piece.title.c_str());
    EngineSliders(piece, &partInks[kThruster], true);
  }
  // Its sections as a row, the nozzle's on the right: a click chooses one.
  void EngineSections(const maptool::Kit& kit, const maptool::KitPiece& piece, const maptool::UnitPart& p) {
    const std::vector<maptool::ThrusterSection>& all = p.thruster.sections.empty() ? piece.thruster.sections : p.thruster.sections;
    const int count = static_cast<int>(all.size());
    if (!count) return;
    if (engineSectionOf != p.id) engineSectionOf = p.id, engineSection = count - 1;
    engineSection = std::clamp(engineSection, 0, count - 1);
    const auto endOf = [](const maptool::ThrusterSection& s) { return s.wideEnd > 0 ? s.wideEnd : s.shape == "petals" ? s.wide * (0.55f + 0.45f * s.open) : s.wide; };
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wide = Room(), high = S(64), gap = S(3);
    float sum = 0, most = 0.1f;
    for (const maptool::ThrusterSection& s : all) sum += std::sqrt(std::max(s.length, 0.05f)), most = std::max({most, s.wide, endOf(s)});
    ImGui::InvisibleButton("##enginesections", ImVec2(wide, high));
    Known("##enginesections");
    const bool over = ImGui::IsItemHovered();
    const float mouse = ImGui::GetIO().MousePos.x;
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, ImVec2(at.x + wide, at.y + high), Ink(0.05f), S(kRoundInside));
    const float room = wide - S(16) - gap * static_cast<float>(count - 1), least = std::min(S(9), room / static_cast<float>(count)), share = (room - least * static_cast<float>(count)) / sum;
    float x = at.x + S(8);
    int under = -1;
    for (int i = 0; i < count; ++i) {
      const maptool::ThrusterSection& s = all[static_cast<size_t>(i)];
      const float w = least + share * std::sqrt(std::max(s.length, 0.05f)), middle = at.y + high / 2;
      if (mouse < x + w + gap / 2 && under < 0) under = i;
      const float a = std::max(s.wide / most, 0.12f) * (high / 2 - S(8)), b = std::max(endOf(s) / most, 0.12f) * (high / 2 - S(8));
      const ImU32 fill = s.shape == "light" ? look.theme->accent : Ink(i == under && over ? 0.4f : 0.25f);
      list->AddQuadFilled(ImVec2(x, middle - a), ImVec2(x + w, middle - b), ImVec2(x + w, middle + b), ImVec2(x, middle + a), fill);
      KnownAt("section", static_cast<size_t>(i) + 1, ImVec2(x + w / 2, middle));
      if (i == engineSection) list->AddRect(ImVec2(x - S(2), at.y + S(3)), ImVec2(x + w + S(2), at.y + high - S(3)), look.theme->accent, S(4), S(2));
      x += w + gap;
    }
    if (under < 0) under = count - 1;
    if (ImGui::IsItemActivated()) engineSection = under;
    Tip("From its intake to its nozzle");
    const std::string id = "\"id\":" + std::to_string(p.id);
    auto one = [&](const char* more) { Run("part_thruster_section", "{" + id + ",\"section\":" + std::to_string(engineSection + 1) + more + "}"); };
    Gap(8);
    const float half = (Room() / look.scale - 8) / 2;
    if (Button("Add one before it", {.enabled = count < 24 && !commands->Busy(), .width = half})) one(",\"insert\":true,\"shape\":\"collar\"");
    ImGui::SameLine(0, S(8));
    if (Button("Drop it", {.enabled = count > 1 && !commands->Busy(), .width = -1})) one(",\"remove\":true"), engineSection = std::max(engineSection - 1, 0);
    if (engineSection >= count) return;
    if (!dragging && !commands->Busy()) engineEdit = all[static_cast<size_t>(engineSection)];
    maptool::ThrusterSection& s = engineEdit;
    Slid slid;
    Heading("This section");
    const struct {
      const char *shape, *name;
    } shapes[] = {{"intake", "Intake"}, {"casing", "Casing"}, {"collar", "Collar"}, {"light", "Light"}, {"fins", "Fins"}, {"vents", "Vents"}, {"cowl", "Cowl"}, {"nozzle", "Nozzle"}, {"petals", "Petals"}, {"claws", "Claws"}, {"ducts", "Ducts"}};
    const float fourth = (Room() / look.scale - 24) / 4;
    for (int i = 0; i < 11; ++i) {
      if (i % 4) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (Button(shapes[i].name, {.on = s.shape == shapes[i].shape, .width = fourth}) && s.shape != shapes[i].shape) s.shape = shapes[i].shape, s.face.clear(), s.count = s.depth = s.raise = 0, slid = {true, true};
    }
    const bool intake = s.shape == "intake", opening = s.shape == "nozzle" || s.shape == "petals" || s.shape == "claws" || s.shape == "ducts";
    Heading("Its cross-section");
    const char* forms[] = {"As before", "Round", "Box", "Octagon"};
    const char* formWords[] = {"", "round", "box", "octagon"};
    auto formOf = [&](const std::string& word) {
      for (int i = 1; i < 4; ++i)
        if (word == formWords[i]) return i;
      return 0;
    };
    int form = formOf(s.form), formEnd = formOf(s.formEnd);
    if (Choice("##engineform", forms, 4, &form)) s.form = formWords[form], slid = {true, true};
    Gap(6);
    const char* ends[] = {"The same", "Round", "Box", "Octagon"};
    if (Choice("##engineformend", ends, 4, &formEnd)) s.formEnd = formWords[formEnd], slid = {true, true};
    Tip("At its end, so that a box can run into a round");
    Gap(10);
    const SliderLook widths{.unit = "%", .as = 100, .bySquare = true, .plain = 1};
    Both(&slid, Slider("Length", &s.length, 0.02f, 20, widths));
    Tip("In the body's widths");
    Both(&slid, Slider("Wide", &s.wide, 0.05f, 10, widths));
    auto orAs = [&](const char* label, float* v, float as, const char* tip) {  // (0: as something else is)
      float is = *v > 0 ? *v : as;
      const Slid e = Slider(label, &is, 0.05f, 10, widths);
      if (e.changed) *v = is;
      Tip(tip);
      Both(&slid, e);
    };
    orAs("High", &s.high, s.wide, "As high as wide until you change it");
    orAs("Wide at its end", &s.wideEnd, endOf(s), "As it begins until you change it; petals: by how open they are");
    orAs("High at its end", &s.highEnd, s.wideEnd > 0 ? s.wideEnd : s.high > 0 ? s.high : s.wide, "As it begins until you change it");
    if (s.form == "box" || s.formEnd == "box") Both(&slid, Slider("Cut corners", &s.corner, 0, 0.95f, {.unit = "%", .as = 100, .plain = 0.3f}));
    if (s.shape != "nozzle" && s.shape != "light" && s.shape != "cowl") {
      Both(&slid, Slider("How many", &s.count, 0, 48, {.plain = 0}));
      if (s.count > 0) s.count = std::round(s.count);
      Tip(intake ? "Its fan's blades or its grille's bars. 0: as many as usual" : "Ribs, bands, fins, vents, petals, claws or ducts. 0: as many as usual");
    }
    if (intake || opening || s.shape == "fins" || s.shape == "cowl") {
      Both(&slid, Slider(s.shape == "fins" ? "Standing out" : s.shape == "claws" ? "Reach past its end" : s.shape == "cowl" ? "Reach back" : "Depth", &s.depth, 0, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 0}));
      Tip("In the body's widths. 0: as usual");
    }
    if (s.shape == "casing" || s.shape == "cowl" || s.shape == "collar") {
      Both(&slid, Slider(s.shape == "collar" ? "Grooves" : "Raised", &s.raise, 0, 1, {.unit = "%", .as = 100, .plain = 0}));
      Tip("0: as usual");
    }
    if (s.shape == "petals" || s.shape == "claws") Both(&slid, Slider(s.shape == "petals" ? "Open" : "Tips curl in", &s.open, 0, 1, {.unit = "%", .as = 100, .plain = 0.5f}));
    if (intake || s.shape == "ducts") {
      Both(&slid, Slider("Rake", &s.rake, -2, 2, {.unit = "%", .as = 100, .plain = 0}));
      Tip(intake ? "Its top reaches so far ahead of its foot" : "Each duct reaches so far past the one below");
    }
    if (intake || s.shape == "vents") {
      Gap(6);
      bool lit = s.lit > 0.5f;
      if (SwitchCard("Lit", intake ? "Its well glows." : "The bed under its louvres glows.", &lit)) s.lit = lit ? 1.0f : 0.0f, slid = {true, true};
    }
    if (intake || opening) {
      Heading("Its opening shows");
      const char* first[] = {"Its own", "Dark", "Glow"};
      const char* second[] = {intake ? "Fan" : "Vanes", intake ? "Grille" : "Holder", "Cone"};
      const char* faces[] = {"", "dark", "glow", intake ? "fan" : "vanes", intake ? "grille" : "holder", "cone"};
      int face = 0;
      for (int i = 1; i < (intake ? 6 : 5); ++i)
        if (s.face == faces[i]) face = i;
      int a = face < 3 ? face : -1, b = face >= 3 ? face - 3 : -1;
      if (Choice("##engineface", first, 3, &a)) s.face = faces[a], slid = {true, true};
      Gap(6);
      if (Choice("##engineface2", second, intake ? 3 : 2, &b)) s.face = faces[3 + b], slid = {true, true};
      Tip(intake ? "What stands in its mouth" : "Holder: a flame holder and a tail cone");
    }
    Both(&slid, ToneOf(kit, "Tone of this section", &s.tone));
    Both(&slid, ToneOf(kit, "Its ribs, fins and rims", &s.trim));
    if (intake || opening) Both(&slid, ToneOf(kit, "Its opening's walls", &s.inside));
    const std::string values = maptool::ThrusterSectionJson(s);  // ({...})
    if (values.size() > 2) Send("part_thruster_section", id + ",\"section\":" + std::to_string(engineSection + 1) + "," + values.substr(1, values.size() - 2), slid);
  }

  // --- an engine's flame: shown at its nozzles while its tab is open, kept with the engine (part_flame) ---

  struct FlameEdit {  // one engine's flame, every value said (the answer's)
    std::string preset;
    float core[3] = {1, 1, 1}, edge[3] = {0.4f, 0.6f, 1}, tip[3] = {1, 0.5f, 0.2f};
    float length = 6, width = 1, shock = 0, flicker = 1, haze = 1, light = 1, idle = 0.35f, bright = 1, mouth = 0;
    bool own = false;  // it has values of its own beside its preset's
  };
  JsonValue flames;                    // part_flame's last answer
  std::string flamesOf, flamesDrawn;   // the unit it was asked for; the unit whose flames are drawn
  uint64_t flamesAt = 0;               // the change it was asked after
  bool flamesOn = true;                // drawn while the tab is open
  float flamePower = 1, flamePowerSent = 1;
  FlameEdit flameEdit;
  uint32_t flameEditOf = 0;
  // The engine chosen under Change, with its flame's tab open.
  bool FlameTab() const {
    if (!Parts() || partHow != 1 || engineTab != 2 || !partChosen) return false;
    const std::shared_ptr<const maptool::UnitParts> now = commands->PartsOf(partsOf);
    const maptool::UnitPart* p = now->Part(partChosen);
    const maptool::Kit* kit = p && !p->old ? KitNamed(p->kit) : nullptr;
    const maptool::KitPiece* piece = kit ? kit->Piece(p->piece) : nullptr;
    return piece && KindOf(*piece) == kThruster;
  }
  void TakeFlames(const JsonValue& v) {
    flames = v, flamesAt = commands->LastChange().number;  // (asked once for this state, whatever the command counts as)
    if (!dragging) flameEditOf = 0;
  }
  // The flames are drawn while an engine's flame tab is open and its switch is on; their values are asked again after every change.
  void FlamesKeep() {
    if (commands->Busy() || dragging) return;
    const bool tab = FlameTab();
    const std::string wanted = tab && flamesOn ? partsOf : "";
    const auto took = [this](const JsonValue& v) { TakeFlames(v); };
    if (flamesDrawn != wanted) {
      const std::string was = std::exchange(flamesDrawn, wanted);
      if (!wanted.empty()) flamesOf = wanted, flamePowerSent = flamePower, Run("part_flame", "{\"show\":true,\"power\":" + Number(flamePower) + ",\"unit\":" + maptool::Quoted(wanted) + "}", took);
      else if (commands->UnitShown() == was) Run("part_flame", "{\"show\":false,\"unit\":" + maptool::Quoted(was) + "}");
      return;
    }
    if (!tab) return;
    if (!wanted.empty() && flamePowerSent != flamePower) return flamePowerSent = flamePower, Run("part_flame", "{\"power\":" + Number(flamePower) + ",\"unit\":" + maptool::Quoted(partsOf) + "}", took);
    if (flamesOf == partsOf && flamesAt == commands->LastChange().number) return;
    flamesOf = partsOf, flamesAt = commands->LastChange().number;
    Run("part_flame", "{\"unit\":" + maptool::Quoted(partsOf) + "}", took);
  }
  static std::string FlameName(const std::string& preset) {  // "uef_lift": "UEF lift"
    if (preset == "own") return "The unit's own";
    const size_t cut = preset.find('_');
    std::string faction = preset.substr(0, cut), rest = cut == std::string::npos ? "" : preset.substr(cut + 1);
    if (faction == "uef") faction = "UEF";
    else if (!faction.empty()) faction[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(faction[0])));
    std::replace(rest.begin(), rest.end(), '_', ' ');
    return rest.empty() ? faction : faction + " " + rest;
  }
  void EngineFlame(const maptool::UnitPart& p) {
    if (SwitchCard("Show the flames", "At every engine of the unit, while this tab is open.", &flamesOn)) flameEditOf = 0;
    if (flamesOn) {
      Gap(8);
      Slider("Power", &flamePower, 0, 1, {.unit = "%", .as = 100, .plain = 1});
      Tip("From at rest to full power. It is only how they are shown");
    }
    if (flamesOf != partsOf) return Gap(10), Hint("One moment.");
    if (flameEditOf != p.id) {
      const JsonValue* mine = nullptr;
      for (const JsonValue& f : flames["flames"].items)
        if (static_cast<uint32_t>(f["id"].NumberOr(0)) == p.id) mine = &f;
      if (!mine) return Gap(10), Hint("One moment.");
      const JsonValue& f = *mine;
      FlameEdit e;
      e.preset = f["preset"].StringOr("own");
      HexColour(f["core"].StringOr(""), e.core), HexColour(f["edge"].StringOr(""), e.edge), HexColour(f["tip"].StringOr(""), e.tip);
      const auto number = [&f](const char* name, float otherwise) { return static_cast<float>(f[name].NumberOr(otherwise)); };
      e.length = number("length", 6), e.width = number("width", 1), e.shock = number("shock", 0), e.flicker = number("flicker", 1), e.haze = number("haze", 1), e.light = number("light", 1), e.idle = number("idle", 0.35f), e.bright = number("bright", 1);
      e.mouth = number("nozzle_wide", 0);
      const JsonValue& own = f["own"];
      for (const char* name : {"core", "edge", "tip"}) e.own = e.own || !own[name].StringOr("").empty();
      for (const char* name : {"length", "width"}) e.own = e.own || own[name].NumberOr(0) > 0;
      for (const char* name : {"shock", "flicker", "haze", "light", "idle", "bright"}) e.own = e.own || own[name].NumberOr(-1) >= 0;
      flameEdit = e, flameEditOf = p.id;
    }
    FlameEdit& e = flameEdit;
    const std::string id = "\"id\":" + std::to_string(p.id);
    Heading("It burns as");
    const std::vector<JsonValue>& presets = flames["presets"].items;
    const float third = (Room() / look.scale - 16) / 3;
    for (size_t i = 0; i < presets.size(); ++i) {
      const std::string name = presets[i].StringOr("");
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      const bool on = e.preset == name;
      if (Button(FlameName(name).c_str(), {.on = on, .enabled = !commands->Busy(), .width = third}) && (!on || e.own)) Run("part_flame", "{" + id + ",\"preset\":" + maptool::Quoted(name) + "}", [this](const JsonValue& v) { TakeFlames(v); });
      if (name == "own") Tip("The colours of this unit's own exhaust in the game");
      else if (on && e.own) Tip("Click to take its own values away again");
    }
    Heading("Its colours");
    const auto colour = [&](const char* label, const char* name, float* rgb, const char* tip) {
      const Slid c = Colour(label, rgb, rgb, "");
      Tip(tip);
      if (rgb[0] >= 0) Send("part_flame", id + ",\"" + name + "\":" + maptool::Quoted(Hex(rgb)), c);
    };
    colour("Its hot middle", "core", e.core, "The core, where it leaves the nozzle");
    colour("Its body", "edge", e.edge, "The flame round the core");
    colour("Its far end", "tip", e.tip, "The fringe it fades into");
    Heading("Its shape");
    const auto value = [&](const char* label, const char* name, float* v, float low, float high, const SliderLook& how, const char* tip) {
      const Slid s = Slider(label, v, low, high, how);
      if (tip[0]) Tip(tip);
      Send("part_flame", id + ",\"" + name + "\":" + Number(*v), s);
    };
    // (lengths in the nozzle's widths; shown as they are on the unit)
    const bool sized = e.mouth > 0;
    value("Length", "length", &e.length, 0.5f, 40, {.unit = sized ? "cm" : "", .as = sized ? e.mouth * 100 : 1, .digits = sized ? 0 : 1, .bySquare = true, .plain = 6}, "At full power");
    value("Width", "width", &e.width, 0.2f, 4, {.unit = sized ? "cm" : "", .as = sized ? e.mouth * 100 : 1, .digits = 1, .bySquare = true, .plain = 1}, "");
    value("At rest", "idle", &e.idle, 0, 1, {.unit = "%", .as = 100, .plain = 0.35f}, "How much of its length is left when the engine idles");
    value("Shock diamonds", "shock", &e.shock, 0, 1, {.unit = "%", .as = 100, .plain = 0}, "The bright knots of a jet at full power");
    Heading("Its life");
    value("Brightness", "bright", &e.bright, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}, "");
    value("Flicker", "flicker", &e.flicker, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}, "");
    value("Heat haze", "haze", &e.haze, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}, "How much the air behind it bends");
    value("Its light", "light", &e.light, 0, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}, "On the hull and the ground");
    Gap(10);
  }

  // --- wings, fins, canards and blades: a planform with a profile (part_wing) ---

  int wingTab = 0, wingFrom = 0;  // wingFrom: a new one takes its piece's shape, or the original's outline between two clicks
  maptool::WingShape wingEdit;
  bool wingTwin = true;
  std::vector<ImVec2> wingClicks;  // the root clicked, while the original's outline is copied
  render::Camera wingView;
  int wingGrab = -1;               // the outline's dot held: station * 2, + 1 its trailing one
  float wingMost[2] = {1, 1};      // the Span and Chord sliders' right ends, held while one is dragged (else they ran away with it)
  // What part_wing takes of a wing's shape: all of it, so that it is what the panel shows.
  static std::string WingValues(const maptool::WingShape& s) {
    std::string all = maptool::WingJson(s);
    all = all.substr(1, all.size() - 2);
    // (an empty list of stations is refused; its plan, sent with it, takes them away)
    if (const size_t none = all.rfind(",\"stations\":[]"); s.stations.empty() && none != std::string::npos) all.erase(none);
    return all;
  }
  // Adding one: a click where its root's front corner lies; or two on the original's own wing, whose outline it takes.
  void WingsPanel(const maptool::KitPiece& piece) {
    Heading(piece.title.c_str());
    const char* ways[] = {"Its own shape", "The original's"};
    if (Choice("##wingfrom", ways, 2, &wingFrom)) wingClicks.clear();
    Tip("The original's: it takes the outline, the size and the place of a wing the unit already has");
    Gap(8);
    Hint(wingFrom == 0 ? "Click on the unit where the front corner of its root lies. It goes out to that side."
         : wingClicks.empty() ? "Click on the original's wing where it leaves the body, a little outside it."
                              : "Now click on that wing's tip.");
    Gap(8);
    SwitchCard("Its twin too", "The same on the unit's other side. Off for a fin in the middle.", &wingTwin);
  }
  void AddWingMouse(ImVec2 m, bool free, bool clicked) {
    maptool::MapCommands::HullPoint hull;
    const bool over = free && commands->HullAt(m.x, m.y, Window().x, Window().y, &hull) && hull.unit == partsOf;
    if (!wingClicks.empty() && !SameView(wingView, commands->camera)) wingClicks.clear(), Say("The view moved: click its root again.");
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    for (const ImVec2& c : wingClicks) list->AddCircleFilled(c, S(4), IM_COL32_WHITE), list->AddLine(c, m, IM_COL32(255, 255, 255, 150), S(1.5f));
    if (over) list->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
    if (!clicked) return;
    if (!over) return Say("Click on the unit itself.");
    if (commands->Busy()) return;
    const std::string start = "{\"kit\":" + maptool::Quoted(partKit) + ",\"preset\":" + maptool::Quoted(partPiece) + ",\"mirror\":" + (wingTwin ? "true" : "false");
    const auto chosen = [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1, wingTab = 0; };
    if (wingFrom == 0) return Run("part_wing", start + ",\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow() + "}", chosen);
    if (wingClicks.empty()) return wingView = commands->camera, wingClicks.push_back(m);
    const ImVec2 root = wingClicks[0];
    wingClicks.clear();
    Run("part_wing", start + ",\"copy\":true,\"pixels\":[" + Pixel(root.x, root.y) + "," + Pixel(m.x, m.y) + "]" + PartWindow() + "}", [this, chosen](const JsonValue& v) {
      chosen(v);
      const float span = static_cast<float>(v["length"].NumberOr(0));
      if (span < PaintSize() * 0.06f) Say("This wing came out only " + std::to_string(std::max(1L, std::lround(span * 100))) + " cm long. Undo, and click the old wing itself: where it leaves the body, then its tip.", true);
    });
  }
  // Its outline seen from above, its root on the left and its leading edge at the top: the dots are dragged, a double click adds or takes one.
  Slid WingOutline(maptool::WingShape* s, float span, float chord) {
    Slid slid;
    std::vector<maptool::WingStation> shown = s->stations;
    const bool own = shown.size() >= 2;
    if (!own) {  // (its plan's, at five places)
      shown.clear();
      for (int i = 0; i < 5; ++i) {
        const float u = static_cast<float>(i) / 4;
        shown.push_back({u, maptool::WingLead(*s, span, chord, u) / std::max(chord, 1e-4f), 1 - (1 - s->taper) * (s->plan == "delta" ? u : std::pow(u, 1 + 0.5f * std::max(s->curve, 0.0f)))});
      }
    }
    float low = 0, high = 1;
    for (const maptool::WingStation& t : shown) low = std::min(low, t.lead), high = std::max(high, t.lead + t.chord);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wide = Room(), tall = S(150), edge = S(12);
    ImGui::InvisibleButton("##wingoutline", ImVec2(wide, tall));
    Known("##wingoutline");
    const bool hovered = ImGui::IsItemHovered(), pressed = ImGui::IsItemActivated(), held = ImGui::IsItemActive();
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, ImVec2(at.x + wide, at.y + tall), Ink(0.05f), S(kRoundInside));
    // (true to its shape: one scale for its span and its chords)
    const float each = std::min((wide - edge * 2) / std::max(span, 1e-4f), (tall - edge * 2) / std::max((high - low) * chord, 1e-4f));
    const float left = at.x + (wide - span * each) / 2, top = at.y + (tall - (high - low) * chord * each) / 2;
    const auto place = [&](float u, float back) { return ImVec2(left + u * span * each, top + (back - low) * chord * each); };
    std::vector<ImVec2> line;
    for (const maptool::WingStation& t : shown) line.push_back(place(t.at, t.lead));
    for (size_t i = shown.size(); i-- > 0;) line.push_back(place(shown[i].at, shown[i].lead + shown[i].chord));
    list->AddConcavePolyFilled(line.data(), static_cast<int>(line.size()), Ink(0.16f));  // (a hooked one is not convex)
    list->AddPolyline(line.data(), static_cast<int>(line.size()), Ink(0.6f), S(1.5f), ImDrawFlags_Closed);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int under = -1;
    float nearest = S(11) * S(11);
    for (size_t i = 0; i < shown.size(); ++i)
      for (int e = 0; e < 2; ++e) {
        const ImVec2 dot = place(shown[i].at, shown[i].lead + (e ? shown[i].chord : 0));
        const float far = (dot.x - mouse.x) * (dot.x - mouse.x) + (dot.y - mouse.y) * (dot.y - mouse.y);
        if (hovered && far < nearest) nearest = far, under = static_cast<int>(i) * 2 + e;
      }
    if (pressed) wingGrab = under;
    if (!held && !ImGui::IsItemDeactivated()) wingGrab = -1;
    const int lit = held ? wingGrab : under;
    for (size_t i = 0; i < shown.size(); ++i)
      for (int e = 0; e < 2; ++e) {
        const ImVec2 dot = place(shown[i].at, shown[i].lead + (e ? shown[i].chord : 0));
        const bool on = lit == static_cast<int>(i) * 2 + e;
        KnownAt(e ? "trailing" : "leading", i + 1, dot);
        list->AddCircleFilled(dot, S(on ? 5 : 3.5f), on ? look.theme->accent : IM_COL32_WHITE);
      }
    const float u = std::clamp((mouse.x - left) / std::max(span * each, 1e-4f), 0.0f, 1.0f), back = low + (mouse.y - top) / std::max(chord * each, 1e-4f);
    if (hovered && ImGui::IsMouseDoubleClicked(0)) {
      wingGrab = -1;
      if (under >= 0 && own && shown.size() > 2 && under / 2 > 0 && under / 2 + 1 < static_cast<int>(shown.size())) shown.erase(shown.begin() + under / 2);  // (its root and its tip stay)
      else if (under < 0 && shown.size() < 24) {  // one more, where the outline is there
        size_t next = 1;
        while (next + 1 < shown.size() && shown[next].at < u) ++next;
        const maptool::WingStation &a = shown[next - 1], &b = shown[next];
        const float t = std::clamp((u - a.at) / std::max(b.at - a.at, 1e-4f), 0.05f, 0.95f);
        shown.insert(shown.begin() + static_cast<std::ptrdiff_t>(next), {a.at + (b.at - a.at) * t, a.lead + (b.lead - a.lead) * t, a.chord + (b.chord - a.chord) * t});
      } else return slid;
      s->stations = shown;
      return {true, true};
    }
    if (held && wingGrab >= 0 && wingGrab / 2 < static_cast<int>(shown.size()) && ImGui::IsMouseDragging(0, S(2))) {
      const size_t i = static_cast<size_t>(wingGrab / 2);
      maptool::WingStation& t = shown[i];
      if (i > 0 && i + 1 < shown.size()) t.at = std::clamp(u, std::min(shown[i - 1].at + 0.02f, t.at), std::max(shown[i + 1].at - 0.02f, t.at));  // (stations closer than that stay)
      if (wingGrab % 2) t.chord = std::clamp(back - t.lead, 0.02f, 10.0f);
      else if (i > 0) {  // (its trailing edge stays where it is; its root's front corner is where the wing begins)
        const float end = t.lead + t.chord;
        t.lead = std::clamp(back, -20.0f, end - 0.02f), t.chord = end - t.lead;
      }
      s->stations = shown, slid.changed = true;
    }
    if (ImGui::IsItemDeactivated() && wingGrab >= 0) slid.done = true, wingGrab = -1;
    Gap(4);
    Hint("Its root is on the left, its front at the top. Drag a dot. A double click on the outline adds one, on a dot takes it away.");
    return slid;
  }
  // A wing chosen: its shape, its profile, and what is on it.
  Slid WingChange(const maptool::Kit& kit, const maptool::KitPiece& piece, const maptool::UnitPart& p, maptool::UnitPart* edit, float madeSpan, float madeChord) {
    Slid all;
    if (!dragging && !commands->Busy()) wingEdit = p.wing.plan.empty() ? piece.wing : p.wing;
    maptool::WingShape& s = wingEdit;
    const char* tabs[] = {"Its shape", "Its profile", "On it"};
    Choice("##wingtab", tabs, 3, &wingTab);
    Gap(10);
    const SliderLook percent{.unit = "%", .as = 100}, degrees{.unit = "\xC2\xB0"};
    const auto whole = [&](const char* label, float* v, float most, const char* tip) {
      const Slid w = Slider(label, v, 0, most, {.plain = 0});
      if (w.changed) *v = std::round(*v);
      if (tip[0]) Tip(tip);
      Both(&all, w);
    };
    const auto words = [&](const char* id, const char* const* names, const char* const* values, int count, std::string* word) {
      int now = 0;
      for (int i = 1; i < count; ++i)
        if (*word == values[i]) now = i;
      if (Choice(id, names, count, &now)) *word = values[now], all = {true, true};
    };
    const float times = std::max(edit->size, 0.05f), span = s.span > 0 ? s.span : madeSpan > 0 ? madeSpan / times : PaintSize() * 0.25f, chord = s.chord > 0 ? s.chord : madeChord > 0 ? madeChord / times : span * 0.45f;
    if (wingTab == 0) {
      Both(&all, WingOutline(&s, span, chord));
      Gap(8);
      const struct {
        const char *plan, *name;
      } plans[] = {{"straight", "Straight"}, {"trapezoid", "Trapezoid"}, {"swept", "Swept"}, {"delta", "Delta"}, {"forward", "Forward"}, {"crescent", "Crescent"}, {"blade", "Blade"}};
      const bool byHand = s.stations.size() >= 2;
      const float fourth = (Room() / look.scale - 24) / 4;
      for (int i = 0; i < 7; ++i) {
        if (i % 4) ImGui::SameLine(0, S(8));
        else if (i) Gap(8);
        const bool on = !byHand && s.plan == plans[i].plan;
        if (Button(plans[i].name, {.on = on, .enabled = !commands->Busy(), .width = fourth}) && !on) Run("part_wing", "{\"id\":" + std::to_string(p.id) + ",\"plan\":" + maptool::Quoted(plans[i].plan) + "}");
      }
      if (byHand) Gap(6), Hint("Its outline is drawn by hand. A plan takes its place.");
      Gap(10);
      if (!dragging) wingMost[0] = std::max(PaintSize() * 1.5f, span * 2), wingMost[1] = std::max(PaintSize() * 1.5f, chord * 2);
      float is = span;
      const Slid longer = Slider("Span", &is, 0.02f, wingMost[0], {.unit = "cm", .as = 100, .bySquare = true, .plain = PaintSize() * 0.25f});
      if (longer.changed) s.span = is;
      Tip("From its root to its tip");
      Both(&all, longer);
      is = chord;
      const Slid deeper = Slider("Chord", &is, 0.02f, wingMost[1], {.unit = "cm", .as = 100, .bySquare = true, .plain = span * 0.45f});
      if (deeper.changed) s.chord = is;
      Tip("Its root, from front to back");
      Both(&all, deeper);
      is = span / std::max(chord, 0.001f);
      const Slid slimmer = Slider("Span to chord", &is, 0.3f, 8, {.digits = 1, .bySquare = true, .plain = s.plan == "delta" ? 1.1f : 2.2f});
      if (slimmer.changed) s.aspect = is, s.chord = 0;  // (the chord then follows the span)
      Tip("How slim it is: its span against its chord. About 1: a broad Cybran plate");
      Both(&all, slimmer);
      if (!byHand) {
        Both(&all, Slider("Taper", &s.taper, 0.02f, 3, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}));
        Tip("Its tip's chord against its root's");
        Both(&all, Slider("Sweep", &s.sweep, -70, 75, {.unit = "\xC2\xB0", .plain = 0}));
        Tip("Its leading edge, back; below 0 forward");
        Both(&all, Slider("Bow", &s.curve, -3, 3, {.digits = 1, .plain = 0}));
        Tip("How its leading edge bows: 1 a crescent, 2 with a forward sweep a blade");
        whole("Straight pieces", &s.steps, 6, "A bowed edge made of so many straight pieces, as the Cybran build. 0: smooth");
      }
      whole("Saw teeth", &s.teeth, 6, "Cut into its trailing edge");
      if (s.teeth > 0.5f) Both(&all, Slider("Their depth", &s.tooth, 0.05f, 0.7f, percent));
      whole("More blades", &s.blades, 3, "Fanned behind it, each shorter, lower and swung further back");
      Heading("How it stands");
      Both(&all, Slider("Rise", &s.dihedral, -90, 90, {.unit = "\xC2\xB0", .plain = 0}));
      Tip("Up from level. 90: it stands, a fin");
      Both(&all, Slider("Twist", &s.twist, -30, 30, {.unit = "\xC2\xB0", .plain = 0}));
      Tip("Its tip's nose up");
      Both(&all, Slider("Pitch", &s.pitch, -45, 45, {.unit = "\xC2\xB0", .plain = 0}));
      Tip("All of it nose up");
      const bool folded = s.fold > 0;
      Both(&all, Slider("Fold at", &s.fold, 0, 0.95f, {.unit = "%", .as = 100, .plain = 0}));
      if (!folded && s.fold > 0 && s.foldAngle == 0) s.foldAngle = 30;  // (a fold begun bends at once, by the Fold slider's own first value)
      Tip("From this share of its span on it bends. 0: no fold");
      if (s.fold > 0) Both(&all, Slider("Fold", &s.foldAngle, -80, 80, {.unit = "\xC2\xB0", .plain = 30})), Tip("Down; below 0 up");
      Both(&all, Slider("Swing", &edit->turn, -180, 180, {.unit = "\xC2\xB0", .plain = 0}));
      Tip("All of it swung back round its root");
      Both(&all, Slider("Lift", &edit->lift, -span, span, {.unit = "cm", .as = 100, .digits = 1, .plain = 0}));
      Both(&all, Slider("Into the body", &s.sink, 0, 0.5f, {.unit = "%", .as = 100, .plain = 0.04f}));
      Tip("How far its root reaches into the body, of its span");
      Both(&all, Slider("Size", &edit->size, 0.1f, 10, {.unit = "%", .as = 100, .bySquare = true, .plain = 1}));
      Gap(6);
      if (SwitchCard("Its twin too", "The same on the unit's other side.", &edit->mirror)) all = {true, true};
    } else if (wingTab == 1) {
      Heading("Its edges");
      const char* edges[] = {"Round", "Sharp", "Chisel"};
      const char* edgeWords[] = {"", "sharp", "chisel"};
      words("##wingedge", edges, edgeWords, 3, &s.edge);
      Tip("Sharp: a diamond. Chisel: flat, with a bevel up from its under side's front");
      Gap(10);
      Both(&all, Slider("Thickness", &s.thick, 0.01f, 0.6f, {.unit = "%", .as = 100, .bySquare = true, .plain = 0.09f}));
      Tip("A share of its chord");
      Both(&all, Slider("At its tip", &s.thickTip, 0, 0.6f, {.unit = "%", .as = 100, .bySquare = true, .plain = 0}));
      Tip("0: as at its root");
      Both(&all, Slider("Thickest at", &s.crown, 0.15f, 0.7f, {.unit = "%", .as = 100, .plain = 0.35f}));
      Tip("How far back from its leading edge");
      Heading("Its tip");
      const char* tips[] = {"Plain", "Light", "Pod", "Fence", "Claw"};
      const char* tipWords[] = {"", "light", "pod", "fence", "claw"};
      words("##wingtip", tips, tipWords, 5, &s.tip);
      Tip("Light: a lamp in a housing. Fence: a small fin across it. Claw: drawn out into a hook");
      Heading("Its root");
      const char* roots[] = {"Plain", "Fillet"};
      const char* rootWords[] = {"", "fillet"};
      words("##wingroot", roots, rootWords, 2, &s.root);
      Tip("Fillet: wider and thicker where it meets the body");
      Gap(10);
      Both(&all, DetailOf(&edit->detail));
    } else {
      Heading("Along its edges");
      Both(&all, Slider("Leading strip", &s.lead, 0, 0.4f, {.unit = "%", .as = 100, .plain = 0}));
      Both(&all, Slider("Trailing strip", &s.trail, 0, 0.4f, {.unit = "%", .as = 100, .plain = 0}));
      Heading("Its field");
      Both(&all, Slider("From the outline", &s.field, 0, 0.3f, {.unit = "%", .as = 100, .digits = 1, .plain = 0}));
      Tip("A field in the army's colour, so far inside its outline. 0: none");
      if (s.field > 0) {
        Both(&all, Slider("Corners cut", &s.fieldCut, 0, 0.2f, {.unit = "%", .as = 100, .digits = 1, .plain = 0}));
        whole("Lines in it", &s.lines, 3, "Raised lines that follow the field");
        bool under = s.belly > 0.5f;
        if (SwitchCard("On its under side too", "The field and its lines.", &under)) s.belly = under ? 1.0f : 0.0f, all = {true, true};
      }
      Heading("Its panels");
      Both(&all, Slider("Second tone from", &s.split, 0, 0.9f, {.unit = "%", .as = 100, .plain = 0}));
      Tip("Its upper side in two bands: behind this share of its chord it wears its field's tone. 0: one tone");
      whole("Lines along", &s.along, 8, "From root to tip");
      whole("Lines across", &s.across, 12, "From front to back");
      whole("Circuit traces", &s.circuit, 6, "From root to tip along its outline, each with a jog, a branch and pads at its ends");
      whole("Slits", &s.slits, 16, "A comb of short ones ahead of its trailing edge");
      whole("Lamps", &s.lamps, 6, "Small ones in housings behind its leading edge, from its tip inward");
      bool rivets = s.rivets > 0.5f;
      if (SwitchCard("Rivets", "Round its outline.", &rivets)) s.rivets = rivets ? 1.0f : 0.0f, all = {true, true};
      Gap(8);
      Both(&all, Slider("Flap", &s.flap, 0, 0.8f, {.unit = "%", .as = 100, .plain = 0}));
      Tip("Inboard, over so much of its span. It is drawn, it does not move");
      Both(&all, Slider("Aileron", &s.aileron, 0, 0.8f, {.unit = "%", .as = 100, .plain = 0}));
      Tip("Outboard, the same");
      if (s.flap > 0 || s.aileron > 0) Both(&all, Slider("Their chord", &s.surface, 0.08f, 0.5f, {.unit = "%", .as = 100, .plain = 0.24f}));
      Both(&all, ToneOf(kit, "Its tone", &s.tone));
      Both(&all, ToneOf(kit, "Its lines and rivets", &s.trim));
      if (s.lead > 0) Both(&all, ToneOf(kit, "Its leading strip", &s.leadTone));
      if (s.trail > 0) Both(&all, ToneOf(kit, "Its trailing strip", &s.trailTone));
      if (s.field > 0 || s.split > 0) Both(&all, ToneOf(kit, s.field > 0 ? "Its field" : "Its second tone", &s.fieldTone));
    }
    Send("part_wing", "\"id\":" + std::to_string(p.id) + ",\"size\":" + Number(edit->size) + ",\"turn\":" + Number(edit->turn) + ",\"lift\":" + Number(edit->lift) + ",\"detail\":" + Number(std::max(edit->detail, 0.0f)) + ",\"mirror\":" + (edit->mirror ? "true" : "false") + "," + WingValues(s), all);
    return all;
  }

  // --- old parts: what of the unit still wears its old texture, and something new in its place ---

  JsonValue oldSeen;       // part_old's answer
  std::string oldColoured;  // the unit shown in colours
  uint64_t oldSeenOf = 0;  // the change it was made after
  bool oldColours = true, oldHas = false, oldAlike = false, oldMirror = false;
  Vec3 oldPlace;  // the chosen one, on the model
  // Asked again after every change; the colours go when the tab is left.
  void OldKeep() {
    const bool here = Parts() && partHow == 3 && !partsOf.empty() && commands->UnitShown() == partsOf;
    if (!here) oldHas = false;
    const std::string wanted = here && oldColours ? partsOf : "";
    if (commands->Busy()) return;
    if (oldColoured != wanted && wanted.empty()) {
      const std::string was = std::exchange(oldColoured, "");
      if (UnitOf(was)) Run("part_old", "{\"show\":false,\"most\":0,\"unit\":" + maptool::Quoted(was) + "}");
      return;
    }
    const uint64_t change = commands->LastChange().number;
    if (!here || dragging || (oldColoured == wanted && oldSeenOf == change && oldSeen["unit"].StringOr("") == partsOf)) return;
    oldColoured = wanted, oldSeenOf = change;
    oldSeen = JsonValue();
    oldSeen.kind = JsonValue::Object;
    oldSeen.members.emplace_back("unit", JsonValue());
    oldSeen.members[0].second.kind = JsonValue::String, oldSeen.members[0].second.text = partsOf;  // (asked once, whatever the answer)
    Run("part_old", std::string("{\"show\":") + (wanted.empty() ? "false" : "true") + ",\"most\":8}", [this](const JsonValue& v) { oldSeen = v; });
  }
  void Replace(const std::string& piece) {
    Run("part_replace", "{\"kit\":" + maptool::Quoted(partKit) + ",\"piece\":" + maptool::Quoted(piece) + ",\"places\":[[" + Number(oldPlace.x) + "," + Number(oldPlace.y) + "," + Number(oldPlace.z) + "]],\"from\":\"nearest\",\"alike\":" + (oldAlike ? "true" : "false") +
                            ",\"mirror\":" + (oldMirror ? "true" : "false") + "}",
        [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), oldHas = false; });
  }
  static bool CanReplace(const maptool::KitPiece& k) { return KindOf(k) == kPlate || KindOf(k) == kPiece; }
  void OldPartsPanel() {
    Gap(12);
    if (oldHas) {
      Heading("This old part");
      const float half = (Room() - S(8)) / 2 / look.scale;
      if (Button("Clean metal", {.primary = true, .enabled = !commands->Busy(), .width = half})) Replace("same");
      Tip("Its own shape, without the old texture");
      ImGui::SameLine(0, S(8));
      if (Button("Take it away", {.enabled = !commands->Busy(), .width = -1})) Replace("none");
      std::string piece;
      if (Pieces(*KitNamed(partKit), "Swap it for", &piece, CanReplace) && !commands->Busy()) Replace(piece);
      Gap(10);
      SwitchCard("All like it", "Every old part of this shape", &oldAlike);
      Gap(8);
      SwitchCard("On both sides", "The one on the unit's other side too", &oldMirror);
    } else if (const maptool::UnitPart* p = commands->PartsOf(partsOf)->Part(partChosen); p && p->old) {
      Heading("Done");
      Hint("Change shows it, with its tone and what else it can be.");
      Gap(8);
      const float half = (Room() - S(8)) / 2 / look.scale;
      if (Button("Change it", {.width = half})) partHow = 1;
      ImGui::SameLine(0, S(8));
      if (Button("Old one back", {.width = -1})) RemovePart();
    } else {
      Hint("Click on an old part of the unit, or choose one from the list.");
    }
    Gap(12);
    SwitchCard("Show it in colours", "How sharp the old texture is", &oldColours);
    if (oldColours) {
      const struct {
        ImU32 colour;
        const char* name;
      } all[] = {{IM_COL32(230, 45, 45, 255), "Very blurred"}, {IM_COL32(242, 130, 40, 255), "Blurred"}, {IM_COL32(235, 210, 50, 255), "Soft"}, {IM_COL32(150, 200, 70, 255), "Nearly sharp"}, {IM_COL32(40, 205, 65, 255), "Sharp"}, {IM_COL32(85, 125, 215, 255), "New"}};
      Gap(10);
      const ImVec2 at = ImGui::GetCursorScreenPos();
      ImGui::Dummy(ImVec2(Room(), S(66)));
      for (int i = 0; i < 6; ++i) {
        const ImVec2 to(at.x + static_cast<float>(i % 2) * Room() / 2, at.y + S(11) + static_cast<float>(i / 2) * S(22));
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(to.x, to.y - S(6)), ImVec2(to.x + S(12), to.y + S(6)), all[i].colour, S(3));
        PutText(ImGui::GetWindowDrawList(), ImVec2(to.x + S(20), to.y), all[i].name, kText, look.theme->quiet);
      }
    }
    if (oldSeen["worst"].kind != JsonValue::Array || oldSeen["unit"].StringOr("") != partsOf) return;
    auto share = [](const JsonValue& v) {
      const double is = v.NumberOr(0) * 100;
      return (is > 0 && is < 1 ? std::string("under 1") : std::to_string(std::lround(is))) + " %";
    };
    Heading("The whole unit");
    Fact("Old texture", share(oldSeen["old"]));
    Fact("Blurred", share(oldSeen["blurred"]));
    Fact("New", share(oldSeen["ours"]));
    const std::vector<JsonValue>& worst = oldSeen["worst"].items;
    if (worst.empty()) return Gap(8), Hint("Nothing blurred is left.");
    Heading("The worst first");
    for (size_t i = 0; i < worst.size(); ++i) {
      const std::vector<JsonValue>& at = worst[i]["place"].items;
      if (at.size() != 3) continue;
      const Vec3 place{static_cast<float>(at[0].number), static_cast<float>(at[1].number), static_cast<float>(at[2].number)};
      const std::string bone = worst[i]["bone"].StringOr("");
      const bool on = oldHas && Length(place - oldPlace) < 1e-5f;
      if (Row(("##old" + std::to_string(i)).c_str(), bone.empty() || Same(bone, partsOf) ? "The body" : PartName(bone), share(worst[i]["share"]), on)) {
        oldHas = true, oldPlace = place;
        if (const auto seen = commands->OldPartSeen(partsOf, place, false, false); seen.there) {  // the view goes to that side of it
          render::Camera& c = commands->camera;
          const Vec3 out = seen.outward;
          c.target = seen.at;
          if (std::hypot(out.x, out.z) > 0.2f) c.heading = std::atan2(out.x, out.z);
          c.pitch = std::clamp(std::asin(std::clamp(out.y, -1.0f, 1.0f)), 0.25f, 1.2f);
          commands->lift = std::clamp(commands->HeightOver(c), 0.0f, PaintSize() * 1.5f);
          commands->Settle();
        }
      }
    }
  }
  // What is in place of an old part, on Change.
  void OldChangePanel(const maptool::Kit& kit, const maptool::UnitPart& p) {
    const std::string id = "\"id\":" + std::to_string(p.id);
    const maptool::KitPiece* piece = kit.Piece(p.piece);
    ImGui::PushID(static_cast<int>(p.id));
    Heading(OldTitle(p).c_str());
    if (const auto made = commands->MadeOf(partsOf, p.id))
      for (const std::string& note : made->notes) Hint(note.c_str());
    const char* ways[] = {"Clean metal", "Nothing"};
    int way = p.piece == "same" ? 0 : p.piece == "none" ? 1 : -1;
    if (Choice("##oldway", ways, 2, &way)) Run("part_set", "{" + id + ",\"piece\":" + (way ? "\"none\"}" : "\"same\"}"));
    std::string other = p.piece;
    if (Pieces(kit, "Or a piece", &other, CanReplace) && other != p.piece) Run("part_set", "{" + id + ",\"piece\":" + maptool::Quoted(other) + "}");
    Gap(10);
    bool alike = p.alike, with = p.with, mirror = p.mirror;
    if (SwitchCard("All like it", "Every old part of this shape", &alike)) Run("part_set", "{" + id + ",\"alike\":" + (alike ? "true}" : "false}"));
    Gap(8);
    if (SwitchCard("On both sides", "The one on the unit's other side too", &mirror)) Run("part_set", "{" + id + ",\"mirror\":" + (mirror ? "true}" : "false}"));
    Gap(8);
    if (SwitchCard("With what sits on it", "Its bolts and small boxes go too", &with)) Run("part_set", "{" + id + ",\"with\":" + (with ? "true}" : "false}"));
    if (p.piece != "none") {
      Slid slid;
      if (piece) {
        Gap(10);
        float quarter = std::round(p.turn / 90);
        const char* turns[] = {"0\xC2\xB0", "90\xC2\xB0", "180\xC2\xB0", "270\xC2\xB0"};
        int turn = (static_cast<int>(quarter) % 4 + 4) % 4;
        if (Choice("##oldturn", turns, 4, &turn)) Run("part_set", "{" + id + ",\"turn\":" + std::to_string(turn * 90) + "}");
        Tip("Its top end to another side");
      }
      Both(&slid, ToneOf(kit, "Tone", &partEdit.tone));
      Send("part_set", id + ",\"tone\":" + (partEdit.tone.empty() ? "null" : maptool::Quoted(partEdit.tone)), slid);
    }
    Gap(12);
    if (Button("Bring the old one back", {.width = -1})) RemovePart();
    Tip("The Delete key does it too");
    ImGui::PopID();
    PartsRoom();
  }
  std::string OldTitle(const maptool::UnitPart& p) const {
    const maptool::Kit* kit = KitNamed(p.kit);
    const maptool::KitPiece* piece = kit ? kit->Piece(p.piece) : nullptr;
    return p.piece == "same" ? "Clean metal" : p.piece == "none" ? "Taken away" : piece ? piece->title : p.piece;
  }
  // A click chooses the old part under the mouse.
  void OldPartMouse(ImVec2 m, bool clicked) {
    maptool::MapCommands::HullPoint hull;
    if (clicked) {
      if (const uint32_t under = commands->PartAt(partsOf, m.x, m.y, Window().x, Window().y)) partChosen = under, oldHas = false, partHow = 1;
      else if (commands->HullAt(m.x, m.y, Window().x, Window().y, &hull) && hull.unit == partsOf) oldHas = true, oldPlace = hull.on, partChosen = 0;
      else oldHas = false;
    }
    if (!oldHas) return;
    const auto seen = commands->OldPartSeen(partsOf, oldPlace, oldAlike, oldMirror);
    DrawLines(seen.lines, IM_COL32_WHITE);
    ImVec2 at;
    if (!seen.there || !picture->Project(seen.at, &at.x, &at.y)) return;
    ImGui::GetBackgroundDrawList()->AddCircleFilled(at, S(6), look.theme->accent);
    ImGui::GetBackgroundDrawList()->AddCircle(at, S(6), IM_COL32_WHITE, 0, S(1.8f));
  }

  // --- turrets: a shell made from values in place of an old one, with its guns, tones and extras ---

  struct OldTurret {  // part_turrets
    int number = 0, like = 0;
    std::string name, turns;
    float width = 0, height = 0, length = 0, thick = 0, share = 0;
  };
  std::vector<OldTurret> oldTurrets;
  std::string turretsOf, grip;  // grip: the one held
  float gripValue = 0;
  ImVec2 gripFrom;
  bool turretWhole = false;
  int turretTab = 0, toneOf = 0, fitting = 0;
  uint32_t fittingOf = 0;
  void AskTurrets() {
    if (turretsOf == partsOf) return;
    turretsOf = partsOf, oldTurrets.clear(), turretWhole = false;
    Run("part_turrets", "{\"unit\":" + maptool::Quoted(partsOf) + "}", [this](const JsonValue& v) {
      auto number = [](const JsonValue& n) { return static_cast<float>(n.NumberOr(0)); };
      for (const JsonValue& t : v["turrets"].items)
        oldTurrets.push_back({static_cast<int>(t["turret"].NumberOr(0)), static_cast<int>(t["like"].items.size()), t["name"].StringOr(""), t["turns"].StringOr(""), number(t["width"]), number(t["height"]), number(t["length"]), number(t["thick"]), number(t["share"])});
    });
  }
  void TurretsPanel() {
    AskTurrets();
    if (oldTurrets.empty()) return Gap(12), Hint("This unit has no turret.");
    const maptool::UnitKind* u = UnitOf(partsOf);
    const bool body = !(u && u->kind == "structure") && std::any_of(oldTurrets.begin(), oldTurrets.end(), [](const OldTurret& t) { return t.share > 0.33f; });
    Heading("Put it in place of");
    for (const OldTurret& t : oldTurrets)
      if (Row(("##turret" + std::to_string(t.number)).c_str(), t.name.empty() ? PartName(t.turns) : t.name, t.like ? "and " + std::to_string(t.like) + " like it" : "", false) && !commands->Busy())
        Run("part_turret", "{\"turret\":" + std::to_string(t.number) + ",\"kit\":" + maptool::Quoted(partKit) + "," + (partStyle.empty() ? "\"preset\":" + maptool::Quoted(partPiece) : "\"style\":" + maptool::Quoted(partStyle)) + ",\"alike\":true" + (body && turretWhole ? ",\"whole\":true}" : "}"),
            [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1; });
    Gap(6);
    Hint("It takes the old one's size and its guns' places.");
    if (!body) return;
    Gap(8);
    SwitchCard("Even the body", "On a robot the body turns with the gun, and would go", &turretWhole);
  }
  void TurretChangePanel(const maptool::Kit& kit, const maptool::KitPiece& piece, const maptool::UnitPart& p) {
    AskTurrets();
    const std::string id = "\"id\":" + std::to_string(p.id);
    maptool::TurretShape& s = partEdit.turret;
    Slid slid;
    std::string sent;
    ImGui::PushID(static_cast<int>(p.id));
    Heading(piece.title.c_str());
    if (const auto made = commands->MadeOf(partsOf, p.id))
      for (const std::string& note : made->notes) Hint(note.c_str());
    Hint("Drag its dots to shape it.");
    Gap(8);
    const char* tabs[] = {"Shell", "Plates", "Guns", "Extras"};
    Choice("##turrettab", tabs, 4, &turretTab);
    Gap(10);
    // One of its values, as a share or (whole) a number; only what is touched is sent.
    auto value = [&](const char* label, const char* name, bool whole = false, const char* tip = nullptr) {
      for (const maptool::TurretValue& t : maptool::kTurretValues) {
        if (std::strcmp(t.name, name)) continue;
        SliderLook how{.plain = piece.turret.*t.value};
        if (!whole) how.unit = "%", how.as = 100;
        const Slid one = Slider(label, &(s.*t.value), t.low, t.high, how);
        if (tip) Tip(tip);
        if (one.changed && whole) s.*t.value = std::round(s.*t.value);
        if (one.changed || one.done) sent = std::string(",\"") + name + "\":" + Number(s.*t.value);
        Both(&slid, one);
      }
    };
    auto word = [&](const char* name, const std::string& now) { Run("part_turret", "{" + id + ",\"" + name + "\":" + maptool::Quoted(now) + "}"); };
    const render::Model* model = picture->world()->models.Unit(partsOf);
    const OldTurret* old = nullptr;
    const int bone = p.points.empty() ? -1 : p.points[0].bone;
    for (const OldTurret& t : oldTurrets)
      if (model && bone >= 0 && bone < static_cast<int>(model->bones.size()) && Same(model->bones[static_cast<size_t>(bone)].name, t.turns)) old = &t;
    if (turretTab == 0) {
      const char* forms[] = {"Closed", "Open", "Ball"};
      const char* words[] = {"closed", "open", "ball"};
      int form = s.form == "open" ? 1 : s.form == "ball" ? 2 : 0;
      if (Choice("##form", forms, 3, &form)) word("form", words[form]);
      Tip("Open: two cheeks with the guns between them, for guns that tilt up far");
      Gap(10);
      auto size = [&](const char* label, const char* name, float* v, float plain) {  // (beside the old one, or as it was when chosen)
        if (plain <= 0) plain = SizeBefore(p.id, name, *v);
        float by = *v / plain;
        const Slid one = Slider(label, &by, 0.2f, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
        if (one.changed) *v = by * plain;
        if (one.changed || one.done) sent = std::string(",\"") + name + "\":" + Number(*v);
        Both(&slid, one);
      };
      size("Length", "length", &s.length, old ? old->length : 0);
      size("Width", "width", &s.width, old ? old->width : 0);
      size("Height", "height", &s.height, old ? old->height : 0);
      auto moved = [&](const char* label, const char* name, float* v) {
        const float most = std::max(old ? old->length : s.length, 0.1f);
        const Slid one = Slider(label, v, -most, most, {.digits = 2});
        if (one.changed || one.done) sent = std::string(",\"") + name + "\":" + Number(*v);
        Both(&slid, one);
      };
      moved("Farther ahead", "ahead", &s.ahead);
      moved("Higher up", "lift", &s.lift);
      if (s.form != "ball") {
        Heading("Its shape");
        value("Front", "front", false, "How wide the front is. Never narrower than its guns");
        value("Rear", "rear");
        value("Roof", "roof", false, "How wide the roof is");
        value("Foot", "foot", false, "How wide it begins");
        value("Widest at", "waist", false, "How high up it is widest");
        value("Front corners", "cheek", false, "How far back the slanted corners reach");
        value("Rear corners", "rear_cheek");
        value("Front slope", "slope", false, "How far the roof stays behind the front");
        value("Rear slope", "rear_slope");
        value("Roof falls ahead", "tilt");
        if (s.form == "open") value("Between the cheeks", "floor", false, "How high the part between them is");
      }
    } else if (turretTab == 1) {
      value("Plates stand out", "plate", false, "0: no raised plates");
      value("Gap round them", "gap");
      value("Rows on the roof", "roof_plates", true);
      value("Ring", "ring", false, "The ring it turns on. 0: none");
      value("Ring's height", "ring_height");
      Heading("Colour of");
      const struct {
        const char *name, *word;
        std::string maptool::TurretShape::*tone;
      } all[] = {{"All of it", "", nullptr}, {"Sides", "side_tone", &maptool::TurretShape::sideTone}, {"Corners", "cheek_tone", &maptool::TurretShape::cheekTone}, {"Roof", "roof_tone", &maptool::TurretShape::roofTone}, {"Roof's front", "roof_front_tone", &maptool::TurretShape::roofFrontTone}, {"Rear", "rear_tone", &maptool::TurretShape::rearTone}};
      const float third = (Room() / look.scale - 16) / 3;
      for (int i = 0; i < 6; ++i) {
        if (i % 3) ImGui::SameLine(0, S(8));
        else if (i) Gap(8);
        if (Button(all[i].name, {.on = toneOf == i, .width = third})) toneOf = i;
      }
      std::string& tone = toneOf ? s.*all[toneOf].tone : partEdit.tone;
      const Slid one = ToneOf(kit, "Tone", &tone);
      if (toneOf) {
        if (one.changed || one.done) sent = std::string(",\"") + all[toneOf].word + "\":" + maptool::Quoted(tone);
        Both(&slid, one);
      } else {
        Send("part_set", id + ",\"tone\":" + (tone.empty() ? "null" : maptool::Quoted(tone)), one);
      }
    } else if (turretTab == 2) {
      const char* names[] = {"One each", "Shared", "Ball", "Launcher", "None"};
      const char* words[] = {"sleeve", "shared", "ball", "launcher", "none"};
      int housing = 0;
      for (int i = 0; i < 5; ++i)
        if (s.housing == words[i]) housing = i;
      if (Choice("##housing", names, 5, &housing)) word("housing", words[housing]);
      Tip("What the guns come out of");
      Gap(10);
      if (housing == 3) value("Tubes across", "columns", true), value("Tubes up", "rows", true);
      if (housing != 4) {
        auto thick = [&](const char* label, const char* name, float* v, float low, float high, float plain) {
          const Slid one = Slider(label, v, low, high, {.digits = 1, .plain = plain});
          Tip("In barrels' thicknesses");
          if (one.changed || one.done) sent = std::string(",\"") + name + "\":" + Number(*v);
          Both(&slid, one);
        };
        thick("How wide", "housing_size", &s.housingSize, 1, 8, piece.turret.housingSize);
        thick("How far out", "housing_length", &s.housingLength, 0, 12, piece.turret.housingLength);
      }
      if (old && old->thick > 0) {
        float by = partEdit.thickness > 0 ? partEdit.thickness / old->thick : 1;
        const Slid one = Slider("Barrels' thickness", &by, 0.2f, 5, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
        if (one.changed) partEdit.thickness = by * old->thick;
        if (one.changed || one.done) sent = ",\"barrel_size\":" + Number(by);
        Both(&slid, one);
      }
      std::string barrel = s.barrel;
      if (Pieces(kit, "Its barrels", &barrel, [](const maptool::KitPiece& k) { return KindOf(k) == kBarrel; }) && barrel != s.barrel) word("barrel", barrel);
      Gap(8);
      const char* others[] = {"The old ones", "None"};
      int other = s.barrel == "old" ? 0 : s.barrel.empty() ? 1 : -1;
      if (Choice("##oldbarrels", others, 2, &other)) word("barrel", other ? "none" : "old");
      for (const maptool::UnitPart& k : commands->PartsOf(partsOf)->parts)
        if (k.inTurret == p.id) {
          Gap(8);
          if (Button("Shape the barrels", {.width = -1})) partChosen = k.id, barrelTab = 1;
          break;
        }
      if (housing != 4) {
        const Slid one = ToneOf(kit, "Colour of the housing", &s.housingTone);
        if (one.changed || one.done) sent = ",\"housing_tone\":" + maptool::Quoted(s.housingTone);
        Both(&slid, one);
      }
    } else {
      FittingsPanel(kit, p);
    }
    if (!sent.empty()) Send("part_turret", id + sent, slid);
    std::string other = p.piece;
    if (turretTab == 0 && Pieces(kit, "Another in its place", &other, [](const maptool::KitPiece& k) { return KindOf(k) == kTurret; }) && other != p.piece) Run("part_turret", "{" + id + ",\"preset\":" + maptool::Quoted(other) + "}");
    KeepLook(id);
    Gap(12);
    if (Button("Bring the old one back", {.width = -1})) RemovePart();
    Tip("The Delete key does it too");
    ImGui::PopID();
    PartsRoom();
  }
  // Hatches, sights, vents and lights on a turret.
  void FittingsPanel(const maptool::Kit& kit, const maptool::UnitPart& p) {
    const std::string id = "\"id\":" + std::to_string(p.id);
    const std::vector<maptool::TurretFitting>& all = p.turret.fittings;
    if (fittingOf != p.id) fittingOf = p.id, fitting = 0;
    const char* faces[] = {"Roof", "Sides", "Corners", "Front", "Rear"};
    const char* words[] = {"roof", "side", "cheek", "front", "rear"};
    auto face = [&](const std::string& f) {
      for (int i = 0; i < 5; ++i)
        if (f == words[i]) return i;
      return 0;
    };
    for (size_t i = 0; i < all.size(); ++i) {
      const maptool::KitPiece* piece = kit.Piece(all[i].piece);
      if (Row(("##fitting" + std::to_string(i)).c_str(), piece ? piece->title : all[i].piece, faces[face(all[i].face)], fitting == static_cast<int>(i) + 1)) fitting = fitting == static_cast<int>(i) + 1 ? 0 : static_cast<int>(i) + 1;
    }
    std::string fresh;
    if (Pieces(kit, "Add one", &fresh, [](const maptool::KitPiece& k) { return KindOf(k) == kPiece; }) && !commands->Busy()) Run("part_fitting", "{" + id + ",\"piece\":" + maptool::Quoted(fresh) + "}"), fitting = static_cast<int>(all.size()) + 1;
    if (fitting < 1 || fitting > static_cast<int>(all.size()) || partEdit.turret.fittings.size() != all.size()) return;
    maptool::TurretFitting& f = partEdit.turret.fittings[static_cast<size_t>(fitting) - 1];
    const maptool::KitPiece* piece = kit.Piece(f.piece);
    Slid slid;
    ImGui::PushID(fitting);
    Heading(piece ? piece->title.c_str() : f.piece.c_str());
    int on = face(f.face);
    if (Choice("##face", faces, 5, &on)) f.face = words[on], slid = {true, true};
    Gap(10);
    Both(&slid, Slider(on == 1 ? "Ahead" : "Across", &f.x, -1, 1, {.unit = "%", .as = 100}));
    Both(&slid, Slider(on == 0 ? "Ahead" : "Up", &f.y, -1, 1, {.unit = "%", .as = 100}));
    Both(&slid, Slider("Size", &f.size, 0.01f, 2, {.unit = "%", .as = 100, .bySquare = true, .plain = 0.2f}));
    Both(&slid, Slider("Turn", &f.turn, -180, 180, {.unit = "\xC2\xB0"}));
    Gap(6);
    if (SwitchCard("On both sides", "The same on its other side", &f.both)) slid = {true, true};
    Both(&slid, ToneOf(kit, "Tone", &f.tone));
    Send("part_fitting", id + ",\"fitting\":" + std::to_string(fitting) + ",\"face\":" + maptool::Quoted(f.face) + ",\"x\":" + Number(f.x) + ",\"y\":" + Number(f.y) + ",\"size\":" + Number(f.size) + ",\"turn\":" + Number(f.turn) + ",\"both\":" + (f.both ? "true" : "false") + ",\"tone\":" + maptool::Quoted(f.tone), slid);
    Gap(10);
    if (Button("Take this one off", {.width = -1})) Run("part_fitting", "{" + id + ",\"fitting\":" + std::to_string(fitting) + ",\"drop\":true}"), fitting = 0;
    ImGui::PopID();
  }
  void KeepLook(const std::string& id) {
    Heading("Keep its look");
    Search("##stylename", styleName, sizeof styleName, "A name, like Blue hose", false);
    Gap(8);
    if (Button("Keep it as your own", {.enabled = styleName[0] != 0, .width = -1})) Run("part_style", "{\"name\":" + maptool::Quoted(styleName) + "," + id + "}", [this](const JsonValue&) { styleName[0] = 0, Say("Kept. You find it under Add."); });
  }
  // --- windows and small lights (part_light) ---
  int lightTab = 0;
  std::string lightOf;  // whose values the next one has
  // All its values, as part_light takes them.
  static std::string LightValues(const maptool::UnitPart& p) {
    const std::string shape = maptool::LightJson(p.light);
    return LightPlace(p) + "," + shape.substr(1, shape.size() - 2);
  }
  static std::string LightPlace(const maptool::UnitPart& p) {
    auto word = [](const char* name, const std::string& v) { return ",\"" + std::string(name) + "\":" + (v.empty() ? "null" : maptool::Quoted(v)); };
    return "\"size\":" + Number(p.size) + ",\"turn\":" + Number(p.turn) + ",\"lift\":" + Number(p.lift) + word("tone", p.tone) + word("glow", p.glow) + ",\"strength\":" + (p.strength >= 0 ? Number(p.strength) : "null") + ",\"mirror\":" + (p.mirror ? "true" : "false");
  }
  Slid LightSliders(const maptool::Kit& kit, const maptool::KitPiece& piece, maptool::UnitPart* p) {
    Slid all;
    maptool::LightShape& s = p->light;
    const maptool::LightShape& plain = piece.light;
    const SliderLook share{.unit = "%", .as = 100, .bySquare = true, .plain = 1};
    auto value = [&](const char* label, float maptool::LightShape::*v, float low, float high, const char* tip = nullptr, bool bySquare = false) {
      Both(&all, Slider(label, &(s.*v), low, high, {.unit = "%", .as = 100, .bySquare = bySquare, .plain = plain.*v}));
      if (tip) Tip(tip);
    };
    auto whole = [&](const char* label, float maptool::LightShape::*v, float low, float high, const char* tip = nullptr) {
      const Slid now = Slider(label, &(s.*v), low, high, {.plain = plain.*v});
      if (tip) Tip(tip);
      if (now.changed) s.*v = std::round(s.*v);
      Both(&all, now);
    };
    auto words = [&](const char* id, const std::vector<std::pair<const char*, const char*>>& names, std::string* v) {
      std::vector<const char*> titles;
      int now = 0;
      for (size_t i = 0; i < names.size(); ++i) {
        titles.push_back(names[i].second);
        if (*v == names[i].first) now = static_cast<int>(i);
      }
      if (Choice(id, titles.data(), static_cast<int>(titles.size()), &now)) *v = names[static_cast<size_t>(now)].first, all = {true, true};
      Gap(10);
    };
    const char* tabs[] = {"Shape", "Frame", "Light", "Play"};
    Choice("##lighttab", tabs, 4, &lightTab);
    Gap(10);
    if (lightTab == 0) {
      words("##pane", {{"square", "Square"}, {"cut", "Cut"}, {"round", "Round"}, {"strip", "Strip"}}, &s.pane);
      Tip("Strip: one light as long as its frame");
      Both(&all, Slider("Size", &p->size, 0.1f, 10, share));
      value("Wide", &maptool::LightShape::width, 0.2f, s.pane == "strip" ? 60.0f : 10.0f, s.pane == "strip" ? "Where it is set with one click" : "Beside its height", true);
      if (s.pane != "strip") {
        whole("Side by side", &maptool::LightShape::columns, 0, 60, "0: as many as fit the line you draw");
        if (s.columns < 0.5f) whole("With one click", &maptool::LightShape::alone, 1, 30, "How many a single click sets");
        value("Gap", &maptool::LightShape::gap, 0.05f, 10, nullptr, true);
      }
      whole("Rows", &maptool::LightShape::rows, 1, 12);
      if (s.rows > 1.5f) value("Gap between rows", &maptool::LightShape::rowGap, 0.05f, 10, nullptr, true);
      value("Slant", &maptool::LightShape::slant, -1.5f, 1.5f);
      Both(&all, Slider("Turn", &p->turn, -180, 180, {.unit = "\xC2\xB0"}));
      const float most = PaintSize() / 20;
      Both(&all, Slider("Farther out", &p->lift, -most, most, {.digits = 3}));
    } else if (lightTab == 1) {
      words("##frame", {{"shared", "Round them all"}, {"each", "One each"}, {"none", "None"}}, &s.frame);
      if (s.frame != "none") {
        value("Wide", &maptool::LightShape::rim, 0.05f, 3, nullptr, true);
        value("Stands out", &maptool::LightShape::raise, 0.02f, 4, nullptr, true);
        value("Lights lie deep", &maptool::LightShape::depth, 0, 3, nullptr, true);
        value("Corners", &maptool::LightShape::corner, 0, 1);
        bool round = s.cornerSides > 1.5f;
        Gap(6);
        if (SwitchCard("Round corners", "Off: cut", &round)) s.cornerSides = round ? 4.0f : 1.0f, all = {true, true};
        Gap(10);
      }
      value("Hood", &maptool::LightShape::hood, 0, 2, "A lip over each light");
      value("Lens", &maptool::LightShape::bulge, 0, 1, "How far the glass bulges");
      if (s.frame != "none") Both(&all, ToneOf(kit, "Tone of the frame", &p->tone));
    } else if (lightTab == 2) {
      value("How many are lit", &maptool::LightShape::lit, 0, 1, "The others are dark glass");
      value("Unlike each other", &maptool::LightShape::vary, 0, 1, "Some are brighter, some weaker");
      if (s.lit < 0.995f || s.vary > 0.005f) {
        Gap(4);
        if (Button("Other ones", {.width = -1})) s.seed = s.seed > 998 ? 1 : s.seed + 1, all = {true, true};
        Tip("Lights up others of them");
      }
      Both(&all, LightOf(p));
    } else {
      words("##play", {{"steady", "Steady"}, {"pulse", "Pulse"}, {"blink", "Blink"}, {"run", "Run"}, {"alternate", "In turn"}}, &s.play);
      if (s.play != "steady") {
        Both(&all, Slider("One round takes", &s.period, 0.1f, 12, {.unit = "s", .digits = 1, .bySquare = true, .plain = plain.period}));
        value("At its weakest", &maptool::LightShape::low, 0, 1);
      }
      if (s.play == "run") {
        whole("Steps", &maptool::LightShape::steps, 2, 12, "How many groups light up one after the other");
        Heading("It runs");
        words("##runs", {{"forward", "Forward"}, {"reverse", "Reverse"}}, &s.runs);
        Tip("Forward: the way you drew the line");
      }
    }
    Gap(10);
    if (SwitchCard("On both sides", "The same on the unit's other side", &p->mirror)) all = {true, true};
    return all;
  }

  // --- treads and wheels (part_treads, part_tread, part_wheel, part_drive) ---
  struct OldRunner {  // a tread, or a wheel (length, height: its radius)
    int number = 0, like = 0;
    bool first = true;  // of those like it
    Vec3 at;
    float length = 0, width = 0, height = 0;
  };
  std::vector<OldRunner> oldTreads, oldWheels;
  std::string treadsOf, treadFits, wheelFits;
  int treadTab = 0, wheelTab = 0, gearOf = 0, treadTone = 0;
  float driveSpeed = 0, driveTurn = 0;
  std::map<std::string, std::unique_ptr<ImTextureData>> linkPictures;
  void AskTreads() {
    if (treadsOf == partsOf) return;
    treadsOf = partsOf, oldTreads.clear(), oldWheels.clear(), treadFits.clear(), wheelFits.clear();
    Run("part_treads", "{\"unit\":" + maptool::Quoted(partsOf) + "}", [this](const JsonValue& v) {
      auto number = [](const JsonValue& n) { return static_cast<float>(n.NumberOr(0)); };
      for (const char* kind : {"tread", "wheel"}) {
        const bool tread = kind[0] == 't';
        for (const JsonValue& t : v[tread ? "treads" : "wheels"].items) {
          OldRunner o;
          o.number = static_cast<int>(t[kind].NumberOr(0)), o.like = static_cast<int>(t["like"].items.size());
          for (const JsonValue& l : t["like"].items) o.first = o.first && l.NumberOr(0) > o.number;
          if (const std::vector<JsonValue>& at = t["place"].items; at.size() == 3) o.at = {number(at[0]), number(at[1]), number(at[2])};
          o.width = number(t["width"]), o.length = number(t[tread ? "length" : "radius"]), o.height = tread ? number(t["height"]) : o.length;
          (tread ? oldTreads : oldWheels).push_back(o);
        }
      }
      treadFits = v["fits"]["tread"].StringOr(""), wheelFits = v["fits"]["wheel"].StringOr("");
      const maptool::Kit* kit = KitNamed(partKit);
      const maptool::KitPiece* piece = kit ? kit->Piece(partPiece) : nullptr;
      if (piece && partStyle.empty()) FitRunner(*kit, KindOf(*piece));
    });
  }
  // The one that fits this unit is chosen first.
  void FitRunner(const maptool::Kit& kit, int kind) {
    const std::string& fits = kind == kTread ? treadFits : wheelFits;
    if ((kind == kTread || kind == kWheel) && treadsOf == partsOf && kit.Piece(fits)) partPiece = fits;
  }
  // A part with no old one to measure by: its size when it was chosen is 100 %. (Not its size now: a drag would multiply itself.)
  std::string sizedOn;
  uint32_t sizedPart = 0;
  std::map<std::string, float> sizedBy;
  float SizeBefore(uint32_t id, const char* name, float now) {
    if (sizedPart != id || sizedOn != partsOf) sizedPart = id, sizedOn = partsOf, sizedBy.clear();
    return sizedBy.try_emplace(name, std::max(now, 0.01f)).first->second;
  }
  const OldRunner* RunnerOf(const maptool::UnitPart& p) const {
    for (const OldRunner& o : p.tread.length > 0 ? oldTreads : oldWheels)
      if (!p.points.empty() && Length(o.at - p.points[0].at) < 0.01f * std::max(1.0f, Length(o.at))) return &o;
    return nullptr;
  }
  void RunnersPanel(bool tread) {
    AskTreads();
    const std::vector<OldRunner>& all = tread ? oldTreads : oldWheels;
    if (all.empty()) return Gap(12), Hint(tread ? "This unit has no treads of its own." : "This unit has no wheels outside its treads. A tread's wheels are chosen with the tread.");
    const auto groups = std::count_if(all.begin(), all.end(), [](const OldRunner& o) { return o.first; });
    Heading("Put it in place of");
    for (const OldRunner& o : all) {
      if (!o.first) continue;
      const std::string title = (groups == 1 ? "The old " : "Old ") + std::string(tread ? "tread" : "wheel") + (o.like ? "s" : "") + (groups > 1 ? " " + std::to_string(o.number) : ""), small = (o.like ? std::to_string(o.like + 1) + " alike, " : "") + Number(std::round(o.length * (tread ? 100 : 200)) / 100) + (tread ? " long" : " high");
      if (Row(("##runner" + std::to_string(o.number)).c_str(), title, small, false) && !commands->Busy())
        Run(tread ? "part_tread" : "part_wheel", std::string(tread ? "{\"tread\":" : "{\"wheel\":") + std::to_string(o.number) + ",\"kit\":" + maptool::Quoted(partKit) + "," + (partStyle.empty() ? "\"preset\":" + maptool::Quoted(partPiece) : "\"style\":" + maptool::Quoted(partStyle)) + "}",
            [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1; });
    }
    Gap(6);
    Hint(tread ? "It takes the old one's size and shape, on both sides." : "They take the old ones' size, on both sides.");
  }
  // Words to choose from, three in a row. True: another one.
  bool Words(const char* heading, const std::vector<std::pair<const char*, const char*>>& all, std::string* now) {
    bool changed = false;
    Heading(heading);
    ImGui::PushID(heading);
    const float third = (Room() / look.scale - 16) / 3;
    for (size_t i = 0; i < all.size(); ++i) {
      if (i % 3) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (Button(all[i].second, {.on = *now == all[i].first, .width = third}) && *now != all[i].first) *now = all[i].first, changed = true;
    }
    ImGui::PopID();
    return changed;
  }
  // A picture of each pattern of links. True: another one was clicked.
  bool LinkPatterns(std::string* pattern) {
    const std::pair<const char*, const char*> all[] = {{"pads", "Pads"}, {"bars", "Bars"}, {"blocks", "Rubber blocks"}, {"chevron", "Chevrons"}, {"claws", "Claws"}, {"scales", "Scales"}, {"lock", "Locked (UEF)"}, {"bent", "Bent (UEF)"}, {"inset", "Inset (UEF)"}, {"octagon", "Octagons (Cybran)"}, {"grille", "Grille (Cybran)"}, {"zigzag", "Zigzag (Cybran)"}, {"slats", "Slats (Aeon)"}, {"tiles", "Tiles (Aeon)"}, {"arrows", "Arrows (Seraphim)"}};
    const float each = (Room() - S(32)) / 5;
    bool clicked = false;
    Heading("Its links");
    ImGui::PushID("links");
    for (int n = 0; n < 15; ++n) {
      const auto& [word, title] = all[n];
      if (n % 5) ImGui::SameLine(0, S(8));
      else if (n) Gap(8);
      std::unique_ptr<ImTextureData>& t = linkPictures[word];
      if (!t) {
        constexpr int kEach = 96;
        maptool::TreadShape shape;
        shape.pattern = word, shape.length = 8, shape.width = 1, shape.height = 2, shape.link = 0.34f, shape.relief = 0.25f, shape.lit = word == std::string("grille") ? 0.5f : 0;
        maptool::KitRole link, pad, lit;
        for (int i = 0; i < 3; ++i) link.color[i] = 0.3f, pad.color[i] = 0.5f, lit.color[i] = i ? 0.2f : 1;
        const maptool::Strip strip = maptool::DrawStrip(shape, link, pad, lit, kEach, kEach, 3);
        t = std::make_unique<ImTextureData>();
        t->Create(ImTextureFormat_RGBA32, kEach, kEach);
        uint8_t* out = t->Pixels;
        for (size_t i = 0; i < strip.colors.size() && i < kEach * kEach; ++i, out += 4) {
          const uint32_t c = strip.colors[i], normal = strip.normals[i];
          const float along = static_cast<float>(normal >> 24) / 127.5f - 1, across = static_cast<float>((normal >> 8) & 255) / 127.5f - 1, light = (0.5f + 0.7f * static_cast<float>(c >> 24) / 255) * std::clamp(1 - 0.7f * along - 0.5f * across, 0.3f, 1.8f);
          for (int k = 0; k < 3; ++k) out[k] = static_cast<uint8_t>(std::clamp(static_cast<float>((c >> (8 * k)) & 255) * light, 0.0f, 255.0f));
          out[3] = 255;
        }
        ImGui::RegisterUserTexture(t.get());
      }
      const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + each, at.y + each);
      if (ImGui::InvisibleButton(word, ImVec2(each, each)) && *pattern != word) *pattern = word, clicked = true;
      Known(word);
      const bool over = ImGui::IsItemHovered();
      Tip(title);
      ImDrawList* list = ImGui::GetWindowDrawList();
      list->AddRectFilled(at, end, Ink(over ? 0.1f : 0.063f), S(kRoundInside));
      if (t->TexID) list->AddImageRounded(t->TexID, ImVec2(at.x + S(3), at.y + S(3)), ImVec2(end.x - S(3), end.y - S(3)), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRoundInside - 2));
      if (*pattern == word) list->AddRect(ImVec2(at.x - S(2), at.y - S(2)), ImVec2(end.x + S(2), end.y + S(2)), look.theme->accent, S(kRoundInside + 2), S(2));
    }
    ImGui::PopID();
    return clicked;
  }
  // Forward or reverse: the way the pattern points, and the way it turns.
  void Ways(const char* command, const std::string& id, const std::string& points, const std::string& runs) {
    const char* ways[] = {"Forward", "Reverse"};
    const struct {
      const char *heading, *name;
      const std::string& now;
    } both[] = {{"The pattern points", "points", points}, {"It turns", "runs", runs}};
    for (const auto& b : both) {
      Heading(b.heading);
      int way = b.now == "reverse";
      ImGui::PushID(b.name);
      if (Choice("##way", ways, 2, &way)) Run(command, "{" + id + ",\"" + b.name + "\":" + (way ? "\"reverse\"}" : "\"forward\"}"));
      ImGui::PopID();
    }
  }
  void DriveSliders() {
    Heading("Let it drive");
    Slid slid = Slider("Speed", &driveSpeed, -8, 8, {.digits = 1});
    Tip("It stays where it is. A double click stops it");
    Both(&slid, Slider("Turning", &driveTurn, -180, 180, {.unit = "\xC2\xB0"}));
    Send("part_drive", "\"speed\":" + Number(driveSpeed) + ",\"turn\":" + Number(driveTurn), slid);
  }
  void StopDrive() {
    if ((driveSpeed == 0 && driveTurn == 0) || commands->Busy() || dragging) return;
    driveSpeed = driveTurn = 0;
    if (!partsOf.empty() && partsOf == commands->UnitShown()) Run("part_drive", "{\"speed\":0,\"turn\":0}");
  }
  Slid DetailOf(float* detail) {
    const char* details[] = {"Detail by size", "Half", "Full"};
    int now = *detail <= 0 ? 0 : *detail < 0.75f ? 1 : 2;
    const bool changed = Choice("##detail", details, 3, &now);
    Tip("More detail takes more triangles");
    if (changed) *detail = now ? static_cast<float>(now) * 0.5f : 0;
    return {changed, changed};
  }
  void TreadChangePanel(const maptool::Kit& kit, const maptool::KitPiece& piece, const maptool::UnitPart& p) {
    AskTreads();
    const bool tread = p.tread.length > 0;
    const char* command = tread ? "part_tread" : "part_wheel";
    const std::string id = "\"id\":" + std::to_string(p.id);
    maptool::TreadShape& s = partEdit.tread;
    maptool::WheelShape& w = partEdit.wheel;
    const OldRunner* old = RunnerOf(p);
    Slid slid;
    std::string sent;
    ImGui::PushID(static_cast<int>(p.id));
    Heading(piece.title.c_str());
    if (const auto made = commands->MadeOf(partsOf, p.id))
      for (const std::string& note : made->notes) Hint(note.c_str());
    if (tread) Hint("Drag its dots to shape it.");
    Gap(8);
    auto one = [&](const Slid& now, const char* name, float v) {
      if (now.changed || now.done) sent = std::string(",\"") + name + "\":" + Number(v);
      Both(&slid, now);
    };
    // One of its values, as a share, a number (whole) or degrees.
    enum { kShare, kWhole, kDegrees };
    auto value = [&](const char* label, const char* name, int how = kShare, const char* tip = nullptr) {
      auto show = [&](float* v, float low, float high, float plain) {
        SliderLook as{.plain = plain};
        if (how == kShare) as.unit = "%", as.as = 100;
        if (how == kDegrees) as.unit = "\xC2\xB0";
        const Slid now = Slider(label, v, low, high, as);
        if (tip) Tip(tip);
        if (now.changed && how == kWhole) *v = std::round(*v);
        one(now, name, *v);
      };
      for (const auto& t : maptool::kTreadValues)
        if (tread && !std::strcmp(t.name, name)) show(&(s.*t.value), t.low, t.high, piece.tread.*t.value);
      for (const auto& t : maptool::kWheelValues)
        if (!tread && !std::strcmp(t.name, name)) show(&(w.*t.value), t.low, t.high, piece.wheel.*t.value);
    };
    auto size = [&](const char* label, const char* name, float* v, float plain) {  // (beside the old one, or as it was when chosen)
      if (plain <= 0) plain = SizeBefore(p.id, name, *v);
      float by = *v / plain;
      const Slid now = Slider(label, &by, 0.2f, 4, {.unit = "%", .as = 100, .bySquare = true, .plain = 1});
      if (now.changed) *v = by * plain;
      one(now, name, *v);
    };
    auto moved = [&](const char* label, const char* name, float* v, float most) { one(Slider(label, v, -most, most, {.digits = 2}), name, *v); };
    auto detail = [&] {
      if (DetailOf(&partEdit.detail).changed) Run("part_set", "{" + id + ",\"detail\":" + (partEdit.detail > 0 ? Number(partEdit.detail) : "null") + "}");
    };
    auto word = [&](const char* name, const std::string& now) { Run(command, "{" + id + ",\"" + name + "\":" + maptool::Quoted(now) + "}"); };
    struct Tone {
      const char *title, *name;
      std::string* tone;
    };
    auto tones = [&](const std::vector<Tone>& all) {
      Heading("Colour of");
      treadTone = std::min(treadTone, static_cast<int>(all.size()) - 1);
      const float third = (Room() / look.scale - 16) / 3;
      for (int i = 0; i < static_cast<int>(all.size()); ++i) {
        if (i % 3) ImGui::SameLine(0, S(8));
        else if (i) Gap(8);
        if (Button((std::string(all[static_cast<size_t>(i)].title) + "##tone").c_str(), {.on = treadTone == i, .width = third})) treadTone = i;
      }
      const Tone& t = all[static_cast<size_t>(treadTone)];
      const Slid now = ToneOf(kit, "Tone", t.tone);
      if (now.changed || now.done) sent = std::string(",\"") + t.name + "\":" + maptool::Quoted(*t.tone);
      Both(&slid, now);
    };
    if (tread) {
      const char* tabs[] = {"Shape", "Links", "Wheels", "Armour", "Drive"};
      if (Choice("##treadtab", tabs, 5, &treadTab)) treadTone = 0;
      Gap(10);
      const float most = std::max(old ? old->height : s.height, 0.1f);
      if (treadTab == 0) {
        size("Length", "length", &s.length, old ? old->length : 0);
        size("Width", "width", &s.width, old ? old->width : 0);
        size("Height", "height", &s.height, old ? old->height : 0);
        moved("Farther ahead", "ahead", &s.ahead, most * 2);
        moved("Higher up", "lift", &s.lift, most);
        moved("Farther out", "out", &s.out, most);
        Heading("Its loop");
        value("Front wheel", "front", kShare, "How high the belt stands round it");
        value("Front off the ground", "front_lift");
        value("Front slope", "road_front", kShare, "Where the belt leaves the ground");
        value("Rear wheel", "rear");
        value("Rear off the ground", "rear_lift");
        value("Rear slope", "road_rear");
        value("Upper run", "top", kShare, "How high the belt runs back");
        value("Sag", "sag", kShare, "How far it hangs between the rollers");
        value("Belt's thickness", "thick");
        Gap(6);
        detail();
      } else if (treadTab == 1) {
        std::string pattern = s.pattern;
        if (LinkPatterns(&pattern)) word("pattern", pattern);
        Gap(6);
        Hint("All treads of a unit have the same links.");
        Gap(8);
        value("Link's length", "link", kShare, "Beside the belt's width");
        value("Side by side", "columns", kWhole);
        if (s.columns > 1) value("Staggered", "stagger");
        value("Gap", "link_gap");
        value("Raised part", "bar");
        value("Depth", "relief");
        value("Worn edges", "wear");
        value("Light between", "lit");
        value("Bolts", "bolts", kWhole);
        tones({{"Links", "link_tone", &s.linkTone}, {"Raised", "pad_tone", &s.padTone}, {"Light", "lit_tone", &s.litTone}});
      } else if (treadTab == 2) {
        value("Road wheels", "roads", kWhole);
        value("Their size", "road_size");
        value("Rollers", "rollers", kWhole, "The small ones under the upper run");
        value("How wide", "wheels", kShare, "All of them, beside the belt");
        Heading("The driving wheel is");
        const char* ends[] = {"At the front", "At the rear"};
        int end = s.driveAt != "front";
        if (Choice("##driveat", ends, 2, &end)) word("drive_at", end ? "rear" : "front");
        Heading("Look of");
        const char* gears[] = {"Driving", "Other end", "Road", "Rollers"};
        const char* names[] = {"drive", "idler", "road", "roller"};
        Choice("##gear", gears, 4, &gearOf);
        std::string now = gearOf == 0 ? s.drive : gearOf == 1 ? s.idler : gearOf == 2 ? s.road : s.roller;
        if (Pieces(kit, "Choose a wheel", &now, [](const maptool::KitPiece& k) { return KindOf(k) == kWheel; })) word(names[gearOf], now);
        Gap(8);
        if (Button("None there", {.on = now.empty(), .width = -1}) && !now.empty()) word(names[gearOf], "none");
      } else if (treadTab == 3) {
        value("Guard over it", "guard", kShare, "How thick it is. 0: none");
        if (s.guard > 0) value("Round the front", "guard_front", kDegrees), value("Round the rear", "guard_rear", kDegrees), value("Over the side", "guard_out");
        value("Skirt", "skirt_high", kShare, "Plates beside the belt, how far down. 0: none");
        if (s.skirtHigh > 0) value("Skirt plates", "skirt_plates", kWhole), value("Gap between them", "skirt_gap"), value("Their thickness", "skirt_thick");
        value("Cover", "cover", kShare, "A panel beside the wheels, how far out. 0: none");
        if (s.cover > 0) value("Cover's rim", "cover_in");
        if (s.skirtHigh > 0) {
          std::string plate = s.skirt;
          if (Pieces(kit, "Plates of the skirt", &plate, [](const maptool::KitPiece& k) { return KindOf(k) == kPlate; })) word("skirt", plate);
          Gap(8);
          if (Button("Plain plates", {.on = plate.empty(), .width = -1}) && !plate.empty()) word("skirt", "none");
        }
        tones({{"Guard", "guard_tone", &s.guardTone}, {"Skirt", "skirt_tone", &s.skirtTone}, {"Cover", "cover_tone", &s.coverTone}});
      }
    } else {
      const char* tabs[] = {"Tire", "Face", "Colours", "Drive"};
      if (Choice("##wheeltab", tabs, 4, &wheelTab)) treadTone = 0;
      Gap(10);
      if (wheelTab == 0) {
        size("Size", "radius", &w.radius, old ? old->length : 0);
        size("Width", "width", &w.width, old ? old->width : 0);
        moved("Farther out", "lift", &partEdit.lift, std::max(w.width, 0.05f) * 2);
        std::string pattern = w.pattern;
        if (Words("Its pattern", {{"none", "None"}, {"blocks", "Blocks"}, {"chevron", "Chevrons"}, {"zigzag", "Zigzag"}, {"ribs", "Ribs"}, {"paddles", "Paddles"}}, &pattern)) word("pattern", pattern);
        Gap(10);
        if (w.pattern != "none") value("Round it", "blocks", kWhole, "How many there are"), value("Their height", "block_height");
        value("Tire", "tire", kShare, "How thick it is. 0: none");
        value("Round edges", "shoulder");
        value("Gap in the middle", "split", kShare, "Makes it a double wheel");
        Gap(6);
        detail();
      } else if (wheelTab == 1) {
        std::string face = w.face;
        if (Words("Its face", {{"disc", "Disc"}, {"spokes", "Spokes"}, {"dish", "Dish"}, {"armor", "Armour"}, {"rings", "Rings"}}, &face)) word("face", face);
        Gap(10);
        if (w.face == "spokes" || w.face == "armor") value(w.face == "armor" ? "Plates" : "Spokes", "spokes", kWhole);
        value("How deep", "dish");
        value("Hub", "hub");
        value("Hub stands out", "hub_out");
        value("Bolts", "bolts", kWhole);
        value("Armour cap", "cap", kShare, "0: none");
        if (w.cap > 0) value("Cap's corners", "cap_sides", kWhole);
        value("Light ring", "ring", kShare, "0: none");
        value("Blocks round the hub", "lugs", kWhole);
        if (w.lugs > 0) value("Their size", "lug");
        value("Teeth", "teeth", kWhole);
        if (w.teeth > 0) value("Teeth's length", "tooth");
      } else if (wheelTab == 2) {
        tones({{"Tire", "tire_tone", &w.tireTone}, {"Rim", "rim_tone", &w.rimTone}, {"Hub", "hub_tone", &w.hubTone}, {"Cap", "cap_tone", &w.capTone}, {"Light", "ring_tone", &w.ringTone}, {"Blocks", "lug_tone", &w.lugTone}});
      }
    }
    if (!sent.empty()) Send(command, id + sent, slid);
    if (tread ? treadTab == 4 : wheelTab == 3) Ways(command, id, tread ? s.points : w.points, tread ? s.runs : w.runs), DriveSliders();
    std::string other = p.piece;
    const int kind = tread ? kTread : kWheel;
    if ((tread ? treadTab : wheelTab) == 0 && Pieces(kit, "Another in its place", &other, [kind](const maptool::KitPiece& k) { return KindOf(k) == kind; }) && other != p.piece) word("preset", other);
    KeepLook(id);
    Gap(12);
    if (Button(old ? "Bring the old one back" : "Remove it", {.width = -1})) RemovePart();
    Tip("The Delete key does it too");
    ImGui::PopID();
    PartsRoom();
  }
  // A turret's or a tread's dots: each drags one of its values. True: the mouse is at one.
  bool TurretMouse(const maptool::UnitPart& p, ImVec2 m, bool free, bool clicked) {
    const struct {
      const char *name, *title;
    } titles[] = {{"length", "Length"}, {"width", "Width"}, {"height", "Height"}, {"front", "Front"}, {"rear", "Rear"}, {"cheek", "Front corners"}, {"rear_cheek", "Rear corners"}, {"waist", "Widest at"}, {"roof", "Roof"}, {"slope", "Front slope"}, {"rear_slope", "Rear slope"}, {"tilt", "Roof falls ahead"}, {"foot", "Foot"}, {"ahead", "Farther ahead"}, {"front_lift", "Front off the ground"}, {"rear_lift", "Rear off the ground"}, {"road_front", "Front slope"}, {"road_rear", "Rear slope"}, {"skirt_high", "Skirt"}};
    const bool tread = p.tread.length > 0;
    if (!grip.empty() && !ImGui::IsMouseDown(0)) {
      if (dragging) dragEnds = true;
      grip.clear();
    }
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    const std::vector<maptool::TurretGrip> grips = commands->PartGrips(partsOf, p.id);
    std::vector<ImVec2> at(grips.size());
    size_t nearest = grips.size();
    float closest = S(11);
    for (size_t i = 0; i < grips.size(); ++i) {
      if (!picture->Project(grips[i].at, &at[i].x, &at[i].y)) at[i] = ImVec2(-1e4f, -1e4f);
      if (!grip.empty() ? grips[i].name == grip : free && std::hypot(m.x - at[i].x, m.y - at[i].y) < closest) closest = std::hypot(m.x - at[i].x, m.y - at[i].y), nearest = i;
    }
    for (size_t i = 0; i < grips.size(); ++i) {
      KnownAt(grips[i].name.c_str(), i + 1, at[i]);
      list->AddCircleFilled(at[i], S(i == nearest ? 7.0f : 4.5f), look.theme->accent);
      list->AddCircle(at[i], S(i == nearest ? 7.0f : 4.5f), IM_COL32_WHITE, 0, S(1.6f));
    }
    if (nearest == grips.size()) return false;
    for (const auto& t : titles)
      if (grips[nearest].name == t.name) {
        const ImVec2 to(at[nearest].x + S(16), at[nearest].y - S(18));
        const float wide = ImGui::CalcTextSize(t.title).x + S(18);
        list->AddRectFilled(ImVec2(to.x - S(9), to.y - S(12)), ImVec2(to.x - S(9) + wide, to.y + S(12)), IM_COL32(16, 18, 24, 225), S(6));
        PutText(list, to, t.title, kText, IM_COL32_WHITE);
      }
    if (clicked && grip.empty() && !dragging && !commands->Busy()) {
      auto hold = [&](const char* name, float now) {
        if (grips[nearest].name == name) grip = name, gripValue = now, gripFrom = holdAt = m;
      };
      for (const maptool::TurretValue& t : maptool::kTurretValues)
        if (!tread) hold(t.name, p.turret.*t.value);
      for (const auto& t : maptool::kTreadValues)
        if (tread) hold(t.name, p.tread.*t.value);
    }
    if (!grip.empty() && ImGui::IsMouseDown(0) && std::hypot(m.x - holdAt.x, m.y - holdAt.y) >= 1) {
      holdAt = m;
      Send(tread ? "part_tread" : "part_turret", "\"id\":" + std::to_string(p.id) + ",\"" + grip + "\":" + Number(commands->GripValue(partsOf, p.id, grip, gripValue, {gripFrom.x, gripFrom.y}, {m.x, m.y}, Window().x, Window().y)), {true, false});
    }
    return true;
  }

  void PartsPanel() {
    Title("Parts", "Plates, ready-made pieces and wires for this unit. Its own files stay as they are.");
    const std::string shown = commands->UnitShown();
    if (shown.empty()) {
      Gap(14);
      if (Button("Choose a unit", {.width = -1})) unitTool = kUnitChoose;
      return;
    }
    if (partsOf != shown) {
      partsOf = shown, partChosen = 0, partPixels.clear(), partCheck = JsonValue(), partTrouble = -1, pickBone = false;
      parted.insert(shown);
      Run("part_list", "{\"unit\":" + maptool::Quoted(shown) + "}");  // (reads what was saved)
      if (const maptool::UnitKind* u = UnitOf(shown); u && KitNamed(u->faction)) partKit = u->faction;
      for (maptool::UnitPart& p : partInks) p = {}, p.size = std::clamp(std::round(PaintSize() * 8) / 20, 0.2f, 4.0f);  // (a size that fits the unit)
      partInks[kLight].size = 1, lightOf.clear();  // (a light's height does so by itself)
      partStyle.clear();
    }
    const std::vector<maptool::Kit>& kits = commands->Kits();
    Gap(14);
    if (kits.empty()) return Hint("There are no parts here yet.");
    if (!KitNamed(partKit)) partKit = kits[0].name;
    const char* ways[] = {"Add", "Change", "Check", "Old"};
    if (Choice("##partshow", ways, 4, &partHow)) partPixels.clear(), pickBone = false;
    if (partHow == 3) return OldPartsPanel();
    if (partHow == 2) return PartsCheckPanel();
    if (partHow == 1) return PartChangePanel();
    if (kits.size() > 1) {
      Heading("Set");
      std::vector<const char*> names;
      int which = 0;
      for (const maptool::Kit& k : kits) {
        if (k.name == partKit) which = static_cast<int>(names.size());
        names.push_back(k.title.c_str());
      }
      if (Choice("##kits", names.data(), static_cast<int>(names.size()), &which)) partKit = kits[static_cast<size_t>(which)].name;
    }
    const maptool::Kit& kit = *KitNamed(partKit);
    if (!kit.Piece(partPiece) && !kit.pieces.empty()) partPiece = kit.pieces[0].name;
    const char* kinds[] = {"Plates", "Pieces", "Wires", "", "Barrels", "Turrets", "Treads", "Wheels", "Lights", "Engines", "Wings"};
    std::vector<int> there;
    const int shows = kit.Piece(partPiece) ? KindOf(*kit.Piece(partPiece)) : kPlate;
    for (int k = 0; k <= kWing; ++k)
      if (k != kArmor && std::any_of(kit.pieces.begin(), kit.pieces.end(), [k](const maptool::KitPiece& p) { return KindOf(p) == k; })) there.push_back(k);
    Gap(12);
    const size_t across = there.size() == 5 || there.size() == 6 ? 3 : 4;
    const float each = (Room() / look.scale - 8 * static_cast<float>(across - 1)) / static_cast<float>(across);
    for (size_t i = 0; i < there.size() && there.size() > 1; ++i) {
      if (i % across) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (!Button((std::string(kinds[there[i]]) + "##group").c_str(), {.on = there[i] == shows, .width = each}) || there[i] == shows) continue;
      for (const maptool::KitPiece& p : kit.pieces)
        if (KindOf(p) == there[i]) {
          partPiece = p.name, partPixels.clear(), partStyle.clear();
          break;
        }
      FitRunner(kit, there[i]);
    }
    const int only = kit.Piece(partPiece) ? KindOf(*kit.Piece(partPiece)) : kPlate;
    if (Pieces(kit, "Choose one", &partPiece, [only](const maptool::KitPiece& p) { return KindOf(p) == only; })) partPixels.clear(), partStyle.clear();
    OwnStyles(only);
    const maptool::KitPiece* piece = kit.Piece(partPiece);
    if (!piece) return;
    const int kind = KindOf(*piece);
    if (kind == kTurret) return TurretsPanel(), PartsRoom();
    if (kind == kTread || kind == kWheel) return RunnersPanel(kind == kTread), PartsRoom();
    if (kind == kThruster) return EnginesPanel(*piece), PartsRoom();
    if (kind == kWing) return WingsPanel(*piece), PartsRoom();
    if (kind == kBarrel) {
      OldGunsPanel();
      Heading(piece->title.c_str());
      BarrelSliders(kit, *piece, &partInks[kind]);
      return PartsRoom();
    }
    Heading(piece->title.c_str());
    if (kind == kLight && lightOf != partKit + "/" + partPiece + "/" + partStyle) {
      lightOf = partKit + "/" + partPiece + "/" + partStyle;
      if (partStyle.empty()) partInks[kLight].light = piece->light;
    }
    Hint(kind == kWire ? "Click where it starts, then where it ends." : kind == kLight ? "Click on the unit to set one. Drag for a row along a line." : !partInks[kind].fill.empty() ? "Click on a flat face of the unit." : "Click on the unit to set one. Drag for a row.");
    Gap(8);
    if (kind == kLight) LightSliders(kit, *piece, &partInks[kind]);
    else PartSliders(kit, *piece, &partInks[kind], kind != kWire, 0.06f);
    PartsRoom();
  }
  void PartChangePanel() {
    const std::shared_ptr<const maptool::UnitParts> now = commands->PartsOf(partsOf);
    Gap(12);
    if (now->parts.empty()) return Hint("Nothing is on this unit yet.");
    const bool many = now->parts.size() > 6;
    if (many) ImGui::BeginChild("##partlist", ImVec2(0, S(190)));
    for (const maptool::UnitPart& p : now->parts) {
      const maptool::Kit* kit = KitNamed(p.kit);
      const maptool::KitPiece* piece = kit ? kit->Piece(p.piece) : nullptr;
      const auto made = commands->MadeOf(partsOf, p.id);
      const std::string small = made && !made->wires.empty() ? "moves" : made && made->pieces > 1 ? std::to_string(made->pieces) : "";
      if (Row(("##part" + std::to_string(p.id)).c_str(), (made && std::any_of(made->notes.begin(), made->notes.end(), [](const std::string& n) { return !n.ends_with(" old parts"); }) ? "! " : "") + (p.old ? OldTitle(p) : piece ? piece->title : p.piece), small, p.id == partChosen)) partChosen = p.id == partChosen ? 0 : p.id;
    }
    if (many) ImGui::EndChild();
    const maptool::UnitPart* p = now->Part(partChosen);
    const maptool::Kit* kit = p ? KitNamed(p->kit) : nullptr;
    const maptool::KitPiece* piece = kit ? kit->Piece(p->piece) : nullptr;
    if (p && p->old && kit) {
      if (!dragging && !commands->Busy()) partEdit = *p;
      return OldChangePanel(*kit, *p);
    }
    if (!piece) return Gap(10), Hint("Click on one, here or on the unit.");
    if (p->turret.length > 0) {
      if (!dragging && !commands->Busy()) partEdit = *p;
      return TurretChangePanel(*kit, *piece, *p);
    }
    if (p->tread.length > 0 || p->wheel.radius > 0) {
      if (!dragging && !commands->Busy()) partEdit = *p;
      return TreadChangePanel(*kit, *piece, *p);
    }
    const auto made = commands->MadeOf(partsOf, p->id);
    if (!dragging && !commands->Busy()) partEdit = *p;
    const int kind = KindOf(*piece);
    const std::string id = "\"id\":" + std::to_string(p->id);
    ImGui::PushID(static_cast<int>(p->id));
    Heading(piece->title.c_str());
    if (made)  // (each once, as a sentence)
      for (size_t i = 0; i < made->notes.size(); ++i)
        if (const std::string& note = made->notes[i]; !note.empty() && std::find(made->notes.begin(), made->notes.begin() + static_cast<std::ptrdiff_t>(i), note) == made->notes.begin() + static_cast<std::ptrdiff_t>(i))
          Hint((static_cast<char>(std::toupper(static_cast<unsigned char>(note[0]))) + note.substr(1) + ".").c_str());
    Hint(p->inTurret ? "It belongs to a turret, which sets its thickness." : p->weapon ? "It is in place of the old one." : kind == kWire ? "Drag its dots. A double click on the wire adds one, a double click on a dot takes it away." : !p->fill.empty() ? "Drag it to another flat face." : p->points.size() > 1 ? "Drag its dots to move the row." : "Drag it on the unit to move it.");
    Gap(8);
    if (kind == kBarrel) {
      const char* tabs[] = {"The barrel", "Its sections"};
      Choice("##barreltab", tabs, 2, &barrelTab);
      Gap(10);
      if (barrelTab) SectionsPanel(*kit, *piece, *p);
    }
    if (kind == kThruster) {
      const char* tabs[] = {"The engine", "Its sections", "Its flame"};
      Choice("##enginetab", tabs, 3, &engineTab);
      Gap(10);
      if (engineTab == 1) EngineSections(*kit, *piece, *p);
      else if (engineTab == 2) EngineFlame(*p);
      else OldEngine(*p, made ? made->thick : p->thickness);
    }
    const Slid slid = kind == kWing ? WingChange(*kit, *piece, *p, &partEdit, made ? made->length : 0, made ? made->thick : 0) : kind == kLight ? LightSliders(*kit, *piece, &partEdit) : kind == kThruster ? engineTab ? Slid() : EngineSliders(*piece, &partEdit, false, made ? made->thick : 0) : kind == kBarrel ? barrelTab ? Slid() : BarrelSliders(*kit, *piece, &partEdit) : PartSliders(*kit, *piece, &partEdit, p->points.size() > 1, p->slack < 0 && made ? made->slack : 0.06f);
    if (kind == kWing) {  // (sent by its own panel)
    } else if (kind == kLight) Send("part_light", id + "," + LightValues(partEdit), slid);
    else if (kind == kThruster) Send("part_thruster", id + "," + EngineValues(partEdit, false), engineTab ? Slid() : slid);
    else if (kind != kBarrel || !barrelTab) Send("part_set", id + "," + PartValues(partEdit, kind), slid);
    Heading("Moves with");
    const render::Model* model = picture->world()->models.Unit(partsOf);
    const int first = p->bone >= 0 ? p->bone : p->points.front().bone, last = p->bone >= 0 ? p->bone : p->points.back().bone;
    auto name = [&](int b) { return b >= 0 && b < static_cast<int>(model->bones.size()) && !Same(model->bones[static_cast<size_t>(b)].name, partsOf) ? PartName(model->bones[static_cast<size_t>(b)].name) : std::string("The body"); };
    Hint((name(first) + (last != first ? " and " + name(last) : "") + (p->bone >= 0 ? ", chosen by you" : "")).c_str());
    Gap(8);
    if (Button(pickBone ? "Click on it\xE2\x80\xA6" : "Choose", {.on = pickBone, .width = (Room() - S(8)) / 2 / look.scale})) pickBone = !pickBone;
    Tip("Then click on the part of the unit it has to move with");
    ImGui::SameLine(0, S(8));
    if (Button("Where it lies", {.enabled = p->bone >= 0, .width = -1})) Run("part_set", "{" + id + ",\"bone\":null}");
    std::string other = p->piece;
    if (Pieces(*kit, "Another in its place", &other, [kind](const maptool::KitPiece& k) { return KindOf(k) == kind; }) && other != p->piece) Run(kind == kThruster ? "part_thruster" : kind == kWing ? "part_wing" : "part_set", kind == kThruster || kind == kWing ? "{" + id + ",\"preset\":" + maptool::Quoted(other) + "}" : "{" + id + ",\"piece\":" + maptool::Quoted(other) + (kind == kBarrel ? ",\"sections\":null}" : "}"));
    KeepLook(id);
    Gap(12);
    if (Button("Remove it", {.width = -1})) RemovePart();
    Tip("The Delete key does it too");
    ImGui::PopID();
    PartsRoom();
  }
  bool outlineOn = false;  // the game's own model's outline over the unit shown (unit_outline)
  std::string outlineOf;
  JsonValue outline;
  void OutlineCard() {
    if (outlineOn && outlineOf != partsOf) outlineOn = false, outline = JsonValue();  // (the lines went with the other unit)
    bool on = outlineOn;
    if (SwitchCard("The original's outline", "The game's own model as amber lines over this one, from any side.", &on) && !commands->Busy()) {
      outlineOn = on, outlineOf = partsOf;
      Run("unit_outline", std::string("{\"show\":") + (on ? "true" : "false") + "}", [this](const JsonValue& v) { outline = v; }, [this] { outlineOn = false; });
    }
    if (!outlineOn || outline["side"].kind != JsonValue::Object) return;
    Gap(6);
    const struct {
      const char* key;
      const char* name;
    } views[] = {{"above", "From above"}, {"side", "From the side"}, {"front", "From the front"}};
    for (const auto& view : views) {
      char text[96];
      std::snprintf(text, sizeof(text), "%s: %.1f %% outside, %.1f %% missing", view.name, outline[view.key]["outside"].NumberOr(0), outline[view.key]["missing"].NumberOr(0));
      Hint(text);
    }
    Tip("Outside: how much of this unit lies beyond the original's shape. Missing: how much of the original's shape it leaves empty. Per cent of the original's area, both at rest");
  }
  void PartsCheckPanel() {
    Gap(12);
    OutlineCard();
    Gap(14);
    Hint("Turns every turret and barrel as far as it goes and looks for wires that get too short and parts that go into something.");
    Gap(10);
    if (Button("Check now", {.primary = true, .enabled = !commands->PartsOf(partsOf)->parts.empty() && !commands->Busy(), .width = -1}))
      Run("part_check", "{}", [this](const JsonValue& v) { partCheck = v, partTrouble = -1, partCheckOf = commands->LastChange().number; });
    if (partCheck["unit"].StringOr("") != partsOf) return;
    const std::vector<JsonValue>& all = partCheck["troubles"].items;
    const std::string count = std::to_string(all.size()) + (all.size() == 1 ? " fault" : " faults");
    Heading(all.empty() ? "All is well" : count.c_str());
    if (partCheckOf != commands->LastChange().number) return Hint("Something has changed since. Check again.");
    for (size_t i = 0; i < all.size(); ++i) {
      std::string what = all[i]["what"].StringOr("");
      const maptool::UnitPart* p = commands->PartsOf(partsOf)->Part(static_cast<uint32_t>(all[i]["part"].NumberOr(0)));
      const maptool::Kit* kit = p ? KitNamed(p->kit) : nullptr;
      if (const maptool::KitPiece* piece = kit ? kit->Piece(p->piece) : nullptr) what = piece->title + ": " + what;
      if (Row(("##trouble" + std::to_string(i)).c_str(), what, "", partTrouble == static_cast<int>(i))) {
        partTrouble = static_cast<int>(i), partChosen = static_cast<uint32_t>(all[i]["part"].NumberOr(0));
        Run("part_check", "{\"show\":" + std::to_string(i + 1) + "}");
      }
      Tip(what);
    }
    if (partTrouble < 0) return;
    Gap(10);
    if (Button("Back to rest", {.width = -1})) partTrouble = -1, Run("unit_pose", "{\"unit\":" + maptool::Quoted(partsOf) + ",\"rest\":true}");
  }
  void PartsMouse() {
    const ImGuiIO& io = ImGui::GetIO();
    OldKeep();
    ExhaustsKeep();
    FlamesKeep();
    if (!Parts() || partHow != 1 || !partChosen) StopDrive();
    if (partTrouble >= 0 && (!Parts() || partHow != 2) && !commands->Busy()) partTrouble = -1, Run("unit_pose", "{\"unit\":" + maptool::Quoted(partsOf) + ",\"rest\":true}");  // (the pose was the check's)
    if (!Parts() || ask != kAskNothing) {
      partPixels.clear(), partPressed = pickBone = partMoves = false, partPoint = -1;
      return;
    }
    TexturesView();
    if (partHow != 0 && partChosen) DrawLines(commands->PartLinesOf(partsOf, partChosen), IM_COL32_WHITE);
    const bool free = !io.WantCaptureMouse && ImGui::IsMousePosValid() && !ImGui::IsMouseDown(1) && !ImGui::IsMouseDown(2), clicked = free && ImGui::IsMouseClicked(0);
    if (clicked && !commands->PartsShown()) {  // (Compare is on)
      Run("part_show", "{\"on\":true}");
      return Say("Your parts are shown again.");
    }
    if (partHow == 0) AddPartMouse(io.MousePos, free, clicked);
    else if (partHow == 1) ChangePartMouse(io.MousePos, free, clicked);
    else if (partHow == 3) OldPartMouse(io.MousePos, clicked);
  }
  static std::string Pixel(float x, float y) { return "[" + Number(x) + "," + Number(y) + "]"; }
  std::string PartWindow() const { return ",\"window\":[" + Number(Window().x) + "," + Number(Window().y) + ",0]"; }
  // A click on the hull sets an engine, its middle there.
  void AddEngineMouse(ImVec2 m, bool free, bool clicked) {
    maptool::MapCommands::HullPoint hull;
    const bool over = free && commands->HullAt(m.x, m.y, Window().x, Window().y, &hull) && hull.unit == partsOf;
    if (clicked && !over) Say("Click on the unit itself.");
    if (clicked && over && !commands->Busy())
      Run("part_thruster", "{\"kit\":" + maptool::Quoted(partKit) + ",\"preset\":" + maptool::Quoted(partPiece) + "," + EngineValues(partInks[kThruster], true) + ",\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow() + "}",
          [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)), partHow = 1, engineTab = 0; });
    if (over) ImGui::GetBackgroundDrawList()->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
  }
  // A click sets a plate or a piece, a drag a row of them; a wire: two clicks, or a drag.
  void AddPartMouse(ImVec2 m, bool free, bool clicked) {
    const maptool::Kit* kit = KitNamed(partKit);
    const maptool::KitPiece* piece = kit ? kit->Piece(partPiece) : nullptr;
    const int kind = piece ? KindOf(*piece) : kTurret;
    if (kind == kTurret || kind == kTread || kind == kWheel || (kind == kLight && partInks[kind].light.height < 0)) return;
    if (kind == kThruster) return AddEngineMouse(m, free, clicked);
    if (kind == kWing) return AddWingMouse(m, free, clicked);
    if (!partPixels.empty() && !SameView(partView, commands->camera)) {  // (the first place stays where it is on the unit)
      ImVec2 at;
      if (picture->Project(partFirst, &at.x, &at.y)) partPixels[0] = {at.x, at.y}, partView = commands->camera;
      else partPixels.clear();
    }
    maptool::MapCommands::HullPoint hull;
    const bool over = free && commands->HullAt(m.x, m.y, Window().x, Window().y, &hull) && hull.unit == partsOf;
    bool sets = false;
    if (clicked && !over) Say("Click on the unit itself.");
    if (clicked && over) {
      if (partPixels.empty()) partPixels = {{m.x, m.y}}, partView = commands->camera, partFirst = hull.at, partPressed = true;
      else sets = true;
    }
    const bool far = !partPixels.empty() && std::hypot(m.x - partPixels[0].first, m.y - partPixels[0].second) > S(8);
    if (partPressed && !ImGui::IsMouseDown(0)) partPressed = false, sets = kind != kWire || (far && over);
    if (!over && partPixels.empty()) return;
    std::vector<std::pair<float, float>> pixels = partPixels;
    if (over && (pixels.empty() || (far && kind != kBarrel && (kind != kPlate || partInks[kind].fill.empty())))) pixels.emplace_back(m.x, m.y);
    std::string places;
    for (const auto& [x, y] : pixels) places += (places.empty() ? "" : ",") + Pixel(x, y);
    const bool light = kind == kLight;
    const std::string values = "{\"kit\":" + maptool::Quoted(partKit) + ",\"piece\":" + maptool::Quoted(partPiece) + "," + (light ? LightPlace(partInks[kind]) + ",\"light_shape\":" + maptool::LightJson(partInks[kind].light) : PartValues(partInks[kind], kind));
    if (sets && (kind != kWire || pixels.size() > 1)) {
      partPixels.clear(), partPreview.clear(), partPreviewOf.clear();
      return Run(light ? "part_light" : "part_add", (light ? "{\"kit\":" + maptool::Quoted(partKit) + ",\"preset\":" + maptool::Quoted(partPiece) + "," + LightValues(partInks[kind]) : values) + ",\"pixels\":[" + places + "]" + PartWindow() + "}", [this](const JsonValue& v) { partChosen = static_cast<uint32_t>(v["id"].NumberOr(0)); });
    }
    const render::Camera& c = commands->camera;
    std::string of = partsOf + values + places;
    for (const float f : {c.heading, c.pitch, c.distance, c.target.x, c.target.y, c.target.z}) of += " " + Number(f);
    if (of != partPreviewOf) {
      partPreviewOf = of;
      JsonValue v;
      std::string why;
      partPreview.clear();
      if (render::ReadJson(values + "}", &v, &why)) partPreview = commands->PartPreview(partsOf, v, pixels, Window().x, Window().y);
    }
    DrawLines(partPreview, IM_COL32(255, 255, 255, 220));
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    if (!partPixels.empty()) list->AddCircleFilled(ImVec2(partPixels[0].first, partPixels[0].second), S(4), IM_COL32_WHITE);
    if (over) list->AddCircleFilled(m, S(2.5f), IM_COL32_WHITE);
  }
  // A click chooses one; its places are dots to drag (one place: the part itself).
  void ChangePartMouse(ImVec2 m, bool free, bool clicked) {
    const std::shared_ptr<const maptool::UnitParts> now = commands->PartsOf(partsOf);
    const maptool::UnitPart* p = now->Part(partChosen);
    maptool::MapCommands::HullPoint hull;
    const bool over = free && commands->HullAt(m.x, m.y, Window().x, Window().y, &hull) && hull.unit == partsOf;
    if (pickBone && p) {
      if (clicked && !over) Say("Click on the unit itself.");
      if (clicked && over) pickBone = false, Run("part_set", "{\"id\":" + std::to_string(p->id) + ",\"bone\":" + maptool::Quoted(hull.bone.empty() ? partsOf : hull.bone) + "}");
      return;
    }
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    std::vector<ImVec2> dots;
    int nearest = -1;
    if (p && (p->turret.length > 0 || p->tread.length > 0) && TurretMouse(*p, m, free, clicked)) return;
    if (p && !p->weapon && !p->old && p->turret.length <= 0 && p->tread.length <= 0 && p->wheel.radius <= 0) {
      float closest = S(11);
      for (const Vec3& at : commands->PartHandles(partsOf, p->id)) {
        ImVec2 d;
        if (!picture->Project(at, &d.x, &d.y)) d = ImVec2(-1e4f, -1e4f);
        if (const float off = std::hypot(m.x - d.x, m.y - d.y); free && off < closest) closest = off, nearest = static_cast<int>(dots.size());
        dots.push_back(d);
      }
      for (int i = 0; i < static_cast<int>(dots.size()); ++i) {
        const float big = S(i == (partPoint >= 0 ? partPoint : nearest) ? 7.0f : 5.0f);
        KnownAt("dot", static_cast<size_t>(i) + 1, dots[static_cast<size_t>(i)]);
        list->AddCircleFilled(dots[static_cast<size_t>(i)], big, look.theme->accent);
        list->AddCircle(dots[static_cast<size_t>(i)], big, IM_COL32_WHITE, 0, S(1.8f));
      }
    }
    const std::string id = p ? "\"id\":" + std::to_string(p->id) : "";
    uint32_t under = free && partPoint < 0 && nearest < 0 ? commands->PartAt(partsOf, m.x, m.y, Window().x, Window().y) : 0;
    if (clicked && nearest < 0)  // (a thin wire need not be hit exactly)
      for (const ImVec2 by : {ImVec2(-1, 0), ImVec2(1, 0), ImVec2(0, -1), ImVec2(0, 1)})
        if (!under) under = commands->PartAt(partsOf, m.x + S(6) * by.x, m.y + S(6) * by.y, Window().x, Window().y);
    const maptool::Kit* kit = p ? KitNamed(p->kit) : nullptr;
    const maptool::KitPiece* piece = kit ? kit->Piece(p->piece) : nullptr;
    if (piece && KindOf(*piece) == kWire && free && ImGui::IsMouseDoubleClicked(0) && !commands->Busy() && !dragging) {
      if (nearest > 0 && nearest + 1 < static_cast<int>(dots.size())) return Run("part_set", "{" + id + ",\"point\":" + std::to_string(nearest + 1) + ",\"drop\":true}");
      if (nearest < 0 && under == p->id) {
        size_t after = 0;
        float best = 1e9f;
        for (size_t i = 0; i + 1 < dots.size(); ++i) {
          const ImVec2 along(dots[i + 1].x - dots[i].x, dots[i + 1].y - dots[i].y);
          const float share = std::clamp(((m.x - dots[i].x) * along.x + (m.y - dots[i].y) * along.y) / std::max(along.x * along.x + along.y * along.y, 1.0f), 0.0f, 1.0f);
          if (const float off = std::hypot(m.x - dots[i].x - along.x * share, m.y - dots[i].y - along.y * share); off < best) best = off, after = i;
        }
        return Run("part_set", "{" + id + ",\"point\":" + std::to_string(after + 1) + ",\"insert\":true,\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow() + "}");
      }
    }
    if (clicked && !dragging) {
      if (nearest < 0) partChosen = under;
      const maptool::UnitPart* held = now->Part(partChosen);
      partPoint = nearest >= 0 ? nearest : held && !held->old && held->turret.length <= 0 && held->tread.length <= 0 && held->wheel.radius <= 0 && held->points.size() == 1 ? 0 : -1;
      partMoves = false, holdAt = m;
      return;
    }
    if (partPoint >= 0 && !ImGui::IsMouseDown(0)) {
      if (partMoves) dragEnds = dragging;
      partPoint = -1, partMoves = false;
    }
    if (partPoint >= 0 && p && over && ImGui::IsMouseDragging(0, S(4)) && std::hypot(m.x - holdAt.x, m.y - holdAt.y) >= 1) {
      holdAt = m, partMoves = true;
      Send("part_set", id + ",\"point\":" + std::to_string(partPoint + 1) + ",\"pixels\":[" + Pixel(m.x, m.y) + "]" + PartWindow(), {true, false});
    }
    if (under && under != partChosen) DrawLines(commands->PartLinesOf(partsOf, under), IM_COL32(255, 255, 255, 130));
  }

  void Side() {
    if (!side || settings || tries || map.empty()) return;
    char id[16];
    std::snprintf(id, sizeof id, "##side%d", page == kPageSound ? soundPick ? 400 : 401 : page == kPageTextures ? paintPick || !Textures() ? 300 : 301 + static_cast<int>(paintTool) : page == kPageUnit ? 100 + static_cast<int>(unitTool) : page == kPageEffects ? 200 + static_cast<int>(effectTool) : static_cast<int>(tool));
    BeginPanel(id, ImVec2(Window().x - S(kEdge), S(kRailTop)), kSideWidth, 0, kSidePad, ImVec2(1, 0), Window().y - S(kRailTop + kEdge + (theirs.empty() ? 0 : 70)));
    if (page == kPageSound) {
      if (soundPick) UnitPanel();
      else sound->Side();
      EndPanel();
      return;
    }
    if (page == kPageTextures) {
      if (paintPick || !Textures()) UnitPanel();
      else TexturesPanel();
      EndPanel();
      return;
    }
    if (page == kPageEffects) {
      if (effectTool == kEffectWeapons) WeaponsPanel();
      else if (effectTool == kEffectAlone) AlonePanel();
      else UnitPanel();
      EndPanel();
      return;
    }
    if (page == kPageUnit) {
      if (unitTool == kUnitMaterials) UnitMaterialsPanel();
      else if (unitTool == kUnitParts) PartsPanel();
      else if (unitTool == kUnitLights) LightsPanel();
      else if (unitTool == kUnitDeath) DeathPanel();
      else UnitPanel();
      EndPanel();
      return;
    }
    switch (tool) {
      case kToolLook: LookPanel(); break;
      case kToolSculpt: SculptPanel(); break;
      case kToolPaint: PaintPanel(); break;
      case kToolMaterials: MaterialsPanel(); break;
      case kToolWater: WaterPanel(); break;
      case kToolPlace: PlacePanel(); break;
      default: break;
    }
    EndPanel();
  }

  void Sky() {
    if (page == kPageSound) return sound->Player();
    if (map.empty()) return;
    BeginPanel("##sky", ImVec2(Window().x / 2, Window().y - S(kEdge)), 0, 0, 10, ImVec2(0.5f, 1));
    const float top = ImGui::GetCursorPosY();
    auto next = [top](float gap, float down) {
      ImGui::SameLine(0, S(gap));
      ImGui::SetCursorPosY(top + S(down));
    };
    if (IconButton("##own", icon::kSun, ownLight ? "The map's own light is on" : "Back to the map's own light", true, ownLight)) ownLight = true, Run("light_set", "{\"own\":true}");
    next(12, 7);
    if (Track("##hour", &hour, 0, 24, S(250), {.digits = 2, .plain = 12, .grey = true}).changed) SendLight();
    next(14, 7);
    char clock[16];
    const int minutes = static_cast<int>(std::lround(hour * 60)) % 1440;
    std::snprintf(clock, sizeof clock, "%02d:%02d", minutes / 60, minutes % 60);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* list = ImGui::GetWindowDrawList();
    PutText(list, ImVec2(at.x, at.y + S(9)), ownLight ? "Map's" : clock, kText, ownLight ? look.theme->quiet : look.theme->text);
    list->AddLine(ImVec2(at.x + S(50), at.y - S(2)), ImVec2(at.x + S(50), at.y + S(20)), look.theme->line, S(1));
    ImGui::Dummy(ImVec2(S(50), S(18)));
    next(12, 0);
    for (int i = 0; i < kWeathers; ++i) {
      if (i) next(2, 0);
      if (IconButton(kWeather[i].name, kWeather[i].icon, kWeather[i].tip, true, !ownLight && weather == i)) weather = i, SendLight();
    }
    if (!ownLight && weather >= 0 && kWeather[weather].strength) {
      next(12, 7);
      if (Track("##strength", &strength, 0, 1, S(90), {.as = 100, .plain = 0.5f, .grey = true}).changed) SendLight();
      Tip("How strong");
    }
    EndPanel();
  }

  void Overview() {
    if (FlatView()) return;
    float w = 0, h = 0;
    picture->MapSize(&w, &h);
    if (map.empty() || w <= 0 || h <= 0) return;
    BeginPanel("##overview", ImVec2(S(kEdge), Window().y - S(kEdge)), kMapSize * std::min(1.0f, w / h), kMapSize * std::min(1.0f, h / w), 0, ImVec2(0, 1));
    const ImVec2 at = ImGui::GetWindowPos(), is = ImGui::GetWindowSize(), b(at.x + is.x, at.y + is.y);
    ImDrawList* list = ImGui::GetWindowDrawList();
    if (overviewTexture) list->AddImageRounded(ImTextureID{overviewTexture.id}, at, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRound));
    if (checkTexture && Checking() && check && checkShown == checkWho) list->AddImageRounded(ImTextureID{checkTexture.id}, at, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRound));
    // what the window sees of the ground
    const render::Camera& c = commands->camera;
    ImVec2 corner[4];
    for (int i = 0; i < 4; ++i) {
      const render::Ray ray = c.PixelRay(i == 1 || i == 2 ? Window().x : 0, i >= 2 ? Window().y : 0, Window().x, Window().y);
      const float most = 3 * std::max(w, h), down = ray.direction.y < -1e-4f ? (ray.origin.y - c.target.y) / -ray.direction.y : most;
      const Vec3 p = ray.origin + ray.direction * std::clamp(down, 0.0f, most);
      corner[i] = ImVec2(at.x + p.x / w * is.x, at.y + p.z / h * is.y);
    }
    list->PushClipRect(ImVec2(at.x + S(2), at.y + S(2)), ImVec2(b.x - S(2), b.y - S(2)), true);
    list->AddConvexPolyFilled(corner, 4, IM_COL32(255, 255, 255, 34));
    list->AddPolyline(corner, 4, IM_COL32_WHITE, S(1.6f), ImDrawFlags_Closed);
    list->PopClipRect();
    list->AddRect(at, b, look.theme->line, S(kRound), S(1));
    ImGui::InvisibleButton("##go", is);
    if (ImGui::IsItemActive()) {
      const ImVec2 m = ImGui::GetIO().MousePos;
      commands->camera.target.x = std::clamp((m.x - at.x) / is.x, 0.0f, 1.0f) * w;
      commands->camera.target.z = std::clamp((m.y - at.y) / is.y, 0.0f, 1.0f) * h;
      commands->Settle();
    }
    EndPanel();
  }

  // The last step a language model (or a script) made, with its own undo.
  void Theirs() {
    const auto& last = commands->LastChange();
    if (last.number != heard) {
      heard = last.number;
      const bool asked = last.command == "protect_set" && last.by == "window";  // (Refresh's own question)
      const bool unit = last.command == "unit_paint";  // (nothing of the map's)
      if (!dragging && !stroke && !asked && !unit) stale = true;
      if (last.command == "protect_set" && !asked) keepStale = true;
      if (!unit) overviewWait = std::min(overviewWait, 0.8f);
      if (last.by == "channel") {
        if (rocking && (last.command == "undo" || last.command == "redo" || last.command == "rock_set" || last.command == "rock_open"))  // (its panel shows what it is now)
          rockNew = rockEnds = rockWhole = rockKept = false, SetRock("", false);
        if (last.command == "rock_close") rocking = rockNew = rockWhole = false;
        theirs.clear();
        if (last.command == "sculpt") theirs = "Claude shaped the land";
        else if (last.command == "paint") theirs = "Claude painted the ground";
        else if (last.command.rfind("layer", 0) == 0) theirs = "Claude changed the ground";
        else if (last.command.rfind("prop_", 0) == 0) theirs = "Claude placed trees or rocks";
        else if (last.command == "planet_set") theirs = "Claude changed the light";
        else if (last.command.rfind("stand_", 0) == 0) theirs = "Claude placed units or buildings";
        else if (last.command.rfind("point_", 0) == 0) theirs = "Claude changed the markers";
        else if (commands->UndoPlace() != stepsSeen && (last.command.rfind("paint_", 0) == 0 || last.command.rfind("lines_", 0) == 0)) theirs = "Claude painted on the unit";  // (not one that only shows or saves)
        else if (commands->UndoPlace() != stepsSeen && last.command.rfind("part_", 0) == 0) theirs = "Claude changed the unit's parts";
        theirsUndo = commands->UndoPlace();
      }
    }
    stepsSeen = commands->UndoPlace();
    if (!theirs.empty() && stepsSeen != theirsUndo) theirs.clear();  // (another step since: the plain undo is that one's)
    if (theirs.empty() || map.empty()) return;
    BeginPanel("##theirs", ImVec2(Window().x - S(kEdge), Window().y - S(kEdge)), kSideWidth, 58, 0, ImVec2(1, 1));
    const ImVec2 at = ImGui::GetWindowPos();
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddCircleFilled(ImVec2(at.x + S(18), at.y + S(29)), S(4), kGood);
    PutText(list, ImVec2(at.x + S(32), at.y + S(29)), theirs, kText, look.theme->text);
    ImGui::SetCursorScreenPos(ImVec2(at.x + S(kSideWidth - 14 - 56), at.y + S(15)));
    if (Button("Undo", {.width = 56, .height = 28})) Run("undo", "{}");
    EndPanel();
  }

  void Notice(float seconds) {
    const std::string at = busy < 0.25f || stroke ? "" : mine.empty() ? "other" : mine.front().second;
    std::string text;
    bool bad = false;
    if (at == "map_open") text = "Opening the map\xE2\x80\xA6";
    else if (at == "map_new") text = "Making the map\xE2\x80\xA6";
    else if (at == "overlay_save" || at == "paint_save") text = "Saving\xE2\x80\xA6";
    else if (at == "death_play" || at == "weapon_play" || at == "effect_play" || at == "unit_show" || at == "paint_open") text = busy > 4 ? "Getting it ready. The first time takes about a minute\xE2\x80\xA6" : "Getting it ready\xE2\x80\xA6";
    else if (at == "play_set" || at == "play_part" || at == "play_load") text = "Going to that moment\xE2\x80\xA6";
    else if (at.rfind("paint_", 0) == 0) text = busy > 1 ? "Painting\xE2\x80\xA6" : "";
    else if (at == "other") text = "Claude is working\xE2\x80\xA6";
    else if (!at.empty()) text = "Changing the ground\xE2\x80\xA6";
    else if ((noticeLeft -= seconds) > 0) text = notice, bad = noticeBad;
    if (text.empty()) return;
    // (a long one in several lines)
    const float room = std::min(std::ceil(TextSize(text, kText).x / look.scale) + 1, 560.0f), left = bad ? 34.0f : 18.0f;
    const float tall = look.text->CalcTextSizeA(S(kText), FLT_MAX, S(room), text.c_str()).y / look.scale;
    BeginPanel("##notice", ImVec2(Window().x / 2, Window().y - S(kEdge + (map.empty() ? 0 : kSkyHeight + 12))), left + room + 18, tall + 24, 0, ImVec2(0.5f, 1));
    const ImVec2 p = ImGui::GetWindowPos();
    ImDrawList* list = ImGui::GetWindowDrawList();
    if (bad) PutText(list, ImVec2(p.x + S(18), p.y + S(20)), "!", kText, kWarn, true);
    list->AddText(look.text, S(kText), ImVec2(p.x + S(left), p.y + S(12)), look.theme->text, text.c_str(), nullptr, S(room));
    EndPanel();
  }

  // Save what is not saved first?
  void Question() {
    if (ask == kAskTries && commands->TriesUnsaved().empty()) ask = kAskNothing;  // (kept meanwhile, by a chat or a command that waited)
    if (ask == kAskNothing) return;
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), Window(), IM_COL32(0, 0, 0, 110));
    ImGui::SetNextWindowFocus();
    BeginPanel("##ask", ImVec2(Window().x / 2, Window().y / 2), 372, 0, 22, ImVec2(0.5f, 0.5f));
    ImGui::PushTextWrapPos(0);
    if (ask == kAskRock) {  // (keeping it needs a name: its own panel has that)
      Title("Close without keeping the rock?", "It is lost if you do.");
      ImGui::PopTextWrapPos();
      Gap(20);
      if (Button("Back to it", {.primary = true, .width = 104})) {
        ask = kAskNothing;
        if (!rocking && !map.empty()) ToRocks();
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ask = kAskNothing;
      ImGui::SameLine(0, S(8));
      if (Button("Close", {.width = 104})) {
        ask = kAskNothing;
        if (rocking) CloseRock();
        rockLeft.reset(), rocksOlder.clear();
        PostMessageW(window, WM_CLOSE, 0, 0);
      }
      return EndPanel();
    }
    if (ask == kAskTries) {  // (keeping them is by unit, on its own page: "Keep these lights", "Keep it")
      const std::string tries = commands->TriesUnsaved();
      Title("Close without keeping what you tried?", ("Lights or effects tried on " + tries + " are not kept. They are lost if you close.").c_str());
      ImGui::PopTextWrapPos();
      Gap(20);
      if (Button("Back to it", {.primary = true, .width = 104}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ask = kAskNothing;
      ImGui::SameLine(0, S(8));
      if (Button("Close", {.width = 104})) {
        ask = kAskNothing;
        triesGiven = true;
        PostMessageW(window, WM_CLOSE, 0, 0);
      }
      return EndPanel();
    }
    const bool land = commands->Unsaved(), unit = ask == kAskClose && (PaintUnsaved() || PartsUnsaved());
    std::set<std::string> units;
    for (const std::string& u : painted)
      if (commands->PaintUnsaved(u)) units.insert(u);
    for (const std::string& u : parted)
      if (commands->PartsUnsaved(u)) units.insert(u);
    const std::string which = units.size() > 1 ? std::to_string(units.size()) + " units" : "the unit";
    Title((land && unit ? "Save your changes to the map and " + which + "?" : unit ? "Save what you made on " + which + "?" : "Save your changes to " + NameOf(map) + "?").c_str(), unit && !land ? "It is lost if you don't." : "They are lost if you don't.");
    ImGui::PopTextWrapPos();
    Gap(20);
    const Ask what = ask;
    // (saved: what was changed while it was being saved is asked for once more; not saved: that was the answer)
    auto on = [this, what](bool saved) {
      if (what == kAskOpen) return Open(askMap, !saved);
      if (what == kAskNew) return MakeNew();
      (saved ? triesGiven : closing) = true;
      PostMessageW(window, WM_CLOSE, 0, 0);
    };
    if (Button("Save", {.primary = true, .width = 104})) {
      ask = kAskNothing;
      std::function<void()> then = [on] { on(true); };
      if (unit) then = [this, on] { SavePaint([this, on] { SaveParts([on] { on(true); }); }); };
      // (a command under way or waiting may be a change: the save waits behind it)
      if (land || (commands->Busy() && !map.empty())) Save(then);
      else then();
    }
    ImGui::SameLine(0, S(8));
    if (Button("Don't save", {.width = 104})) ask = kAskNothing, on(false);
    ImGui::SameLine(0, S(8));
    if (Button("Cancel", {.width = 104}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ask = kAskNothing;
    EndPanel();
  }

  // --- the brush ---

  std::string Path() const {
    std::string path;
    for (const auto& p : points) path += (path.empty() ? "[" : ",[") + Number(p.first) + "," + Number(p.second) + "]";
    return path;
  }
  void SendPaint() {
    const std::string values = "{\"points\":[" + Path() + "],\"radius\":" + Number(paintRadius) + ",\"hardness\":" + Number(1 - softEdge) + ",\"share\":" + Number(paintShare) +
                               ",\"ragged\":" + Number(ragged) + (strokeTurned ? ",\"restore\":true" : ",\"layer\":" + std::to_string(paint)) +
                               (steepOnly ? ",\"steep_only\":true" : "") + (strokeSent ? ",\"again\":true}" : "}");
    strokeBusy = true;
    Run(
        "paint", values,
        [this](const JsonValue&) {
          strokeBusy = false;
          strokeSent = true;
        },
        [this] { strokeBusy = stroke = false; });
  }
  void SendScatter() {
    std::string values = "{\"points\":[" + Path() + "],\"radius\":" + Number(placeRadius);
    if (!strokeTurned) {
      std::string names;
      for (const std::string& p : chosen) names += (names.empty() ? "" : ",") + maptool::Quoted(p);
      values += ",\"props\":[" + names + "],\"spacing\":" + Number(spacing) + ",\"size_from\":" + Number(std::min(sizeFrom, sizeTo)) + ",\"size_to\":" + Number(std::max(sizeFrom, sizeTo)) +
                ",\"steep\":" + Number(steepest) + (placeKeep == 0 ? "" : placeKeep == 1 ? ",\"keep\":\"places\"" : ",\"keep\":\"nothing\"") + ",\"clumps\":" + Number(clumps) + ",\"water\":" + (inWater ? "true" : "false") + ",\"seed\":" + std::to_string(seed);
    } else if (eraseAll) {
      values += ",\"which\":\"all\"";
    }
    strokeBusy = true;
    Run(
        strokeTurned ? "prop_erase" : "prop_scatter", values + (strokeSent ? ",\"again\":true}" : "}"),
        [this](const JsonValue& v) {
          strokeBusy = false;
          strokeSent = true;
          if (strokeLast && !strokeTurned && v["placed"].NumberOr(1) <= 0) Say(placeKeep < 2 ? "Nothing fits here. \"Keep clear\" holds this ground free, or it is too steep." : "Nothing fits here: too steep or under water.");
        },
        [this] { strokeBusy = stroke = false; });
  }
  std::string Placed() const {
    return "\"prop\":" + maptool::Quoted(chosenLast) + ",\"x\":" + Number(heldX) + ",\"z\":" + Number(heldZ) + ",\"heading\":" + Number(heldTurn) + ",\"size\":" + Number(oneSize);
  }
  // One prop: set down or taken hold of by the press, then turned or moved until the button is let go.
  void OneProp(bool over, const Vec3& hit) {
    if (placeHow == kColour) return;
    if (over && ImGui::IsMouseClicked(0) && !commands->Busy()) {
      if (placeHow == kOne) {
        if (chosenLast.empty()) return Say("Choose what to place first.");
        const float turn = static_cast<float>(seed = seed * 73 % 997) * 360 / 997;
        heldX = hit.x, heldZ = hit.z, heldTurn = turn;
        const int steps = commands->UndoPlace();
        Run("prop_place", "{" + Placed() + "}", [this, steps](const JsonValue&) {
          // (turning it sets it down again in the place of this: one step of undo)
          heldDrag = dragging = ImGui::IsMouseDown(0);
          dragEnds = false;
          dragSteps = steps;
          dragNumber = commands->LastChange().number;
        });
      } else {
        LetGo();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        held = commands->PropAt(mouse.x, mouse.y, Window().x, Window().y);
        float best = held ? 0 : S(18);  // (a small one: the nearest to the mouse)
        for (const render::OverlayProp& p : commands->Props().placed) {
          ImVec2 at;
          if (best <= 0 || std::hypot(p.x - hit.x, p.z - hit.z) > 60 || !picture->Project({p.x, hit.y, p.z}, &at.x, &at.y)) continue;
          if (const float far = std::hypot(at.x - mouse.x, at.y - mouse.y); far < best) best = far, held = p.number;
        }
        if (const render::OverlayProp* p = Held()) heldX = p->x, heldZ = p->z, heldDrag = true;
      }
      return;
    }
    if (!heldDrag) return;
    const bool down = ImGui::IsMouseDown(0);
    if (over && down && ImGui::IsMouseDragging(0, S(6))) {
      if (placeHow == kOne) {  // (it looks towards the mouse)
        const float turn = std::fmod(std::atan2(hit.x - heldX, hit.z - heldZ) * 57.29578f + 360, 360.0f);
        if (std::fabs(turn - heldTurn) > 1) heldTurn = turn, Send("prop_place", Placed(), {true, false});
      } else if (std::hypot(hit.x - heldX, hit.z - heldZ) > 0.1f) {
        heldX = hit.x, heldZ = hit.z;
        Send("prop_change", "\"number\":" + std::to_string(held) + ",\"x\":" + Number(hit.x) + ",\"z\":" + Number(hit.z), {true, false});
      }
    }
    if (!down) heldDrag = false, dragEnds = true;
  }
  // What the brush did so far, in the place of what was sent of this stroke before.
  void SendStroke() {
    pointsSent = points.size();
    grownSent = strokeTime >= 0.85f;
    if (Painting()) return SendPaint();
    if (Scattering()) return SendScatter();
    const Shape& s = kShapes[shape];
    const std::string how = strokeTurned ? s.turned : s.tool;
    const float grown = std::clamp(0.15f + strokeTime, 0.0f, 1.0f);  // (about a second to the full effect)
    std::string values = "{\"tool\":\"" + how + "\",\"points\":[" + Path() + "],\"radius\":" + Number(radius) + ",\"hardness\":" + Number(s.hardness);
    if (how == "raise" || how == "lower" || how == "ridges" || how == "noise") values += ",\"amount\":" + Number((s.height ? height : 3) * grown);
    else values += ",\"share\":" + Number((s.height ? 0.5f : effect) * grown);
    if (how == "ridges" || how == "noise") values += ",\"grain\":" + Number(std::max(1.0f, radius * (1.1f - grain)));
    values += strokeSent ? ",\"again\":true}" : "}";
    strokeBusy = true;
    Run(
        "sculpt", values,
        [this](const JsonValue& v) {
          strokeBusy = false;
          const float up = std::fabs(static_cast<float>(v["most_up"].NumberOr(0))), down = std::fabs(static_cast<float>(v["most_down"].NumberOr(0)));
          strokeUp = up >= down ? up : -down;
          strokeSent = true;
          if (strokeLast && v["vertices_changed"].NumberOr(0) <= 0) Say("This ground is kept as it is. Sculpt has the choice below the brush.");
        },
        [this] { strokeBusy = stroke = false; });
  }

  void Ring(const Vec3& middle, float r, bool dashed) {  // on the ground; outside the map level
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    float w = 0, h = 0;
    picture->MapSize(&w, &h);
    ImVec2 last;
    bool had = false;
    for (int i = 0; i <= 72; ++i) {
      const float a = static_cast<float>(i) / 72 * 6.2831853f;
      Vec3 p{middle.x + r * std::cos(a), middle.y, middle.z + r * std::sin(a)};
      if (p.x >= 0 && p.z >= 0 && p.x <= w && p.z <= h) p.y = picture->GroundHeight(p.x, p.z);
      ImVec2 at;
      const bool seen = picture->Project(p, &at.x, &at.y);
      if (seen && had && (!dashed || i % 2)) {
        list->AddLine(last, at, IM_COL32(0, 0, 0, 70), S(dashed ? 3.0f : 4.5f));
        list->AddLine(last, at, IM_COL32(255, 255, 255, dashed ? 150 : 255), S(dashed ? 1.5f : 2.5f));
      }
      last = at, had = seen;
    }
  }

  void Brush(float seconds) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool open = side && !settings && !tries, stands = tool == kToolPlace && placeWhat != kNature && open, one = tool == kToolPlace && placeWhat == kNature && !Scattering() && open;
    const bool brush = (tool == kToolSculpt || (Painting() && paint >= 0) || Scattering()) && open, land = tool == kToolSculpt;
    if (map.empty() || page != kPageMap || ask != kAskNothing || Rocking() || (!brush && !stands && !one)) {
      stroke = heldDrag = stoodDrag = pointDrag = false;
      return;
    }
    Vec3 hit;
    const bool over = !io.WantCaptureMouse && ImGui::IsMousePosValid() && (stroke || heldDrag || stoodDrag || pointDrag || !commands->Busy()) &&
                      (tool == kToolPlace ? commands->LandAt(io.MousePos.x, io.MousePos.y, Window().x, Window().y, &hit) : picture->GroundAt(io.MousePos.x, io.MousePos.y, &hit));
    if (stands && !commands->Own()) {
      if (placeWhat == kMarkers) PointMouse(DrawPoints(), over, hit);
      else StandMouse(over, hit);
      return;
    }
    if (over && ImGui::IsMouseClicked(0) && commands->ShownAs() != "ours") {  // (Compare is on: the changes first)
      Run("overlay_show", "{\"show\":\"ours\"}");
      Say("Your changes are shown again.");
      return;
    }
    if (stands) {
      if (placeWhat == kMarkers) return PointMouse(DrawPoints(), over, hit);
      StandMouse(over, hit);
      Vec3 c[8];
      if (stood && commands->StandBox(stood, c)) Ring({(c[0].x + c[5].x) / 2, c[0].y, (c[0].z + c[5].z) / 2}, std::hypot(c[5].x - c[0].x, c[5].z - c[0].z) * 0.5f + 0.6f, false);
      return;
    }
    if (one) {
      OneProp(over, hit);
      Vec3 c[8];
      if (placeHow == kChange && held && commands->PropBox(held, c))
        Ring({(c[0].x + c[5].x) / 2, c[0].y, (c[0].z + c[5].z) / 2}, std::hypot(c[5].x - c[0].x, c[5].z - c[0].z) * 0.5f + 0.6f, false);
      return;
    }
    if (over && ImGui::IsMouseClicked(0) && !stroke && !strokeBusy && Scattering() && !io.KeyShift && chosen.empty()) return Say("Choose what to place first.");
    if (over && ImGui::IsMouseClicked(0) && !stroke && !strokeBusy) {
      seed = seed * 73 % 997;
      stroke = true;
      strokeSent = strokeLast = false;
      strokeTurned = io.KeyShift;
      strokeTime = strokeUp = 0;
      points = {{hit.x, hit.z}};
    }
    if (stroke) {
      strokeTime += seconds;
      if (over && std::hypot(hit.x - points.back().first, hit.z - points.back().second) > std::max(0.5f, Radius() * 0.2f)) {
        if (points.size() >= 190)  // (the command takes 200: every second one left out)
          for (size_t i = 1; i < points.size() - 1; ++i) points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
        points.emplace_back(hit.x, hit.z);
        pointsSent = 0;
      }
      if (!strokeBusy) {
        strokeLast = !ImGui::IsMouseDown(0);
        if (strokeLast || pointsSent != points.size() || (land && !grownSent)) SendStroke();
        if (strokeLast) stroke = false, stale = true;
      }
    }
    if (!over) return;
    // its ring, on the ground
    ImDrawList* list = ImGui::GetBackgroundDrawList();
    Ring(hit, Radius(), false);
    if (!Scattering()) Ring(hit, Radius() * (0.5f + 0.5f * (Painting() ? 1 - softEdge : kShapes[shape].hardness)), true);
    // how high it goes at the most: an arrow
    const bool up = std::strcmp(stroke ? (strokeTurned ? kShapes[shape].turned : kShapes[shape].tool) : io.KeyShift ? kShapes[shape].turned : kShapes[shape].tool, "lower") != 0;
    ImVec2 foot, tip;
    if (land && kShapes[shape].height && picture->Project(hit, &foot.x, &foot.y) && picture->Project({hit.x, hit.y + (up ? height : -height), hit.z}, &tip.x, &tip.y) &&
        std::fabs(tip.y - foot.y) > S(12)) {
      const float head = S(tip.y < foot.y ? 7.0f : -7.0f);
      const ImVec2 left(tip.x - S(7), tip.y + head), right(tip.x + S(7), tip.y + head);
      const ImU32 white = IM_COL32_WHITE;
      list->AddLine(foot, tip, white, S(2));
      list->AddLine(tip, left, white, S(2));
      list->AddLine(tip, right, white, S(2));
    } else {
      list->AddCircleFilled(io.MousePos, S(2.5f), IM_COL32_WHITE);
    }
    if (stroke && strokeSent && land && kShapes[shape].height) {
      char text[32];
      std::snprintf(text, sizeof text, "%+.1f m", static_cast<double>(strokeUp));
      const ImVec2 at(io.MousePos.x + S(22), io.MousePos.y - S(52)), is(TextSize(text, kText).x + S(24), S(34));
      list->AddRectFilled(at, ImVec2(at.x + is.x, at.y + is.y), look.theme->panel, S(kRoundInside));
      PutText(list, ImVec2(at.x + S(12), at.y + is.y / 2), text, kText, look.theme->text);
    }
  }

  void Keys() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ask != kAskNothing || map.empty() || stroke) return;
    if (io.KeyCtrl) {
      const bool z = ImGui::IsKeyPressed(ImGuiKey_Z), redo = ImGui::IsKeyPressed(ImGuiKey_Y) || (z && io.KeyShift);
      if (z && !io.KeyShift && CanUndo()) Undo();
      if (redo && CanRedo()) Redo();
      if (ImGui::IsKeyPressed(ImGuiKey_S, false) && UnsavedHere()) SaveHere();
    }
    if (page == kPageSound) {
      if (!io.KeyCtrl) sound->Keys();
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) settings = tries = soundPick = false;
      return;
    }
    if (page == kPageTextures) {
      float& size = inks[paintTool].size;
      if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) size = std::max(0.001f, size / 1.15f);
      if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) size = std::min(0.4f, size * 1.15f);
      if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && paintTool == kPaintChoose && !commands->Busy()) RemoveStroke();
      if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) EndDraw(), genOnModel.clear(), genAt.clear();
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) settings = tries = false;
      return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) Radius() = std::max(2.0f, Radius() / 1.15f);
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) Radius() = std::min(300.0f, Radius() * 1.15f);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !commands->Busy() && !dragging) {
      if (stood && (Placing(kBuildings) || Placing(kUnits))) Run("stand_remove", "{\"number\":" + std::to_string(stood) + "}"), stood = 0;
      if (point && Placing(kMarkers)) Run("point_remove", "{\"number\":" + std::to_string(point) + "}"), point = 0;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && held && page == kPageMap && tool == kToolPlace && placeWhat == kNature && placeHow == kChange) Run("prop_remove", "{\"number\":" + std::to_string(held) + "}"), LetGo();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && Parts() && partHow == 1 && !commands->Busy() && !dragging) RemovePart();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) partPixels.clear(), pickBone = false;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && light && page == kPageUnit && unitTool == kUnitLights && !commands->Busy() && !dragging) ChangeLights("lights_remove", ",\"light\":" + std::to_string(light)), light = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) addLight = pickColour = false, rockPick = nullptr, mapMenu = settings = tries = false, LetGo();
  }

  void TakeOverview(float seconds) {
    if (map.empty() || (overviewWait -= seconds) > 0 || stroke || dragging || commands->Busy()) return;
    overviewWait = 1e9f;  // (until something changes)
    float w = 0, h = 0;
    picture->MapSize(&w, &h);
    const float most = S(kMapSize) + (overviewOdd ? 1.0f : 0.0f);  // (the picture is kept by its size: another one is drawn anew)
    overviewOdd = !overviewOdd;
    overviewWidth = std::max(16, static_cast<int>(most * std::min(1.0f, w / h)));
    overviewHeight = std::max(16, static_cast<int>(most * std::min(1.0f, h / w)));
    overview = picture->DrawMinimap(overviewWidth, overviewHeight, false);
    overviewNew = overview.size() == static_cast<size_t>(overviewWidth) * static_cast<size_t>(overviewHeight);
  }

  // within the window's pass
  void Draw(render::gfx::Device& device, int width, int height) {
    ImGui::SetCurrentContext(context);
    if (width <= 0) {  // (the device goes)
      gfx->LetGo();
      pictures->LetGo();
        overviewTexture = checkTexture = {};
      checkNew = !checkPixels.empty();
      overviewNew = !overview.empty();
      return;
    }
    pictures->Make(device);
    if (overviewNew) {
      for (uint32_t& p : overview) p |= 0xff000000u;
      render::gfx::TextureDesc td;
      td.width = overviewWidth;
      td.height = overviewHeight;
      td.format = render::gfx::Format::BGRA8;
      td.data = overview.data();
      td.dataSize = overview.size() * 4;
      const render::gfx::Texture old = overviewTexture;
      overviewTexture = device.CreateTexture(td);
      if (old) retired.push_back(old);
      overviewNew = false;
    }
    if (checkNew) {
      render::gfx::TextureDesc td;
      td.width = checkWidth;
      td.height = checkHeight;
      td.format = render::gfx::Format::BGRA8;
      td.data = checkPixels.data();
      td.dataSize = checkPixels.size() * 4;
      if (checkTexture) retired.push_back(checkTexture);
      checkTexture = device.CreateTexture(td);
      checkNew = false;
    }
    gfx->Draw(device, ImGui::GetDrawData(), width, height);
    for (const render::gfx::Texture& t : retired) device.Destroy(t);  // (this frame's panels were the last to show them)
    retired.clear();
  }
  std::vector<render::gfx::Texture> retired;

  void Style() {
    look.theme = &kThemes[theme];
    // (as large as the screen asks for, but in a small window not so large that the panels fill it)
    const float fits = std::min(Window().x / 1920, Window().y / 1080);
    const float by = std::max(fits, std::min(ImGui_ImplWin32_GetDpiScaleForHwnd(window), fits * 1.25f));
    const float scale = size ? static_cast<float>(std::max(size, 75)) / 100 : std::round(std::clamp(by, 1.0f, 2.5f) * 20) / 20;
    if (scale != look.scale) overviewWait = 0.3f;
    look.scale = scale;
    ImGuiStyle& style = ImGui::GetStyle();
    style.ItemSpacing = ImVec2(0, 0);
    style.ScrollbarSize = S(6);
    style.ScrollbarRounding = S(3);
    auto set = [&style](ImGuiCol which, ImU32 colour) { style.Colors[which] = ImGui::ColorConvertU32ToFloat4(colour); };
    set(ImGuiCol_Text, look.theme->text);
    set(ImGuiCol_InputTextCursor, look.theme->text);
    set(ImGuiCol_ScrollbarBg, 0);
    set(ImGuiCol_ScrollbarGrab, Ink(0.16f));
    set(ImGuiCol_ScrollbarGrabHovered, Ink(0.3f));
    set(ImGuiCol_ScrollbarGrabActive, Ink(0.3f));
  }

  void Frame(float seconds) {
    ImGui::SetCurrentContext(context);
    ImGui_ImplWin32_NewFrame();
    // (the unit list is read at its first use, about 0.4 s: while a map loads, not at the first click on Unit)
    if (!unitsRead && commands->Busy() && ++busyFrames > 5) unitsRead = true, commands->UnitsThere();
    if (script.Running()) script.Step(picture, commands);
    ImGui::GetIO().DeltaTime = std::max(seconds, 1e-4f);
    if (Window().x < 1 || Window().y < 1) ImGui::GetIO().DisplaySize = ImVec2(1, 1);  // (the window put away)
    busy = commands->Busy() ? busy + seconds : 0;
    if (!mapsAsked) ReadMaps();
    if (const std::string now = commands->MapName(); now != map) {
      map = now;
      mapMenu = map.empty();
      stale = keepStale = true;
      overviewWait = 0.5f;
      layer = 0;
      paint = -1;
      pickMaterial = propsAsked = false;
      dragging = dragEnds = false, dragCommand.clear();  // (a value for the map before)
      if (rocking) LeaveRock();  // (as when its panel is left)
      rocking = false;  // (the tool put it away)
      if (page == kPageSound) sound->Leave();
      page = kPageMap;
      lightsOf.clear();
      chosen.clear();
      chosenLast.clear();
      LetGo();
    }
    if (stale && !map.empty() && !dragging && !stroke && mine.empty()) Refresh();
    Style();
    ImGui::NewFrame();
    ImGui::PushFont(look.text, S(kText));
    Drag();
    StepRock();
    Brush(seconds);
    LightMouse();
    PickMouse();
    TexturesMouse();
    PartsMouse();
    TakeCheck();
    DrawCheck();
    if (commands->Play().On() && !PlaysHere() && playMine && mine.empty()) playMine = false, Run("play_stop", "{}");  // (the unit stands there again)
    Top();
    if (!map.empty()) Rail();
    Side();
    Settings();
    Tries();
    Overview();
    Sky();
    Theirs();
    MapMenu();
    Notice(seconds);
    Question();
    Keys();
    ImGui::PopFont();
    ImGui::Render();
    TakeOverview(seconds);
  }
};

Panels::Impl* Panels::Impl::one = nullptr;

Panels::Panels(void* window, render::WorldPicture* picture, maptool::MapCommands* commands, const moho::Vfs* vfs, const std::string& work) : impl_(new Impl) {
  Impl& m = *impl_;
  m.window = static_cast<HWND>(window);
  m.picture = picture;
  m.commands = commands;
  m.vfs = vfs;
  m.work = work;
  m.ReadSettings();
  IMGUI_CHECKVERSION();
  m.context = ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = io.LogFilename = nullptr;
  ImFontConfig config;
  config.FontDataOwnedByAtlas = false;
  look.text = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kMedium), sizeof kMedium, 0, &config);
  look.bold = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kSemibold), sizeof kSemibold, 0, &config);
  ImGui_ImplWin32_Init(window);
  m.gfx = std::make_unique<ImguiGfx>();
  m.pictures = std::make_unique<Pictures>(vfs);
  m.script.Read();
  m.game.Read(work);
  Impl::one = &m;
  m.before = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(m.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Impl::Proc)));
  picture->SetWindowPanels([&m](render::gfx::Device& device, int width, int height) { m.Draw(device, width, height); });
}

Panels::~Panels() {
  Impl& m = *impl_;
  m.picture->SetWindowPanels(nullptr);
  if (IsWindow(m.window)) SetWindowLongPtrW(m.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m.before));
  ImGui::SetCurrentContext(m.context);
  ImGui_ImplWin32_Shutdown();
  for (ImTextureData* t : ImGui::GetPlatformIO().Textures) t->SetTexID(ImTextureID_Invalid), t->SetStatus(ImTextureStatus_Destroyed);  // (the device lets go of its own)
  ImGui::GetIO().BackendFlags &= ~(ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset);
  ImGui::GetIO().BackendRendererName = nullptr;
  for (auto& [name, t] : m.partPictures)
    if (t) ImGui::UnregisterUserTexture(t.get());
  ImGui::DestroyContext(m.context);
  Impl::one = nullptr;
}

void Panels::Frame(float seconds) { impl_->Frame(seconds); }

}  // namespace takumi
