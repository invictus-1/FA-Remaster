// The report (ours; the report bundle's part (c), Chris's "logs extremely detailed so we don't have to keep coming back
// and forth", 2026-11-14): one console command, remaster_report [a note], writes ONE zip that holds what a bug report
// needs, into the folder "reports" beside the preferences, and says where:
//   README.txt         what is inside, when, our build, the player's note
//   log_now.txt        this run's log so far (its head names the machine; the last 400 interface events written into
//                      it just before, at its end)
//   log_before.txt     the log of the run before this one: the newest older moho64ui_*.log in the same folder, or, for a
//                      log a launcher named with --log (game.log), the <name>_prev<.ext> the launcher kept
//   dump_before.dmp    that run's crash dump when it crashed (log_crash.txt + dump_crash.dmp: the newest older crash
//                      among the kept logs when the run before did not crash): the environment's values, the user's and the PC's names,
//                      the user's name in paths masked with '_' (same length:
//                      the dump stays readable; Chris, 2026-11-15, on what a dump carries: "Yes, masked")
//   dump_freeze_before.dmp, dump_freeze_now.dmp  the dump of the run before, or of this run, as it stood without a frame
//                      (user/freeze_dump.h, 2026-11-20), masked the same way
//   LastGame.SCFAReplay  the game being played or last played, as far as it is written (its own format, untouched)
//   game.prefs         the preferences file, the profiles' names written "<profile name>"
// In the text files the user's own folder (C:\Users\<name>, in any case and with either slash) is written
// "<user folder>" (on Linux also the name in /media/<name> and users/<name>: "<user name>"), and the profiles' names
// "<profile name>" (MaskProfileWords: Chris, 2026-12-04): a report may be
// passed around. Nothing is sent anywhere: the file stays on the PC until the player
// passes it on. moho64ui_Report([note [, onDesktop]]) -> the zip's file | nil, why (the same, for a script; with
// onDesktop the zip goes onto the Desktop: the report by hand, /moho64ui/lua/report.lua, 2026-11-20).
// moho64ui_ReportFile("list" | "open" | "opened"): the reports on the Desktop listed and opened again, their game played
// back to the player's asking (Open a Report on the main menu, /moho64ui/lua/reportopen.lua, 2026-11-28).
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "zlib.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
extern char** environ;
#endif

#include "core/log.h"
#include "core/zip.h"
#include "script/script_state.h"
#include "user/events.h"
#include "user/notices.h"
#include "user/replay_timeline.h"
#include "user/user_state.h"

namespace moho::ui {

extern const char kBuildCommit[];

namespace {

std::filesystem::path PathOf(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string Name(const std::filesystem::path& p) {
  const std::u8string u = p.filename().u8string();
  return std::string(u.begin(), u.end());
}
// (a file found in a folder: a name that cannot be written as UTF-8 throws, and no file of ours has one: "")
std::string NameOrNone(const std::filesystem::path& p) {
  try {
    return Name(p);
  } catch (const std::exception&) {
    return "";
  }
}

// (UTF-8, with the system's own slashes)
std::string TextOf(const std::filesystem::path& p) {
  const std::u8string u = p.u8string();
  std::string s(u.begin(), u.end());
#ifdef _WIN32
  for (char& c : s)
    if (c == '/') c = '\\';
#endif
  return s;
}

bool ReadWhole(const std::filesystem::path& file, std::string* out) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return false;
  std::ostringstream all;
  all << f.rdbuf();
  *out = all.str();
  return true;
}

// The user's own folder in the forms it can stand in a file (the Fable lead's check of 2026-11-17: the first version
// took the folder from getenv alone, the system's ANSI code page, so a folder with a letter outside ASCII, "Jürgen" or
// any name not in Latin letters, was hidden nowhere: the logs are UTF-8 and a dump's paths UTF-16):
//   wide    as the system has it (Windows: _wgetenv; a dump's module paths and the Windows environment block);
//   narrow  UTF-8 as given, UTF-8 in small letters (the engine's display form of a path is in small letters), and the
//           ANSI code page's bytes (what the C runtime's own copy of the environment holds), each once.
// Without a trailing slash; a value shorter than 4 (a root) gives none.
struct HomeForms {
  std::wstring wide;
  std::vector<std::string> narrow;
};

const HomeForms& Home() {
  static const HomeForms forms = [] {
    HomeForms f;
    auto trim = [](auto& s) {
      while (!s.empty() && (s.back() == '\\' || s.back() == '/')) s.pop_back();
    };
    auto add = [&](std::string s) {
      trim(s);
      if (s.size() < 4) return;
      for (const std::string& have : f.narrow)
        if (have == s) return;
      f.narrow.push_back(std::move(s));
    };
#ifdef _WIN32
    if (const wchar_t* w = _wgetenv(L"USERPROFILE")) f.wide = w;
    trim(f.wide);
    if (f.wide.size() < 4) f.wide.clear();
    auto utf8 = [](const std::wstring& w) {
      std::string s;
      const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
      if (n > 0) s.resize(static_cast<size_t>(n)), WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
      return s;
    };
    if (!f.wide.empty()) {
      add(utf8(f.wide));
      std::wstring lower = f.wide;
      for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));
      add(utf8(lower));
    }
    if (const char* a = std::getenv("USERPROFILE")) add(a);
    // (and the SYSTEM's ANSI code page's bytes, both ways Windows makes them: with its "best fit" letters ("Jürgen" as
    // "Jurgen" on a Japanese system) and without (a '?' for each such letter). This program's own code page is
    // UTF-8, so its getenv gives UTF-8 again (seen 2026-11-17); the system's page is what a file written by another
    // program, read into this one's memory, holds. Asked for by its number: CP_ACP here means UTF-8.)
    if (!f.wide.empty()) {
      UINT page = 0;
      if (GetLocaleInfoW(LOCALE_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&page),
                         sizeof(page) / sizeof(wchar_t)) > 0 && page != 0 && page != CP_UTF8) {
        for (const DWORD flags : {DWORD(0), DWORD(WC_NO_BEST_FIT_CHARS)}) {
          std::string s;
          const int n = WideCharToMultiByte(page, flags, f.wide.c_str(), static_cast<int>(f.wide.size()), nullptr, 0, nullptr, nullptr);
          if (n > 0) s.resize(static_cast<size_t>(n)), WideCharToMultiByte(page, flags, f.wide.c_str(), static_cast<int>(f.wide.size()), s.data(), n, nullptr, nullptr);
          add(std::move(s));
        }
      }
    }
#else
    // (and the folder's other names: where a link in it leads, "/var/home/..." for "/home/...", which the program's own
    // place is told as, and the one the system has for the user)
    std::error_code ec;
    if (const char* h = std::getenv("HOME"); h && *h) {
      add(h);
      const std::filesystem::path real = std::filesystem::canonical(PathOf(h), ec);
      if (!ec) add(TextOf(real));
    }
    if (const passwd* who = getpwuid(getuid()); who && who->pw_dir) add(who->pw_dir);
#endif
    return f;
  }();
  return forms;
}

bool SameSlash(unsigned a, unsigned b) { return (a == '\\' || a == '/') && (b == '\\' || b == '/'); }
// (ASCII letters in either case; every other byte as it is)
bool SameByte(unsigned char a, unsigned char b) {
  if (SameSlash(a, b)) return true;
  return a == b || (a < 0x80 && b < 0x80 && std::tolower(a) == std::tolower(b));
}
// Whether what follows a folder's name goes on with that name: a letter, digit, '_' or '-', or a '.' with a letter or
// digit after it ("C:\Users\chris" in "C:\Users\christine" or "C:\Users\chris.old" is another folder; "...\chris."
// at a sentence's end is this one).
bool NameGoesOn(unsigned char next, unsigned char afterNext) {
  if (std::isalnum(next) || next == '_' || next == '-') return true;
  return next == '.' && std::isalnum(afterNext) != 0;
}

// (Linux) The folders besides the home folder that carry the user's name: "/media/<name>", where removable and second
// disks are mounted (Debian's and Ubuntu's; the others' "/run/media/<name>" ends in it: a game on a second disk puts it
// into every path of the log), and "/users/<name>" of a Wine folder ("drive_c/users/<name>"). None elsewhere.
const std::vector<std::string>& NamedFolders() {
  static const std::vector<std::string> folders = []() -> std::vector<std::string> {
#ifdef __linux__
    const passwd* who = getpwuid(getuid());
    std::string name = who && who->pw_name ? who->pw_name : "";
    if (const char* user = std::getenv("USER"); name.empty() && user) name = user;
    if (!name.empty() && name.find('/') == std::string::npos) return {"/media/" + name, "/users/" + name};
#endif
    return {};
  }();
  return folders;
}

// The user's own folder in a text, in each of its narrow forms, ASCII letters in any case and with either slash, made
// "<user folder>"; in the other folders that carry the user's name, the name "<user name>".
std::string ShortenUserFolder(const std::string& text) {
  std::string now = text;
  std::vector<std::string> folders = Home().narrow;
  const size_t homes = folders.size();
  folders.insert(folders.end(), NamedFolders().begin(), NamedFolders().end());
  for (size_t f = 0; f < folders.size(); ++f) {
    const std::string& h = folders[f];
    std::string out;
    out.reserve(now.size());
    for (size_t i = 0; i < now.size();) {
      bool match = i + h.size() <= now.size();
      for (size_t k = 0; match && k < h.size(); ++k) match = SameByte(static_cast<unsigned char>(now[i + k]), static_cast<unsigned char>(h[k]));
      if (match && i + h.size() < now.size()) {
        const size_t n = i + h.size();
        match = !NameGoesOn(static_cast<unsigned char>(now[n]), n + 1 < now.size() ? static_cast<unsigned char>(now[n + 1]) : 0);
      }
      if (match) {
        out += f < homes ? "<user folder>" : h.substr(0, h.rfind('/') + 1) + "<user name>";
        i += h.size();
      } else {
        out.push_back(now[i++]);
      }
    }
    now.swap(out);
  }
  return now;
}

// The user's name masked where the user's folder stands in a binary file (a crash dump; Chris, 2026-11-15: "Yes,
// masked"): wherever the folder occurs, in one of its narrow forms or in UTF-16 at any byte (a string in a dump's
// memory need not lie on an even byte of the file), letters in any case and with either slash, its last part (the
// name) is overwritten with '_' of the same length. Every string keeps its length and place, so the dump stays
// readable by a debugger; "C:\Users\" stays. Returns how many places were masked.
size_t MaskUserNameInPaths(std::string& data) {
  size_t masked = 0;
  for (const std::string& h : Home().narrow) {
    const size_t slash = h.find_last_of("\\/");
    if (slash == std::string::npos || slash + 1 >= h.size()) continue;
    for (size_t i = 0; i + h.size() <= data.size(); ++i) {
      bool match = true;
      for (size_t k = 0; match && k < h.size(); ++k) match = SameByte(static_cast<unsigned char>(data[i + k]), static_cast<unsigned char>(h[k]));
      if (!match) continue;
      const size_t n = i + h.size();
      if (n < data.size() && NameGoesOn(static_cast<unsigned char>(data[n]), n + 1 < data.size() ? static_cast<unsigned char>(data[n + 1]) : 0)) continue;
      for (size_t k = slash + 1; k < h.size(); ++k) data[i + k] = '_';
      ++masked;
      i += h.size() - 1;
    }
  }
  const std::wstring& w = Home().wide;
  const size_t slash = w.find_last_of(L"\\/");
  if (!w.empty() && slash != std::wstring::npos && slash + 1 < w.size()) {
    auto unit = [&](size_t at) -> unsigned { return static_cast<unsigned char>(data[at]) | static_cast<unsigned>(static_cast<unsigned char>(data[at + 1])) << 8; };
    const size_t span = w.size() * 2;
    for (size_t i = 0; i + span <= data.size(); ++i) {
      bool match = true;
      for (size_t k = 0; match && k < w.size(); ++k) {
        const unsigned have = unit(i + 2 * k), want = static_cast<unsigned>(w[k]) & 0xffff;
        match = have == want || SameSlash(have, want) || std::towlower(static_cast<wint_t>(have)) == std::towlower(static_cast<wint_t>(want));
      }
      if (!match) continue;
      if (i + span + 2 <= data.size()) {
        const unsigned next = unit(i + span), after = i + span + 4 <= data.size() ? unit(i + span + 2) : 0;
        if (next < 0x80 && NameGoesOn(static_cast<unsigned char>(next), after < 0x80 ? static_cast<unsigned char>(after) : 0)) continue;
        if (next >= 0x80 && std::iswalnum(static_cast<wint_t>(next))) continue;
      }
      for (size_t k = slash + 1; k < w.size(); ++k) data[i + 2 * k] = '_', data[i + 2 * k + 1] = 0;
      ++masked;
      i += span - 1;
    }
  }
  return masked;
}

// Every place `needle` (bytes) stands in `data` overwritten with '_' (`wide`: the needle is UTF-16, each character's
// two bytes become '_' and 0; it is looked for at every byte). ASCII letters match in either case; only where no
// letter or digit stands right before and after (a whole word). Returns how many places.
size_t MaskWord(std::string& data, const std::string& needle, bool wide) {
  if (needle.empty()) return 0;
  auto word = [](unsigned char c) { return std::isalnum(c) != 0; };
  auto same = [](unsigned char a, unsigned char b) { return a == b || (a < 0x80 && b < 0x80 && std::tolower(a) == std::tolower(b)); };
  const size_t step = wide ? 2 : 1;
  size_t masked = 0;
  for (size_t i = 0; i + needle.size() <= data.size(); ++i) {
    size_t k = 0;
    while (k < needle.size() && same(static_cast<unsigned char>(data[i + k]), static_cast<unsigned char>(needle[k]))) ++k;
    if (k < needle.size()) continue;
    if (i >= step && word(static_cast<unsigned char>(data[i - step])) && (!wide || data[i - 1] == 0)) continue;
    const size_t n = i + needle.size();
    if (n + step <= data.size() && word(static_cast<unsigned char>(data[n])) && (!wide || data[n + 1] == 0)) continue;
    for (size_t j = 0; j < needle.size(); j += step) {
      data[i + j] = '_';
      if (wide) data[i + j + 1] = 0;
    }
    ++masked;
    i += needle.size() - 1;
  }
  return masked;
}

