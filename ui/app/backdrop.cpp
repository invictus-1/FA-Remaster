#include "app/backdrop.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "core/log.h"
#include "core/vfs.h"
#include "maui/ui_scale.h"

#ifdef MOHO64UI_WORLD_PICTURE
#include "render/world.h"
#include "render/world_picture.h"
#endif

namespace moho::ui {

Backdrop::Backdrop(const Vfs* vfs, std::string map) : vfs_(vfs), map_(std::move(map)) {
  if (const char* at = std::getenv("MOHO64UI_BACKDROP_AT")) along_ = std::atof(at);
  hold_ = std::getenv("MOHO64UI_BACKDROP_HOLD") != nullptr;
}

Backdrop::Backdrop(const Vfs* vfs, Mode mode) : Backdrop(vfs, std::string(kDuskMap)) { SetMode(mode); }

void Backdrop::SetMode(Mode mode) {
  mode_ = mode;
  map_ = mode == Mode::Flight ? "/maps/SETONS_R/SETONS_R.scmap" : kDuskMap;  // (MenuFlight::kMap)
}

void Backdrop::Begin(bool vulkan, int textureDetail, bool direct, int lightPrototype, int textureStreaming) {
  if (begun_ || !running_) return;
  vulkan_ = vulkan;
  textureDetail_ = textureDetail;
  textureStreaming_ = textureStreaming;
  lightPrototype_ = lightPrototype;
  direct_ = direct;
  begun_ = true;
  if (!direct) {
    SetPictureState(PictureState::Opening);  // (before the thread is there: an ask of its device waits for the picture)
    thread_ = std::thread([this] { Run(); });
  }
}

Backdrop::~Backdrop() { Stop(); }

void Backdrop::Stop() {
  running_ = false;
  if (thread_.joinable()) thread_.join();
  if (stillLoader_.joinable()) stillLoader_.join();
  std::lock_guard<std::mutex> lock(mutex_);
  ready_.clear(), shown_.clear();
  readyW_ = readyH_ = shownW_ = shownH_ = 0;
}

const uint32_t* Backdrop::Latest(int width, int height) {
  if (direct_) return nullptr;  // (the window's picture shows it; stopped: nothing)
  std::lock_guard<std::mutex> lock(mutex_);
  wantW_ = width, wantH_ = height;
  asked_ = std::chrono::steady_clock::now();
  if (readyW_ == width && readyH_ == height && readyCount_ != shownCount_) {
    shown_.swap(ready_);  // (the thread makes its next picture in the one shown before)
    shownW_ = readyW_, shownH_ = readyH_, shownCount_ = readyCount_;
  }
  if (shownW_ == width && shownH_ == height && !shown_.empty()) return shown_.data();
  if (liveSeen_) return nullptr;  // (between two showings of this run: black, then the picture comes in)
  if ((stillTriedW_ != width || stillTriedH_ != height) && !stillLoading_) {
    stillTriedW_ = width, stillTriedH_ = height;
    stillLoading_ = true;
    if (stillLoader_.joinable()) stillLoader_.join();  // (the one before is done)
    stillLoader_ = std::thread([this, width, height] { LoadStill(width, height); });
  }
  if (stillW_ != width || stillH_ != height) return nullptr;
  if (!stillShown_) Logf(LogLevel::Info, "moho64ui: the menu's background: the kept picture is shown until the map is read");
  stillShown_ = true;
  return still_.data();
}

// The direct way (see backdrop.h). The veil is the read-back way's darkening of the picture's
// pixels (by k / 256, k = 200 at full strength) as black of the alpha that leaves as much of the
// world: the renderer lays the interface over it, premultiplied, keeping (255 - alpha) / 255 of it
// (the same within one step of 255). The showings as the read-back way's: the first at full
// strength at once (as after the kept picture, which the window's picture, opened before the
// window shows, has no need of), after half a second unasked again from black over a second and a
// half (its pictures come in from black when the menu comes back).
int Backdrop::Show(float x0, float y0, float x1, float y1) {
  const HeadScale& s = ScaleOfHead(0);  // (in pixels from here)
  if (s.on()) x0 = std::round(x0 * s.x), x1 = std::round(x1 * s.x), y0 = std::round(y0 * s.y), y1 = std::round(y1 * s.y);
  using Clock = std::chrono::steady_clock;
  const auto now = Clock::now();
  if (!everShown_) {
    everShown_ = true;
    firstShown_ = now;
    shownSince_ = now - std::chrono::seconds(10);
    Logf(LogLevel::Info, "moho64ui: the menu's background is shown in the window's own picture, %dx%d", static_cast<int>(x1 - x0),
         static_cast<int>(y1 - y0));
  } else if (now - lastShown_ > std::chrono::milliseconds(500)) {
    shownSince_ = now;
  }
  lastShown_ = now;
  shownThisFrame_ = true;
  movieHeight_ = static_cast<float>(static_cast<int>(y1 - y0));  // (the read-back way's picture's height)
  const float in = static_cast<float>(std::min(1.0, std::chrono::duration<double>(now - shownSince_).count() / 1.5));
  const uint32_t k = static_cast<uint32_t>(200.0f * in);  // of 256 (as Run's)
  return static_cast<int>(std::lround(255.0 * (1.0 - k / 256.0)));
}

#ifdef MOHO64UI_WORLD_PICTURE
namespace {
// The camera's way, `seconds` along it: once round the middle of the map in five minutes, looking
// the way it goes, from low enough to see the land roll by. The round is narrower from west to
// east than from north to south: on this map the land runs north to south through the middle with
// open water on both sides, and the way keeps a shore in sight.
render::Camera WayAt(const render::WorldPicture& picture, double seconds) {
  float mapW = 512, mapH = 512;
  picture.MapSize(&mapW, &mapH);
  float a = static_cast<float>(seconds * (2.0 * 3.14159265358979 / 300.0)) + 2.17f;
  float radiusX = 0.12f * mapW, radiusZ = 0.24f * mapH;
  render::Camera camera;
  camera.target.x = mapW * 0.5f + radiusX * std::cos(a);
  camera.target.z = mapH * 0.5f + radiusZ * std::sin(a);
  camera.target.y = picture.GroundHeight(camera.target.x, camera.target.z);
  camera.heading = 1.5f * 3.14159265f - std::atan2(radiusZ * std::cos(a), -radiusX * std::sin(a));
  camera.pitch = 0.58f;
  camera.distance = 210.0f;
  camera.fovY = 0.62f;
  return camera;
}
}  // namespace
#endif

bool Backdrop::TakeView(const render::WorldPicture& picture, int width, int height, render::Camera* camera, double* tick) {
#ifdef MOHO64UI_WORLD_PICTURE
  (void)width;
  if (!shownThisFrame_) return false;
  shownThisFrame_ = false;
  const bool hold = hold_ || mode_ == Mode::Still;
  const double t = (hold ? 0.0 : std::chrono::duration<double>(std::chrono::steady_clock::now() - firstShown_).count()) + along_;
  *camera = WayAt(picture, t);
  FitToMovie(camera, height);
  *tick = (t - along_) * 10.0;  // (the world's moment by the time shown, as Run's)
  return true;
#else
  (void)picture, (void)width, (void)height, (void)camera, (void)tick;
  return false;
#endif
}

// (The read-back way's picture was the movie's size, its field of view over the movie's height: the window's picture
// spans as much over the movie's rows. The movie fills the window's height, centred (main.lua's CreateBackMovie), so
// the two are the same picture; one not centred would show its part of the world off by as much.)
void Backdrop::FitToMovie(render::Camera* camera, int height) const {
#ifdef MOHO64UI_WORLD_PICTURE
  if (movieHeight_ >= 1 && std::fabs(movieHeight_ - static_cast<float>(height)) >= 1)
    camera->fovY = 2.0f * std::atan(std::tan(camera->fovY * 0.5f) * static_cast<float>(height) / movieHeight_);
#else
  (void)camera, (void)height;
#endif
}

void Backdrop::Dress(render::WorldPicture& picture) {
#ifdef MOHO64UI_WORLD_PICTURE
  // The evening: a low sun, some clouds.
  if (render::World* world = picture.world()) {
    world->timeOfDay = kDuskHour;
    world->cloudCover = 0.45f;
  }
#else
  (void)picture;
#endif
}

namespace {
std::filesystem::path StillFile(int width, int height) {
  std::error_code ec;
  std::filesystem::path dir = std::filesystem::temp_directory_path(ec);
  return dir / ("moho64ui_backdrop_" + std::to_string(width) + "x" + std::to_string(height) + ".raw");
}
}  // namespace

// The kept picture: two 32-bit numbers (width, height), then the pixels. (On the loader's thread; what it read is
// handed over under the lock.)
void Backdrop::LoadStill(int width, int height) {
  std::vector<uint32_t> pixels;
  bool read = false;
  {
    std::ifstream in(StillFile(width, height), std::ios::binary);
    int32_t size[2] = {0, 0};
    if (in.read(reinterpret_cast<char*>(size), sizeof size) && size[0] == width && size[1] == height) {
      pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
      read = static_cast<bool>(in.read(reinterpret_cast<char*>(pixels.data()), static_cast<std::streamsize>(pixels.size() * 4)));
    }
  }
  std::lock_guard<std::mutex> lock(mutex_);
  stillLoading_ = false;
  stillW_ = stillH_ = 0;
  if (!read) return;
  still_.swap(pixels);
  stillW_ = width, stillH_ = height;
}

void Backdrop::SaveStill(const std::vector<uint32_t>& pixels, int width, int height) {
  // (beside the old one first, then over it: a program ended in the middle leaves the old picture whole)
  const std::filesystem::path file = StillFile(width, height);
  std::filesystem::path fresh = file;
  fresh += ".new";
  bool written = true;
  {
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    int32_t size[2] = {width, height};
    out.write(reinterpret_cast<const char*>(size), sizeof size);
    out.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size() * 4));
    out.close();
    if (!out) written = false;
  }
  std::error_code ec, gone;
  if (written) std::filesystem::rename(fresh, file, ec);
  if (!written || ec) std::filesystem::remove(fresh, gone);
}

