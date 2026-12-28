// The machine's block at the head of the log (ours; the report bundle's part (b), Chris's "logs extremely detailed so
// we don't have to keep coming back and forth", 2026-11-14): one block of lines right after the log opens, so that a
// log sent from another PC says what it ran on without a question back: the processor, the memory, every graphics
// adapter with its memory and driver version, the screens (size, refresh, scale), the system's version and our build.
// The game's version and the mods mounted follow in the start-up's own lines further down.
// No names: no computer name, no user name, no path (a log may be passed around). Facts only read from the system;
// nothing here changes anything, and a fact the system does not give is written "unknown".
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "core/log.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#else
#include <sys/utsname.h>
#include <unistd.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>
#ifdef __GLIBC__
#include <gnu/libc-version.h>
#endif
#endif
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <cpuid.h>
#define MACHINE_HAS_CPUID 1
#endif

namespace moho::ui {

extern const char kBuildCommit[];

namespace {

std::string Trim(std::string s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  size_t b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string CpuName() {
#ifdef MACHINE_HAS_CPUID
  unsigned int top = __get_cpuid_max(0x80000000u, nullptr);
  if (top >= 0x80000004u) {
    char brand[49] = {};
    for (unsigned int i = 0; i < 3; ++i) {
      unsigned int r[4] = {};
      __get_cpuid(0x80000002u + i, &r[0], &r[1], &r[2], &r[3]);
      std::memcpy(brand + i * 16, r, 16);
    }
    std::string s = Trim(brand);
    if (!s.empty()) return s;
  }
#endif
#ifndef _WIN32
  std::ifstream f("/proc/cpuinfo");
  std::string line;
  while (std::getline(f, line))
    if (line.rfind("model name", 0) == 0 && line.find(':') != std::string::npos) return Trim(line.substr(line.find(':') + 1));
#endif
  return "unknown";
}

#ifdef _WIN32
std::string Narrow(const wchar_t* w) {
  if (!w) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return std::string();
  std::string s(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}

int PhysicalCores() {
  DWORD bytes = 0;
  GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
  if (bytes == 0) return 0;
  std::string buffer(bytes, '\0');
  auto* info = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data());
  if (!GetLogicalProcessorInformationEx(RelationProcessorCore, info, &bytes)) return 0;
  int cores = 0;
  for (DWORD at = 0; at < bytes;) {
    auto* one = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + at);
    if (one->Relationship == RelationProcessorCore) ++cores;
    if (one->Size == 0) break;
    at += one->Size;
  }
  return cores;
}

// A value of HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion (advapi32 loaded by name: the program does not link it)
bool WindowsValue(const wchar_t* name, DWORD type, void* out, DWORD size) {
  HMODULE advapi = LoadLibraryExW(L"advapi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!advapi) return false;
  using Get = LONG(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
  auto get = reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(advapi, "RegGetValueW")));
  bool ok = false;
  if (get) {
    DWORD bytes = size;
    ok = get(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name, type, nullptr, out, &bytes) == ERROR_SUCCESS;
  }
  FreeLibrary(advapi);
  return ok;
}

std::string WindowsVersion() {
  // (RtlGetVersion: GetVersionEx answers by the program's manifest, not the system)
  struct Version { ULONG size, major, minor, build, platform; WCHAR csd[128]; } v = {};
  v.size = sizeof(v);
  using Rtl = LONG(WINAPI*)(Version*);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  auto rtl = ntdll ? reinterpret_cast<Rtl>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))) : nullptr;
  if (!rtl || rtl(&v) != 0) return "Windows, version unknown";
  wchar_t product[128] = {}, display[64] = {};
  DWORD ubr = 0;
  const bool hasProduct = WindowsValue(L"ProductName", RRF_RT_REG_SZ, product, sizeof(product));
  const bool hasDisplay = WindowsValue(L"DisplayVersion", RRF_RT_REG_SZ, display, sizeof(display));
  const bool hasUbr = WindowsValue(L"UBR", RRF_RT_REG_DWORD, &ubr, sizeof(ubr));
  // (Windows 11 still names itself "Windows 10" in ProductName: the build number tells, 22000 and later are 11)
  std::string name = hasProduct ? Narrow(product) : std::string("Windows");
  if (v.build >= 22000 && name.rfind("Windows 10", 0) == 0) name = "Windows 11" + name.substr(10);
  char text[256];
  std::snprintf(text, sizeof(text), "%s%s%s, %lu.%lu build %lu%s", name.c_str(), hasDisplay ? " " : "",
                hasDisplay ? Narrow(display).c_str() : "", v.major, v.minor, v.build,
                hasUbr ? ("." + std::to_string(ubr)).c_str() : "");
  return text;
}