// The raw memory a minidump holds, as (file offset, size) ranges: each thread's stack and saved registers (ThreadList, stream 3), the faulting thread's registers (stream 6) and the
// memory near the stacks (MemoryList, stream 5). Empty when the file is not a dump this reads.
std::vector<std::pair<size_t, size_t>> DumpRanges(const std::string& d) {
  std::vector<std::pair<size_t, size_t>> out;
  auto u32 = [&](size_t at) -> uint32_t {
    if (at + 4 > d.size()) return 0;
    return uint32_t(uint8_t(d[at])) | uint32_t(uint8_t(d[at + 1])) << 8 | uint32_t(uint8_t(d[at + 2])) << 16 | uint32_t(uint8_t(d[at + 3])) << 24;
  };
  if (d.size() < 32 || d.compare(0, 4, "MDMP") != 0) return out;
  const uint32_t streams = u32(8), dir = u32(12);
  auto add = [&](uint32_t size, uint32_t rva) {
    if (size && size_t(rva) + size <= d.size()) out.emplace_back(rva, size);
  };
  for (uint32_t i = 0; i < streams && i < 256; ++i) {
    const uint32_t type = u32(dir + 12 * i), rva = u32(dir + 12 * i + 8);
    if (type == 3)  // MINIDUMP_THREAD: 48 bytes, its Stack descriptor (start u64, size u32, rva u32) at +24
      for (uint32_t n = u32(rva), k = 0; k < n && k < 4096; ++k) {
        add(u32(rva + 4 + 48 * k + 32), u32(rva + 4 + 48 * k + 36));
        // and its registers (ThreadContext: size u32, rva u32 at +40). Found 2026-11-20 by the report's test: a copy
        // of the environment block made with the wide registers leaves its last 16-byte pieces IN them, so a
        // thread's saved registers held "...=", "WINDIR=C:" in UTF-16: the end of the block, whatever stands there.
        add(u32(rva + 4 + 48 * k + 40), u32(rva + 4 + 48 * k + 44));
      }
    if (type == 6)  // MINIDUMP_EXCEPTION_STREAM: the faulting thread's registers once more (ThreadContext at +160)
      add(u32(rva + 160), u32(rva + 164));
    if (type == 5)  // MINIDUMP_MEMORY_DESCRIPTOR: 16 bytes (start u64, size u32, rva u32)
      for (uint32_t n = u32(rva), k = 0; k < n && k < 65536; ++k) add(u32(rva + 4 + 16 * k + 8), u32(rva + 4 + 16 * k + 12));
  }
  return out;
}

// A crash dump's memory can hold a piece of the program's environment block (seen 2026-11-15 in a dump of the
// engine's before its gate 170, which took the memory the stacks point at: PATH, SHELL, a password-like entry; often
// cut off where a captured range ends), and an environment may hold anything: folders, the PC's name, a token. So
// wherever, inside the dump's memory, one of this program's environment variables begins an entry ("NAME=", ASCII or
// UTF-16 at any byte, the name in any case, no letter / digit / '_' before it), its value is overwritten with '_' up
// to its NUL or the end of that range (never past it); the name is kept. Our own MOHO64* switches stay (the log names
// them anyway). The crashed run's environment is not known here: this run's, started the same way, stands in for its
// names (INFERRED: the same launcher gives the same names). Then the user's and the computer's names wherever they
// stand alone as a whole word, anywhere in the file: in UTF-16 from 3 letters, in plain bytes from 4 ASCII letters (a
// 3-letter word of plain bytes turns up by chance in a few hundred KB of stack about once in five dumps, and
// overwriting that would change a value a reader of the dump needs; such a name is still masked in every path).
// Returns how many places.
size_t MaskEnvironment(std::string& data) {
  size_t masked = 0;
  std::vector<std::string> names;  // (ASCII names only: Windows' own and every launcher's are)
  std::wstring user, host;
#ifdef _WIN32
  if (wchar_t* block = GetEnvironmentStringsW()) {
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
      const std::wstring w(p);
      const size_t eq = w.find(L'=', 1);  // (Windows keeps entries like "=C:=C:\..." whose name begins with '=')
      if (eq == std::wstring::npos) continue;
      std::string name, upper;
      bool ascii = true;
      for (size_t i = 0; i < eq; ++i) {
        if (w[i] >= 0x80) ascii = false;
        name.push_back(static_cast<char>(w[i] & 0x7f));
        upper.push_back(static_cast<char>(std::toupper(w[i] & 0x7f)));
      }
      if (!ascii || name.empty()) continue;
      names.push_back(name);
      if (upper == "USERNAME") user = w.substr(eq + 1);
      if (upper == "COMPUTERNAME") host = w.substr(eq + 1);
    }
    FreeEnvironmentStringsW(block);
  }
#else
  for (char** e = environ; e && *e; ++e) {
    const std::string entry(*e);
    const size_t eq = entry.find('=', 1);
    if (eq == std::string::npos) continue;
    names.push_back(entry.substr(0, eq));
    const std::string value = entry.substr(eq + 1);
    if (names.back() == "USER") user.assign(value.begin(), value.end());
    if (names.back() == "HOSTNAME") host.assign(value.begin(), value.end());
  }
#endif
  const auto ranges = DumpRanges(data);
  for (const auto& [start, size] : ranges) {
    const size_t end = start + size;
    for (const std::string& name : names) {
      std::string upper = name;
      for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      if (upper.rfind("MOHO64", 0) == 0) continue;
      // (a name of one or two letters is not looked for: "_=" (the shell's own variable) stands by chance in a few
      // hundred KB of stack two or three times, and each would overwrite what follows it up to a NUL; found by the
      // report's test, 2026-11-17. Windows' own two-letter name is OS, whose value says nothing)
      if (name.size() < 3) continue;
      for (int wide = 0; wide <= 1; ++wide) {
        const size_t step = wide ? 2 : 1, len = (name.size() + 1) * step;  // ("NAME=")
        for (size_t i = start; i + len <= end; ++i) {
          // an entry's start: the range's start, or no letter, digit or '_' right before (a NUL in the block itself; the
          // heap's bytes before the C runtime's own copy of each entry; and "PATH=" inside "EXECPATH=" is not one)
          if (i >= start + step) {
            const unsigned char before = static_cast<unsigned char>(data[i - step]);
            if ((std::isalnum(before) || before == '_') && (!wide || data[i - 1] == 0)) continue;
          }
          bool match = true;
          for (size_t k = 0; match && k <= name.size(); ++k) {
            const char want = k < name.size() ? name[k] : '=';
            match = std::toupper(static_cast<unsigned char>(data[i + k * step])) == std::toupper(static_cast<unsigned char>(want)) &&
                    (!wide || data[i + k * step + 1] == 0);
          }
          if (!match) continue;
          size_t j = i + len;
          bool any = false;
          for (; j + step <= end; j += step) {
            if (data[j] == 0 && (!wide || data[j + 1] == 0)) break;
            data[j] = '_';
            if (wide) data[j + 1] = 0;
            any = true;
          }
          if (any) ++masked;
          i = j;
        }
      }
    }
  }
  for (const std::wstring& n : {user, host}) {
    if (n.size() < 3) continue;
    std::string utf16, plain;
    bool ascii = true;
    for (wchar_t c : n) {
      utf16.push_back(static_cast<char>(c & 0xff)), utf16.push_back(static_cast<char>((c >> 8) & 0xff));
      if (c >= 0x80) ascii = false;
      plain.push_back(static_cast<char>(c & 0x7f));
    }
    masked += MaskWord(data, utf16, true);
    if (ascii && plain.size() >= 4) masked += MaskWord(data, plain, false);
  }
  return masked;
}

// THE PROFILES' NAMES (Chris, 2026-12-04: "yeah strip the profile names from the report"). The preferences hold the
// player's profiles, each with its own Name, and the game writes that name into its logs (the lobby, the brains, the
// replay's folder); a report may be posted where anyone reads it. So the names are masked as the user's folder is:
//   game.prefs      every string whose value is a profile's name becomes "<profile name>", whatever its length;
//   the text parts  (the logs, warnings.txt, the README's note and blocks) every place a name of 3 characters or more
//                   stands as a whole word, in its case as written, becomes <profile name>. A name of one or two letters
//                   is masked in game.prefs only: masked as a word through a log it would wreck the log ("Al", "Jo");
//   the dumps       as the user's name: '_' of the same length, in UTF-16 from 3 characters, in plain bytes from 4;
//   the replay      untouched: it holds the names the game gave its players in the game's own format, and its bytes
//                   are what its playback and its replay proof go by (a name changed there, unproven, could change
//                   the game it plays back: a script may read a player's name).
// The names come from the preferences' profile table, profile = { current = N, profiles = { { ..., Name = "X", ... },
// ... } }: each entry's own Name, not a nested table's (a lobby preset's Name = "lastGame"). No such table: no names,
// and nothing changes. Read as Lua is read (braces' depth, strings with their escapes, comments), not by a pattern.

// A Lua text's tokens, as far as the profile table needs them: names, strings (with their value, the escapes read:
// the game writes \" \\ \n \r \0), and every other character on its own (a number's run of characters as one);
// comments skipped.
struct LuaToken {
  enum Kind { Word, String, Other } kind;
  size_t begin, end;  // (the bytes it takes in the text)
  std::string value;  // (a Word's text, a String's value, an Other's characters)
};

std::vector<LuaToken> LuaTokens(const std::string& s) {
  std::vector<LuaToken> out;
  const size_t n = s.size();
  auto longOpen = [&](size_t at) -> long {  // a long bracket [[, [=[, ... at `at`: its level, else -1
    if (at >= n || s[at] != '[') return -1;
    size_t k = at + 1;
    while (k < n && s[k] == '=') ++k;
    return k < n && s[k] == '[' ? static_cast<long>(k - at - 1) : -1;
  };
  auto longClose = [&](size_t at, long level, size_t* contentEnd) {  // (at: the opening's first '['; returns its end)
    const std::string close = "]" + std::string(static_cast<size_t>(level), '=') + "]";
    const size_t e = s.find(close, at + static_cast<size_t>(level) + 2);
    *contentEnd = e == std::string::npos ? n : e;
    return e == std::string::npos ? n : e + close.size();
  };
  for (size_t i = 0; i < n;) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (std::isspace(c)) {
      ++i;
    } else if (c == '-' && i + 1 < n && s[i + 1] == '-') {  // a comment: a long one, else to its line's end
      size_t unused = 0;
      const long level = longOpen(i + 2);
      if (level >= 0) {
        i = longClose(i + 2, level, &unused);
      } else {
        const size_t e = s.find('\n', i);
        i = e == std::string::npos ? n : e + 1;
      }
    } else if (c == '"' || c == '\'') {
      LuaToken t{LuaToken::String, i, 0, {}};
      size_t k = i + 1;
      while (k < n && s[k] != static_cast<char>(c) && s[k] != '\n') {
        if (s[k] != '\\' || k + 1 >= n) {
          t.value += s[k++];
          continue;
        }
        const char e = s[k + 1];
        k += 2;
        switch (e) {
          case 'n': t.value += '\n'; break;
          case 'r': t.value += '\r'; break;
          case 't': t.value += '\t'; break;
          case 'a': t.value += '\a'; break;
          case 'b': t.value += '\b'; break;
          case 'f': t.value += '\f'; break;
          case 'v': t.value += '\v'; break;
          default:
            if (e >= '0' && e <= '9') {  // (\ddd: up to three digits)
              int v = e - '0';
              for (int d = 1; d < 3 && k < n && s[k] >= '0' && s[k] <= '9'; ++d) v = v * 10 + (s[k++] - '0');
              t.value += static_cast<char>(v);
            } else {
              t.value += e;  // (\" \' \\, and a line's end)
            }
        }
      }
      t.end = k < n && s[k] == static_cast<char>(c) ? k + 1 : k;  // (a string not closed ends at its line)
      i = t.end;
      out.push_back(std::move(t));
    } else if (const long level = longOpen(i); level >= 0) {  // a long string (the game writes none; read all the same)
      size_t contentEnd = 0;
      LuaToken t{LuaToken::String, i, longClose(i, level, &contentEnd), {}};
      size_t from = std::min(i + static_cast<size_t>(level) + 2, contentEnd);
      if (from < contentEnd && s[from] == '\r') ++from;  // (Lua skips a newline right after the opening)
      if (from < contentEnd && s[from] == '\n') ++from;
      t.value = s.substr(from, contentEnd - from);
      i = t.end;
      out.push_back(std::move(t));
    } else if (std::isalnum(c) || c == '_') {  // a name, or a number's characters
      size_t k = i;
      while (k < n && (std::isalnum(static_cast<unsigned char>(s[k])) || s[k] == '_' || (!std::isalpha(c) && c != '_' && s[k] == '.'))) ++k;
      out.push_back({std::isdigit(c) ? LuaToken::Other : LuaToken::Word, i, k, s.substr(i, k - i)});
      i = k;
    } else {
      out.push_back({LuaToken::Other, i, i + 1, std::string(1, static_cast<char>(c))});
      ++i;
    }
  }
  return out;
}

// The profiles' names in the preferences' tokens (above), each once, in their order; none without a profile table.
std::vector<std::string> ProfileNames(const std::vector<LuaToken>& t) {
  enum Table { Profile, Profiles, Entry, Plain };
  std::vector<Table> open;  // (the tables open where a token stands; none at the file's own level)
  std::vector<std::string> names;
  auto is = [&](size_t i, char ch) { return i < t.size() && t[i].kind == LuaToken::Other && t[i].value.size() == 1 && t[i].value[0] == ch; };
  // the key of the field whose '=' stands at `eq`: X = ..., or ["X"] = ...
  auto key = [&](size_t eq, std::string* k) {
    if (eq >= 1 && t[eq - 1].kind == LuaToken::Word) return *k = t[eq - 1].value, true;
    if (eq >= 3 && is(eq - 1, ']') && t[eq - 2].kind == LuaToken::String && is(eq - 3, '[')) return *k = t[eq - 2].value, true;
    return false;
  };
  for (size_t i = 0; i < t.size(); ++i) {
    std::string k;
    if (is(i, '{')) {
      const bool keyed = i >= 1 && is(i - 1, '=') && key(i - 1, &k);
      Table next = Plain;
      if (open.empty() && keyed && k == "profile") next = Profile;
      else if (!open.empty() && open.back() == Profile && keyed && k == "profiles") next = Profiles;
      else if (!open.empty() && open.back() == Profiles) next = Entry;  // (each profile, with a key or without)
      open.push_back(next);
    } else if (is(i, '}')) {
      if (!open.empty()) open.pop_back();
    } else if (!open.empty() && open.back() == Entry && t[i].kind == LuaToken::String && i >= 1 && is(i - 1, '=') && key(i - 1, &k) &&
               k == "Name" && !t[i].value.empty() && std::find(names.begin(), names.end(), t[i].value) == names.end()) {
      names.push_back(t[i].value);
    }
  }
  return names;
}

