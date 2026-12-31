// [bgload] (load_test.h)
#include "load_test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <cstdio>
#include <vector>

#include <condition_variable>  // [session]
#include <functional>
#include <memory>
#include <mutex>

#include "cpu_times.h"
#include "hitch_log.h"
#include "live_sim.h"  // [session]
#include "png.h"
#include "window.h"
#include "window_show.h"
#include "world.h"
#include "world_picture.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

namespace {
using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
double Mb(long long bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }
}  // namespace

int LoadTest(const moho::Vfs& vfs, const LoadTestSetup& s) {
  std::string error;
  auto window = Window::Create("FA Remastered (load test)", s.width, s.height, &error, true, s.lookFrames > 0);
  if (!window) {
    fprintf(stderr, "render: --load-test: %s\n", error.c_str());
    return 1;
  }
  const int w = window->Width(), h = window->Height();
  // a made-up interface: a dark bar along the top and a red box (what the menu's screens would be)
  std::vector<uint32_t> layer(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
  for (int y = 0; y < std::min(h, 48); ++y)
    for (int x = 0; x < w; ++x) layer[static_cast<size_t>(y) * w + x] = 0xc0101418u;
  for (int y = 80; y < std::min(h, 180); ++y)
    for (int x = 40; x < std::min(w, 400); ++x) layer[static_cast<size_t>(y) * w + x] = 0xffc02020u;

  WorldPicture picture;
  picture.SetParticlesKept(s.particlesKept);  // [keepdefault]
  picture.SetVulkan(s.vulkan);
  picture.SetCardImitation(s.noRayTracing, s.cardMemoryMB);  // [edgelive]
  if (!s.shaderCache.empty()) picture.SetShaderCache(s.shaderCache);  // [firststart]
  picture.SetUpscale(s.upscale);  // [firststart] (--fsr)
  picture.SetTemporalUpscale(s.temporalUpscale);  // (--fsr3)
  ShowIn(*window, &picture);
  picture.SetVsync(s.vsync);
  picture.SetLoadBudget(s.budgetMs);
  if (s.timeOfDay >= 0 && !s.dayAfterSwap) picture.SetDayAndWeather(s.timeOfDay, 0, false);
  auto looks = [&](const std::string& settings) {
    const std::string set = "," + settings + ",";
    picture.SetAtmosphere(set.find(",atmosphere,") != std::string::npos);
    picture.SetSoftShadows(set.find(",soft-shadows,") != std::string::npos);
    picture.SetRayTracing(set.find(",ray-tracing,") != std::string::npos);
    picture.SetWeatherEffects(set.find(",weather-effects,") != std::string::npos);
    picture.SetGroundDetail(set.find(",ground-detail,") != std::string::npos);
  };
  if (!s.settings.empty()) looks(s.settings);
  if (s.hitchLog >= 0) {  // (what the frames' thread makes, noted; a long frame printed with it)
    HitchLog::mainThread = std::this_thread::get_id();
    HitchLog::names = false;  // [waitnames]
    HitchLog::on = true;
    CpuTimes::on = true;
  }
  const Clock::time_point started = Clock::now();
  if (!picture.Open(&vfs, s.openFirst ? s.mapA : std::string(), &error)) {
    fprintf(stderr, "render: --load-test: the picture did not open: %s\n", error.c_str());
    return 1;
  }
  printf("render: --load-test: the picture open (%s) after %.0f ms, %dx%d, vsync %s, a budget of %.1f ms a frame\n",
         s.openFirst ? s.mapA.c_str() : "no map", Ms(started, Clock::now()), w, h, s.vsync ? "on" : "off", s.budgetMs);

  // [session] the game loading beside a map opened behind (--load-session): its simulation's start held (onStarted waits)
  // until the map is shown; then its beats asked for at 10 a second (perFrame)
  std::unique_ptr<LiveSim> live;
  std::mutex simLock;
  std::condition_variable simCv;
  const moho::Sim* simStarted = nullptr;
  bool simReleased = false;
  std::function<void()> perFrame;
  bool warmView = false;  // [session] (a session's map shown by the warm frames' own camera: what they drew is what is shown)
  // one frame: the camera over the middle of the map shown, the interface over it; the time since the frame before
  double tick = 0;
  bool layerGiven = false;
  Clock::time_point last = Clock::now();
  std::vector<uint8_t> shown;
  auto frame = [&](bool capture) {
    window->Pump(nullptr);
    Camera cam;
    float mw = 0, mh = 0;
    picture.MapSize(&mw, &mh);
    cam.target = {mw * 0.5f, 0, mh * 0.5f};
    cam.target.y = picture.GroundHeight(cam.target.x, cam.target.z);
    cam.distance = std::max(60.0f, 0.35f * std::min(mw, mh));
    cam.pitch = 0.75f;
    cam.heading = 0.4f;  // (held: the pictures of one map, opened either way, comparable pixel for pixel)
    if (perFrame) perFrame();  // [session] (the game's beats asked for)
    if (warmView) cam.pitch = 1.0f, cam.heading = 0;  // [session] (WorldPicture's warm frames' camera where none is given)
    picture.SetInterfaceLayer(layer.data(), w, h, w, 0, 0, layerGiven ? 0 : w, layerGiven ? 0 : h);
    layerGiven = true;
    if (capture) picture.CaptureNextWindowFrame(&shown);
    picture.DrawToWindow(cam, w, h, tick);
    tick += 1.0 / 6.0;
    const Clock::time_point now = Clock::now();
    const double ms = Ms(last, now);
    last = now;
    if (s.hitchLog >= 0) {
      std::vector<HitchLog::Note> notes = HitchLog::Take();
      struct Clear {
        ~Clear() { CpuTimes::parts.clear(); }
      } clear;
      if (ms > s.hitchLog) {
        int elsewhere = 0;
        for (const HitchLog::Note& n : notes) elsewhere += n.elsewhere ? 1 : 0;
        const WorldPicture::Stats& st = picture.LastStats();
        printf("render: --load-test: a frame of %.1f ms (%d notes from other threads meanwhile; the picture's own: waited %.1f, prepared %.1f, drew %.1f, "
               "ended %.1f ms, the card %.1f ms)\n",
               ms, elsewhere, st.waitMs, st.prepareMs, st.drawMs, st.endMs, st.gpuMs);
        for (const auto& part : CpuTimes::parts)
          if (part.second >= 1) printf("render:   (part) %s %.1f ms\n", part.first, part.second);
        for (const HitchLog::Note& n : notes)
          if (!n.elsewhere && n.ms >= 0.5) printf("render:   %*s%s %.1f ms\n", 2 * n.depth, "", n.what.c_str(), n.ms);
      }
    }
    return ms;
  };
  auto settle = [&](int frames, double* median, double* longest) {
    std::vector<double> t;
    for (int i = 0; i < frames; ++i) t.push_back(frame(false));
    std::sort(t.begin(), t.end());
    *median = t[t.size() / 2];
    *longest = t.back();
  };
  auto write = [&](const char* name) {
    frame(true);
    if (s.pictures.empty()) return;
    const std::string file = s.pictures.substr(0, s.pictures.rfind('.')) + "_" + name + ".png";
    printf("render: --load-test: %s %s\n", name,
           shown.size() >= static_cast<size_t>(w) * h * 4 && WritePng(file, shown.data(), w, h) ? file.c_str() : "showed nothing");
    last = Clock::now();  // (the picture's writing is no frame's time)
  };

  double median = 0, longest = 0;
  settle(30, &median, &longest);
  printf("render: --load-test: %s shown: frames %.2f ms (the median), longest %.2f ms, card %.0f MB\n", s.openFirst ? s.mapA.c_str() : "the interface alone",
         median, longest, Mb(picture.LastStats().cardBytes));
  const long long alone = picture.LastStats().cardBytes;  // [letgo] (what the card holds with no world: --load-let-go's measure)

  // [backdrop] --load-backdrop: a made-up picture the loading film's size (1280x1024: bands of colour, a ring in the
  // middle, its edge marked) on the black of no world, then over the first map at half strength, tinted, its frames
  // timed; written as _backdrop.png and _backdrop_over.png
  const int bw = 1280, bh = 1024;
  std::vector<uint32_t> testPicture;
  const auto fit = static_cast<WorldPicture::BackdropFit>(std::clamp(s.backdrop, 0, 2));
  if (s.backdrop >= 0) {
    testPicture.resize(static_cast<size_t>(bw) * bh);
    for (int y = 0; y < bh; ++y)
      for (int x = 0; x < bw; ++x) {
        const float dx = static_cast<float>(x - bw / 2), dy = static_cast<float>(y - bh / 2);
        const float r = std::sqrt(dx * dx + dy * dy);
        uint32_t c = 0xFF000000u | (static_cast<uint32_t>(x * 255 / bw) << 16) | (static_cast<uint32_t>(y * 255 / bh) << 8) | 0x40u;
        if (std::fabs(r - 300) < 12 || x < 8 || y < 8 || x >= bw - 8 || y >= bh - 8) c = 0xFFFFFFFFu;
        testPicture[static_cast<size_t>(y) * bw + x] = c;
      }
    picture.SetBackdrop(testPicture.data(), bw, bh, bw, fit, false);
    settle(60, &median, &longest);
    printf("render: --load-test: the backdrop (fit %d) on no world: frames %.2f ms (the median), longest %.2f ms\n", s.backdrop, median, longest);
    write("backdrop");
  }

  if (s.openFirst) {  // (the map Open opened, settled as the others are, for comparing with the same map opened behind)
    settle(240, &median, &longest);
    write("a");
  }
  std::vector<std::pair<std::string, std::string>> phases;  // (map, picture's name)
  if (!s.openFirst) phases.push_back({s.mapA, "a"});
  for (int c = 0; c < s.cycles; ++c) {
    phases.push_back({s.mapB, c == 0 ? "b" : ""});
    phases.push_back({s.mapA, c == 0 ? "a2" : ""});
  }
  if (!s.takeover.empty()) phases.resize(std::min<size_t>(phases.size(), 1));  // [takewarm]
  int failed = 0;
  double letGoMs = 0;  // [loadclock] (the session let go after the map before: in the next map's line)
  for (size_t k = 0; k < phases.size(); ++k) {
    const std::string& map = phases[k].first;
    // [ui 39] (--load-game-looks: <map> with its own looks, the others with --settings'; given before BeginMap, held, or
    // after the swap, as the interface did)
    const std::string* mapLooks = s.gameLooks.empty() ? nullptr : map == s.mapB ? &s.gameLooks : &s.settings;
    if (mapLooks && s.holdLooks) {
      picture.HoldLooks(true);
      looks(*mapLooks);
    }
    bool sessionHere = false, prepared = false;  // [session]
    // [loadclock] the time from the frame before to this map's first frame: the session opened or the one before let go, and
    // BeginMap, all the test's own work between frames (until 12-15 it was counted as the first frame's: the "longest" of
    // a load beside or after a session, 300-700 ms, was that, not a frame). Printed by itself.
    Clock::time_point opening = Clock::now();
    double sessionOpenMs = 0;
    if (!s.session.empty() && map == s.mapB && !live) {
      LiveSim::Setup ls;
      ls.initFile = s.initFile;
      ls.session = s.session;
      ls.modUids = s.modUids;
      ls.seed = s.seed;
      ls.maps = s.maps;
      opening = Clock::now();  // [loadclock]
      live = std::make_unique<LiveSim>();
      {  // (a second game in one run - the session's map given as both maps: the first game's simulation is gone and was
         // let go; without this the new one's models were asked of the dead one, and the new one was never held. Found
         // 2026-11-20, a crash in the engine's view of a simulation that no longer was; the engine read the frames)
        std::lock_guard<std::mutex> lock(simLock);
        simStarted = nullptr;
        simReleased = false;
      }
      std::string why;
      if (!live->Open(ls, &why)) {
        fprintf(stderr, "render: --load-test: the session: %s\n", why.c_str());
        return 1;
      }
      live->onStarted = [&](const moho::Sim& sim) {  // (the simulation's thread: held until the map is shown)
        std::unique_lock<std::mutex> lock(simLock);
        simStarted = &sim;
        simCv.notify_all();
        simCv.wait(lock, [&] { return simReleased; });
      };
      live->onBeat = [&](const moho::Sim& sim) { picture.Beat(sim); };
      live->Start();
      sessionOpenMs = Ms(opening, Clock::now());  // [loadclock]
      sessionHere = true;
      printf("render: --load-test: the session %s loads beside %s\n", s.session.c_str(), map.c_str());
    }
    auto simWaiting = [&] {  // (the session's simulation not started yet)
      if (!sessionHere) return false;
      std::lock_guard<std::mutex> lock(simLock);
      return simStarted == nullptr;
    };
    const Clock::time_point begun = Clock::now();
    // [firststart] battle-effects among a map's looks (--settings, --load-game-looks): the interface's world switches of
    // that name (its Battle Effects, Energy Shields, Water Ripples, High shadows: its game_session.cpp, WorldLooks) given
    // BEFORE the map opens, as its game gives them (BeginMap's `before`). A map opened with them has surface shaders of its
    // own (found 2026-11-20: the interface's game compiled 30 shaders no run of the viewer had made; a dump of the
    // sources showed the one line they differed by, the blasts' define, set when the map opens)
    std::function<void(World&)> worldBefore;
    if ((mapLooks ? *mapLooks : s.settings).find("battle-effects") != std::string::npos)
      worldBefore = [](World& w) {
        w.blastWaves = w.blastDust = w.blastDebris = w.rockHits = w.litSmoke = w.smokeShadows = w.heatShimmer = w.unitScars = true;
        w.hotMetal = w.movementDust = w.volumeExplosions = w.realExhausts = w.remasteredBuild = w.energyShields = w.waterRipples = true;
        w.lampShadows = true;
        w.shadowSize = 4096;
      };
    if (s.lookFrames > 0)  // [edgelive]
      worldBefore = [more = worldBefore](World& w) {
        if (more) more(w);
        w.look = Look::Original;
      };
    if (!picture.BeginMap(map, worldBefore)) {
      fprintf(stderr, "render: --load-test: BeginMap(%s) refused\n", map.c_str());
      return 1;
    }
    const double beginMs = Ms(begun, Clock::now());
    if (s.dayAfterSwap && s.timeOfDay >= 0 && map == s.mapB && s.loadDay) picture.SetLoadDayAndWeather(s.timeOfDay, 0, false);  // [session]
    const double betweenMs = Ms(last, Clock::now());  // [loadclock]
    last = Clock::now();
    // the frames while it opens behind
    std::vector<double> t;
    long long peak = 0;
    bool fail = false;
    for (;;) {
      if (sessionHere && !prepared && s.prepareSession && !simWaiting()) {  // [session] (the game loaded: handed over, as the interface would)
        prepared = true;
        if (!picture.PrepareSession(*simStarted)) fprintf(stderr, "render: --load-test: PrepareSession refused\n");
      }
      if (picture.MapReady() && !simWaiting()) break;
      if (sessionHere && live->GetState() == LiveSim::State::Failed) {
        fprintf(stderr, "render: --load-test: the session failed: %s\n", live->Problem().c_str());
        return 1;
      }
      if (picture.MapFailed(&error)) {
        fprintf(stderr, "render: --load-test: %s could not be opened: %s\n", map.c_str(), error.c_str());
        picture.CancelMap();
        fail = true;
        break;
      }
      if (Ms(begun, Clock::now()) > 180000) {
        fprintf(stderr, "render: --load-test: %s not ready after 3 minutes\n", map.c_str());
        return 1;
      }
      t.push_back(frame(false));
      peak = std::max(peak, picture.LastStats().cardBytes);
    }
    if (fail) {
      ++failed;
      letGoMs = 0;  // [loadclock] (told with no line: the map failed)
      continue;
    }
    const double readyMs = Ms(begun, Clock::now());
    std::vector<double> sorted = t;
    std::sort(sorted.begin(), sorted.end());
    const double loadMedian = sorted.empty() ? 0 : sorted[sorted.size() / 2], loadLongest = sorted.empty() ? 0 : sorted.back();
    int over = 0;
    for (double x : t) over += x > 16.7 ? 1 : 0;
    const long long before = picture.LastStats().cardBytes;
    const Clock::time_point swapping = Clock::now();
    if (!picture.SwapMap()) {
      fprintf(stderr, "render: --load-test: SwapMap(%s) refused\n", map.c_str());
      return 1;
    }
    if (mapLooks && !s.holdLooks) looks(*mapLooks);  // [ui 39]
    if (s.dayAfterSwap && s.timeOfDay >= 0) picture.SetDayAndWeather(map == s.mapB ? s.timeOfDay : -1, 0, false);  // [session]
    if (sessionHere) {  // [session] (the game started on the picture, its first beat let go, its beats asked for from now)
      picture.GameStarted(*simStarted);
      {
        std::lock_guard<std::mutex> lock(simLock);
        simReleased = true;
      }
      simCv.notify_all();
      const Clock::time_point shown = Clock::now();
      perFrame = [&live, shown] { live->RunTo(1 + static_cast<uint32_t>(Ms(shown, Clock::now()) / 100.0)); };
      warmView = true;
    }
    const double swapMs = Ms(swapping, Clock::now());
    const double first = frame(false);  // (the new world's first three frames)
    const double second = frame(false), third = frame(false);
    double after = 0;
    for (int i = 0; i < 10; ++i) after = std::max(after, frame(false));
    peak = std::max(peak, picture.LastStats().cardBytes);
    settle(240, &median, &longest);
    const WorldPicture::LoadNumbers n = picture.LastLoadNumbers();
    printf("render: --load-test: %s: BeginMap %.1f ms (%.0f ms from the frame before to the first, no frame's: the session opened in %.0f ms, the one before let go in %.0f ms); ready after %.2f s (open %.2f s, %ld asks of the frames' thread, %.1f ms of them, at most "
           "%.2f ms a frame); %zu frames meanwhile, %.2f ms the median, longest %.2f ms, %d over 16.7 ms; SwapMap %.2f ms; %d warm frames, the longest "
           "%.1f ms; the first three frames after it %.2f, %.2f, %.2f ms, the 10 after them at most %.2f ms; then %.2f ms the median, longest %.2f ms; card %.0f MB before the swap, %.0f MB at most, %.0f MB "
           "four seconds after\n",
           map.c_str(), beginMs, betweenMs, sessionOpenMs, letGoMs, readyMs / 1000.0, n.openSeconds, n.asks, n.serviceMs, n.longestServiceMs, t.size(), loadMedian, loadLongest, over,
           swapMs, n.warmFrames, n.warmLongestMs, first, second, third, after, median, longest, Mb(before), Mb(peak), Mb(picture.LastStats().cardBytes));
    if (!phases[k].second.empty()) write(phases[k].second.c_str());
    for (int i = 0; k == 0 && s.lookFrames > 0 && i < s.lookTimes; ++i) {  // [edgelive]
      World* w = picture.world();
      if (!w) break;
      const long long had = picture.LastStats().cardBytes;
      w->look = w->look == Look::Original ? Look::Modern : Look::Original;
      settle(s.lookFrames, &median, &longest);
      printf("render: --load-test: the look changed to %s: the %d frames after it %.2f ms the median, longest %.2f ms; card %.0f MB, %.0f MB before\n",
             w->look == Look::Original ? "the original" : "the remastered", s.lookFrames, median, longest, Mb(picture.LastStats().cardBytes), Mb(had));
      write(("look" + std::to_string(i)).c_str());
    }
    for (int i = 0; k == 0 && s.switchLooks > 0 && i < s.switchTimes; ++i) {  // [lookswap] (as a game does it: the world's own switches, between frames)
      World* w = picture.world();
      if (!w) break;
      w->water.clearWater = w->water.clearWater ? 0 : 15;
      w->streams.clear = w->streams.clear ? 0 : 15;
      settle(s.switchLooks, &median, &longest);
      printf("render: --load-test: clear water and streams switched to %d: the %d frames after it %.2f ms the median, longest %.2f ms\n", w->water.clearWater, s.switchLooks, median, longest);
      write(("switch" + std::to_string(i)).c_str());
    }
    if (k == 0 && !s.takeover.empty()) {  // [takewarm]
      picture.SetWorldShown(false);  // (the loading screen)
      settle(10, &median, &longest);
      looks(s.takeover);
      const Clock::time_point warming = Clock::now();
      std::vector<double> behind;
      if (!s.takeoverCold) {
        Camera cam;
        float mw = 0, mh = 0;
        picture.MapSize(&mw, &mh);
        cam.target = {mw * 0.5f, 0, mh * 0.5f};
        cam.target.y = picture.GroundHeight(cam.target.x, cam.target.z);
        cam.distance = std::max(60.0f, 0.35f * std::min(mw, mh));  // (as `frame` shows it: the game's first camera)
        cam.pitch = 0.75f;
        cam.heading = 0.4f;
        picture.WarmShown(cam, s.timeOfDay, false);
        while (!picture.ShownWarm() && Ms(warming, Clock::now()) < 300000) behind.push_back(frame(false));
        if (!picture.ShownWarm()) fprintf(stderr, "render: --load-test: the world shown not warm after 5 minutes\n");
      }
      const double warmMs = Ms(warming, Clock::now());
      if (!picture.RestartMap()) {
        fprintf(stderr, "render: --load-test: RestartMap refused\n");
        return 1;
      }
      looks(s.takeover);
      picture.SetWorldShown(true);
      picture.CameraCut();
      last = Clock::now();
      const double one = frame(false), two = frame(false), three = frame(false);
      settle(240, &median, &longest);
      const WorldPicture::WarmNumbers n = picture.LastWarmNumbers();
      printf("render: --load-test: the world taken over with other looks (%s): %.2f s behind the loading screen, %zu frames shown meanwhile, the longest %.1f ms; %d warm frames, "
             "the longest %.1f ms; then the game's first three frames %.1f, %.1f, %.1f ms, the 240 after them %.2f ms the median, longest %.2f ms\n",
             s.takeoverCold ? "cold" : "warmed", warmMs / 1000.0, behind.size(), behind.empty() ? 0.0 : *std::max_element(behind.begin(), behind.end()), n.frames, n.longestMs, one, two,
             three, median, longest);
      write("takeover");
    }
    letGoMs = 0;  // [loadclock] (told once)
    if (sessionHere) {  // [session] (the game stopped before the next map: its beats are this map's)
      perFrame = nullptr;
      warmView = false;
      {
        std::lock_guard<std::mutex> lock(simLock);
        simReleased = true;
      }
      simCv.notify_all();
      const Clock::time_point letting = Clock::now();  // [loadclock]
      live.reset();
      letGoMs = Ms(letting, Clock::now());
    }
    if (s.backdrop >= 0 && k == 0) {  // [backdrop] (the backdrop under, unseen with the world drawn; then over it)
      picture.SetBackdrop(testPicture.data(), bw, bh, bw, fit, true);
      picture.SetBackdropLook(0.5f, 0xFFC080);
      settle(60, &median, &longest);
      printf("render: --load-test: the backdrop over %s at half strength: frames %.2f ms (the median), longest %.2f ms\n", map.c_str(), median, longest);
      write("backdrop_over");
      picture.SetBackdrop(nullptr, 0, 0, 0, fit, false);
      picture.SetBackdropLook(1);
    }
  }
  // [letgo] --load-let-go: the world shown let go of, the card's memory before and after its frames (written: _letgo.png,
  // the backdrop and the interface alone), then the first map begun again as in a picture just opened (_after_letgo.png)
  if (s.letGo) {
    // (the system's count of what this program has on the card, CardMemory, and the device's own of what it has made)
    const double held = picture.CardMemory().usedMB;
    const long long heldOwn = picture.LastStats().cardBytes;  // (and the device's own count of what it has made)
    if (s.backdrop >= 0) picture.SetBackdrop(testPicture.data(), bw, bh, bw, fit, false);  // (as the menu's film: the backdrop over no world)
    const Clock::time_point letting = Clock::now();
    if (!picture.LetGoOfWorld()) {
      fprintf(stderr, "render: --load-test: LetGoOfWorld refused\n");
      return 1;
    }
    const double callMs = Ms(letting, Clock::now());
    // (four seconds of frames, as the swaps' lines give it: the world is let go of on a thread of its own, its device's
    // leftovers between frames)
    std::vector<double> after;
    while (Ms(letting, Clock::now()) < 4000) after.push_back(frame(false));
    std::sort(after.begin(), after.end());
    printf("render: --load-test: the world let go of (LetGoOfWorld %.2f ms): card %.0f MB used before, %.0f MB four seconds after (the device's own count %.0f MB, "
           "then %.0f MB; %.0f MB with the interface alone at the start); %zu frames meanwhile, %.2f ms the median, longest %.2f ms\n",
           callMs, held, picture.CardMemory().usedMB, Mb(heldOwn), Mb(picture.LastStats().cardBytes), Mb(alone), after.size(),
           after.empty() ? 0.0 : after[after.size() / 2], after.empty() ? 0.0 : after.back());
    write("letgo");
    if (s.backdrop >= 0) picture.SetBackdrop(nullptr, 0, 0, 0, fit, false);
    const Clock::time_point begun = Clock::now();
    error.clear();
    if (!picture.BeginMap(s.mapA)) {
      fprintf(stderr, "render: --load-test: BeginMap(%s) after LetGoOfWorld refused\n", s.mapA.c_str());
      return 1;
    }
    while (!picture.MapReady()) {
      if (picture.MapFailed(&error) || Ms(begun, Clock::now()) > 180000) {
        fprintf(stderr, "render: --load-test: %s after LetGoOfWorld: %s\n", s.mapA.c_str(), error.empty() ? "not ready after 3 minutes" : error.c_str());
        return 1;
      }
      frame(false);
    }
    if (!picture.SwapMap()) {
      fprintf(stderr, "render: --load-test: SwapMap(%s) after LetGoOfWorld refused\n", s.mapA.c_str());
      return 1;
    }
    settle(240, &median, &longest);
    printf("render: --load-test: %s again after LetGoOfWorld: ready after %.2f s; then %.2f ms the median, longest %.2f ms; card %.0f MB used\n", s.mapA.c_str(),
           Ms(begun, Clock::now()) / 1000.0, median, longest, picture.CardMemory().usedMB);
    write("after_letgo");
  }
  return failed ? 1 : 0;
}

}  // namespace render
