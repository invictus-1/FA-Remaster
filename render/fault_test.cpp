// [lightcheck] (fault_test.h)
#include "fault_test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef near
#undef far
#endif

#include "gfx.h"
#include "live_sim.h"
#include "unit_wear.h"
#include "window.h"
#include "window_show.h"
#include "world.h"
#include "world_picture.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

namespace {

int gFailed = 0;
void Say(bool good, const char* what, const std::string& seen) {
  if (!good) ++gFailed;
  printf("render: --fault-test: %s: %s (%s)\n", good ? "PASS" : "FAIL", what, seen.c_str());
  fflush(stdout);
}

int Differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by) {
  if (a.empty() || a.size() != b.size()) return -1;
  int n = 0;
  for (size_t i = 0; i + 3 < a.size(); i += 4) {
    int most = 0;
    for (size_t c = 0; c < 3; ++c) most = std::max(most, std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c])));
    if (most > by) ++n;
  }
  return n;
}

// The simulation gives a dead unit's number out again: what comes under it is another unit, with nothing of the dead one's damage.
void WearOfTheDead(bool seenDead) {
  UnitWear wear;
  wear.scars = true;
  const std::vector<std::string> names = {"uel0201"};
  Frame frame;
  frame.blueprints = &names;
  FrameUnit u;
  u.id = 7;
  u.health = u.maxHealth = 1000;
  const auto beat = [&](uint32_t tick, bool there) {
    frame.tick = tick;
    frame.units.clear();
    if (there) frame.units.push_back(u);
    wear.Watch(frame, tick * 0.1, 0, 0, [](uint32_t, bool) -> const Model* { return nullptr; });
  };
  beat(10, true);
  u.health = 900;
  beat(11, true);
  u.health = 60;
  beat(12, true);
  const int hurt = wear.Tier(7);
  u.health = 0;
  u.dead = true;
  if (seenDead) beat(13, true);
  for (uint32_t t = 14; t < 130; ++t) beat(t, false);
  u.dead = false;
  if (seenDead) {  // (made whole by a script)
    u.health = 1000;
  } else {  // (begun by a builder)
    u.fractionComplete = 0.1f;
    u.beingBuilt = true;
    u.health = 100;
  }
  beat(131, true);
  Say(hurt > 0 && wear.Tier(7) == 0, seenDead ? "a unit made under a dead one's number is unhurt" : "a unit begun under a gone one's number is unhurt",
      "tier " + std::to_string(hurt) + " before, " + std::to_string(wear.Tier(7)) + " after");
}

// The device alone: a texture's number used again within a frame; what is made and let go of between two frames.
void DeviceFaults(const RecoverTestSetup& s) {
  std::string error;
  auto window = Window::Create("FA Remastered (fault test)", 256, 256, &error, true, false);
  gfx::DeviceDesc dd;
  dd.backend = s.vulkan ? gfx::DeviceDesc::Backend::Vulkan : gfx::DeviceDesc::Backend::Direct3D12;
  if (window) dd.window = window->Handle();
  dd.width = dd.height = 256;
  dd.vsync = false;
  dd.debug = s.debug;
  dd.shaderCache = s.shaderCache;
  auto device = window ? gfx::Device::Create(dd, &error) : nullptr;
  if (!device) return Say(false, "a device", error);
  static const char kSource[] =
      "Texture2D t : register(t0);\n"
      "float4 VS(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0.5, 1); }\n"
      "float4 PS(float4 p : SV_Position) : SV_Target { return t.Load(int3(0, 0, 0)); }\n";
  gfx::PipelineDesc pd;
  pd.name = "fault test";
  pd.vertexSource = pd.pixelSource = kSource;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  gfx::Pipeline fill = device->CreatePipeline(pd, &error);
  if (!fill) return Say(false, "its pipeline", error);
  const auto plain = [&](uint32_t color, int side) {
    std::vector<uint32_t> pixels(static_cast<size_t>(side) * static_cast<size_t>(side), color);
    gfx::TextureDesc td;
    td.width = td.height = side;
    td.data = pixels.data();
    td.dataSize = pixels.size() * 4;
    return device->CreateTexture(td);
  };
  const float black[4] = {0, 0, 0, 1};
  const auto draw = [&](gfx::Texture t) {
    device->SetPipeline(fill);
    device->SetTexture(0, t);
    device->Draw(3, 0, 1);
  };
  std::vector<uint8_t> shown;
  gfx::Texture red = plain(0xff0000ffu, 4);
  device->BeginFrame(black);
  draw(red);
  device->Destroy(red);
  gfx::Texture blue = plain(0xffff0000u, 4);
  const bool same = blue.id == red.id;
  draw(blue);
  device->EndFrame(&shown, true);
  const int r = shown.size() > 2 ? shown[0] : -1, b = shown.size() > 2 ? shown[2] : -1;
  Say(r == 0 && b == 255, "a texture made under a number let go of in the same frame is the one drawn",
      std::string(same ? "the same number" : "another number") + ", red " + std::to_string(r) + ", blue " + std::to_string(b));
  // (large ones, so that the copy is still running when the slot comes round; --debug: the validation layer says what is let go of too early)
  for (int f = 0; f < 60 && !device->Lost(); ++f) {
    gfx::Texture gone[3];
    for (gfx::Texture& t : gone) t = plain(0xff00ff00u + static_cast<uint32_t>(f), 2048);
    for (gfx::Texture& t : gone) device->Destroy(t);
    device->BeginFrame(black);
    draw(blue);
    device->EndFrame(nullptr, true);
  }
  Say(!device->Lost(), s.debug ? "60 times made and let go of between two frames (the validation layer's words above, if any)" : "60 times made and let go of between two frames (say --debug)",
      device->Lost() ? "the device was lost" : "the device lives");
}

}  // namespace

