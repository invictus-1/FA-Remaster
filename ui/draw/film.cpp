// The main menu's film (draw/film.h). Ours.
#include "draw/film.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <sys/stat.h>

#include "core/hostfs.h"
#include "core/log.h"
#include "draw/draw.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// (the GUIDs Media Foundation's headers declare are defined here: this program links no mfuuid library)
#include <initguid.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <d3d11.h>
#include <d3d10.h>
#endif

namespace moho::ui {

namespace {
#ifdef _WIN32
// Media Foundation's functions, looked up when the film first plays: linked by name, a Windows "N" edition without the
// Media Feature Pack (no mfplat.dll) would not start the program at all.
struct MediaFoundation {
  HRESULT(WINAPI* startup)(ULONG, DWORD) = nullptr;
  HRESULT(WINAPI* shutdown)() = nullptr;
  HRESULT(WINAPI* createAttributes)(IMFAttributes**, UINT32) = nullptr;
  HRESULT(WINAPI* createMediaType)(IMFMediaType**) = nullptr;
  HRESULT(WINAPI* createReader)(LPCWSTR, IMFAttributes*, IMFSourceReader**) = nullptr;
  HRESULT(WINAPI* createManager)(UINT*, IMFDXGIDeviceManager**) = nullptr;  // (the video card's decoder: optional)
  PFN_D3D11_CREATE_DEVICE createDevice = nullptr;
  bool ok = false;
};
const MediaFoundation& Mf() {
  static const MediaFoundation mf = [] {
    MediaFoundation m;
    // (from System32 alone: a DLL of the same name beside the program or in the current folder is never loaded)
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!plat || !rw) return m;
    m.startup = reinterpret_cast<decltype(m.startup)>(reinterpret_cast<void*>(GetProcAddress(plat, "MFStartup")));
    m.shutdown = reinterpret_cast<decltype(m.shutdown)>(reinterpret_cast<void*>(GetProcAddress(plat, "MFShutdown")));
    m.createAttributes = reinterpret_cast<decltype(m.createAttributes)>(reinterpret_cast<void*>(GetProcAddress(plat, "MFCreateAttributes")));
    m.createMediaType = reinterpret_cast<decltype(m.createMediaType)>(reinterpret_cast<void*>(GetProcAddress(plat, "MFCreateMediaType")));
    m.createReader = reinterpret_cast<decltype(m.createReader)>(reinterpret_cast<void*>(GetProcAddress(rw, "MFCreateSourceReaderFromURL")));
    m.createManager = reinterpret_cast<decltype(m.createManager)>(reinterpret_cast<void*>(GetProcAddress(plat, "MFCreateDXGIDeviceManager")));
    if (HMODULE d3d = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
      m.createDevice = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d3d, "D3D11CreateDevice")));
    m.ok = m.startup && m.shutdown && m.createAttributes && m.createMediaType && m.createReader;
    return m;
  }();
  return mf;
}
#endif

bool FileThere(const std::string& path) {
  struct stat s;
  return !path.empty() && stat(path.c_str(), &s) == 0 && (s.st_mode & S_IFREG);
}
}  // namespace

std::string FilmPlayer::Find(const std::string& folder, int height, std::string* still) {
  static const int kHeights[] = {1080, 1440, 2160};
  // (the smallest at or above the window's height; else the largest there: among the videos first, its still with it
  // when that is there; with no video at all, a still alone the same way)
  auto pick = [&](const char* ext) {
    int best = 0;
    for (int h : kHeights) {
      if (!FileThere(folder + "/menu_" + std::to_string(h) + ext)) continue;
      if (best == 0 || (best < height && h > best) || (h >= height && h < best)) best = h;
    }
    return best;
  };
  const int v = pick(".mp4"), p = v ? v : pick(".jpg");
  const std::string base = folder + "/menu_" + std::to_string(p);
  if (still) *still = p && FileThere(base + ".jpg") ? base + ".jpg" : "";
  return v ? base + ".mp4" : "";
}