bool Backdrop::WaitUntilReady(double seconds) {
  using Clock = std::chrono::steady_clock;
  auto end = Clock::now() + std::chrono::duration<double>(seconds);
  Clock::time_point since{};  // when the first picture of that size was there
  while (Clock::now() < end) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      asked_ = Clock::now();  // (still wanted)
      if (wantW_ > 0 && readyW_ == wantW_ && readyH_ == wantH_ && since == Clock::time_point{}) since = asked_;
      if (since != Clock::time_point{} && asked_ - since > std::chrono::milliseconds(2500)) return true;
    }
    if (!running_) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}

// --- the graphics device lost, and made again (backdrop.h) ---

void Backdrop::SetPictureState(PictureState state) {
  {
    std::lock_guard<std::mutex> lock(deviceMutex_);
    pictureState_ = state;
  }
  deviceCv_.notify_all();
}

std::string Backdrop::DeviceLostReason() {
  std::lock_guard<std::mutex> lock(deviceMutex_);
  return deviceReason_;
}

uint64_t Backdrop::Pictures() {
  std::lock_guard<std::mutex> lock(mutex_);
  return readyCount_;
}

bool Backdrop::OwnPicture() {
  std::lock_guard<std::mutex> lock(deviceMutex_);
  return pictureState_ == PictureState::Opening || pictureState_ == PictureState::Up;
}