// The preferences with every string whose value is a profile's name written "<profile name>" (tokens: the
// preferences' own); `count` counts them.
std::string MaskProfileStrings(const std::string& prefs, const std::vector<LuaToken>& t, const std::vector<std::string>& names, size_t* count) {
  std::string out;
  out.reserve(prefs.size());
  size_t from = 0;
  for (const LuaToken& k : t) {
    if (k.kind != LuaToken::String || std::find(names.begin(), names.end(), k.value) == names.end()) continue;
    out.append(prefs, from, k.begin - from);
    out += "\"<profile name>\"";
    from = k.end;
    ++*count;
  }
  out.append(prefs, from, std::string::npos);
  return out;
}

// The character (code point) of UTF-8 text that begins at byte `at` / ends just before it; 0 at the text's edge, and
// U+FFFD for bytes that are no UTF-8.
uint32_t CharAt(const std::string& s, size_t at) {
  if (at >= s.size()) return 0;
  const unsigned char c = static_cast<unsigned char>(s[at]);
  const int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
  if (more == 0) return c;
  if (more < 0 || at + static_cast<size_t>(more) >= s.size()) return 0xfffd;
  uint32_t v = c & (0x3f >> more);
  for (int k = 1; k <= more; ++k) {
    const unsigned char b = static_cast<unsigned char>(s[at + static_cast<size_t>(k)]);
    if ((b & 0xc0) != 0x80) return 0xfffd;
    v = v << 6 | (b & 0x3f);
  }
  return v;
}
uint32_t CharBefore(const std::string& s, size_t at) {
  if (at == 0 || at > s.size()) return 0;
  size_t b = at - 1;
  for (int k = 0; k < 3 && b > 0 && (static_cast<unsigned char>(s[b]) & 0xc0) == 0x80; ++k) --b;
  return CharAt(s, b);
}
// (a letter or digit of any script, or '_': what a word goes on with)
bool WordChar(uint32_t c) {
  if (c == '_') return true;
  if (c < 0x80) return std::isalnum(static_cast<int>(c)) != 0;
  return c <= 0xffff && c != 0xfffd && std::iswalnum(static_cast<wint_t>(c)) != 0;
}

// A text part with each profile's name of 3 characters or more written <profile name> wherever it stands as a whole
// word (no letter, digit or '_' right before it where the name begins with one, nor right after it where it ends with
// one), in its case as written; the longest name first where two begin at one place. What is masked already
// ("<user folder>", "<profile name>") is left as it is, so a profile named "user" or "profile" leaves the marks whole.
// `count` counts the places.
std::string MaskProfileWords(const std::string& text, const std::vector<std::string>& names, size_t* count) {
  std::vector<std::string> list;
  for (const std::string& name : names) {
    size_t chars = 0;
    for (unsigned char c : name) chars += (c & 0xc0) != 0x80;
    // (one or two letters: game.prefs only, see above)
    if (chars >= 3) list.push_back(name);
  }
  if (list.empty()) return text;
  std::sort(list.begin(), list.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
  static const std::string kMarks[] = {"<user folder>", "<user name>", "<profile name>"};
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    bool done = false;
    for (const std::string& m : kMarks)
      if (!done && text.compare(i, m.size(), m) == 0) out += m, i += m.size(), done = true;
    for (size_t k = 0; !done && k < list.size(); ++k) {
      const std::string& w = list[k];
      if (text.compare(i, w.size(), w) != 0) continue;
      if (WordChar(CharAt(w, 0)) && WordChar(CharBefore(text, i))) continue;
      if (WordChar(CharBefore(w, w.size())) && WordChar(CharAt(text, i + w.size()))) continue;
      out += "<profile name>";
      i += w.size();
      ++*count;
      done = true;
    }
    if (!done) out.push_back(text[i++]);
  }
  return out;
}

// The profiles' names masked in a dump as the user's name is (MaskEnvironment): '_' of the same length wherever a name
// stands as a whole word, in UTF-16 from 3 characters, in plain bytes (UTF-8) from 4. Returns how many places.
size_t MaskProfileNamesInDump(std::string& dump, const std::vector<std::string>& names) {
  size_t masked = 0;
  for (const std::string& name : names) {
    std::string utf16;
    size_t chars = 0;
    for (size_t i = 0; i < name.size(); ++chars) {
      uint32_t c = CharAt(name, i);
      const unsigned char lead = static_cast<unsigned char>(name[i]);
      i += lead < 0x80 ? 1 : (lead & 0xe0) == 0xc0 ? 2 : (lead & 0xf0) == 0xe0 ? 3 : (lead & 0xf8) == 0xf0 ? 4 : 1;
      auto unit = [&](uint32_t u) { utf16.push_back(static_cast<char>(u & 0xff)), utf16.push_back(static_cast<char>((u >> 8) & 0xff)); };
      if (c > 0xffff) c -= 0x10000, unit(0xd800 | (c >> 10)), unit(0xdc00 | (c & 0x3ff));
      else unit(c);
    }
    if (chars >= 3) masked += MaskWord(dump, utf16, true);
    if (name.size() >= 4) masked += MaskWord(dump, name, false);
  }
  return masked;
}

// This install's key for saved games (savegames.key beside the preferences; sim/saved_game.h: "Keep the key out of
// problem reports") masked in a dump with '_': its 32 bytes as they are, and as its seal's two pads hold them (each
// byte ^ 0x36 and ^ 0x5c: Hmac's blocks, core/pack.cpp). The engine keeps the key and those blocks on the stack while
// it saves, reads or loads a game and does not wipe them after, so the dump of a crash or of a freeze during or after
// one can hold them, and with them anybody could seal a file that this install then loads (the Fable lead's check,
// 2026-12-09, of a doubt of 2026-12-07). The whole file is searched, not only the stacks. Returns how many places.
size_t MaskSaveKey(std::string& dump, const std::filesystem::path& keyFile) {
  std::string key;
  if (keyFile.empty() || !ReadWhole(keyFile, &key) || key.size() != 32) return 0;
  size_t masked = 0;
  for (const unsigned pad : {0x00u, 0x36u, 0x5cu}) {
    std::string form = key;
    for (char& c : form) c = static_cast<char>(static_cast<unsigned char>(c) ^ pad);
    for (size_t at = dump.find(form); at != std::string::npos; at = dump.find(form, at + form.size())) dump.replace(at, form.size(), form.size(), '_'), ++masked;
  }
  return masked;
}

// A zip of whole files in memory (deflated by zlib where that is smaller, else stored), UTF-8 names.
class ZipWriter {
 public:
  ZipWriter() {
    std::time_t now = std::time(nullptr);
    std::tm t = {};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    time_ = static_cast<uint16_t>((t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2));
    date_ = static_cast<uint16_t>(((t.tm_year - 80) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday);
  }
  void Add(const std::string& name, const std::string& content) {
    const uint32_t crc = static_cast<uint32_t>(crc32(0L, reinterpret_cast<const Bytef*>(content.data()), static_cast<uInt>(content.size())));
    std::string packed;
    uint16_t method = 0;
    if (!content.empty()) {
      z_stream z = {};
      if (deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK) {
        packed.resize(deflateBound(&z, static_cast<uLong>(content.size())));
        z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(content.data()));
        z.avail_in = static_cast<uInt>(content.size());
        z.next_out = reinterpret_cast<Bytef*>(packed.data());
        z.avail_out = static_cast<uInt>(packed.size());
        const int r = deflate(&z, Z_FINISH);
        packed.resize(z.total_out);
        deflateEnd(&z);
        if (r == Z_STREAM_END && packed.size() < content.size()) method = 8;
      }
    }
    const std::string& body = method == 8 ? packed : content;
    const uint32_t offset = static_cast<uint32_t>(data_.size());
    Put32(data_, 0x04034b50);
    Put16(data_, 20), Put16(data_, 0x0800), Put16(data_, method), Put16(data_, time_), Put16(data_, date_);
    Put32(data_, crc), Put32(data_, static_cast<uint32_t>(body.size())), Put32(data_, static_cast<uint32_t>(content.size()));
    Put16(data_, static_cast<uint16_t>(name.size())), Put16(data_, 0);
    data_ += name;
    data_ += body;
    Put32(central_, 0x02014b50);
    Put16(central_, 20), Put16(central_, 20), Put16(central_, 0x0800), Put16(central_, method), Put16(central_, time_), Put16(central_, date_);
    Put32(central_, crc), Put32(central_, static_cast<uint32_t>(body.size())), Put32(central_, static_cast<uint32_t>(content.size()));
    Put16(central_, static_cast<uint16_t>(name.size())), Put16(central_, 0), Put16(central_, 0), Put16(central_, 0), Put16(central_, 0);
    Put32(central_, 0), Put32(central_, offset);
    central_ += name;
    ++count_;
  }
  std::string Finish() const {
    std::string out = data_ + central_;
    Put32(out, 0x06054b50);
    Put16(out, 0), Put16(out, 0), Put16(out, count_), Put16(out, count_);
    Put32(out, static_cast<uint32_t>(central_.size())), Put32(out, static_cast<uint32_t>(data_.size()));
    Put16(out, 0);
    return out;
  }

 private:
  static void Put16(std::string& s, uint16_t v) { s.push_back(char(v & 0xff)), s.push_back(char(v >> 8)); }
  static void Put32(std::string& s, uint32_t v) { Put16(s, uint16_t(v & 0xffff)), Put16(s, uint16_t(v >> 16)); }
  std::string data_, central_;
  uint16_t count_ = 0, time_ = 0, date_ = 0;
};

// The two ways a run's log is named, and where the runs before it are (the Fable lead's check, 2026-11-17: the first
// version knew only the first way, so a report made from Chris's launchers held no log before and no crash dump):
//   the default  moho64ui_<date>_<time>.log in the folder "logs" beside the preferences, the newest ten kept: the
//                earlier runs' logs lie beside it, a crashed run's dump beside its log (LogBefore, LastCrashedBefore);
//   a launcher's a name given with --log (Chris's Play-*.bat: game.log). The launcher copies the log to
//                <name>_prev<.ext> before each start, so that is the run before; a crash's dump lies beside the log
//                as <log>.dmp and stays there until the next crash writes over it, whichever run it was.
bool DefaultLogName(const std::filesystem::path& log) {
  return Name(log).rfind("moho64ui_", 0) == 0 && log.extension() == ".log";
}

// A file's time as "2026-11-17 14:05" (the local clock), "" when it cannot be read
std::string FileTime(const std::filesystem::path& file) {
  std::error_code ec;
  const auto written = std::filesystem::last_write_time(file, ec);
  if (ec) return "";
  // (the file clock's time carried over to the system clock by the two clocks' "now": good to a moment, on every system)
  const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
      written - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
  const std::time_t t = std::chrono::system_clock::to_time_t(system);
  std::tm tm = {};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char text[64];
  std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &tm);
  return text;
}

// The log in the same folder written just before this run's (the newest moho64ui_*.log other than `now`), "" if none
std::filesystem::path LogBefore(const std::filesystem::path& now) {
  std::error_code ec;
  std::filesystem::path best;
  std::string bestName;
  std::error_code step;  // (stepped by hand: a range-for throws when the drive cannot be read half way)
  for (std::filesystem::directory_iterator it(now.parent_path(), step), end; !step && it != end; it.increment(step)) {
    const auto& e = *it;
    if (!e.is_regular_file(ec)) continue;
    const std::string name = NameOrNone(e.path());
    if (name.rfind("moho64ui_", 0) != 0 || e.path().extension() != ".log") continue;
    if (std::filesystem::equivalent(e.path(), now, ec)) continue;
    if (name < Name(now) && name > bestName) bestName = name, best = e.path();
  }
  return best;
}

// The crash dump beside a log, "" when that run did not crash (the engine's crash handler writes it beside the log:
// "<log>.dmp" for a log named by --log, "<log without .log>.dmp" for the default log).
std::filesystem::path DumpOf(const std::filesystem::path& log) {
  std::error_code ec;
  std::string stem = TextOf(log);
  const std::string whole = stem + ".dmp";
  if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".log") == 0) stem.resize(stem.size() - 4);
  for (const std::string& candidate : {whole, stem + ".dmp"})
    if (std::filesystem::is_regular_file(PathOf(candidate), ec)) return PathOf(candidate);
  return {};
}

// Whether a kept log's run crashed: a dump beside it; where no dump is written (not Windows) the crash's own lines in it.
bool RunCrashed(const std::filesystem::path& log) {
  if (!DumpOf(log).empty()) return true;
#ifdef _WIN32
  return false;
#else
  // (the crash's lines are the last of such a log: its end is enough, however long it is)
  std::ifstream f(log, std::ios::binary);
  f.seekg(0, std::ios::end);
  const std::streamoff size = f.tellg(), most = 256 * 1024;
  if (size <= 0) return false;
  std::string end(static_cast<size_t>(std::min(size, most)), '\0');
  f.seekg(size - static_cast<std::streamoff>(end.size()));
  f.read(end.data(), static_cast<std::streamsize>(end.size()));
  return end.find("error: crash: ") != std::string::npos;
#endif
}

// The newest log older than `now` in the same folder whose run crashed, "" when none: so that a report made a start or
// two after the crash still has it (the logs folder keeps the newest ten).
std::filesystem::path LastCrashedBefore(const std::filesystem::path& now) {
  std::error_code ec;
  std::filesystem::path best;
  std::string bestName;
  std::error_code step;  // (stepped by hand: a range-for throws when the drive cannot be read half way)
  for (std::filesystem::directory_iterator it(now.parent_path(), step), end; !step && it != end; it.increment(step)) {
    const auto& e = *it;
    if (!e.is_regular_file(ec)) continue;
    const std::string name = NameOrNone(e.path());
    if (name.rfind("moho64ui_", 0) != 0 || e.path().extension() != ".log") continue;
    if (std::filesystem::equivalent(e.path(), now, ec)) continue;
    if (name < Name(now) && name > bestName && RunCrashed(e.path())) bestName = name, best = e.path();
  }
  return best;
}