void FilmPlayer::Stop() {
  {
    std::lock_guard<std::mutex> g(lock_);
    quit_ = true;
  }
  wake_.notify_all();
}

FilmPlayer::~FilmPlayer() {
  Stop();
  if (thread_.joinable()) thread_.join();
}

void FilmPlayer::Open(const std::string& video, const std::string& still, std::string stillData) {
  if (thread_.joinable()) return;
  video_ = video, still_ = still, stillData_ = std::move(stillData);
  thread_ = std::thread([this] { Run(); });
}

void FilmPlayer::Fail(const std::string& why) {
  std::lock_guard<std::mutex> g(lock_);
  numbers_.videoFailed = true;
  if (numbers_.why.empty()) numbers_.why = why;
}

FilmPlayer::Frame FilmPlayer::TakeFree() {
  std::lock_guard<std::mutex> g(lock_);
  Frame f;
  if (!free_.empty()) f = std::move(free_.back()), free_.pop_back();
  return f;
}

FilmPlayer::Numbers FilmPlayer::Stats() const {
  std::lock_guard<std::mutex> g(lock_);
  return numbers_;
}

bool FilmPlayer::Advance(double seconds) {
  std::unique_lock<std::mutex> g(lock_);
  // (the still first, once, until the video's first picture is there)
  if (!started_ && !stillTaken_ && stillReady_ && ready_.empty()) {
    shown_ = std::move(stillFrame_);
    stillTaken_ = shownIsStill_ = true;
    return true;
  }
  const long long step = numbers_.frameRate > 0 ? static_cast<long long>(1e7 / numbers_.frameRate) : 166667;
  const long long dt = static_cast<long long>(seconds * 1e7);
  if (ready_.empty()) {
    // (the decoder behind: the clock stands at most one picture past the one shown, so that no picture decoded late is
    // passed over: the film slows; counted once a wait)
    if (started_) {
      const long long limit = shown_.time + step;
      if (clock_.now + dt >= limit) {
        if (!waiting_) ++numbers_.slowed, waiting_ = true;
        clock_.now = std::max(clock_.now, limit);
      } else {
        clock_.now += dt;
      }
    }
    return false;
  }
  const bool waited = waiting_;
  waiting_ = false;
  if (!started_) {  // (the film's clock begins with its first picture; a still never shown is let go of)
    started_ = true;
    clock_.now = ready_.front().time;
    if (!stillTaken_) stillFrame_ = Frame{};
  } else if (waited) {
    clock_.now = std::max(clock_.now, ready_.front().time);  // (after a wait: the next picture now, none of a burst passed over)
  } else {
    clock_.now += dt;
  }
  // The newest picture due by the clock; the earlier ones due go back unshown.
  if (ready_.front().time > clock_.now && !shownIsStill_ && !shown_.pixels.empty()) {
    clock_.Follow(shown_.time, step, dt);
    return false;
  }
  while (ready_.size() >= 2 && ready_[1].time <= clock_.now) {
    free_.push_back(std::move(ready_.front()));
    ready_.pop_front();
    ++numbers_.skipped;
  }
  if (!shown_.pixels.empty() && !shownIsStill_) free_.push_back(std::move(shown_));
  shown_ = std::move(ready_.front());
  ready_.pop_front();
  shownIsStill_ = false;
  ++numbers_.shown;
  clock_.Follow(shown_.time, step, dt);
  g.unlock();
  wake_.notify_all();
  return true;
}

const uint32_t* FilmPlayer::Shown(int* width, int* height) const {
  if (shown_.pixels.empty()) return nullptr;
  *width = shown_.width, *height = shown_.height;
  return shown_.pixels.data();
}