void LogAdapters() {
  // (dxgi loaded through the factory the program links; the driver's version is the user-mode driver's, as DXGI gives it)
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
    Logf(LogLevel::Info, "moho64ui: the machine: graphics: unknown (no DXGI factory)");
    return;
  }
  int count = 0;
  for (UINT i = 0;; ++i) {
    IDXGIAdapter1* adapter = nullptr;
    if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) break;
    DXGI_ADAPTER_DESC1 d = {};
    if (SUCCEEDED(adapter->GetDesc1(&d))) {
      char driver[64] = "unknown";
      LARGE_INTEGER umd = {};
      if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
        const uint64_t q = static_cast<uint64_t>(umd.QuadPart);
        std::snprintf(driver, sizeof(driver), "%u.%u.%u.%u", unsigned(q >> 48), unsigned((q >> 32) & 0xffff),
                      unsigned((q >> 16) & 0xffff), unsigned(q & 0xffff));
      }
      // (NVIDIA names its drivers by the last five digits: 32.0.16.2114 is 621.14)
      if (d.VendorId == 0x10de && std::strcmp(driver, "unknown") != 0) {
        const uint64_t q = static_cast<uint64_t>(umd.QuadPart);
        const unsigned five = unsigned(((q >> 16) & 0xffff) % 10) * 10000 + unsigned(q & 0xffff);
        const size_t n = std::strlen(driver);
        std::snprintf(driver + n, sizeof(driver) - n, " (NVIDIA %u.%02u)", five / 100, five % 100);
      }
      const bool software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
      Logf(LogLevel::Info, "moho64ui: the machine: graphics %u: %s%s, %.0f MB own memory, %.0f MB shared, vendor %04x device %04x, driver %s",
           i, Narrow(d.Description).c_str(), software ? " (software)" : "", d.DedicatedVideoMemory / 1048576.0,
           d.SharedSystemMemory / 1048576.0, d.VendorId, d.DeviceId, driver);
      ++count;
    }
    adapter->Release();
  }
  factory->Release();
  if (count == 0) Logf(LogLevel::Info, "moho64ui: the machine: graphics: none listed");
}