bool MarksItsEnd(const std::string& log);    // (below, with the run that did not close in order)
bool ClosedInOrder(const std::string& log);

// A LOG AT A GLANCE, for the report's README (2026-11-18: whoever opens a report should see the gist before any
// digging): from a log's text (the user's folder already hidden) the machine and the game's files, a fault's lines,
// the last things the player did (the "moho64ui: event" lines), the last errors and warnings and the last long
// frames, each a few lines, each line cut at 240 characters; and whether the run closed in order. "" for a log that
// holds none of it.
bool EndedFrozen(const std::string& log, double* since, double* atLeast, std::string* part);  // (below)
std::string Glance(const std::string& log, const std::string& part, bool running = false) {
  std::vector<std::string> machine, fault, events, commands, bad, frames, stalls, frozen;
  // (an event's kind: the word after "info: moho64ui: event" and the seconds)
  auto kindOf = [](const std::string& line) {
    size_t at = line.find_first_not_of(' ', 22);
    at = at == std::string::npos ? at : line.find(' ', at);
    at = at == std::string::npos ? at : line.find_first_not_of(' ', at);
    if (at == std::string::npos) return std::string();
    return line.substr(at, line.find(' ', at) - at);
  };
  auto keepLast = [](std::vector<std::string>& list, std::string line, size_t most) {
    list.push_back(std::move(line));
    if (list.size() > most) list.erase(list.begin());
  };
  auto begins = [](const std::string& line, const char* with) { return line.rfind(with, 0) == 0; };
  for (size_t at = 0; at < log.size();) {
    size_t end = log.find('\n', at);
    if (end == std::string::npos) end = log.size();
    std::string line = log.substr(at, end - at);
    at = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.size() > 240) line = line.substr(0, 240) + "...";
    if (begins(line, "info: moho64ui: the machine: (")) continue;  // (the block's own head)
    if (begins(line, "info: moho64ui: the machine: ") && machine.size() < 16) machine.push_back(line.substr(29));
    else if (begins(line, "info: moho64ui: the game: ") && machine.size() < 18) machine.push_back(line.substr(16));
    else if (begins(line, "error: crash: ")) { if (fault.size() < 16) fault.push_back(line.substr(7)); }
    // (console commands apart: the game's scripts run about ninety at every start, which would push the player's own
    // clicks, keys and orders out of a list of the last twenty)
    else if (begins(line, "info: moho64ui: event ") && kindOf(line) == "console") keepLast(commands, line.substr(16), 5);
    else if (begins(line, "info: moho64ui: event ")) keepLast(events, line.substr(16), 20);
    else if (begins(line, "info: moho64ui: no frame for ") || begins(line, "info: moho64ui: still no frame after ") ||
             begins(line, "info: moho64ui: frames again") || begins(line, "info: moho64ui: the main loop went on") ||
             begins(line, "warning: moho64ui: freeze: the simulation's beat ") || begins(line, "info: moho64ui: the simulation's beat ") ||
             begins(line, "info: moho64ui: freeze: dump written ") || begins(line, "info: moho64ui: freeze: every thread's frames"))
      keepLast(stalls, line.substr(16), 8);
    else if (begins(line, "error: moho64ui: freeze: thread ")) {
      // (Linux: the threads' frames, written as a crash's lines are; the standing thread is the first: up to 12 of its)
      const std::string thread = line.substr(25, line.find(' ', 32) - 25);  // ("thread 1234")
      if (frozen.empty() || (frozen.size() < 12 && frozen[0].compare(0, thread.size() + 1, thread + " ") == 0)) frozen.push_back(line.substr(25));
    }
    else if (begins(line, "error: ") || begins(line, "warning: ")) keepLast(bad, line, 10);
    else if (line.find("moho64ui: long frame ") != std::string::npos || line.find("moho64ui: a long frame: ") != std::string::npos)
      keepLast(frames, line.substr(line.find("moho64ui: ") + 10), 5);
  }
  if (machine.empty() && fault.empty() && events.empty() && commands.empty() && bad.empty() && frames.empty() && stalls.empty()) return "";
  std::string out = "\n== " + part + " at a glance ==\n";
  auto section = [&](const char* title, const std::vector<std::string>& lines) {
    if (lines.empty()) return;
    out += std::string(title) + "\n";
    for (const std::string& l : lines) out += "  " + l + "\n";
  };
  if (running) out += "This run was still going when the report was written from inside it.\n";
  else if (!fault.empty()) out += "THIS RUN STOPPED WITH A FAULT.\n";
  else if (MarksItsEnd(log) && ClosedInOrder(log)) out += "This run closed in order.\n";
  else if (MarksItsEnd(log)) {
    double since = 0, atLeast = 0;
    std::string in;
    if (EndedFrozen(log, &since, &atLeast, &in)) {
      char buf[160];
      std::snprintf(buf, sizeof buf, "THIS RUN FROZE: no frame from second %.1f of the run on, for at least %.0f s before it ended", since, atLeast);
      out += std::string(buf) + " (the main loop was in: " + in + ").\n";
    } else {
      out += "THIS RUN DID NOT CLOSE IN ORDER (its log has no last line: a forced close, the PC going off, or a freeze shorter than the watch's 5 s).\n";
    }
  }
  section("The fault:", fault);
  section("The machine and the game's files:", machine);
  section("The last things done in the interface (seconds since the start, kind, what):", events);
  section("The last console commands (the game's scripts run many at a start):", commands);
  section("The last errors and warnings:", bad);
  section("The times without a frame (5 s or more: the freeze watch):", stalls);
  section("Where the standing thread was (all threads' frames are in the log):", frozen);
  section("The last long frames:", frames);
  return out;
}

// A crashed run's log and its dump into the zip as <part>.txt and <part>.dmp, the dump masked; the README's lines
// (`profiles`: the profiles' names, masked in both)
void AddCrashedRun(ZipWriter& zip, const std::filesystem::path& log, const std::filesystem::path& dumpFile,
                   const std::string& logPart, const std::string& dumpPart, const std::string& which, std::string* inside,
                   bool withLog, std::string* glance, const std::vector<std::string>& profiles, size_t* profileWords, const std::filesystem::path& keyFile) {
  std::string text;
  if (withLog && ReadWhole(log, &text)) {
    text = MaskProfileWords(ShortenUserFolder(text), profiles, profileWords);
    *glance += Glance(text, logPart);
    zip.Add(logPart, text);
    *inside += "- " + logPart + ": the log of " + which + " (" + Name(log) + ")\n";
  }
  std::string dump;
  if (!ReadWhole(dumpFile, &dump)) return;
  const size_t keys = MaskSaveKey(dump, keyFile);  // (first: its bytes whole)
  // (the environment's values first: a value holding the user's folder must still match whole)
  const size_t environment = MaskEnvironment(dump);
  const size_t masked = MaskUserNameInPaths(dump);
  const size_t names = MaskProfileNamesInDump(dump, profiles);
  zip.Add(dumpPart, dump);
  *inside += "- " + dumpPart + ": the crash dump of " + which + " (the threads' stacks" +
             " whole and their registers, a little code round each thread's place, the modules, the fault;\n"
             "  no heap. The engine's dumps before its gate 170 held more: the memory the stacks point at).\n"
             "  Masked with '_', every string keeping its length so the dump stays readable: the values of the\n"
             "  program's environment variables wherever a piece of that block was caught, the user's and the PC's\n"
             "  names (" + std::to_string(environment) + " place(s)), the user's name in paths (" + std::to_string(masked) +
             " place(s)), the profiles'\n  names (" + std::to_string(names) + " place(s)), this install's key for saved games (" + std::to_string(keys) +
             " place(s)). Reading it needs the moho64ui.pdb of the commit in that log's head.\n";
  Logf(LogLevel::Info, "moho64ui: the report: a crash dump put in (%s), masked in %zu + %zu + %zu + %zu place(s)", which.c_str(), environment, masked, names, keys);
}

// The freeze dump beside a log (user/freeze_dump.h: written by a second run of the program when the main loop had
// stood for ten seconds), "" when there is none: named as the crash's with ".freeze.dmp" for ".dmp".
std::filesystem::path FreezeDumpOf(const std::filesystem::path& log) {
  std::error_code ec;
  std::string stem = TextOf(log);
  const std::string whole = stem + ".freeze.dmp";
  if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".log") == 0) stem.resize(stem.size() - 4);
  for (const std::string& candidate : {whole, stem + ".freeze.dmp"})
    if (std::filesystem::is_regular_file(PathOf(candidate), ec)) return PathOf(candidate);
  return {};
}

// A freeze's dump into the zip as <part>, masked as a crash's; the README's lines
void AddFreezeDump(ZipWriter& zip, const std::filesystem::path& dumpFile, const std::string& part, const std::string& which, std::string* inside,
                   const std::vector<std::string>& profiles, const std::filesystem::path& keyFile) {
  std::string dump;
  if (dumpFile.empty() || !ReadWhole(dumpFile, &dump)) return;
  const size_t keys = MaskSaveKey(dump, keyFile);
  const size_t environment = MaskEnvironment(dump);
  const size_t masked = MaskUserNameInPaths(dump);
  const size_t names = MaskProfileNamesInDump(dump, profiles);
  zip.Add(part, dump);
  *inside += "- " + part + ": the dump of " + which + " as it STOOD WITHOUT A FRAME (written from outside by a second run of\n"
             "  the program after ten seconds without one; the file is of " + FileTime(dumpFile) + "): every thread's stack and\n"
             "  registers, as a crash dump, masked the same way (" + std::to_string(environment) + " + " + std::to_string(masked) +
             " + " + std::to_string(names) + " + " + std::to_string(keys) + " place(s)). That run's log names each thread's\n  frames under 'freeze: dump written' (places in the image, a crash's kind).\n";
  Logf(LogLevel::Info, "moho64ui: the report: a freeze dump put in (%s), masked in %zu + %zu + %zu + %zu place(s)", which.c_str(), environment, masked, names, keys);
}

// The screenshot of the report by hand (Chris, 2026-11-27, the ideas' number 3: "Report a Problem" also saves a
// picture of that moment). The question's script (/moho64ui/lua/report.lua) asks for it BEFORE its box comes up:
// the window's next shown frame, read back by the renderer (UserState::Config::captureWindow), kept here as it came
// and made a PNG only when the report is written (the packing takes a moment; the asking must not). It goes into the
// zip as screenshot.jpg (a JPEG of quality 90: a game's picture packed without loss is too large to pass on): whole
// when that is at most 6 MB (MOHO64UI_REPORT_PICTURE_MAX, bytes, for tests), else halved while it is larger and at
// least 1280 wide after. It shows the game's window only, never the Desktop or another program.
struct ReportPicture {
  enum State { None, Waiting, Taken } state = None;
  std::vector<uint8_t> rgba;
  int w = 0, h = 0;
};
ReportPicture g_picture;