void FilmPlayer::Run() {
  // The still: read and decoded here (a 4K JPG takes some 50-100 ms), handed over once.
  if (!still_.empty() || !stillData_.empty()) {
    Image image;
    if (auto bytes = stillData_.empty() ? hostfs::ReadFile(still_) : std::optional<std::string>(std::move(stillData_)); bytes && DecodeImage(*bytes, image) && image.valid()) {
      for (uint32_t& c : image.pixels) c |= 0xff000000u;
      std::lock_guard<std::mutex> g(lock_);
      stillFrame_.pixels = std::move(image.pixels), stillFrame_.width = image.width, stillFrame_.height = image.height;
      numbers_.stillW = image.width, numbers_.stillH = image.height;
      stillReady_ = true;
    } else {
      Logf(LogLevel::Warning, "moho64ui: the menu's film: its still %s cannot be read", still_.c_str());
    }
  }
  {
    std::lock_guard<std::mutex> g(lock_);
    if (quit_) {
      done_ = true;
      return;
    }
  }
  if (video_.empty()) {
    Fail("no video beside the still");
    done_ = true;
    return;
  }
#ifdef _WIN32
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const MediaFoundation& mf = Mf();
  if (!mf.ok || FAILED(mf.startup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
    Fail("Windows has no Media Foundation here (an N edition without the Media Feature Pack?)");
    if (SUCCEEDED(com)) CoUninitialize();
    done_ = true;
    return;
  }
  IMFAttributes* attributes = nullptr;
  IMFSourceReader* reader = nullptr;
  IMFMediaType* type = nullptr;
  auto release = [](auto*& p) {
    if (p) p->Release(), p = nullptr;
  };
  int width = 0, height = 0;    // (the picture shown: the display aperture, e.g. 1920x1080 of a 1920x1088 decoded frame)
  int offsetX = 0, offsetY = 0, codedH = 0;
  LONG stride = 0;
  // (the size and row step of the pictures as the reader gives them now)
  auto readType = [&]() -> bool {
    IMFMediaType* current = nullptr;
    if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &current))) return false;
    UINT32 w = 0, h = 0;
    const bool ok = SUCCEEDED(MFGetAttributeSize(current, MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0;
    UINT32 s = 0;
    stride = SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)) ? static_cast<LONG>(s) : static_cast<LONG>(w * 4);
    UINT32 num = 0, den = 0;
    double rate = 0;
    if (SUCCEEDED(MFGetAttributeRatio(current, MF_MT_FRAME_RATE, &num, &den)) && den) rate = static_cast<double>(num) / den;
    width = static_cast<int>(w), height = static_cast<int>(h), codedH = height, offsetX = offsetY = 0;
    MFVideoArea area{};
    if (SUCCEEDED(current->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof area, nullptr)) && area.Area.cx > 0 &&
        area.Area.cy > 0 && area.OffsetX.value >= 0 && area.OffsetY.value >= 0 && area.OffsetX.value + area.Area.cx <= width &&
        area.OffsetY.value + area.Area.cy <= height)
      offsetX = area.OffsetX.value, offsetY = area.OffsetY.value, width = area.Area.cx, height = area.Area.cy;
    current->Release();
    std::lock_guard<std::mutex> g(lock_);
    numbers_.videoW = width, numbers_.videoH = height;
    if (rate > 0) numbers_.frameRate = rate;
    return ok;
  };
  std::string why;
  std::wstring path(video_.size() + 1, L'\0');
  path.resize(static_cast<size_t>(std::max(0, MultiByteToWideChar(CP_UTF8, 0, video_.c_str(), -1, path.data(), static_cast<int>(path.size())) - 1)));
  // The video card's decoder first (a Direct3D 11 device of the player's own, handed to Media Foundation: the decode and
  // the turn to 32-bit pixels on the card, the pixels read back); else Windows' own decoder on the processor
  // (MOHO64UI_FILM_SOFTWARE=1 asks for it).
  ID3D11Device* device = nullptr;
  IMFDXGIDeviceManager* manager = nullptr;
  bool hardware = false;
  auto open = [&](bool onCard) -> std::string {
    release(type), release(reader), release(attributes);
    if (onCard) {
      if (!mf.createManager || !mf.createDevice) return "no video card decoder interface";
      const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
      if (FAILED(mf.createDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 levels, 4, D3D11_SDK_VERSION, &device, nullptr, nullptr)))
        return "no Direct3D 11 device with video";
      ID3D10Multithread* threads = nullptr;
      if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D10Multithread), reinterpret_cast<void**>(&threads))))
        threads->SetMultithreadProtected(TRUE), threads->Release();
      UINT token = 0;
      if (FAILED(mf.createManager(&token, &manager)) || FAILED(manager->ResetDevice(device, token))) return "the device could not be handed over";
    }
    if (FAILED(mf.createAttributes(&attributes, 3))) return "Media Foundation's attributes could not be made";
    if (onCard) {
      attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager);
      attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
      attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    } else {
      attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    if (FAILED(mf.createReader(path.c_str(), attributes, &reader))) return "the video cannot be opened (" + video_ + ")";
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE);
    if (FAILED(mf.createMediaType(&type)) || FAILED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
        FAILED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32)) ||
        FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type)))
      return "the video's pictures cannot be had as 32-bit pixels (no decoder for it on this PC?)";
    if (!readType()) return "the video has no picture size";
    return "";
  };
  const bool software = std::getenv("MOHO64UI_FILM_SOFTWARE") && std::string(std::getenv("MOHO64UI_FILM_SOFTWARE")) == "1";
  std::string cardWhy = software ? "MOHO64UI_FILM_SOFTWARE=1" : open(true);
  hardware = cardWhy.empty();
  if (!hardware) {
    release(manager), release(device);
    why = open(false);
  }
  {
    std::lock_guard<std::mutex> g(lock_);
    numbers_.hardware = hardware;
    numbers_.cardWhy = cardWhy;
  }
  long long duration = 0;
  if (why.empty()) {
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &v)) && v.vt == VT_UI8)
      duration = static_cast<long long>(v.uhVal.QuadPart);
    PropVariantClear(&v);
    std::lock_guard<std::mutex> g(lock_);
    numbers_.duration = duration / 1e7;
  }
  long long base = 0, origin = -1, first = -1, last = 0, framesThisRound = 0;  // (origin: the file's first picture's time)
  while (why.empty()) {
    {
      std::unique_lock<std::mutex> g(lock_);
      wake_.wait(g, [this] { return quit_ || ready_.size() < kAhead; });
      if (quit_) break;
    }
    const auto t0 = std::chrono::steady_clock::now();
    DWORD stream = 0, flags = 0;
    LONGLONG time = 0;
    IMFSample* sample = nullptr;
    if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &stream, &flags, &time, &sample))) {
      // (the video card's decoder failing before its first picture: once more on the processor)
      if (hardware && Stats().decoded == 0) {
        release(manager), release(device);
        cardWhy = "its decoder gave no picture";
        hardware = false;
        why = open(false);
        std::lock_guard<std::mutex> g(lock_);
        numbers_.hardware = false, numbers_.cardWhy = cardWhy;
        continue;
      }
      why = "the video could not be decoded";
      break;
    }
    if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) readType();
    if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) {
      release(sample);
      // (the video card's decoder failing before its first picture, in this form too: once more on the processor)
      if (hardware && Stats().decoded == 0) {
        release(manager), release(device);
        cardWhy = "its decoder gave no picture";
        hardware = false;
        why = open(false);
        std::lock_guard<std::mutex> g(lock_);
        numbers_.hardware = false, numbers_.cardWhy = cardWhy;
        continue;
      }
      if ((flags & MF_SOURCE_READERF_ERROR) || framesThisRound == 0) {
        why = framesThisRound == 0 ? "the video holds no picture" : "the video could not be decoded";
        break;
      }
      // Again from the first picture: the next round's times follow on from this one's (its length: the file's, else
      // the last picture's time and one picture more).
      const double rate = Stats().frameRate;
      const long long step = rate > 0 ? static_cast<long long>(1e7 / rate) : 166667;
      base += last - first + step;  // (the pictures' own times: a file whose first picture is not at 0 holds no extra pause)
      PROPVARIANT at;
      PropVariantInit(&at);
      at.vt = VT_I8;
      at.hVal.QuadPart = 0;
      const auto s0 = std::chrono::steady_clock::now();
      const bool sought = SUCCEEDED(reader->SetCurrentPosition(GUID{}, at));
      PropVariantClear(&at);
      if (!sought) {
        why = "the video could not start again";
        break;
      }
      framesThisRound = 0, first = -1;
      std::lock_guard<std::mutex> g(lock_);
      ++numbers_.loops;
      numbers_.seekMsMax = std::max(numbers_.seekMsMax, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count());
      continue;
    }
    if (!sample) continue;
    if (first < 0) first = time;
    if (origin < 0) origin = time;
    last = time;
    IMFMediaBuffer* buffer = nullptr;
    BYTE* bytes = nullptr;
    DWORD length = 0;
    Frame f = TakeFree();
    const size_t rowBytes = static_cast<size_t>(width) * 4, skipBytes = static_cast<size_t>(offsetX) * 4;
    const size_t absStride = static_cast<size_t>(stride < 0 ? -stride : stride);
    // (a picture on the card: its rows as they lie, Lock2D's first row and step; else one block in memory, the type's step)
    IMF2DBuffer* plane = nullptr;
    LONG pitch = 0;
    bool locked2d = false, locked = false;
    if (SUCCEEDED(sample->GetBufferByIndex(0, &buffer)) && SUCCEEDED(buffer->QueryInterface(__uuidof(IMF2DBuffer), reinterpret_cast<void**>(&plane))) &&
        SUCCEEDED(plane->Lock2D(&bytes, &pitch)))
      locked2d = true;
    else {
      release(plane), release(buffer);
      locked = SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && SUCCEEDED(buffer->Lock(&bytes, nullptr, &length));
      if (locked && length < absStride * (codedH - 1) + skipBytes + rowBytes) buffer->Unlock(), locked = false;
    }
    if (locked2d || locked) {
      f.pixels.resize(static_cast<size_t>(width) * height);
      f.width = width, f.height = height;
      for (int y = 0; y < height; ++y) {
        // (a negative row step: the rows from the bottom)
        const int line = offsetY + y;
        const BYTE* row = locked2d ? bytes + static_cast<ptrdiff_t>(pitch) * line + skipBytes
                                   : bytes + absStride * static_cast<size_t>(stride < 0 ? codedH - 1 - line : line) + skipBytes;
        uint32_t* to = f.pixels.data() + static_cast<size_t>(y) * width;
        std::memcpy(to, row, rowBytes);
        for (int x = 0; x < width; ++x) to[x] |= 0xff000000u;  // (the fourth byte is not alpha: opaque)
      }
      if (locked2d) plane->Unlock2D();
      else buffer->Unlock();
      f.time = base + time - origin;
      ++framesThisRound;
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      std::lock_guard<std::mutex> g(lock_);
      ready_.push_back(std::move(f));
      ++numbers_.decoded;
      numbers_.decodeMsMax = std::max(numbers_.decodeMsMax, ms);
    }
    release(plane);
    release(buffer);
    release(sample);
  }
  if (!why.empty()) Fail(why);
  release(type);
  release(reader);
  release(attributes);
  release(manager);
  release(device);
  mf.shutdown();
  if (SUCCEEDED(com)) CoUninitialize();
#else
  Fail("no video player on this system yet: the still alone");
#endif
  done_ = true;
}

}  // namespace moho::ui