BOOL CALLBACK OneScreen(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
  int* index = reinterpret_cast<int*>(data);
  MONITORINFOEXW info = {};
  info.cbSize = sizeof(info);
  if (!GetMonitorInfoW(monitor, &info)) return TRUE;
  DEVMODEW mode = {};
  mode.dmSize = sizeof(mode);
  const bool hasMode = EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) != 0;
  // (the screen's scale: shcore's GetDpiForMonitor, loaded by name; 96 = 100 %)
  unsigned dpiX = 0, dpiY = 0;
  if (HMODULE shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
    using Dpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (auto dpi = reinterpret_cast<Dpi>(reinterpret_cast<void*>(GetProcAddress(shcore, "GetDpiForMonitor")))) {
      UINT x = 0, y = 0;
      if (SUCCEEDED(dpi(monitor, 0, &x, &y))) dpiX = x, dpiY = y;
    }
    FreeLibrary(shcore);
  }
  // The size: the display mode's own pixels. The monitor's rectangle is in the program's units, which Windows scales
  // down while the program has not yet said it is DPI-aware (at the log's head it has not: a 4K screen at 150 %
  // answers 2560x1440, seen 2026-11-15); then the scale is the mode's width over the rectangle's, not the DPI's
  // answer (96 for such a program).
  const RECT& r = info.rcMonitor;
  const long logicalWidth = long(r.right - r.left), logicalHeight = long(r.bottom - r.top);
  const long width = hasMode ? long(mode.dmPelsWidth) : logicalWidth, height = hasMode ? long(mode.dmPelsHeight) : logicalHeight;
  char scale[32] = "scale unknown";
  if (hasMode && logicalWidth > 0 && width != logicalWidth)
    std::snprintf(scale, sizeof(scale), "scale %ld %%", (width * 100 + logicalWidth / 2) / logicalWidth);
  else if (dpiX)
    std::snprintf(scale, sizeof(scale), "scale %u %%", dpiX * 100 / 96);
  Logf(LogLevel::Info, "moho64ui: the machine: screen %d%s: %ldx%ld, %s, %s, %d-bit colour",
       (*index)++, (info.dwFlags & MONITORINFOF_PRIMARY) ? " (main)" : "", width, height,
       hasMode ? (std::to_string(mode.dmDisplayFrequency) + " Hz").c_str() : "refresh unknown", scale,
       hasMode ? int(mode.dmBitsPerPel) : 0);
  (void)dpiY;
  return TRUE;
}
#endif

#ifdef __linux__
// A small file of the system's (/proc, /sys) in one line, "" when it cannot be read
std::string FirstLine(const std::filesystem::path& file) {
  std::ifstream f(file);
  std::string line;
  std::getline(f, line);
  return Trim(line);
}

// The value of NAME=value (in quotes or not) in a list of such lines, "" when it is not there
std::string ValueIn(const std::filesystem::path& file, const std::string& name) {
  std::ifstream f(file);
  for (std::string line; std::getline(f, line);) {
    if (line.compare(0, name.size() + 1, name + "=") != 0) continue;
    line = Trim(line.substr(name.size() + 1));
    if (line.size() >= 2 && (line.front() == '"' || line.front() == '\'') && line.back() == line.front()) line = line.substr(1, line.size() - 2);
    return line;
  }
  return "";
}

std::string Env(const char* name) {
  const char* v = std::getenv(name);
  return v && *v ? v : "";
}

// The system: its own name and version, the kernel, the C library, and what may stand between it and the program
std::string LinuxName() {
  std::string name = ValueIn("/etc/os-release", "PRETTY_NAME");
  if (name.empty()) name = ValueIn("/usr/lib/os-release", "PRETTY_NAME");
  const std::string like = ValueIn("/etc/os-release", "ID_LIKE");
  if (name.empty()) name = "Linux, distribution unknown";
  if (!like.empty()) name += " (like " + like + ")";
  std::error_code ec;
  if (std::filesystem::exists("/.flatpak-info", ec)) name += ", inside Flatpak";
  else if (!Env("SNAP").empty()) name += ", inside a Snap";
  else if (!Env("APPIMAGE").empty()) name += ", from an AppImage";
  if (!Env("STEAM_RUNTIME").empty() || !Env("PRESSURE_VESSEL_RUNTIME").empty()) name += ", in Steam's runtime";
  return name;
}

// The processor's physical cores: each thread lists the threads of its own core, so each core gives one list (the cores'
// numbers alone can repeat in another cluster of an ARM processor)
int LinuxCores() {
  std::set<std::string> cores;
  std::error_code ec;
  for (std::filesystem::directory_iterator it("/sys/devices/system/cpu", ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("cpu", 0) != 0 || name.size() < 4 || name.find_first_not_of("0123456789", 3) != std::string::npos) continue;
    const std::string list = FirstLine(it->path() / "topology" / "thread_siblings_list");
    if (!list.empty()) cores.insert(list);
  }
  return static_cast<int>(cores.size());
}

