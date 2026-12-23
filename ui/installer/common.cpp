// common.cpp - the shared helpers of common.h.
#include "common.h"

#include <shlobj.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace fas {

std::wstring Widen(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string Narrow(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}

std::wstring Join(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    std::wstring r = a;
    if (r.back() != L'\\' && r.back() != L'/') r += L'\\';
    for (wchar_t c : b) r += (c == L'/') ? L'\\' : c;
    return r;
}

std::wstring Parent(const std::wstring& p) {
    size_t k = p.find_last_of(L"\\/");
    if (k == std::wstring::npos) return {};
    if (k == 2 && p.size() > 1 && p[1] == L':') return p.substr(0, 3);  // the parent of C:\x is C:\ itself
    return p.substr(0, k);
}

std::wstring LeafName(const std::wstring& p) {
    size_t k = p.find_last_of(L"\\/");
    return k == std::wstring::npos ? p : p.substr(k + 1);
}

std::wstring FullPath(const std::wstring& p_in) {
    // A path stops at an embedded NUL (Windows reads it so): what follows is not part of it.
    std::wstring p = p_in.substr(0, p_in.find(L'\0'));
    if (p.empty()) return {};
    for (auto& c : p) if (c == L'/') c = L'\\';
    // The long-path prefixes name the same places as the plain forms: "\\?\C:\x" is "C:\x", "\\?\UNC\s\x" is "\\s\x".
    // (The device namespace "\\.\" is kept as it is, and every check refuses it.)
    if (p.rfind(L"\\\\?\\UNC\\", 0) == 0) p = L"\\\\" + p.substr(8);
    else if (p.rfind(L"\\\\?\\", 0) == 0) p = p.substr(4);
    std::wstring buf(32768, L'\0');
    DWORD n = GetFullPathNameW(p.c_str(), (DWORD)buf.size(), buf.data(), nullptr);
    std::wstring r = (n > 0 && n < buf.size()) ? buf.substr(0, n) : p;
    // No trailing backslash, except for a drive's root ("C:\").
    while (r.size() > 3 && r.back() == L'\\') r.pop_back();
    return r;
}

std::wstring Lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}

std::string FoldKey(const std::string& utf8) {
    // Upper case by the invariant culture, close to NTFS's own upcase table: "ä.dds" and "Ä.DDS" are one file name.
    std::wstring w = Widen(utf8);
    if (w.empty()) return {};
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr, 0);
    if (n <= 0) return utf8;
    std::wstring u(n, L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, w.c_str(), (int)w.size(), u.data(), n, nullptr, nullptr, 0);
    return Narrow(u);
}

bool HasControl(const std::string& s) {
    for (unsigned char c : s) if (c < 0x20 || c == 0x7F) return true;
    return false;
}

void TestPause(const std::string& point) {
#ifdef FAS_TEST_HOOKS
    wchar_t v[2048] = {};
    DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_TEST_PAUSE", v, 2048);
    if (n == 0 || n >= 2048) return;
    std::wstring s(v, n);
    size_t bar = s.find(L'|');
    if (bar == std::wstring::npos || Narrow(s.substr(0, bar)) != point) return;
    std::wstring dir = s.substr(bar + 1);
    WriteSmallFile(Join(dir, Widen("paused-" + point)), "paused\n");
    Log("TEST (FAR_SETUP_TEST_PAUSE): paused at %s", point.c_str());
    for (int i = 0; i < 2400 && !IsFile(Join(dir, Widen("go-" + point))); ++i) Sleep(50);
    Log("TEST (FAR_SETUP_TEST_PAUSE): going on from %s", point.c_str());
#else
    (void)point;
#endif
}

bool IsDeviceName(const std::string& seg) {
    // Windows' device names, also with the superscript digits it reads as COM1-3 / LPT1-3 (UTF-8 below), and the
    // console's own; a name is one whatever its extension, and with spaces or dots before the extension.
    static const char* reserved[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7",
                                     "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
                                     "com\xc2\xb9", "com\xc2\xb2", "com\xc2\xb3", "lpt\xc2\xb9", "lpt\xc2\xb2", "lpt\xc2\xb3",
                                     "conin$", "conout$", "com0", "lpt0"};
    std::string stem = seg.substr(0, seg.find('.'));
    for (auto& c : stem) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    for (const char* r : reserved)
        if (stem == r) return true;
    return false;
}