// The interface's thread: an ask handed to the picture's thread and waited for. A picture still being opened is waited
// for first (its Open ends by itself); false when there is no picture of its own, or its thread ended meanwhile.
bool Backdrop::AskDevice(DeviceAsk ask, Recovered* result) {
  std::unique_lock<std::mutex> lock(deviceMutex_);
  deviceCv_.wait(lock, [this] { return pictureState_ != PictureState::Opening; });
  if (pictureState_ != PictureState::Up) return false;
  deviceAsk_ = ask, deviceAnswered_ = false;
  deviceCv_.wait(lock, [this] { return deviceAnswered_ || pictureState_ != PictureState::Up; });
  if (!deviceAnswered_) {  // (the thread ended with the ask unserved)
    deviceAsk_ = DeviceAsk::None;
    return false;
  }
  if (result) *result = deviceResult_;
  return deviceAnswer_;
}

bool Backdrop::LetGoOfLostDevice() { return AskDevice(DeviceAsk::LetGo, nullptr); }
bool Backdrop::LoseDeviceForTest() { return AskDevice(DeviceAsk::Lose, nullptr); }
Backdrop::Recovered Backdrop::RecoverDevice(bool takeMapAsGone) {
  Recovered r;
  AskDevice(takeMapAsGone ? DeviceAsk::RecoverNoMap : DeviceAsk::Recover, &r);
  return r;
}