double MemoryGB(const char* name) {  // (a line of /proc/meminfo, in kB; -1: not there)
  std::ifstream f("/proc/meminfo");
  for (std::string line; std::getline(f, line);)
    if (line.rfind(std::string(name) + ":", 0) == 0) return std::atof(line.c_str() + std::strlen(name) + 1) / 1048576.0;
  return -1;
}

// The graphics cards the kernel drives (/sys/class/drm/card<n>), each with its driver; what Vulkan makes of them is in
// the renderer's own lines
void LogLinuxCards() {
  std::error_code ec;
  std::vector<std::filesystem::path> cards;
  for (std::filesystem::directory_iterator it("/sys/class/drm", ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("card", 0) == 0 && name.size() > 4 && name.find_first_not_of("0123456789", 4) == std::string::npos) cards.push_back(it->path() / "device");
  }
  std::sort(cards.begin(), cards.end());
  int index = 0;
  for (const auto& card : cards) {
    const std::string vendor = FirstLine(card / "vendor"), device = FirstLine(card / "device");
    if (vendor.empty()) continue;  // (no PCI device: a virtual screen)
    const std::string driver = ValueIn(card / "uevent", "DRIVER");
    const std::string version = driver.empty() ? "" : FirstLine("/sys/module/" + driver + "/version");
    const double memory = std::atof(FirstLine(card / "mem_info_vram_total").c_str()) / 1048576.0;  // (amdgpu's only)
    const char* maker = vendor == "0x10de" ? "NVIDIA" : vendor == "0x1002" ? "AMD" : vendor == "0x8086" ? "Intel" : "another maker's";
    char own[48] = "";
    if (memory > 0) std::snprintf(own, sizeof own, ", %.0f MB own memory", memory);
    Logf(LogLevel::Info, "moho64ui: the machine: graphics %d: %s, vendor %s device %s%s, kernel driver %s%s%s", index++, maker, vendor.c_str(),
         device.c_str(), own, driver.empty() ? "unknown" : driver.c_str(), version.empty() ? "" : " ", version.c_str());
  }
  if (index == 0) Logf(LogLevel::Info, "moho64ui: the machine: graphics: no card listed by the kernel (the renderer's lines, render: card:, say what Vulkan found)");
}

// "on battery", "on mains power", "" where the system tells nothing (most desktop PCs)
std::string Power() {
  std::error_code ec;
  bool mains = false, battery = false;
  for (std::filesystem::directory_iterator it("/sys/class/power_supply", ec), end; !ec && it != end; it.increment(ec)) {
    const std::string type = FirstLine(it->path() / "type");
    if ((type == "Mains" || type == "USB") && FirstLine(it->path() / "online") == "1") mains = true;
    if (type == "Battery" && FirstLine(it->path() / "scope") != "Device") battery = true;  // (a mouse's is "Device")
  }
  return mains ? "on mains power" : battery ? "on battery" : "";
}
#endif

}  // namespace

double ComputerMemoryGB() {
  if (const char* test = std::getenv("MOHO64UI_MEMORY_GB"); test && *test) return std::atof(test);  // (a test's: docs/ui-switches.md)
#ifdef _WIN32
  MEMORYSTATUSEX memory = {};
  memory.dwLength = sizeof(memory);
  return GlobalMemoryStatusEx(&memory) ? memory.ullTotalPhys / 1073741824.0 : 0;
#else
  const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
  return pages > 0 && page > 0 ? double(pages) * double(page) / 1073741824.0 : 0;
#endif
}