bool HasShortAlias(const std::string& seg) {
    for (size_t i = 0; i + 1 < seg.size(); ++i)
        if (seg[i] == '~' && seg[i + 1] >= '0' && seg[i + 1] <= '9') return true;
    return false;
}

PathFacts LookAtPath(const std::wstring& p) {
    PathFacts f;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return f;
    f.exists = true;
    f.dir = (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    f.reparse = (a.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    f.size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    // (the number of names: from the file itself, opened without following a link at its end and without any right)
    HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION bi{};
        if (GetFileInformationByHandle(h, &bi)) f.links = bi.nNumberOfLinks;
        CloseHandle(h);
    }
    return f;
}

bool IsNetworkPath(const std::wstring& p_in) {
    std::wstring p = p_in;
    for (auto& c : p) if (c == L'/') c = L'\\';
    if (p.rfind(L"\\\\?\\UNC\\", 0) == 0 || p.rfind(L"\\\\.\\UNC\\", 0) == 0) return true;
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') {
        // (\\?\C:\x and \\.\C:\x are local forms; any other \\name is a server)
        if (p.size() >= 4 && (p[2] == L'?' || p[2] == L'.') && p[3] == L'\\') {
            std::wstring rest = p.substr(4);
            return rest.size() >= 2 && rest[1] == L':' ? IsNetworkPath(rest) : false;
        }
        return true;
    }
    std::wstring full = FullPath(p);
    if (full.size() >= 2 && full[0] == L'\\' && full[1] == L'\\') return true;
    if (full.size() >= 2 && full[1] == L':') {
        wchar_t root[4] = {full[0], L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
    return false;
}

bool NoNetSwitch() {
    wchar_t v[8] = {};
    DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_NO_NET", v, 8);
    return n > 0 && n < 8 && std::wstring(v, n) == L"1";
}

std::string Printable(const std::string& s, size_t max) {
    std::string o;
    for (unsigned char c : s) {
        if (o.size() >= max) { o += "..."; break; }
        o += (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    return o;
}

bool IsInside(const std::wstring& path, const std::wstring& folder) {
    if (path.empty() || folder.empty()) return false;
    std::wstring p = Lower(FullPath(path)), f = Lower(FullPath(folder));
    if (p == f) return true;
    if (f.back() != L'\\') f += L'\\';
    return p.compare(0, f.size(), f) == 0;
}

bool IsFile(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring Slashes(std::wstring p, wchar_t to) {
    for (auto& c : p) if (c == L'\\' || c == L'/') c = to;
    return p;
}

std::wstring ExePath() {
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    buf.resize(n);
    return buf;
}

std::wstring KnownFolder(int which) {
    const KNOWNFOLDERID& id = which == 0 ? FOLDERID_LocalAppData : which == 1 ? FOLDERID_Programs : which == 2 ? FOLDERID_Desktop
                            : which == 3 ? FOLDERID_ProgramFiles : FOLDERID_ProgramFilesX86;
    PWSTR s = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &s)) && s) r = s;
    if (s) CoTaskMemFree(s);
    return r;
}

bool IsElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool r = GetTokenInformation(tok, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

std::string NowText() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    TIME_ZONE_INFORMATION tz;
    DWORD k = GetTimeZoneInformation(&tz);
    long bias = -(tz.Bias + (k == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : k == TIME_ZONE_ID_STANDARD ? tz.StandardBias : 0));
    char buf[40];
    snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d %c%02ld%02ld", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             bias < 0 ? '-' : '+', labs(bias) / 60, labs(bias) % 60);
    return buf;
}

std::wstring TempFolder() {
    wchar_t buf[MAX_PATH + 2];
    DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    return FullPath(std::wstring(buf, n));
}

bool ReadSmallFile(const std::wstring& p, std::string& out, size_t limit) {
    out.clear();
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(h, &sz) && (uint64_t)sz.QuadPart <= limit;
    if (ok) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    }
    CloseHandle(h);
    if (!ok) out.clear();
    return ok;
}

bool WriteSmallFile(const std::wstring& p, std::string_view data) {
    std::wstring tmp = p + L".fa-setup-new";
    // (always a new file: what a stopped run left under this name goes first, and a link or a second name of another
    // file there goes itself, never what it names)
    DeleteFileW(tmp.c_str());
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size());
    ok = ok && FlushFileBuffers(h);  // (on the disk before it takes the name: the power gone now leaves the one before)
    CloseHandle(h);
    if (ok) ok = MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

bool RemoveTree(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return true;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        // A file, or a junction / link: the link itself goes, never what it points to.
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        return (a & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(p.c_str()) != 0 : DeleteFileW(p.c_str()) != 0;
    }
    bool ok = true;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(p, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            ok = RemoveTree(Join(p, fd.cFileName)) && ok;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return RemoveDirectoryW(p.c_str()) != 0 && ok;
}

bool RunsNow(const std::wstring& p) {
    // Windows opens no program or library for writing while it runs. (Nothing is written. A read-only file is not taken
    // for a running one; one that another program holds without sharing it is: it could not be replaced either.)
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return false; }
    const DWORD e = GetLastError();
    return e == ERROR_SHARING_VIOLATION || e == ERROR_USER_MAPPED_FILE;
}

std::string HumanBytes(uint64_t b) {
    char buf[64];
    double v = (double)b;
    if (b >= (1ull << 30)) snprintf(buf, sizeof buf, "%.1f GB", v / (1ull << 30));
    else if (b >= (1ull << 20)) snprintf(buf, sizeof buf, "%.0f MB", v / (1ull << 20));
    else if (b >= 1024) snprintf(buf, sizeof buf, "%.0f KB", v / 1024);
    else snprintf(buf, sizeof buf, "%llu bytes", (unsigned long long)b);
    return buf;
}

std::wstring HumanBytesW(uint64_t b) { return Widen(HumanBytes(b)); }

std::wstring Grouped(uint64_t n) {
    std::wstring s = std::to_wstring(n), r;
    int k = 0;
    for (size_t i = s.size(); i-- > 0;) {
        r.insert(r.begin(), s[i]);
        if (++k % 3 == 0 && i > 0) r.insert(r.begin(), L',');
    }
    return r;
}

std::string Today() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char buf[16];
    snprintf(buf, sizeof buf, "%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
    return buf;
}

std::wstring LongDate(const std::string& iso) {
    static const wchar_t* months[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July",
                                      L"August", L"September", L"October", L"November", L"December"};
    int y = 0, m = 0, d = 0;
    if (iso.size() == 10 && sscanf(iso.c_str(), "%4d-%2d-%2d", &y, &m, &d) == 3 && m >= 1 && m <= 12 && d >= 1 && d <= 31)
        return std::to_wstring(d) + L" " + months[m - 1] + L" " + std::to_wstring(y);
    return Widen(iso);
}

double Now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

double MsSinceProcessStart() {
    FILETIME created, e, k, u, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &e, &k, &u)) return -1;
    GetSystemTimePreciseAsFileTime(&now);
    auto v = [](FILETIME f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    return (double)(int64_t)(v(now) - v(created)) / 10000.0;
}

static std::mutex g_log_mutex;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static std::wstring g_log_path;

void LogOpen(const std::wstring& path) {
    g_log_path = FullPath(path);
    // Appended, never truncated: a /log= naming another file must not empty it.
    g_log = CreateFileW(g_log_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

const std::wstring& LogPath() { return g_log_path; }

void Log(const char* fmt, ...) {
    char buf[4096];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof buf - n - 2, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    n = (int)std::min<size_t>(n + m, sizeof buf - 3);
    buf[n++] = '\r';
    buf[n++] = '\n';
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log != INVALID_HANDLE_VALUE) {
        DWORD put;
        WriteFile(g_log, buf, n, &put, nullptr);
    }
}

}  // namespace fas