// RGB rows (3 bytes a pixel) as a JPEG, written here (the tree holds no JPEG writer, and a picture of a game packed
// without loss is 4 MB at 1920x1080 and four times that at 3840x2160: measured 2026-11-27): the baseline kind, 8 bits,
// no colour subsampling (the interface's coloured text stays sharp), the standard's example tables (ITU T.81 annex K)
// with the quantisation scaled to `quality` (1..100) the usual way.
std::string JpegOf(const std::vector<uint8_t>& rgb, int w, int h, int quality) {
  static const uint8_t zigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                     41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                     30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
  static const uint8_t baseQ[2][64] = {
      {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,  14, 13, 16, 24, 40,  57,  69,  56,
       14, 17, 22, 29, 51,  87,  80,  62,  18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
       49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99},
      {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
       99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99}};
  static const uint8_t dcBits[2][16] = {{0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0}, {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}};
  static const uint8_t dcVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  static const uint8_t acBits[2][16] = {{0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d}, {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}};
  static const uint8_t acVals[2][162] = {
      {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
       0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18,
       0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
       0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
       0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
       0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
       0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5,
       0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa},
      {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08,
       0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25,
       0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47,
       0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
       0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
       0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
       0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4,
       0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa}};
  if (w <= 0 || h <= 0 || w > 65535 || h > 65535 || rgb.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 3) return "";
  quality = std::clamp(quality, 1, 100);
  const int scale = quality < 50 ? 5000 / quality : 200 - 2 * quality;
  uint8_t qt[2][64];
  for (int t = 0; t < 2; ++t)
    for (int i = 0; i < 64; ++i) qt[t][i] = static_cast<uint8_t>(std::clamp((baseQ[t][i] * scale + 50) / 100, 1, 255));
  struct Huffman {
    uint16_t code[256] = {};
    uint8_t size[256] = {};
    Huffman(const uint8_t* bits, const uint8_t* vals) {
      int next = 0, k = 0;
      for (int len = 1; len <= 16; ++len) {
        for (int i = 0; i < bits[len - 1]; ++i, ++k) code[vals[k]] = static_cast<uint16_t>(next++), size[vals[k]] = static_cast<uint8_t>(len);
        next <<= 1;
      }
    }
  };
  const Huffman dc[2] = {Huffman(dcBits[0], dcVals), Huffman(dcBits[1], dcVals)};
  const Huffman ac[2] = {Huffman(acBits[0], acVals[0]), Huffman(acBits[1], acVals[1])};

  std::string out;
  out.reserve(static_cast<size_t>(w) * static_cast<size_t>(h) / 2 + 1024);
  auto put8 = [&](int v) { out.push_back(static_cast<char>(v)); };
  auto put16 = [&](int v) { put8(v >> 8), put8(v & 0xff); };
  put16(0xffd8);
  put16(0xffe0), put16(16), out.append("JFIF\0", 5), put16(0x0101), put8(0), put16(1), put16(1), put16(0);
  for (int t = 0; t < 2; ++t) {
    put16(0xffdb), put16(67), put8(t);
    for (int i = 0; i < 64; ++i) put8(qt[t][zigzag[i]]);
  }
  put16(0xffc0), put16(17), put8(8), put16(h), put16(w), put8(3);
  for (int c = 0; c < 3; ++c) put8(c + 1), put8(0x11), put8(c ? 1 : 0);
  for (int t = 0; t < 2; ++t) {
    put16(0xffc4), put16(19 + 12), put8(t);
    out.append(reinterpret_cast<const char*>(dcBits[t]), 16), out.append(reinterpret_cast<const char*>(dcVals), 12);
    put16(0xffc4), put16(19 + 162), put8(0x10 | t);
    out.append(reinterpret_cast<const char*>(acBits[t]), 16), out.append(reinterpret_cast<const char*>(acVals[t]), 162);
  }
  put16(0xffda), put16(12), put8(3);
  for (int c = 0; c < 3; ++c) put8(c + 1), put8(c ? 0x11 : 0x00);
  put8(0), put8(63), put8(0);

  uint32_t held = 0;
  int heldBits = 0;
  auto bits = [&](uint32_t value, int count) {
    held = (held << count) | (value & ((1u << count) - 1)), heldBits += count;
    while (heldBits >= 8) {
      const uint8_t byte = static_cast<uint8_t>(held >> (heldBits - 8));
      out.push_back(static_cast<char>(byte));
      if (byte == 0xff) out.push_back('\0');
      heldBits -= 8;
    }
  };
  auto category = [](int v) {
    int n = 0;
    for (int a = v < 0 ? -v : v; a; a >>= 1) ++n;
    return n;
  };
  float cosine[8][8];
  for (int u = 0; u < 8; ++u)
    for (int x = 0; x < 8; ++x) cosine[u][x] = 0.5f * (u ? 1.0f : 0.70710678f) * std::cos((2 * x + 1) * u * 3.14159265358979f / 16.0f);
  int before[3] = {0, 0, 0};
  float plane[3][64], rows[64];
  int q[64];
  for (int by = 0; by < h; by += 8)
    for (int bx = 0; bx < w; bx += 8) {
      // (a block over the edge repeats the edge's pixels)
      for (int y = 0; y < 8; ++y) {
        const uint8_t* line = rgb.data() + static_cast<size_t>(std::min(by + y, h - 1)) * static_cast<size_t>(w) * 3;
        for (int x = 0; x < 8; ++x) {
          const uint8_t* px = line + static_cast<size_t>(std::min(bx + x, w - 1)) * 3;
          const float r = px[0], g = px[1], b = px[2];
          plane[0][y * 8 + x] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
          plane[1][y * 8 + x] = -0.168736f * r - 0.331264f * g + 0.5f * b;
          plane[2][y * 8 + x] = 0.5f * r - 0.418688f * g - 0.081312f * b;
        }
      }
      for (int c = 0; c < 3; ++c) {
        const int t = c ? 1 : 0;
        const float* f = plane[c];
        for (int y = 0; y < 8; ++y)
          for (int u = 0; u < 8; ++u) {
            float sum = 0;
            for (int x = 0; x < 8; ++x) sum += f[y * 8 + x] * cosine[u][x];
            rows[y * 8 + u] = sum;
          }
        float freq[64];
        for (int u = 0; u < 8; ++u)
          for (int v = 0; v < 8; ++v) {
            float sum = 0;
            for (int y = 0; y < 8; ++y) sum += rows[y * 8 + u] * cosine[v][y];
            freq[v * 8 + u] = sum;
          }
        for (int i = 0; i < 64; ++i) q[i] = static_cast<int>(std::lround(freq[zigzag[i]] / static_cast<float>(qt[t][zigzag[i]])));
        const int diff = q[0] - before[c];
        before[c] = q[0];
        int n = category(diff);
        bits(dc[t].code[n], dc[t].size[n]);
        if (n) bits(static_cast<uint32_t>(diff < 0 ? diff + (1 << n) - 1 : diff), n);
        int run = 0;
        for (int i = 1; i < 64; ++i) {
          if (!q[i]) {
            ++run;
            continue;
          }
          for (; run > 15; run -= 16) bits(ac[t].code[0xf0], ac[t].size[0xf0]);
          n = category(q[i]);
          bits(ac[t].code[(run << 4) | n], ac[t].size[(run << 4) | n]);
          bits(static_cast<uint32_t>(q[i] < 0 ? q[i] + (1 << n) - 1 : q[i]), n);
          run = 0;
        }
        if (run) bits(ac[t].code[0], ac[t].size[0]);
      }
    }
  bits(0x7f, 7);  // (the last byte filled with ones)
  put16(0xffd9);
  return out;
}

// The picture taken for the report into the zip as screenshot.jpg (nothing when none was taken), and forgotten.
bool AddReportPicture(ZipWriter& zip, std::string* inside) {
  if (g_picture.state != ReportPicture::Taken) return g_picture = ReportPicture(), false;
  int w = g_picture.w, h = g_picture.h;
  const int fullW = w, fullH = h;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  for (size_t i = 0, n = static_cast<size_t>(w) * static_cast<size_t>(h); i < n; ++i)
    rgb[i * 3] = g_picture.rgba[i * 4], rgb[i * 3 + 1] = g_picture.rgba[i * 4 + 1], rgb[i * 3 + 2] = g_picture.rgba[i * 4 + 2];
  g_picture = ReportPicture();
  const char* asked = std::getenv("MOHO64UI_REPORT_PICTURE_MAX");
  const size_t most = asked && *asked ? static_cast<size_t>(std::strtoull(asked, nullptr, 10)) : size_t(6) * 1000 * 1000;
  const auto t0 = std::chrono::steady_clock::now();
  std::string jpeg = JpegOf(rgb, w, h, 90);
  while (!jpeg.empty() && jpeg.size() > most && w / 2 >= 1280) {
    // (halved: each pixel the mean of four)
    const int hw = w / 2, hh = h / 2;
    std::vector<uint8_t> half(static_cast<size_t>(hw) * static_cast<size_t>(hh) * 3);
    for (int y = 0; y < hh; ++y)
      for (int x = 0; x < hw; ++x)
        for (int c = 0; c < 3; ++c) {
          const uint8_t* p = rgb.data() + (static_cast<size_t>(y) * 2 * static_cast<size_t>(w) + static_cast<size_t>(x) * 2) * 3 + c;
          half[(static_cast<size_t>(y) * static_cast<size_t>(hw) + static_cast<size_t>(x)) * 3 + c] =
              static_cast<uint8_t>((p[0] + p[3] + p[static_cast<size_t>(w) * 3] + p[static_cast<size_t>(w) * 3 + 3] + 2) / 4);
        }
    rgb.swap(half), w = hw, h = hh;
    jpeg = JpegOf(rgb, w, h, 90);
  }
  if (jpeg.empty()) {
    Logf(LogLevel::Warning, "moho64ui: the report: the window's picture could not be packed; the report goes without it");
    return false;
  }
  zip.Add("screenshot.jpg", jpeg);
  const std::string size = std::to_string(w) + "x" + std::to_string(h);
  *inside += "- screenshot.jpg: the game's window as it was when the report was asked for, before the question came up\n  (" + size +
             (w != fullW ? ", made smaller from " + std::to_string(fullW) + "x" + std::to_string(fullH) + " to keep the report small" : std::string()) +
             "; the game's own picture only, nothing else of the screen)\n";
  Logf(LogLevel::Info, "moho64ui: the report: the window's picture put in (%s%s, %zu bytes, packed in %.0f ms)", size.c_str(),
       w != fullW ? (" of " + std::to_string(fullW) + "x" + std::to_string(fullH)).c_str() : "", jpeg.size(),
       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  return true;
}

std::string Stamp(const char* form) {
  std::time_t now = std::time(nullptr);
  std::tm t = {};
#ifdef _WIN32
  localtime_s(&t, &now);
#else
  localtime_r(&now, &t);
#endif
  char text[64];
  std::strftime(text, sizeof(text), form, &t);
  return text;
}

// The crash dump of the newest earlier run that crashed, "" when none is kept: by the log's kind (DefaultLogName), as
// WriteReport finds what it puts in.
std::filesystem::path NewestCrashDump(const std::filesystem::path& now) {
  if (!DefaultLogName(now)) return DumpOf(now);
  const std::filesystem::path crashed = LastCrashedBefore(now);
  return crashed.empty() ? std::filesystem::path() : DumpOf(crashed);
}

// The player's Desktop (the automatic crash report's place: Chris, 2026-11-18, "Yes, on the Desktop"; his plan of
// 2026-11-15: "if a crash occurs it post the details on desktop and the user can send it over"). MOHO64UI_REPORT_FOLDER
// names another folder (the tests': never the lab's own Desktop). Windows: the shell's own answer (the Desktop may
// lie in OneDrive); elsewhere the desktop's own list of folders, else $HOME/Desktop when there is one. "" when none is found.
std::filesystem::path DesktopFolder() {
  if (const char* named = std::getenv("MOHO64UI_REPORT_FOLDER"); named && *named) return PathOf(named);
#ifdef _WIN32
  using Get = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPWSTR);
  std::filesystem::path found;
  if (HMODULE shell = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {  // (by name: this file includes no shell header)
    if (auto get = reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(shell, "SHGetFolderPathW")))) {
      wchar_t path[MAX_PATH] = {};
      if (get(nullptr, 0x0010 /* CSIDL_DESKTOPDIRECTORY */, nullptr, 0, path) == 0 && path[0]) found = path;
    }
    FreeLibrary(shell);
  }
  return found;
#else
  std::error_code ec;
  const char* home = std::getenv("HOME");
  if (!home || !*home) return {};
  // (the folder is named in the system's language, "Schreibtisch": the desktop's own list of folders says which,
  // freedesktop.org's user-dirs.dirs, a line XDG_DESKTOP_DIR="$HOME/Schreibtisch" or an absolute path in quotes, a
  // backslash before a quote, a dollar or a backslash; the home folder itself there means: no Desktop)
  const char* config = std::getenv("XDG_CONFIG_HOME");
  std::string list;
  if (ReadWhole((config && *config ? PathOf(config) : PathOf(home) / ".config") / "user-dirs.dirs", &list)) {
    std::istringstream lines(list);
    for (std::string line; std::getline(lines, line);) {
      const size_t at = line.find_first_not_of(" \t");
      static const std::string kKey = "XDG_DESKTOP_DIR=\"";
      if (at == std::string::npos || line.compare(at, kKey.size(), kKey) != 0) continue;
      std::string value;
      for (size_t i = at + kKey.size(); i < line.size() && line[i] != '"'; ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) ++i;
        value.push_back(line[i]);
      }
      std::filesystem::path named;
      if (value.rfind("$HOME", 0) == 0 && (value.size() == 5 || value[5] == '/')) named = PathOf(home + value.substr(5));
      else if (!value.empty() && value[0] == '/') named = PathOf(value);
      if (!named.empty() && std::filesystem::equivalent(named, PathOf(home), ec)) return {};
      if (!named.empty() && std::filesystem::is_directory(named, ec)) return named;
    }
  }
  const std::filesystem::path desktop = PathOf(home) / "Desktop";
  return std::filesystem::is_directory(desktop, ec) ? desktop : std::filesystem::path();
#endif
}

// The log of the run before this one, "" when none is kept: by the log's kind (DefaultLogName).
std::filesystem::path RunBefore(const std::filesystem::path& now) {
  if (DefaultLogName(now)) return LogBefore(now);
  std::error_code ec;
  const std::filesystem::path before = now.parent_path() / PathOf(Name(now.stem()) + "_prev" + Name(now.extension()));
  return std::filesystem::is_regular_file(before, ec) ? before : std::filesystem::path();
}

// A RUN THAT DID NOT CLOSE IN ORDER (a freeze the player ended, a forced close, the PC going off: no crash handler
// runs, no dump is written, and such ends are as common as faults). A run's log says at its head that it will end
// with the line "moho64ui: closed in order" (main.cpp: so a log of a build before 2026-11-18, which never wrote that
// line, is not taken for one), and the program writes that line as its last. A log with the first and without the
// second, and no crash's lines (a crash is the dump's matter), is of a run that did not close in order, unless the
// file is still held open by another running copy of the program.
bool MarksItsEnd(const std::string& log) { return log.find("ends this log with the line 'moho64ui: closed in order'") != std::string::npos; }
bool ClosedInOrder(const std::string& log) { return log.find("info: moho64ui: closed in order") != std::string::npos; }
// A run's freeze (the freeze watch's lines, user/events.h): true when the log ENDS inside a time without frames (a
// "no frame for" line with no "frames again" after it): since which second of the run, for at least how many
// seconds before the log ends, and what the main loop was in.
bool EndedFrozen(const std::string& log, double* since, double* atLeast, std::string* part) {
  bool open = false;
  auto partOf = [](const std::string& line) {
    const size_t at = line.find("(the main loop is in: ");
    const size_t end = line.rfind(')');
    return at == std::string::npos || end == std::string::npos || end < at + 22 ? std::string("?") : line.substr(at + 22, end - at - 22);
  };
  for (size_t at = 0; at < log.size();) {
    size_t end = log.find('\n', at);
    if (end == std::string::npos) end = log.size();
    std::string line = log.substr(at, end - at);
    at = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.rfind("info: moho64ui: no frame for ", 0) == 0) {
      open = true;
      *atLeast = std::atof(line.c_str() + 29);
      const size_t s = line.find("since second ");
      *since = s == std::string::npos ? 0 : std::atof(line.c_str() + s + 13);
      *part = partOf(line);
    } else if (open && line.rfind("info: moho64ui: still no frame after ", 0) == 0) {
      *atLeast = std::atof(line.c_str() + 37);
      *part = partOf(line);
    } else if (line.rfind("info: moho64ui: frames again", 0) == 0 || line.rfind("info: moho64ui: the main loop went on", 0) == 0) {
      open = false;
    }
  }
  return open;
}