#ifdef MOHO64UI_WORLD_PICTURE
// The picture's thread, between two frames: an ask of the interface's thread done and answered. True while the
// picture has no device to draw with (lost, or let go of and not made again yet): the thread then draws nothing.
bool Backdrop::ServeDevice(render::WorldPicture& picture) {
  DeviceAsk ask;
  {
    std::lock_guard<std::mutex> lock(deviceMutex_);
    ask = deviceAsk_;
  }
  if (ask == DeviceAsk::None) return deviceLetGo_ || deviceLost_;
  bool answer = true;
  Recovered r;
  if (ask == DeviceAsk::LetGo) {
    answer = picture.LetGoOfLostDevice();
    deviceLetGo_ = answer;
  } else if (ask == DeviceAsk::Lose) {
    answer = picture.LoseDeviceForTest();  // (its next frame notices)
  } else {
    r.own = true;
    r.ok = picture.RecoverDevice(&r.error);
    if (r.ok && ask == DeviceAsk::RecoverNoMap) r.ok = false, r.error = "a check: its map is taken to be gone";
    r.lost = !r.ok && picture.DeviceLost();
    const render::WorldPicture::RecoverNumbers n = picture.LastRecoverNumbers();
    r.seconds = n.seconds, r.deviceSeconds = n.deviceSeconds, r.mapSeconds = n.mapSeconds, r.deviceTries = n.deviceTries;
    answer = r.ok;
    if (r.ok) {
      // (the host's part, as after the map was first opened: the evening is this program's switch on the world, and
      // the world is another object now; nothing else of this picture is set on its world)
      Dress(picture);
      if (const render::World* world = picture.world()) r.timeOfDay = world->timeOfDay, r.cloudCover = world->cloudCover;
      deviceLetGo_ = false;
      deviceLost_ = false;
      std::lock_guard<std::mutex> lock(deviceMutex_);
      deviceReason_.clear();
    } else if (!r.lost) {
      // (a device, but the map could not be opened again: this picture shows nothing more and its thread ends; the
      // menu goes on without its background and says so, GameSession::RecoverPictures)
      running_ = false;
    }
  }
  {
    std::lock_guard<std::mutex> lock(deviceMutex_);
    deviceAsk_ = DeviceAsk::None;
    deviceAnswer_ = answer, deviceResult_ = r, deviceAnswered_ = true;
    // (its map gone: this picture is no longer one of the program's from now, not only once the thread has taken it
    // down, which lasts seconds: the next ask must not wait for it)
    if (!running_) pictureState_ = PictureState::Ended;
  }
  deviceCv_.notify_all();
  return deviceLetGo_ || deviceLost_;
}
#endif