int FaultTest(const moho::Vfs& vfs, const RecoverTestSetup& s) {
  gFailed = 0;
  WearOfTheDead(true);
  WearOfTheDead(false);
  DeviceFaults(s);
  if (s.session.empty()) {
    printf("render: --fault-test: %d failed (without --session: the picture's own not tried)\n", gFailed);
    return gFailed ? 1 : 0;
  }
  std::string error;
  auto window = Window::Create("FA Remastered (fault test)", s.width, s.height, &error, true, false);
  auto second = Window::Create("FA Remastered (fault test, second)", 640, 360, &error, true, false);
  if (!window || !second) return Say(false, "two windows", error), 1;
  const int w = window->Width(), h = window->Height();
  WorldPicture picture;
  LiveSim live;
  LiveSim::Setup ls;
  ls.initFile = s.initFile;
  ls.session = s.session;
  ls.modUids = s.modUids;
  ls.seed = s.seed;
  ls.maps = s.maps;
  live.SetFocusArmy(s.focus);
  if (!live.Open(ls, &error)) return Say(false, "the session", error), 1;
  picture.SetVulkan(s.vulkan);
  picture.SetDebug(s.debug);
  picture.SetShaderCache(s.shaderCache);
  ShowIn(*window, &picture);
  picture.SetVsync(false);
  picture.SetFocusArmy(s.focus);
  if (s.timeOfDay >= 0) picture.SetDayAndWeather(s.timeOfDay, s.dayLength, false);
  if (!picture.Open(&vfs, live.MapPath(), &error)) return Say(false, "the picture", error), 1;
  live.onStarted = [&](const moho::Sim& sim) { picture.GameStarted(sim); };
  live.onBeat = [&](const moho::Sim& sim) { picture.Beat(sim); };
  live.Start();
  const uint32_t target = static_cast<uint32_t>(std::max(s.tick, 1.0));
  const auto begun = std::chrono::steady_clock::now();
  while (live.GetState() == LiveSim::State::Loading || live.LastTick() < target) {
    if (live.GetState() == LiveSim::State::Failed || std::chrono::steady_clock::now() - begun > std::chrono::minutes(8)) return Say(false, "the game", live.Problem()), 1;
    live.RunTo(target);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  Camera cam;
  cam.target = {s.cam[0], 0, s.cam[1]};
  cam.distance = s.cam[2];
  cam.pitch = s.cam[3] * 3.14159265f / 180;
  cam.heading = s.cam[4] * 3.14159265f / 180;
  cam.target.y = picture.GroundHeight(cam.target.x, cam.target.z);
  std::vector<uint32_t> layer(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
  bool given = false;
  const auto draw = [&](double tick, std::vector<uint8_t>* shown) {
    window->Pump(nullptr);
    second->Pump(nullptr);
    picture.SetInterfaceLayer(layer.data(), w, h, w, 0, 0, given ? 0 : w, given ? 0 : h);
    given = true;
    if (shown) picture.CaptureNextWindowFrame(shown);
    picture.DrawToWindow(cam, w, h, tick);
  };
  for (int f = 0; f < 60; ++f) draw(target, nullptr);

  // a second window made larger in a frame the interface has begun already (it asked where the life bars go)
  std::vector<WorldPicture::LifeBarAnchor> anchors;
  const bool made = picture.UseSecondWindow(second->Handle(), 640, 360);
  std::vector<uint32_t> small(640 * 360, 0xff204060u), large(800 * 450, 0xff602040u);
  picture.SetSecondInterfaceLayer(small.data(), 640, 360, 640, 0, 0, 640, 360);
  for (int f = 0; f < 5; ++f) draw(target, nullptr);
  const bool before = picture.SecondWindowDrawnLastFrame();
  picture.LifeBarAnchors(cam, w, h, target, &anchors);
#if defined(_WIN32)
  {  // (the window itself too, as when a player drags its edge: Vulkan's pictures always have the window's own size)
    RECT client = {0, 0, 800, 450};
    const HWND hwnd = static_cast<HWND>(second->Handle());
    AdjustWindowRectEx(&client, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
    SetWindowPos(hwnd, nullptr, 0, 0, client.right - client.left, client.bottom - client.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    second->Pump(nullptr);
  }
#endif
  picture.SetSecondInterfaceLayer(large.data(), 800, 450, 800, 0, 0, 800, 450);
  // (a frame its screen is not ready for is left out, by design: so until eight are drawn; with the fault none ever was)
  int drawn = 0, tried = 0;
  for (; tried < 200 && drawn < 8; ++tried) {
    draw(target, nullptr);
    if (picture.SecondWindowDrawnLastFrame()) ++drawn;
    picture.SetSecondInterfaceLayer(large.data(), 800, 450, 800, 0, 0, 0, 0);
  }
  Say(made && before && drawn >= 8, "the second window goes on after its size changed in a frame begun",
      std::string(before ? "drawn" : "NOT drawn") + " before, " + std::to_string(drawn) + " of " + std::to_string(tried) + " frames after");
  picture.CloseSecondWindow();

  // a replay's jump back: the world not shown, the game started over, the interface asks for the life bars, the world shown again
  std::vector<uint8_t> first, next;
  const int units = static_cast<int>(anchors.size());
  picture.SetWorldShown(false);
  draw(target, nullptr);
  const bool again = picture.RestartMap();
  draw(target, nullptr);
  draw(target, nullptr);
  picture.LifeBarAnchors(cam, w, h, target, &anchors);
  picture.SetWorldShown(true);
  printf("render: --fault-test: the first frame shown after the jump back comes now (%d units had a life bar)\n", units);
  fflush(stdout);
  draw(target, &first);
  draw(target, &next);
  const int off = Differ(first, next, 24);
  Say(again && off >= 0 && off < w * h / 50, "the first frame after a jump back is the new game's", std::to_string(off) + " pixels unlike the next frame's");

  // a game left while a photo of it is being made: given up, the world shown again at once
  const auto drop = [](auto& p) {
    if constexpr (requires { p.DropPhoto(); }) p.DropPhoto();
  };
  std::vector<uint8_t> after;
  const bool started = picture.StartPhoto(cam, w * 2, h * 2, target);
  draw(target, nullptr);
  picture.LifeBarAnchors(cam, w, h, target, &anchors);  // (the interface has begun the next frame already)
  drop(picture);
  const bool gone = !picture.PhotoAtWork();
  draw(target, &after);
  draw(target, &after);
  const int unlike = Differ(next, after, 24);
  Say(started && gone && unlike >= 0 && unlike < w * h / 50, "a photo given up leaves nothing behind", std::string(started ? "" : "not started, ") + (gone ? "gone" : "still at work") + ", " + std::to_string(unlike) + " pixels unlike the window before it");
  int least = 255, most = 0;  // (two black pictures are alike too)
  for (size_t i = 0; i < next.size(); ++i)
    if (i % 4 != 3) least = std::min<int>(least, next[i]), most = std::max<int>(most, next[i]);
  Say(most - least > 100, "the pictures compared show something", std::to_string(least) + " to " + std::to_string(most));

  // a building destroyed where the army did not see it, still remembered when the card's device is lost and made again
  // (seen by army 1: with none, a spectator sees all and remembers nothing)
  picture.SetFocusArmy(1);
  live.SetFocusArmy(1);
  // (the beats kept were of what the army before saw, and went with it: the game a second on, for the recovery's warm frame is
  // drawn with the last frame's units, and what is remembered is gone through in it)
  const uint32_t later = target + 10;
  for (const auto from = std::chrono::steady_clock::now(); live.LastTick() < later && std::chrono::steady_clock::now() - from < std::chrono::minutes(1);) {
    live.RunTo(later);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  for (int f = 0; f < 5; ++f) draw(later, nullptr);
  int held = -1, kept = -1, shownKept = -1;
  if (picture.world()) {
    picture.world()->RememberForTest(0x000ffff0u, 0, {4, 0, 4});
    held = picture.world()->RememberedCount();
  }
  const bool lost = picture.LoseDeviceForTest();
  draw(later, nullptr);
  const bool back = picture.DeviceLost() && picture.RecoverDevice(&error);
  if (back && picture.world()) kept = picture.world()->RememberedCount();
  given = false;
  draw(later, &after);
  if (picture.world()) shownKept = picture.world()->RememberedCount();
  Say(lost && back && held > 0 && kept >= held && shownKept >= held, "what is remembered under the fog outlasts a lost device",
      std::to_string(held) + " before, " + std::to_string(kept) + " after the recovery, " + std::to_string(shownKept) + " after its first frame" + (back ? "" : ": not recovered, " + error));
  printf("render: --fault-test: %d failed\n", gFailed);
  return gFailed ? 1 : 0;
}

}  // namespace render