bool HeldOpenElsewhere(const std::filesystem::path& file) {
#ifdef _WIN32
  // (asked for alone: refused with a sharing violation while any program has the file open; a log's writer has)
  const HANDLE h = CreateFileW(file.wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
  CloseHandle(h);
#elif defined(__linux__)
  // (the files the user's other programs hold open, as the system lists them: the links in /proc/<process>/fd, only read
  // and never followed, since one may lead to a network disk that does not answer; another user's are not readable and
  // hold no log of ours)
  std::error_code ec, each;
  const std::filesystem::path wanted = std::filesystem::canonical(file, ec);
  if (ec) return false;
  const std::string self = std::to_string(getpid());
  for (std::filesystem::directory_iterator p("/proc", ec), end; !ec && p != end; p.increment(ec)) {
    const std::string number = Name(p->path());
    if (number.find_first_not_of("0123456789") != std::string::npos || number == self) continue;
    each.clear();
    for (std::filesystem::directory_iterator f(p->path() / "fd", each), none; !each && f != none; f.increment(each)) {
      std::error_code gone;
      if (std::filesystem::read_symlink(f->path(), gone) == wanted) return true;
    }
  }
#else
  (void)file;
#endif
  return false;
}

// `byItself`: "" for a report asked for; else what it was written for by itself ("a crash", ...).
std::string WriteReportInto(lua_State* L, const std::string& note, const std::filesystem::path& into, const std::string& byItself, std::string* why);

}  // namespace

// The report's zip written; its file, or "" with `why` set.
std::string WriteReport(lua_State* L, const std::string& note, std::string* why) {
  return WriteReportInto(L, note, {}, "", why);
}

// THE AUTOMATIC REPORT (the first steps of Chris's debugger, 2026-11-15: "something that auto activates the
// second the app runs and is a background thing that can be disabled in settings but if a crash occurs it post the
// details on desktop and the user can send it over"; 2026-11-18: "Yes, on the Desktop"). Called once when the main
// menu is made (the menu's hook, which has read the option Crash Reports): when a kept earlier run crashed (its dump
// is there) and no report was written for that dump yet, the report is written by itself onto the Desktop (the
// "reports" folder when there is no Desktop), the menu's notice line says so, and the dump is remembered in
// reports/auto_reported.txt (its name, size and time), so it is done once for a crash, not at every start. A crash
// handler does none of this: zipping in a crashing program could fault again; the next start is whole.
// The same for the run before when it did not close in order (a freeze, a forced close, the PC off: MarksItsEnd): no
// dump exists then, the report holds that run's log, which the program now writes to its disk every second. When that
// log ends inside a time without frames (the freeze watch's lines, EndedFrozen), the report and the menu say "froze".
// Returns the zip's file; "" when nothing was to do or it failed (`why` says which).
std::string AutoCrashReport(lua_State* L, std::string* why) {
  static bool asked = false;
  static std::string written;
  if (asked) return *why = written.empty() ? "asked already in this run: nothing was to report" : "written already in this run: " + written, "";
  asked = true;
  const UserState::Config& cfg = UserState::From(L)->config();
  const std::string log = RunLogFile();
  if (log.empty() || cfg.prefsFile.empty()) return *why = "this run writes no log or keeps no preferences file", "";
  std::error_code ec;
  const std::filesystem::path folder = PathOf(cfg.prefsFile).parent_path() / "reports";
  const std::filesystem::path marks = folder / "auto_reported.txt";
  std::string known;
  ReadWhole(marks, &known);
  auto stamp = [&](const std::filesystem::path& file) {
    const auto size = std::filesystem::file_size(file, ec);
    const auto time = std::filesystem::last_write_time(file, ec).time_since_epoch().count();
    return Name(file) + " " + std::to_string(size) + " " + std::to_string(static_cast<long long>(time));
  };
  auto reported = [&](const std::string& identity) { return ("\n" + known).find("\n" + identity + "\n") != std::string::npos; };
  // (1) a crash: the newest kept run with a dump, not reported yet
  std::string identity, what, sentence;
  const std::filesystem::path dump = NewestCrashDump(PathOf(log));
  if (!dump.empty() && !reported(stamp(dump))) {
    identity = stamp(dump);
    what = "a crash";
    sentence = "The game stopped with a fault the last time it ran.";
  }
#ifndef _WIN32
  // (no dump is written there: the crash is known by its log, the newest kept one with a crash's lines, whatever else that
  // log says: a fault in the program's last moments comes after "closed in order", and a program whose memory the
  // system is still writing out holds its log open)
  std::filesystem::path crashed = DefaultLogName(PathOf(log)) ? LastCrashedBefore(PathOf(log)) : RunBefore(PathOf(log));
  if (!crashed.empty() && !RunCrashed(crashed)) crashed.clear();
  if (!crashed.empty() && !reported("crash " + stamp(crashed))) {
    identity = "crash " + stamp(crashed);
    what = "a crash";
    sentence = crashed == RunBefore(PathOf(log)) ? "The game stopped with a fault the last time it ran." : "The game stopped with a fault in an earlier run.";
  }
#endif
  // (2) else the run before this one, when it did not close in order (see MarksItsEnd)
  if (identity.empty()) {
    const std::filesystem::path before = RunBefore(PathOf(log));
    std::string text;
    if (!before.empty() && ReadWhole(before, &text) && MarksItsEnd(text) && !ClosedInOrder(text) && !HeldOpenElsewhere(before) &&
        !reported("not closed " + stamp(before))) {
      const bool faulted = text.find("error: crash: ") != std::string::npos;
      double since = 0, atLeast = 0;
      std::string part;
      if (!faulted && EndedFrozen(text, &since, &atLeast, &part)) {
        // (the freeze watch saw it stand: said as what it was)
        identity = "not closed " + stamp(before);
        what = "a freeze";
        // (it stood in shaders being compiled when it was ended, the watch's own word: said as that, the report all the same)
        const size_t lastStall = text.rfind("moho64ui: no frame for ");
        const bool compiling = lastStall != std::string::npos && text.find("; shaders are being compiled: ", lastStall) != std::string::npos;
        sentence = compiling ? "The game was closed while it was compiling shaders the last time it ran (a first start after an install or a new build can stand for minutes, once)."
                             : "The game froze the last time it ran and was closed.";
      } else if (!faulted) {
        identity = "not closed " + stamp(before);
        what = "a run that did not close in order";
        sentence = "The game did not close properly the last time it ran (a freeze, a forced close, or the PC going off).";
#ifdef _WIN32
      } else if (DumpOf(before).empty() && (DefaultLogName(PathOf(log)) || dump.empty())) {
        // (a fault whose dump could not be written: its log's crash lines are all there is, and worth a report)
        identity = "not closed " + stamp(before);
        what = "a crash whose dump could not be written";
        sentence = "The game stopped with a fault the last time it ran.";
#endif
      }
    }
  }
  if (identity.empty()) return *why = dump.empty() ? "no earlier run crashed or failed to close in order" : "a report was written for that crash already", "";
  const std::filesystem::path desktop = DesktopFolder();
  bool onDesktop = !desktop.empty() && std::filesystem::is_directory(desktop, ec);
  std::string failed;
  std::string file = WriteReportInto(L, "", onDesktop ? desktop : std::filesystem::path(), what, &failed);
  if (file.empty() && onDesktop) {  // (a Desktop that takes no files, a protected or a full one: into the reports folder)
    Logf(LogLevel::Info, "moho64ui: the report: not onto the Desktop (%s)", failed.c_str());
    onDesktop = false, failed.clear();
    file = WriteReportInto(L, "", std::filesystem::path(), what, &failed);
  }
  if (file.empty()) return *why = failed, "";
  std::filesystem::create_directories(folder, ec);
  if (std::ofstream out(marks, std::ios::binary | std::ios::app); out) out << identity << "\n";
  written = file;
  const std::string name = Name(PathOf(file));
  AddMenuNotice(onDesktop ? "%s A report for it is on your Desktop: %s. Nothing was sent anywhere; passing it on helps find the cause. (Options > Interface > Crash Reports turns this off.)"
                          : "%s A report for it is in the game's reports folder: %s. Nothing was sent anywhere; passing it on helps find the cause. (Options > Interface > Crash Reports turns this off.)",
                {sentence, name});
  Logf(LogLevel::Info, "moho64ui: the report: written by itself for %s (%s; %s)", what.c_str(), identity.c_str(), onDesktop ? "onto the Desktop" : "into the reports folder");
  return file;
}