void Backdrop::Run() {
  // (however this thread ends, an ask of its picture's device no longer waits for it)
  struct Ended {
    Backdrop* self;
    ~Ended() { self->SetPictureState(PictureState::Ended); }
  } ended{this};
#ifdef MOHO64UI_WORLD_PICTURE
  using Clock = std::chrono::steady_clock;
  while (running_ && !begun_) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  if (!running_) return;
  render::WorldPicture picture;
  picture.SetVulkan(vulkan_);
  picture.SetTextureDetail(textureDetail_);
  picture.SetTextureStreaming(textureStreaming_);
  if (lightPrototype_ != 0) picture.SetLightPrototype(lightPrototype_);  // (render::SetLightPrototype: set by beginBackdrop)
  if (!shaderCache_.empty()) picture.SetShaderCache(shaderCache_);  // (checks: --shader-cache)
  std::string error;
  auto t0 = Clock::now();
  if (!picture.Open(vfs_, map_, &error)) {
    Logf(LogLevel::Warning, "moho64ui: the menu's background: %s cannot be shown (%s)", map_.c_str(), error.c_str());
    running_ = false;
    return;
  }
  Dress(picture);
  SetPictureState(PictureState::Up);
  Logf(LogLevel::Info, "moho64ui: the menu's background: %s, ready after %.1f s", map_.c_str(),
       std::chrono::duration<double>(Clock::now() - t0).count());
  // (For pictures of it: MOHO64UI_BACKDROP_AT=<seconds> starts that far along the camera's way.)
  const double along = along_;
  const auto start = Clock::now();
  bool resting = true;     // nobody was asking
  auto shownSince = start; // when the pictures began (again): they come in from black
  std::vector<uint32_t> work;  // the next picture, made outside the lock, then swapped with ready_
  while (running_) {
    // (the graphics device lost: what the interface's thread asks of this picture, done here between two frames; no
    // frame is drawn while the picture has no device. The renderer's request 71 B.)
    if (ServeDevice(picture)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    auto frameStart = Clock::now();
    int w = 0, h = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (frameStart - asked_ < std::chrono::milliseconds(500)) w = wantW_, h = wantH_;
      if ((w <= 0 || h <= 0) && !resting) {  // (an old picture is not shown when the menu comes back)
        readyW_ = readyH_ = shownW_ = shownH_ = 0;
      }
    }
    if (w <= 0 || h <= 0) {  // nobody is asking (not yet, or another screen is up)
      if (!resting) Logf(LogLevel::Info, "moho64ui: the menu's background rests (nothing shows it)");
      resting = true;
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      continue;
    }
    if (resting) {
      shownSince = frameStart;
      bool afterStill = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        afterStill = stillShown_ && !liveSeen_;
      }
      // (Taking over from the kept picture of the same view: at full strength at once.)
      if (afterStill) shownSince = frameStart - std::chrono::seconds(10);
      Logf(LogLevel::Info, "moho64ui: the menu's background is shown, %dx%d%s", w, h, afterStill ? " (after the kept picture)" : "");
    }
    resting = false;
    double t = hold_ ? 0.0 : std::chrono::duration<double>(frameStart - start).count();
    const render::Camera camera = WayAt(picture, t + along);
    const std::vector<uint32_t>& pixels = picture.Draw(camera, w, h, t * 10.0);
    // (one call a frame: the frame just drawn found the graphics device gone. What Draw gave is its last picture
    // again, not a new one; the interface's thread sees DeviceLost and has every picture of the program made anew.)
    if (picture.DeviceLost()) {
      {
        std::lock_guard<std::mutex> lock(deviceMutex_);
        deviceReason_ = picture.DeviceLostReason();
      }
      deviceLost_ = true;
      continue;
    }
    if (pixels.size() == static_cast<size_t>(w) * static_cast<size_t>(h)) {
      // Darker than the world is, so the menu's own signs stand out; the picture comes in over
      // its first second and a half.
      float in = static_cast<float>(std::min(1.0, std::chrono::duration<double>(frameStart - shownSince).count() / 1.5));
      uint32_t k = static_cast<uint32_t>(200.0f * in);  // of 256
      work.resize(pixels.size());
      for (size_t i = 0; i < pixels.size(); ++i) {
        uint32_t p = pixels[i];
        uint32_t rb = ((p & 0x00ff00ffu) * k >> 8) & 0x00ff00ffu, g = ((p & 0x0000ff00u) * k >> 8) & 0x0000ff00u;
        work[i] = 0xff000000u | rb | g;
      }
      bool keepIt = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_.swap(work);
        readyW_ = w, readyH_ = h;
        ++readyCount_;
        keepIt = !liveSeen_ && !stillSaved_ && t < 2.0 && along == 0;
        if (keepIt) stillSaved_ = true;
        liveSeen_ = true;
      }
      // This run's first picture, at full strength, is kept for the next start (written outside the lock).
      if (keepIt) {
        std::vector<uint32_t> keep(pixels.size());
        for (size_t i = 0; i < pixels.size(); ++i) {
          uint32_t p = pixels[i];
          keep[i] = 0xff000000u | (((p & 0x00ff00ffu) * 200u >> 8) & 0x00ff00ffu) | (((p & 0x0000ff00u) * 200u >> 8) & 0x0000ff00u);
        }
        SaveStill(keep, w, h);
      }
    }
    std::this_thread::sleep_until(frameStart + std::chrono::milliseconds(33));  // thirty a second is plenty
  }
#else
  running_ = false;
#endif
}

}  // namespace moho::ui