void LogMachineBlock() {
  Logf(LogLevel::Info, "moho64ui: the machine: (what this run ran on, for a report; no names, no paths)");
  Logf(LogLevel::Info, "moho64ui: the machine: our build: commit %s, %s", kBuildCommit, sizeof(void*) == 8 ? "64-bit" : "32-bit");
  const unsigned logical = std::thread::hardware_concurrency();
#ifdef _WIN32
  Logf(LogLevel::Info, "moho64ui: the machine: system: %s", WindowsVersion().c_str());
  const int cores = PhysicalCores();
  Logf(LogLevel::Info, "moho64ui: the machine: processor: %s, %d cores, %u threads", CpuName().c_str(), cores, logical);
  MEMORYSTATUSEX memory = {};
  memory.dwLength = sizeof(memory);
  if (GlobalMemoryStatusEx(&memory))
    Logf(LogLevel::Info, "moho64ui: the machine: memory: %.1f GB, %.1f GB free at the start", memory.ullTotalPhys / 1073741824.0,
         memory.ullAvailPhys / 1073741824.0);
  else
    Logf(LogLevel::Info, "moho64ui: the machine: memory: unknown");
  LogAdapters();
  int screens = 0;
  EnumDisplayMonitors(nullptr, nullptr, OneScreen, reinterpret_cast<LPARAM>(&screens));
  if (screens == 0) Logf(LogLevel::Info, "moho64ui: the machine: screens: none listed");
#elif defined(__linux__)
  struct utsname u = {};
  const bool named = uname(&u) == 0;
  const char* libc = "unknown C library";
#ifdef __GLIBC__
  const std::string glibc = std::string("glibc ") + gnu_get_libc_version();
  libc = glibc.c_str();
#endif
  Logf(LogLevel::Info, "moho64ui: the machine: system: %s, kernel %s (%s), %s", LinuxName().c_str(), named ? u.release : "unknown",
       named ? u.machine : "?", libc);
  // (the session as the desktop names it; which of the two the window really uses is SDL's line, "window system")
  const std::string desktop = Env("XDG_CURRENT_DESKTOP"), session = Env("XDG_SESSION_TYPE");
  Logf(LogLevel::Info, "moho64ui: the machine: desktop: %s, session %s (Wayland %s, X11 %s)", desktop.empty() ? "unknown" : desktop.c_str(),
       session.empty() ? "unknown" : session.c_str(), Env("WAYLAND_DISPLAY").empty() ? "no" : "yes", Env("DISPLAY").empty() ? "no" : "yes");
  const std::string governor = FirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"), power = Power();
  Logf(LogLevel::Info, "moho64ui: the machine: processor: %s, %d cores, %u threads%s%s%s%s", CpuName().c_str(), LinuxCores(), logical,
       governor.empty() ? "" : ", speed governor ", governor.c_str(), power.empty() ? "" : ", ", power.c_str());
  const double total = MemoryGB("MemTotal"), available = MemoryGB("MemAvailable"), swap = MemoryGB("SwapTotal"), swapFree = MemoryGB("SwapFree");
  if (total > 0)
    Logf(LogLevel::Info, "moho64ui: the machine: memory: %.1f GB, %.1f GB free at the start, swap %.1f GB (%.1f GB free)", total, available,
         std::max(swap, 0.0), std::max(swapFree, 0.0));
  else
    Logf(LogLevel::Info, "moho64ui: the machine: memory: unknown");
  LogLinuxCards();
#else
  struct utsname u = {};
  if (uname(&u) == 0)
    Logf(LogLevel::Info, "moho64ui: the machine: system: %s %s (%s)", u.sysname, u.release, u.machine);
  else
    Logf(LogLevel::Info, "moho64ui: the machine: system: unknown");
  Logf(LogLevel::Info, "moho64ui: the machine: processor: %s, %u threads", CpuName().c_str(), logical);
  const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && page > 0)
    Logf(LogLevel::Info, "moho64ui: the machine: memory: %.1f GB", double(pages) * double(page) / 1073741824.0);
  Logf(LogLevel::Info, "moho64ui: the machine: graphics and screens: in the renderer's lines (render: card:) below");
#endif
}

}  // namespace moho::ui