namespace {

// `into`: the folder ("": "reports" beside the preferences); `byItself`: what the automatic report is for ("": by hand).
// The game's warnings and errors by kind (core/log.h LogTallyEntries, the host's GameSession::GameWarnings: the game
// running's, or the game played last's; the debugger's step D, 2026-11-28): warnings.txt for the zip, every kind, those
// of the game first, most frequent first, each with its first and last game tick; and a short block for the README:
// at most 40 of the game's kinds, the loading's (tick -1: before the first tick) only counted.
std::string TickText(int tick) {
  if (tick < 0) return "loading";
  char b[48];
  const int s = tick / 10;
  std::snprintf(b, sizeof b, "%d:%02d (tick %d)", s / 60, s % 60, tick);
  return b;
}
void WarningsParts(std::vector<LogTallyEntry> all, bool gameRuns, std::string* file, std::string* block) {
  std::vector<LogTallyEntry> game, loading;
  for (LogTallyEntry& e : all) (e.lastTick >= 0 ? game : loading).push_back(std::move(e));
  auto order = [](const LogTallyEntry& a, const LogTallyEntry& b) {
    return a.count != b.count ? a.count > b.count : a.firstTick != b.firstTick ? a.firstTick < b.firstTick : a.message < b.message;
  };
  std::sort(game.begin(), game.end(), order);
  std::sort(loading.begin(), loading.end(), order);
  auto lines = [](const std::vector<LogTallyEntry>& list) {
    int n = 0;
    for (const LogTallyEntry& e : list) n += e.count;
    return n;
  };
  const std::string whose = gameRuns ? "the game running" : "the game played last (as it stood when it ended), or this run's when none was played";
  std::string& f = *file;
  f = "FA Remastered: the warnings and errors by kind, of " + whose + ".\n"
      "Each kind is the message's first line (addresses and large numbers written '#'); its count; error when an error\n"
      "line is among them, else warning; the game tick it first and last came at (ten a second; 'loading' before the\n"
      "game's first tick). One kind a line: count, error or warning, first, last, the message (tab between).\n\n";
  f += "In the game: " + std::to_string(game.size()) + " kinds, " + std::to_string(lines(game)) + " lines\n";
  for (const LogTallyEntry& e : game)
    f += std::to_string(e.count) + "\t" + (e.error ? "error" : "warning") + "\tfirst " + TickText(e.firstTick) + "\tlast " +
         TickText(e.lastTick) + "\t" + e.message + "\n";
  f += "\nWhile loading (before the game's first tick), or outside a game: " + std::to_string(loading.size()) + " kinds, " +
       std::to_string(lines(loading)) + " lines\n";
  for (const LogTallyEntry& e : loading) f += std::to_string(e.count) + "\t" + (e.error ? "error" : "warning") + "\t" + e.message + "\n";
  std::string& b = *block;
  if (game.empty()) {
    b = "\nWarnings and errors in the game: none.\n";
  } else {
    b = "\nWarnings and errors in the game, most frequent first (" + std::to_string(game.size()) + " kinds, " +
        std::to_string(lines(game)) + " lines; warnings.txt has them all):\n";
    for (size_t i = 0; i < game.size() && i < 40; ++i) {
      const LogTallyEntry& e = game[i];
      b += "- " + std::to_string(e.count) + "x " + (e.error ? "error" : "warning") + ", first " + TickText(e.firstTick) + ", last " +
           TickText(e.lastTick) + ": " + e.message + "\n";
    }
    if (game.size() > 40) b += "- (" + std::to_string(game.size() - 40) + " kinds more in warnings.txt)\n";
  }
  b += std::to_string(loading.size()) + " kinds of notes while loading (blueprints and the like), listed in warnings.txt.\n";
}

std::string WriteReportInto(lua_State* L, const std::string& note, const std::filesystem::path& into, const std::string& byItself, std::string* why) {
  const UserState::Config& cfg = UserState::From(L)->config();
  const std::string log = RunLogFile();
  std::filesystem::path folder = into;
  if (!folder.empty()) {
  } else if (!cfg.prefsFile.empty()) folder = PathOf(cfg.prefsFile).parent_path() / "reports";
  else if (!log.empty()) folder = PathOf(log).parent_path().parent_path() / "reports";
  if (folder.empty()) return *why = "this run has no preferences file and no log, so no folder to write the report into", "";
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  std::filesystem::path file = folder / ("remaster_report_" + Stamp("%Y-%m-%d_%H-%M-%S") + ".zip");
  for (int n = 2; std::filesystem::exists(file, ec) && n < 100; ++n)
    file = folder / ("remaster_report_" + Stamp("%Y-%m-%d_%H-%M-%S") + "_" + std::to_string(n) + ".zip");

  // (the last events into the log first, then the log to its disk, so that the copy holds them)
  LogLastEvents("the report (remaster_report)", 400);
  Logf(LogLevel::Info, "moho64ui: the report: writing %s", ShortenUserFolder(TextOf(file)).c_str());
  LogFlush();

  ZipWriter zip;
  std::string inside;
  std::string glance, glanceNow;  // (the logs at a glance, for the README: the earlier runs' first, this run's last)
  std::string text;
  // (the preferences first: their profiles' names are masked in every part below; see MaskProfileWords)
  std::string prefs;
  const bool havePrefs = !cfg.prefsFile.empty() && ReadWhole(PathOf(cfg.prefsFile), &prefs);
  // (where the game keeps its key for saved games: app/game_session.cpp SaveKeyFile, in the player's folder, else the current one)
  const std::filesystem::path keyFile = PathOf(cfg.userDir.empty() ? "." : cfg.userDir) / "savegames.key";
  const std::vector<LuaToken> prefsTokens = havePrefs ? LuaTokens(prefs) : std::vector<LuaToken>();
  const std::vector<std::string> profiles = ProfileNames(prefsTokens);
  size_t profileWords = 0, profileStrings = 0;
  auto clean = [&](const std::string& t) { return MaskProfileWords(ShortenUserFolder(t), profiles, &profileWords); };
  const char* const freezeDumped = "moho64ui: freeze: dump written to ";  // (events.cpp's line)
  bool dumpedNow = false;
  if (!log.empty() && ReadWhole(PathOf(log), &text)) {
    dumpedNow = text.find(freezeDumped) != std::string::npos;
    text = clean(text);
    glanceNow = Glance(text, "log_now.txt", true);
    zip.Add("log_now.txt", text);
    inside += "- log_now.txt: this run's log so far (its head names the machine; the last 400 interface events are written\n"
              "  into it just before its end)\n";
  } else {
    inside += "- (no log of this run: it writes none)\n";
  }
  if (!log.empty() && DefaultLogName(PathOf(log))) {
    const std::filesystem::path before = LogBefore(PathOf(log));
    if (!before.empty() && ReadWhole(before, &text)) {
      text = clean(text);
      glance += Glance(text, "log_before.txt");
      zip.Add("log_before.txt", text);
      inside += "- log_before.txt: the log of the run before this one (" + Name(before) + ")\n";
    } else {
      inside += "- (no log of a run before this one in the same folder)\n";
    }
    // The newest crash among the kept logs (the run before, or an older one when the player started again in between;
    // the engine's crash window asks for remaster_report at the next start): its dump, and its log when that is not
    // the log before already in the zip.
    const std::filesystem::path crashed = LastCrashedBefore(PathOf(log));
    if (!crashed.empty()) {
      const bool isBefore = !before.empty() && Name(crashed) == Name(before);
      if (isBefore)
        AddCrashedRun(zip, crashed, DumpOf(crashed), "log_before.txt", "dump_before.dmp", "the run before this one, which CRASHED", &inside, false, &glance, profiles, &profileWords, keyFile);
      else
        AddCrashedRun(zip, crashed, DumpOf(crashed), "log_crash.txt", "dump_crash.dmp", "the last run that crashed", &inside, true, &glance, profiles, &profileWords, keyFile);
    }
    // A freeze's dump: the run before's (it stood and was ended), and this run's own (it stood and went on).
    if (!before.empty()) AddFreezeDump(zip, FreezeDumpOf(before), "dump_freeze_before.dmp", "the run before this one", &inside, profiles, keyFile);
    if (dumpedNow) AddFreezeDump(zip, FreezeDumpOf(PathOf(log)), "dump_freeze_now.dmp", "this run", &inside, profiles, keyFile);
  } else if (!log.empty()) {
    // A log named by a launcher: the run before is <name>_prev<.ext>, a crash's dump <log>.dmp beside this log.
    const std::filesystem::path now = PathOf(log);
    const std::filesystem::path before = now.parent_path() / PathOf(Name(now.stem()) + "_prev" + Name(now.extension()));
    bool beforeCrashed = false, dumpedBefore = false;
    if (ReadWhole(before, &text)) {
      beforeCrashed = text.find("error: crash: ") != std::string::npos;
      dumpedBefore = text.find(freezeDumped) != std::string::npos;
      text = clean(text);
      glance += Glance(text, "log_before.txt");
      zip.Add("log_before.txt", text);
      inside += "- log_before.txt: the log of the run before this one (" + Name(before) + ", kept by the launcher)\n";
    } else {
      inside += "- (no log of a run before this one: the launcher kept none as " + Name(before) + ")\n";
    }
    const std::filesystem::path dump = DumpOf(now);
    if (!dump.empty()) {
      const std::string when = FileTime(dump);
      if (beforeCrashed)
        AddCrashedRun(zip, before, dump, "log_before.txt", "dump_before.dmp",
                      "the run before this one, which CRASHED (the dump's file is of " + when + ")", &inside, false, &glance, profiles, &profileWords, keyFile);
      else
        AddCrashedRun(zip, before, dump, "log_crash.txt", "dump_crash.dmp",
                      "an earlier run that crashed (the dump's file is of " + when + "; that run's log is no longer kept)", &inside, false, &glance, profiles, &profileWords, keyFile);
    }
    // A freeze's dump lies beside this log under one name, written over at each freeze: this run's when this run's
    // log says it wrote one, else the run before's when that log says so (an older one is no run's in the zip: left).
    if (dumpedNow) AddFreezeDump(zip, FreezeDumpOf(now), "dump_freeze_now.dmp", "this run", &inside, profiles, keyFile);
    else if (dumpedBefore) AddFreezeDump(zip, FreezeDumpOf(now), "dump_freeze_before.dmp", "the run before this one", &inside, profiles, keyFile);
  }
  const std::string replay = cfg.currentReplay ? cfg.currentReplay() : std::string();
  if (!replay.empty() && ReadWhole(PathOf(replay), &text)) {
    zip.Add("LastGame.SCFAReplay", text);
    inside += "- LastGame.SCFAReplay: the game being played or last played, as far as it is written (the game's own\n"
              "  replay format, as written: it holds the names the game gave its players, the player's profile name\n"
              "  among them, as they were in the game; left as they are, so that it plays back the same game)\n";
    // (the replay proof beside it, as far as it is written: a game still running has it up to its last second; opened
    // again, the replay compares with it by itself and its timeline says whether it plays back the same game)
    if (ReadWhole(PathOf(replay + ".gfp"), &text) && !text.empty()) {
      zip.Add("LastGame.SCFAReplay.gfp", text);
      inside += "- LastGame.SCFAReplay.gfp: that game's fingerprint (the replay proof: a hash of the game every fifth of a\n"
                "  second, so that its replay can be proven to play back the same game; no names, nothing of the PC)\n";
    } else {
      inside += "- (no LastGame.SCFAReplay.gfp: that game wrote no replay proof, the option Replay Proof off)\n";
    }
  } else {
    inside += "- (no replay: no game played in this run yet, or a game that writes none)\n";
  }
  // (the game's warnings and errors by kind: warnings.txt, and a block in the README below)
  std::string warningsBlock;
  if (cfg.gameWarnings) {
    std::string warnings;
    WarningsParts(cfg.gameWarnings(), cfg.liveSim != nullptr, &warnings, &warningsBlock);
    zip.Add("warnings.txt", clean(warnings));
    inside += "- warnings.txt: the warnings and errors of the game by kind, with the game tick each first and last came at\n";
    warningsBlock = clean(warningsBlock);
  }
  if (havePrefs) {
    zip.Add("game.prefs", ShortenUserFolder(MaskProfileStrings(prefs, prefsTokens, profiles, &profileStrings)));
    inside += "- game.prefs: the preferences (the options, the key bindings, the profiles; the profiles' names left out,\n"
              "  each written \"<profile name>\")\n";
  }
  // (the screenshot of the report by hand; a report written by itself has none and takes none)
  if (byItself.empty()) AddReportPicture(zip, &inside);
  std::string readme = std::string("FA Remastered: a report (") +
                       (!byItself.empty() ? "written by itself at the start after " + byItself + ": the option Crash Reports, Options > Interface"
                                          : into.empty() ? std::string("the console's remaster_report")
                                                         : std::string("made by hand: Report a Problem, in the game's menu, on the main menu or by its key")) +
                       "), written " + Stamp("%Y-%m-%d %H:%M:%S") + ".\nOur build: commit " + std::string(kBuildCommit) + ".\n";
  readme += !note.empty() ? "The player's note: " + clean(note) + "\n"
            : !byItself.empty() ? std::string("The player's note: none (the console's remaster_report <a note> writes a report with one).\n")
                          : std::string("The player's note: none (remaster_report <a note> adds one).\n");
  readme += glance + glanceNow;
  readme += warningsBlock;
  readme += "\nInside:\n" + inside +
            "\n== Left out ==\n"
            "In the text files the user's own folder is written <user folder>, and the profiles' names <profile name>" +
            (profiles.empty() ? std::string(" (the preferences\nname no profile)")
                              : " (in game.prefs\nevery string that is one, " + std::to_string(profileStrings) + " place(s); in the logs, warnings.txt and this file every whole\n"
                                "word that is one, of 3 letters or more, " + std::to_string(profileWords) + " place(s))") +
            "; in the dumps both are masked with '_'.\n"
#ifdef __linux__
            "In the other folders that carry the user's name (/media/<name>, a Wine folder's users/<name>) the name is written <user name>.\n"
#endif
            "The replay keeps the players' names (above). Nothing else is changed.\n"
            "Nothing was sent anywhere: this file stays on this PC until you pass it on yourself.\n";
  zip.Add("README.txt", readme);

  std::ofstream out(file, std::ios::binary);
  const std::string bytes = zip.Finish();
  if (!out || !out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
    *why = "cannot write " + ShortenUserFolder(TextOf(file));
    Logf(LogLevel::Warning, "moho64ui: the report: %s", why->c_str());
    return "";
  }
  out.close();
  if (!out) {  // (a full disk shows only when what is still in memory goes out; no half report stays behind, to be sent later)
    std::error_code gone;
    std::filesystem::remove(file, gone);
    *why = "cannot write " + ShortenUserFolder(TextOf(file)) + " whole (is the disk full?)";
    Logf(LogLevel::Warning, "moho64ui: the report: %s", why->c_str());
    return "";
  }
  Logf(LogLevel::Info, "moho64ui: the report: written, %zu bytes: %s", bytes.size(), ShortenUserFolder(TextOf(file)).c_str());
  NoteEvent("report", !byItself.empty() ? "a report written by itself (" + byItself + " the time before)" : std::string("a report written"));
  return TextOf(file);
}

// moho64ui_Report([note [, onDesktop]]) -> the zip's file | nil, why. With `onDesktop` true the zip goes onto the
// Desktop as the automatic reports do (the report by hand: /moho64ui/lua/report.lua, Chris 2026-11-20), into the
// reports folder where there is no Desktop; else into the reports folder (the console's remaster_report).
// (at most so many of a kind in one run: no script fills the player's Desktop)
constexpr int kFilesARun = 50;
int l_Report(lua_State* L) {
  static int written = 0;
  const char* note = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
  std::string why;
  std::string file;
  if (written >= kFilesARun) {
    why = "too many reports in one run of the game";
  } else if (lua_toboolean(L, 2)) {
    std::filesystem::path desktop = DesktopFolder();
    file = WriteReportInto(L, note ? note : "", desktop, "", &why);
  } else {
    file = WriteReport(L, note ? note : "", &why);
  }
  if (file.empty()) {
    lua_pushnil(L);
    lua_pushstring(L, why.c_str());
    return 2;
  }
  ++written;
  lua_pushstring(L, file.c_str());
  return 1;
}

// moho64ui_ReportPicture(what) (the screenshot of the report by hand, above): "take" asks for the window's next shown
// frame and says whether one will come (false where the program draws into no window); "state" says "none", "waiting"
// or "taken"; "drop" forgets it (the question was called off).
int l_ReportPicture(lua_State* L) {
  const std::string what = lua_isstring(L, 1) ? lua_tostring(L, 1) : "state";
  if (what == "take") {
    g_picture = ReportPicture();
    const UserState::Config& cfg = UserState::From(L)->config();
    const bool coming = cfg.captureWindow && cfg.captureWindow([](const std::vector<uint8_t>& rgba, int w, int h) {
      if (g_picture.state != ReportPicture::Waiting) return;  // (called off meanwhile)
      if (rgba.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4 || w <= 0 || h <= 0) {
        g_picture = ReportPicture();
        Logf(LogLevel::Info, "moho64ui: the report: the window's picture was not read back; the report goes without one");
        return;
      }
      g_picture.rgba = rgba, g_picture.w = w, g_picture.h = h, g_picture.state = ReportPicture::Taken;
      Logf(LogLevel::Info, "moho64ui: the report: the window's picture taken (%dx%d)", w, h);
    });
    // (the state after the asking: the hook may not answer before it returns, but would it, its answer stands)
    if (coming && g_picture.state == ReportPicture::None) g_picture.state = ReportPicture::Waiting;
    lua_pushboolean(L, coming);
    return 1;
  }
  if (what == "drop") {
    g_picture = ReportPicture();
    return 0;
  }
  lua_pushstring(L, g_picture.state == ReportPicture::Taken ? "taken" : g_picture.state == ReportPicture::Waiting ? "waiting" : "none");
  return 1;
}

// moho64ui_SettingsFile(what, ...): a player's settings as a file on the Desktop (Chris, 2026-11-27, the ideas' number
// 9: "settings exported to and imported from a file"; the script is /moho64ui/lua/settingsfile.lua, which makes and
// reads the text). Only files named FA_Remastered_settings*.txt in the Desktop folder (in tests:
// MOHO64UI_REPORT_FOLDER) are written, listed and read: a script cannot name another place.
//   "write", text -> the file written (FA_Remastered_settings_<date>_<time>.txt) | nil, why
//   "list"        -> { { name = "FA_Remastered_settings_....txt", when = "2026-11-27 17:50" }, ... } newest first, 12 at most
//                    (and, where the system names no Desktop, the folder used instead)
//   "read", name  -> the file's text (256 KB at most) | nil, why
int l_SettingsFile(lua_State* L) {
  const std::string what = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
  auto fail = [L](const std::string& why) {
    lua_pushnil(L);
    lua_pushstring(L, why.c_str());
    return 2;
  };
  std::filesystem::path folder = DesktopFolder();
#ifndef _WIN32
  if (const char* home = std::getenv("HOME"); folder.empty() && home && *home) folder = PathOf(home);  // (a desktop without such a folder)
#endif
  if (folder.empty()) return fail("this PC names no Desktop folder");
  static const std::string head = "FA_Remastered_settings", tail = ".txt";
  auto ours = [](const std::string& name) {
    return name.size() > head.size() + tail.size() && name.compare(0, head.size(), head) == 0 &&
           name.compare(name.size() - tail.size(), tail.size(), tail) == 0 && name.find_first_of("/\\:") == std::string::npos &&
           name.find("..") == std::string::npos && PlainFileName(name);
  };
  std::error_code ec;
  if (what == "write") {
    if (!lua_isstring(L, 2)) return fail("no text to write");
    static int written = 0;
    if (written >= kFilesARun) return fail("too many settings files in one run of the game");
    const std::string text(lua_tostring(L, 2), lua_strlen(L, 2));
    std::filesystem::create_directories(folder, ec);
    std::filesystem::path file = folder / (head + "_" + Stamp("%Y-%m-%d_%H-%M-%S") + tail);
    for (int n = 2; std::filesystem::exists(file, ec) && n < 100; ++n)
      file = folder / (head + "_" + Stamp("%Y-%m-%d_%H-%M-%S") + "_" + std::to_string(n) + tail);
    std::ofstream out(file, std::ios::binary);
    if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size()))) return fail("cannot write " + ShortenUserFolder(TextOf(file)));
    out.close();
    if (!out) {
      std::filesystem::remove(file, ec);
      return fail("cannot write " + ShortenUserFolder(TextOf(file)) + " whole (is the disk full?)");
    }
    ++written;
    Logf(LogLevel::Info, "moho64ui: the settings file: written, %zu bytes: %s", text.size(), ShortenUserFolder(TextOf(file)).c_str());
    lua_pushstring(L, TextOf(file).c_str());
    return 1;
  }
  if (what == "list") {
    struct Found {
      std::string name, when;
      std::filesystem::file_time_type time;
    };
    std::vector<Found> found;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code each;
      if (!it->is_regular_file(each)) continue;
      const std::string name = NameOrNone(it->path());  // (the player's own Desktop: any name may lie there)
      if (ours(name)) found.push_back({name, FileTime(it->path()), it->last_write_time(each)});
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.time != b.time ? a.time > b.time : a.name > b.name; });
    if (found.size() > 12) found.resize(12);
    lua_newtable(L);
    int i = 0;
    for (const Found& f : found) {
      lua_newtable(L);
      lua_pushstring(L, "name");
      lua_pushstring(L, f.name.c_str());
      lua_rawset(L, -3);
      lua_pushstring(L, "when");
      lua_pushstring(L, f.when.c_str());
      lua_rawset(L, -3);
      lua_rawseti(L, -2, ++i);
    }
    if (DesktopFolder().empty()) return lua_pushstring(L, TextOf(folder).c_str()), 2;
    return 1;
  }
  if (what == "read") {
    const std::string name = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    if (!ours(name)) return fail("not a settings file's name");
    const std::filesystem::path file = folder / PathOf(name);
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return fail("there is no such file on the Desktop");
    if (size > 256 * 1024) return fail("the file is too large to be a settings file");
    std::string text;
    if (!ReadWhole(file, &text)) return fail("the file cannot be read");
    lua_pushlstring(L, text.data(), text.size());
    return 1;
  }
  return fail("moho64ui_SettingsFile: 'write', 'list' or 'read'");
}

