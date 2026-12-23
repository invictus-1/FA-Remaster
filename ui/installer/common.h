// common.h - small helpers the whole setup program shares: text conversion, paths, files, time and the log.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fas {

// The program's exit codes, also written to the log; the tests read them.
enum ExitCode : int {
    kExitOk = 0,
    kExitBadArgs = 1,        // a command line the program does not understand
    kExitChecksFailed = 2,   // FAF or the game not found
    kExitTargetRefused = 3,  // the install folder is not allowed (inside the game's or FAF's folder, a file, ...)
    kExitNoSpace = 4,        // the drive has too little free space
    kExitPackRefused = 5,    // a pack named on the command line is damaged or unsafe
    kExitFailed = 6,         // the install failed and was rolled back
    kExitCancelled = 7,      // the install was cancelled and rolled back
    kExitUninstallFailed = 8,
    kExitShotFailed = 10,
    kExitListUnreachable = 11, // the list of art packs could not be read, and a pack named on the command line is not beside the setup
    kExitPartFailed = 12,      // a part of a pack could not be downloaded right (the parts already fetched are kept)
    kExitBusy = 13,            // another setup is working on the same folder
};

// UTF-8 <-> UTF-16.
std::wstring Widen(std::string_view s);
std::string Narrow(std::wstring_view s);

// Paths. Every path the program keeps is absolute, with backslashes and without a trailing backslash.
std::wstring Join(const std::wstring& a, const std::wstring& b);
std::wstring Parent(const std::wstring& p);
std::wstring LeafName(const std::wstring& p);
std::wstring FullPath(const std::wstring& p);
std::wstring Lower(std::wstring s);
// A file name's key for "the same name" as NTFS sees it (case folded for every language, not ASCII only).
std::string FoldKey(const std::string& utf8);
// Whether a string read from a record or a pack holds a NUL or another control character (never in a path).
bool HasControl(const std::string& s);
bool IsInside(const std::wstring& path, const std::wstring& folder);  // true also when both are the same folder
bool IsFile(const std::wstring& p);
bool IsDir(const std::wstring& p);
std::wstring Slashes(std::wstring p, wchar_t to);
std::wstring ExePath();
// 0 = local app data, 1 = Start menu programs, 2 = desktop, 3 = Program Files, 4 = Program Files (x86)
std::wstring KnownFolder(int which);
// Whether this process runs with administrator rights (the setup never asks for them).
bool IsElevated();
// The local time as "2026-11-28 15:14 -0700", as ui/tools/package.py writes its dates.
std::string NowText();
std::wstring TempFolder();

// One name (a path's segment): whether Windows reads it as a device (CON, NUL, COM1, LPT¹, CONIN$, ... whatever its
// extension, with spaces or dots before it), and whether it holds an 8.3 alias's "~<digit>" (units/ABCDEF~1 can name
// another folder than its letters say).
bool IsDeviceName(const std::string& seg);
bool HasShortAlias(const std::string& seg);
// What a path is, without following a link at its end: there or not, a folder, a reparse point (link, junction),
// how many names the file has (a hard link: more than one), its size.
struct PathFacts {
    bool exists = false, dir = false, reparse = false;
    DWORD links = 0;
    uint64_t size = 0;
};
PathFacts LookAtPath(const std::wstring& p);
// A path on another machine: \\server\share (also \\?\UNC\) or a drive letter mapped to a network share.
bool IsNetworkPath(const std::wstring& p);
// FAR_SETUP_NO_NET=1 in the environment: no address but this PC's own, and no network path (net.h).
bool NoNetSwitch();
// Text from outside (a server's header, a list's title) made fit for a page or the log: printable ASCII only (anything
// else becomes '?'), at most `max` characters.
std::string Printable(const std::string& s, size_t max = 80);

// For tests only, in the test build (FAS_TEST_HOOKS; the release build has none of it): with
// FAR_SETUP_TEST_PAUSE=<point>|<folder> the run, at that point, writes <folder>\paused-<point> and waits (at most 120 s)
// until <folder>\go-<point> is there, so that a test can change the disk at an exact moment. Elsewhere: nothing.
void TestPause(const std::string& point);

// Small whole files (json, cfg): read at most `limit` bytes; write through a temporary name and a rename.
bool ReadSmallFile(const std::wstring& p, std::string& out, size_t limit = 64u << 20);
bool WriteSmallFile(const std::wstring& p, std::string_view data);

// Removes a folder and everything in it (used for the setup's own work folder and the settings folder).
bool RemoveTree(const std::wstring& p);
// Whether the program or library at `p` is running now, or held by another program so that it cannot be replaced.
bool RunsNow(const std::wstring& p);

// "2.1 GB", "640 MB", "12 KB".
std::string HumanBytes(uint64_t b);
std::wstring HumanBytesW(uint64_t b);
// "1,284"
std::wstring Grouped(uint64_t n);
// The local date as 2026-11-28.
std::string Today();
// "2026-11-28" -> "28 November 2026"; anything else is returned unchanged.
std::wstring LongDate(const std::string& iso);

// Seconds from an arbitrary start, from the performance counter.
double Now();
// Milliseconds from the creation of this process to now (the start-up figure the brief asks for).
double MsSinceProcessStart();

// The log: one file per run, every line flushed at once so that a crash leaves what had happened.
void LogOpen(const std::wstring& path);
void Log(const char* fmt, ...);
const std::wstring& LogPath();

}  // namespace fas