// OPEN A REPORT (the debugger's step C, second half; Chris, 2026-11-28): a report's zip of the Desktop opened again,
// its game played back to where the player asked. What a report holds is read from its own parts: the README's line
// "The player's note: <note> [asked at game time m:ss]" (report.lua's Write puts the time there) and whether it holds
// LastGame.SCFAReplay. The zip is read by the engine's own reader of the game's archives (core/zip.h ZipArchive: our
// ZipWriter's zips are plain stored / deflated entries).
struct ReportFacts {
  std::string note;   // the player's note as typed ("" for none), the time of the asking taken off
  double asked = -1;  // the game's time of the asking in seconds (-1: none, a report made outside a game)
  bool replay = false;
};

// The README's note line read: `line` is what follows "The player's note: ".
void ReadNoteLine(std::string line, ReportFacts* facts) {
  while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
  // (the time of the asking at the line's end: "[asked at game time 12:05]")
  static const std::string mark = "[asked at game time ";
  const size_t at = line.rfind(mark);
  if (at != std::string::npos && !line.empty() && line.back() == ']') {
    const std::string time = line.substr(at + mark.size(), line.size() - 1 - at - mark.size());
    const size_t colon = time.find(':');
    bool digits = colon != std::string::npos && colon > 0 && time.size() - colon - 1 == 2;
    for (size_t i = 0; digits && i < time.size(); ++i)
      if (i != colon && !std::isdigit(static_cast<unsigned char>(time[i]))) digits = false;
    if (digits) {
      facts->asked = std::atof(time.substr(0, colon).c_str()) * 60.0 + std::atof(time.substr(colon + 1).c_str());
      line.erase(at);
      while (!line.empty() && line.back() == ' ') line.pop_back();
    }
  }
  // (a report without a note says "none (...)": WriteReportInto)
  if (line.rfind("none (the console's remaster_report ", 0) == 0 || line.rfind("none (remaster_report ", 0) == 0) line.clear();
  facts->note = line;
}

bool ReadReportFacts(const ZipArchive& zip, ReportFacts* facts) {
  bool readme = false;
  for (const ZipArchive::Entry& e : zip.Entries()) {
    if (e.name == "LastGame.SCFAReplay" && e.size > 0) facts->replay = true;
    if (e.name != "README.txt" || e.size > 1024 * 1024) continue;
    const std::optional<std::string> text = zip.Read(e);
    if (!text) continue;
    readme = true;
    static const std::string head = "The player's note: ";
    size_t at = text->find("\n" + head);
    if (at != std::string::npos) {
      at += 1 + head.size();
      const size_t end = text->find('\n', at);
      ReadNoteLine(text->substr(at, end == std::string::npos ? std::string::npos : end - at), facts);
    }
  }
  return readme;
}

// The report opened last ("open"), for the replay's interface to find once ("opened"): which file was extracted, the
// report's name and the game's time of the asking.
struct OpenedReport {
  bool set = false;
  std::string file, name;
  double asked = -1;
};
OpenedReport g_opened;

bool SameFile(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (SameSlash(static_cast<unsigned char>(a[i]), static_cast<unsigned char>(b[i]))) continue;
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}

// moho64ui_ReportFile(what, ...): the reports on the Desktop (in tests: MOHO64UI_REPORT_FOLDER), as l_SettingsFile has
// its files: only zips named remaster_report_*.zip in that folder are listed and read; a script cannot name another.
//   "list"         -> { { name, when = "2026-11-28 15:04", note = <the note or "">, asked = <seconds> | nil,
//                     replay = <it holds LastGame.SCFAReplay> }, ... } newest first, 12 at most (and, where the system names no
//                     Desktop, the folder used instead)
//   "open", name   -> the report's game extracted to <the preferences' folder>/reports/opened/<the zip's name without
//                     .zip>.SCFAReplay (an older copy of that name written over), its file | nil, why. Kept as the
//                     report opened last, for "opened".
//   "opened"       -> in the replay of the report opened last, once: { name, file, asked = <seconds> | nil }; nil
//                     otherwise (and the note forgotten: a replay that is not that one, or asked a second time, as
//                     the timeline's jump back makes the interface anew)
int l_ReportFile(lua_State* L) {
  const std::string what = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
  auto fail = [L](const std::string& why) {
    lua_pushnil(L);
    lua_pushstring(L, why.c_str());
    return 2;
  };
  if (what == "opened") {
    if (!g_opened.set) return 0;
    ReplayTimelineSource* timeline = UserState::From(L)->config().timeline;
    if (!timeline) return 0;  // (not a replay's interface: the note waits for one)
    const OpenedReport opened = g_opened;
    g_opened = OpenedReport();
    if (!SameFile(timeline->BookmarksFile(), ReplayBookmarksFile(opened.file))) return 0;
    lua_newtable(L);
    lua_pushstring(L, "name");
    lua_pushstring(L, opened.name.c_str());
    lua_rawset(L, -3);
    lua_pushstring(L, "file");
    lua_pushstring(L, opened.file.c_str());
    lua_rawset(L, -3);
    if (opened.asked >= 0) {
      lua_pushstring(L, "asked");
      lua_pushnumber(L, opened.asked);
      lua_rawset(L, -3);
    }
    return 1;
  }
  std::filesystem::path folder = DesktopFolder();
  // (without a Desktop the reports lie in the game's own folder of them: l_Report)
  if (const std::string& prefs = UserState::From(L)->config().prefsFile; folder.empty() && !prefs.empty()) folder = PathOf(prefs).parent_path() / "reports";
  if (folder.empty()) return fail("this PC names no Desktop folder");
  static const std::string head = "remaster_report_", tail = ".zip";
  auto ours = [](const std::string& name) {
    return name.size() > head.size() + tail.size() && name.compare(0, head.size(), head) == 0 &&
           name.compare(name.size() - tail.size(), tail.size(), tail) == 0 && name.find_first_of("/\\:") == std::string::npos &&
           name.find("..") == std::string::npos && PlainFileName(name);
  };
  std::error_code ec;
  if (what == "list") {
    struct Found {
      std::string name, when;
      std::filesystem::file_time_type time;
      std::filesystem::path path;
    };
    std::vector<Found> found;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code each;
      if (!it->is_regular_file(each)) continue;
      const std::string name = NameOrNone(it->path());  // (the player's own Desktop: any name may lie there)
      if (ours(name)) found.push_back({name, FileTime(it->path()), it->last_write_time(each), it->path()});
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.time != b.time ? a.time > b.time : a.name > b.name; });
    if (found.size() > 12) found.resize(12);
    lua_newtable(L);
    int i = 0;
    for (const Found& f : found) {
      ReportFacts facts;
      const std::unique_ptr<ZipArchive> zip = ZipArchive::Open(TextOf(f.path));
      if (zip) ReadReportFacts(*zip, &facts);
      lua_newtable(L);
      lua_pushstring(L, "name");
      lua_pushstring(L, f.name.c_str());
      lua_rawset(L, -3);
      lua_pushstring(L, "when");
      lua_pushstring(L, f.when.c_str());
      lua_rawset(L, -3);
      lua_pushstring(L, "note");
      lua_pushstring(L, facts.note.c_str());
      lua_rawset(L, -3);
      if (facts.asked >= 0) {
        lua_pushstring(L, "asked");
        lua_pushnumber(L, facts.asked);
        lua_rawset(L, -3);
      }
      lua_pushstring(L, "replay");
      lua_pushboolean(L, facts.replay ? 1 : 0);
      lua_rawset(L, -3);
      if (!zip) {  // (a zip of that name the reader cannot open: listed, nothing to open in it)
        lua_pushstring(L, "unreadable");
        lua_pushboolean(L, 1);
        lua_rawset(L, -3);
      }
      lua_rawseti(L, -2, ++i);
    }
    if (DesktopFolder().empty()) return lua_pushstring(L, TextOf(folder).c_str()), 2;
    return 1;
  }
  if (what == "open") {
    const std::string name = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    if (!ours(name)) return fail("not a report's name");
    const std::filesystem::path file = folder / PathOf(name);
    if (!std::filesystem::is_regular_file(file, ec)) return fail("there is no such report on the Desktop");
    const std::unique_ptr<ZipArchive> zip = ZipArchive::Open(TextOf(file));
    if (!zip) return fail("the report cannot be read as a zip");
    ReportFacts facts;
    ReadReportFacts(*zip, &facts);
    const ZipArchive::Entry* game = nullptr;
    for (const ZipArchive::Entry& e : zip->Entries())
      if (e.name == "LastGame.SCFAReplay") game = &e;
    if (!game || game->size == 0) return fail("no game in it (the report was made outside a game)");
    const std::optional<std::string> bytes = zip->Read(*game);
    if (!bytes) return fail("its game's record cannot be read from the zip");
    if (bytes->rfind("Supreme Commander v1.50", 0) != 0) return fail("its game's record is not a replay of the game");
    const UserState::Config& cfg = UserState::From(L)->config();
    if (cfg.prefsFile.empty()) return fail("this run has no preferences file, so no folder to open the report into");
    const std::filesystem::path into = PathOf(cfg.prefsFile).parent_path() / "reports" / "opened";
    std::filesystem::create_directories(into, ec);
    const std::filesystem::path out = into / PathOf(name.substr(0, name.size() - tail.size()) + ".SCFAReplay");
    {
      std::ofstream f(out, std::ios::binary | std::ios::trunc);
      if (!f || !f.write(bytes->data(), static_cast<std::streamsize>(bytes->size()))) return fail("cannot write " + ShortenUserFolder(TextOf(out)));
      f.close();
      if (!f) {
        std::filesystem::remove(out, ec);
        return fail("cannot write " + ShortenUserFolder(TextOf(out)) + " whole (is the disk full?)");
      }
    }
    // (the replay proof beside it, so that the replay compares by itself and its timeline shows the verdict; a .gfp of
    // an earlier opening of that name goes when this report has none: it is not this replay's)
    {
      const std::filesystem::path proof = PathOf(TextOf(out) + ".gfp");
      const ZipArchive::Entry* print = nullptr;
      for (const ZipArchive::Entry& e : zip->Entries())
        if (e.name == "LastGame.SCFAReplay.gfp") print = &e;
      const std::optional<std::string> printBytes = print ? zip->Read(*print) : std::nullopt;
      if (printBytes && !printBytes->empty()) {
        std::ofstream f(proof, std::ios::binary | std::ios::trunc);
        if (!f || !f.write(printBytes->data(), static_cast<std::streamsize>(printBytes->size())))
          Logf(LogLevel::Warning, "moho64ui: a report opened: cannot write its replay proof %s", ShortenUserFolder(TextOf(proof)).c_str());
      } else {
        std::filesystem::remove(proof, ec);
      }
    }
    g_opened.set = true, g_opened.file = TextOf(out), g_opened.name = name, g_opened.asked = facts.asked;
    Logf(LogLevel::Info, "moho64ui: a report opened: %s, its game (%zu bytes) into %s%s", name.c_str(), bytes->size(), ShortenUserFolder(TextOf(out)).c_str(),
         facts.asked >= 0 ? (", the player asked at " + std::to_string(static_cast<int>(facts.asked) / 60) + ":" +
                             (static_cast<int>(facts.asked) % 60 < 10 ? "0" : "") + std::to_string(static_cast<int>(facts.asked) % 60)).c_str()
                          : ", no time of the asking in it");
    lua_pushstring(L, TextOf(out).c_str());
    return 1;
  }
  return fail("moho64ui_ReportFile: 'list', 'open' or 'opened'");
}

// moho64ui_AutoCrashReport() -> the zip's file | nil, why: the automatic crash report (AutoCrashReport), asked by the
// main menu's hook once the option allows it; a second call in a run writes nothing and says what the first did.
int l_AutoCrashReport(lua_State* L) {
  std::string why;
  const std::string file = AutoCrashReport(L, &why);
  if (file.empty()) {
    lua_pushnil(L);
    lua_pushstring(L, why.c_str());
    return 2;
  }
  lua_pushstring(L, file.c_str());
  return 1;
}

}  // namespace

void RegisterReportBindings(lua_State* L) {
  lua_register(L, "moho64ui_Report", l_Report);
  lua_register(L, "moho64ui_AutoCrashReport", l_AutoCrashReport);
  lua_register(L, "moho64ui_ReportPicture", l_ReportPicture);
  lua_register(L, "moho64ui_SettingsFile", l_SettingsFile);
  lua_register(L, "moho64ui_ReportFile", l_ReportFile);
}

}  // namespace moho::ui
