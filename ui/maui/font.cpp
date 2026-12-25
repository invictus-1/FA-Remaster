#include "maui/font.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "core/vfs.h"
#include "draw/draw.h"

// GDI on Windows; elsewhere (and on Windows with MOHO64UI_STB_FONTS, to compare the two) the font
// files are read and drawn here with stb_truetype (ui/third_party/stb).
#if defined(_WIN32) && !defined(MOHO64UI_STB_FONTS)
#define MOHO64UI_GDI_FONTS 1
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "third_party/stb/stb_truetype.h"
#endif

namespace moho::ui {
namespace {

// UTF-8 to the 16-bit characters the original works with (a character beyond 16 bits keeps its
// low 16 bits; a zero ends the string).
std::vector<wchar_t> Decode(const std::string& s) {
  std::vector<wchar_t> out;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    unsigned cp = c;
    size_t n = 1;
    if ((c >> 5) == 6) cp = c & 0x1f, n = 2;
    else if ((c >> 4) == 14) cp = c & 0x0f, n = 3;
    else if ((c >> 3) == 30) cp = c & 0x07, n = 4;
    for (size_t k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
    i += n;
    wchar_t w = static_cast<wchar_t>(cp & 0xffff);
    if (!w) break;
    out.push_back(w);
  }
  return out;
}

std::string g_language;  // (SetTextLanguage)

#ifdef MOHO64UI_GDI_FONTS

struct GdiFont {
  HFONT font = nullptr;
  int size = 0;
  bool bold = false;
  FontMetrics metrics;
  int cellHeight = 0, pad = 0;  // tmHeight and tmAveCharWidth
  std::unordered_map<wchar_t, float> advances;
  std::unordered_map<wchar_t, GlyphMask> glyphs;
};

// One memory DC with a 128x128 32-bit bitmap, as the original measures its characters on.
HDC MeasureDC() {
  static HDC dc = nullptr;
  if (!dc) {
    dc = CreateCompatibleDC(nullptr);
    if (dc) SelectObject(dc, CreateBitmap(128, 128, 1, 32, nullptr));
  }
  return dc;
}

std::map<std::pair<std::string, int>, GdiFont>& Fonts() {
  static std::map<std::pair<std::string, int>, GdiFont> cache;
  return cache;
}

GdiFont& Font(const std::string& family, int size) {
  auto& cache = Fonts();
  auto key = std::make_pair(family, size);
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  GdiFont f;
  f.size = size;
  HDC dc = MeasureDC();
  f.font = CreateFontA(-size, 0, 0, 0, 0, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, family.c_str());
  if (dc && f.font) {
    SelectObject(dc, f.font);
    TEXTMETRICW tm{};
    if (GetTextMetricsW(dc, &tm)) {
      f.metrics.height = static_cast<float>(tm.tmHeight);
      f.metrics.ascent = static_cast<float>(tm.tmAscent);
      f.metrics.descent = static_cast<float>(tm.tmDescent);
      f.metrics.internalLeading = static_cast<float>(tm.tmInternalLeading);
      f.metrics.externalLeading = static_cast<float>(tm.tmExternalLeading);
      f.cellHeight = tm.tmHeight;
      f.pad = tm.tmAveCharWidth;
      f.bold = tm.tmWeight >= FW_SEMIBOLD;
    }
  } else {
    Logf(LogLevel::Warning, "moho64ui: cannot create font %s %d", family.c_str(), size);
  }
  return cache.emplace(key, std::move(f)).first->second;
}

// Whether the font itself has a character (not one that Windows links to it).
bool Has(GdiFont& f, wchar_t ch) {
  HDC dc = MeasureDC();
  if (!dc || !f.font) return false;
  SelectObject(dc, f.font);
  WORD glyph = 0xffff;
  return GetGlyphIndicesW(dc, &ch, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) == 1 && glyph != 0xffff;
}

// The font a character is drawn from: the font itself, whose missing letters Windows links; in a Chinese game a Chinese letter or
// mark it lacks comes from the font for that script (font.h, SetTextLanguage), if the PC has it.
GdiFont& FaceFor(GdiFont& f, wchar_t ch) {
  const char* family = g_language == "cn" ? "Microsoft YaHei" : g_language == "tw" ? "Microsoft JhengHei" : nullptr;
  const unsigned c = static_cast<unsigned>(ch);
  if (!family || !((c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF)) || Has(f, ch)) return f;
  GdiFont& script = Font(f.bold ? std::string(family) + " Bold" : family, f.size);
  return Has(script, ch) ? script : f;
}

float CharAdvance(GdiFont& f, wchar_t ch) {
  auto it = f.advances.find(ch);
  if (it != f.advances.end()) return it->second;
  if (GdiFont& face = FaceFor(f, ch); &face != &f) return f.advances.emplace(ch, CharAdvance(face, ch)).first->second;
  float adv = 0;
  HDC dc = MeasureDC();
  if (dc && f.font) {
    SelectObject(dc, f.font);
    RECT rc{0, 0, 0, 0};
    DrawTextW(dc, &ch, 1, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    adv = static_cast<float>(rc.right - rc.left);
  }
  f.advances.emplace(ch, adv);
  return adv;
}

// A character's picture, made as the original makes it (FA exe 0x425940): drawn in white on black
// with DrawText into a cell that leaves the font's average character width free on both sides
// (for parts that reach beyond the advance), then read back; a pixel's brightness is its
// coverage. The cell is cut down to the part that has ink.
const GlyphMask& Glyph(GdiFont& f, wchar_t ch) {
  auto it = f.glyphs.find(ch);
  if (it != f.glyphs.end()) return it->second;
  if (GdiFont& face = FaceFor(f, ch); &face != &f) {  // (kept with this font's, and set on this font's baseline)
    GlyphMask other = Glyph(face, ch);
    other.top += static_cast<int>(f.metrics.ascent) - static_cast<int>(face.metrics.ascent);
    return f.glyphs.emplace(ch, std::move(other)).first->second;
  }
  GlyphMask mask;
  int cellW = static_cast<int>(CharAdvance(f, ch)) + 2 * f.pad, cellH = f.cellHeight;
  static HDC dc = nullptr;
  static HBITMAP dib = nullptr;
  static uint32_t* bits = nullptr;
  static int dibW = 0, dibH = 0;
  if (cellW > 0 && cellH > 0 && f.font) {
    if (!dc) dc = CreateCompatibleDC(nullptr);
    if (dc && (cellW > dibW || cellH > dibH)) {
      const int wantW = std::max(dibW, std::max(cellW, 256)), wantH = std::max(dibH, std::max(cellH, 128));
      BITMAPINFO bi{};
      bi.bmiHeader.biSize = sizeof bi.bmiHeader;
      bi.bmiHeader.biWidth = wantW;
      bi.bmiHeader.biHeight = -wantH;  // rows from the top
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      void* p = nullptr;
      HBITMAP fresh = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
      if (fresh) {
        SelectObject(dc, fresh);
        if (dib) DeleteObject(dib);
        dib = fresh;
        bits = static_cast<uint32_t*>(p);
        dibW = wantW, dibH = wantH;  // (only once it is there: the old one is smaller)
      }
    }
    if (dc && bits && cellW <= dibW && cellH <= dibH) {
      SelectObject(dc, f.font);
      RECT cell{0, 0, cellW, cellH};
      FillRect(dc, &cell, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
      SetBkColor(dc, RGB(0, 0, 0));
      SetTextColor(dc, RGB(255, 255, 255));
      RECT rc{f.pad, 0, cellW, cellH};
      DrawTextW(dc, &ch, 1, &rc, DT_NOPREFIX | DT_NOCLIP | DT_SINGLELINE);
      GdiFlush();
      int x0 = cellW, x1 = 0, y0 = cellH, y1 = 0;
      for (int y = 0; y < cellH; ++y)
        for (int x = 0; x < cellW; ++x)
          if (bits[static_cast<size_t>(y) * static_cast<size_t>(dibW) + static_cast<size_t>(x)] & 0x00ffffffu) {
            x0 = std::min(x0, x), x1 = std::max(x1, x + 1);
            y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
          }
      if (x1 > x0) {
        mask.width = x1 - x0;
        mask.height = y1 - y0;
        mask.left = x0 - f.pad;
        mask.top = y0;
        mask.coverage.resize(static_cast<size_t>(mask.width) * static_cast<size_t>(mask.height));
        for (int y = y0; y < y1; ++y)
          for (int x = x0; x < x1; ++x)
            mask.coverage[static_cast<size_t>(y - y0) * static_cast<size_t>(mask.width) + static_cast<size_t>(x - x0)] =
                static_cast<uint8_t>((bits[static_cast<size_t>(y) * static_cast<size_t>(dibW) + static_cast<size_t>(x)] >> 8) & 0xff);
      }
    }
  }
  return f.glyphs.emplace(ch, std::move(mask)).first->second;
}

#else  // MOHO64UI_GDI_FONTS: the font files' own drawing, with stb_truetype

// The font files, each kept whole as long as the program runs (stb_truetype reads from it): the
// game's (/fonts/*.ttf, InitFonts), then those of the system that stand in for a family the game
// has not.
std::vector<std::unique_ptr<std::string>>& FontFiles() {
  static std::vector<std::unique_ptr<std::string>> files;
  return files;
}

// Why a font file cannot be used, empty when it is whole: stb_truetype believes every number in it, so one cut short or damaged
// is read far outside its memory (2026-12-23, these calls alone in a test: of 200 copies of the game's Arial cut at any place 101
// crashed, of 200 with 64 bytes changed 24, some of them also with every table inside the file). So each table that is read here
// must lie in the file and add up to the checksum its maker wrote beside it (the format's own; the 2,700 fonts of the game and of
// a Linux PC that can be drawn have it right). In a .ttc every face is looked at, a table that several share once (its place is
// from the file's start). A file made so that many tables lie over each other would take very long: what is added up ends at four
// times the file's size.
std::string FontFileFault(const std::string& file) {
  const auto* d = reinterpret_cast<const unsigned char*>(file.data());
  const uint64_t size = file.size();
  auto u32 = [&](uint64_t at) { return static_cast<uint32_t>(d[at]) << 24 | static_cast<uint32_t>(d[at + 1]) << 16 | static_cast<uint32_t>(d[at + 2]) << 8 | d[at + 3]; };
  if (size < 12) return "it is empty or cut short";
  const bool collection = std::memcmp(d, "ttcf", 4) == 0;
  std::vector<uint64_t> faces{0};
  if (collection) {
    const uint64_t count = u32(8);
    if (count == 0 || 12 + count * 4 > size) return "its list of faces is damaged";
    faces.clear();
    for (uint64_t i = 0; i < count; ++i) faces.push_back(u32(12 + i * 4));
  }
  std::set<uint64_t> seen;                         // (faces)
  std::set<std::pair<uint64_t, uint64_t>> summed;  // (tables: place; length and sum)
  uint64_t added = 0;                              // (bytes)
  for (const uint64_t face : faces) {
    if (face + 12 > size) return "it is cut short";
    if (!seen.insert(face).second) continue;
    const uint32_t kind = u32(face);
    if (kind != 0x00010000 && kind != 0x4F54544F && kind != 0x74727565 && kind != 0x74797031 && kind != 0x31000000) return "it is no TrueType or OpenType font";
    const uint64_t tables = static_cast<uint64_t>(d[face + 4]) << 8 | d[face + 5];
    if (tables == 0 || face + 12 + tables * 16 > size) return "its list of tables is damaged";
    for (uint64_t i = 0; i < tables; ++i) {
      const uint64_t entry = face + 12 + i * 16, at = u32(entry + 8), length = u32(entry + 12);
      if ((added += 16) > size * 4) return "its tables lie over each other";  // (the lists count as well)
      const std::string table(reinterpret_cast<const char*>(d + entry), 4);
      static const std::set<std::string> kRead{"cmap", "loca", "head", "glyf", "hhea", "hmtx", "kern", "GPOS", "CFF ", "maxp", "name", "OS/2"};  // (by stb_truetype and MakeFont)
      if (!kRead.count(table)) continue;
      if (at + length > size) return "it is cut short or damaged (its table \"" + table + "\" ends outside the file)";
      if (!summed.insert({at, static_cast<uint64_t>(length) << 32 | u32(entry + 4)}).second) continue;
      if ((added += length) > size * 4) return "its tables lie over each other";
      const bool head = table == "head";  // (its third word is the whole file's sum: taken as 0 in its own)
      uint32_t sum = 0;
      for (uint64_t k = 0; k < length; ++k)  // (big-endian words, the last filled up with zeros)
        if (!head || k < 8 || k >= 12) sum += static_cast<uint32_t>(d[at + k]) << (24 - 8 * (k & 3));
      if (sum != u32(entry + 4)) return "it is damaged (its table \"" + table + "\" does not add up to its checksum)";
    }
  }
  return std::string();
}

struct FileFont {
  stbtt_fontinfo info{};
  bool ok = false;
  int size = 0;       // a stand-in for a character the face has not is taken at the same size
  bool bold = false;  // (the head table's style): the stand-in is bold then
  float scale = 0;  // font units to pixels: the em is `size` pixels high, as GDI's CreateFont(-size)
  FontMetrics metrics;
  std::unordered_map<wchar_t, float> advances;
  std::unordered_map<wchar_t, GlyphMask> glyphs;
};

int U16(const unsigned char* p) { return (p[0] << 8) | p[1]; }
int S16(const unsigned char* p) { return static_cast<int16_t>(static_cast<uint16_t>((p[0] << 8) | p[1])); }

// A face of the files by name, in GDI's order: one whose full name is the name ("Arial Bold", or
// the same in another language: "Arial Gras"), else the regular face of the family of that name,
// else any face of it. Null when no file has it.
const unsigned char* FindFace(const std::string& name, int* offset) {
  for (int flags : {0, STBTT_MACSTYLE_NONE, STBTT_MACSTYLE_BOLD, STBTT_MACSTYLE_ITALIC, STBTT_MACSTYLE_BOLD | STBTT_MACSTYLE_ITALIC}) {
    for (const auto& file : FontFiles()) {
      const auto* data = reinterpret_cast<const unsigned char*>(file->data());
      const int at = stbtt_FindMatchingFont(data, name.c_str(), flags);
      if (at >= 0) {
        *offset = at;
        return data;
      }
    }
  }
  return nullptr;
}

// The system's font file for a family the game's files do not have: on Linux the one fontconfig
// picks (it finds a stand-in: Liberation Sans for Arial); on a Mac the font folders by name.
std::string SystemFontFile(const std::string& family) {
  for (char c : family)  // (handed to a shell below: plain names only)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != ' ' && c != '-' && c != '_') return std::string();
#if defined(__linux__)
  std::string out;
  const std::string command = "fc-match -f '%{file}' '" + family + "' 2>/dev/null";
  if (std::FILE* p = popen(command.c_str(), "r")) {
    char buf[1024];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
    pclose(p);
  }
  return out;
#elif defined(__APPLE__)
  const char* home = std::getenv("HOME");
  for (const std::string& folder : {std::string("/System/Library/Fonts/Supplemental/"), std::string("/Library/Fonts/"),
                                    std::string("/System/Library/Fonts/"), std::string(home ? home : "") + "/Library/Fonts/"})
    for (const char* ext : {".ttf", ".otf", ".ttc"}) {
      std::error_code ec;
      if (std::filesystem::exists(folder + family + ext, ec)) return folder + family + ext;
    }
  return std::string();
#else
  return std::string();
#endif
}

const unsigned char* AddSystemFont(const std::string& path, int* offset, int index = 0) {
  // Each file is looked at once (a large one takes some 20 ms), as long as it is the same when it is read again: its size and its
  // beginning, where every table's checksum stands (the system may put another in its place meanwhile). `whole` false: left out.
  struct Seen { size_t size = 0; std::string beginning; bool whole = false; };
  static std::map<std::string, Seen> looked;
  if (const auto known = looked.find(path); known != looked.end() && !known->second.whole) return nullptr;
  std::FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  auto data = std::make_unique<std::string>();
  char buf[65536];
  for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) data->append(buf, n);
  std::fclose(f);
  if (Seen& seen = looked[path]; !seen.whole || seen.size != data->size() || data->compare(0, seen.beginning.size(), seen.beginning) != 0) {
    const std::string fault = FontFileFault(*data);
    seen = {data->size(), data->substr(0, 4096), fault.empty()};
    if (!fault.empty()) {
      Logf(LogLevel::Warning, "moho64ui: the system font %s is left out: %s", path.c_str(), fault.c_str());
      return nullptr;
    }
  }
  const auto* bytes = reinterpret_cast<const unsigned char*>(data->data());
  const int at = stbtt_GetFontOffsetForIndex(bytes, index);
  if (at < 0) return nullptr;
  Logf(LogLevel::Info, "moho64ui: system font %s", path.c_str());
  FontFiles().push_back(std::move(data));
  *offset = at;
  return bytes;
}

FileFont MakeFont(const unsigned char* data, int offset, int size, const char* name);

std::map<std::pair<std::string, int>, FileFont>& Fonts() {
  static std::map<std::pair<std::string, int>, FileFont> cache;
  return cache;
}

FileFont& Font(const std::string& family, int size) {
  auto& cache = Fonts();
  auto key = std::make_pair(family, size);
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  int offset = 0;
  const unsigned char* data = FindFace(family, &offset);
  if (!data) data = AddSystemFont(SystemFontFile(family), &offset);
  if (!data) data = FindFace("Arial", &offset);  // (the game's own, as a last stand-in)
  if (!data && !FontFiles().empty()) {
    data = reinterpret_cast<const unsigned char*>(FontFiles().front()->data());
    offset = stbtt_GetFontOffsetForIndex(data, 0);
  }
  return cache.emplace(key, MakeFont(data, offset, size, family.c_str())).first->second;
}

FileFont MakeFont(const unsigned char* data, int offset, int size, const char* name) {
  FileFont f;
  if (data && offset >= 0 && stbtt_InitFont(&f.info, data, offset)) {
    f.ok = true;
    f.size = size;
    f.bold = (U16(f.info.data + f.info.head + 44) & 1) != 0;  // (macStyle's first bit)
    f.scale = stbtt_ScaleForMappingEmToPixels(&f.info, static_cast<float>(size));
    // GDI's text metrics of a TrueType font: ascent and descent from the OS/2 table's Windows
    // values (the hhea table's without one), the external leading what the hhea line gap adds
    // beyond them.
    const unsigned char* d = f.info.data;
    int os2 = 0;  // (Apple's old, shorter OS/2 table has not these values: as without one)
    for (int i = 0, n = U16(d + offset + 4); i < n; ++i) {
      const unsigned char* entry = d + offset + 12 + i * 16;
      if (std::memcmp(entry, "OS/2", 4) != 0) continue;
      const uint32_t length = static_cast<uint32_t>(U16(entry + 12)) << 16 | U16(entry + 14);
      if (length >= 78) os2 = static_cast<int>(stbtt__find_table(f.info.data, static_cast<stbtt_uint32>(f.info.fontstart), "OS/2"));
      break;
    }
    const int hhea = f.info.hhea;
    const int hAscent = S16(d + hhea + 4), hDescent = S16(d + hhea + 6), lineGap = S16(d + hhea + 8);
    const int winAscent = os2 ? U16(d + os2 + 74) : hAscent, winDescent = os2 ? U16(d + os2 + 76) : -hDescent;
    f.metrics.ascent = std::floor(static_cast<float>(winAscent) * f.scale + 0.5f);
    f.metrics.descent = std::floor(static_cast<float>(winDescent) * f.scale + 0.5f);
    f.metrics.height = f.metrics.ascent + f.metrics.descent;
    f.metrics.internalLeading = f.metrics.height - static_cast<float>(size);
    const int extra = lineGap - ((winAscent + winDescent) - (hAscent - hDescent));
    f.metrics.externalLeading = extra > 0 ? std::floor(static_cast<float>(extra) * f.scale + 0.5f) : 0.0f;
  } else {
    Logf(LogLevel::Warning, "moho64ui: cannot create font %s %d", name, size);
  }
  return f;
}

// Whether a face has a character: stb_truetype answers glyph 0 (.notdef) for one it has not. (A face that did
// not load has none: the search reads its tables.)
bool Has(FileFont& f, wchar_t ch) { return f.ok && stbtt_FindGlyphIndex(&f.info, static_cast<int>(ch)) != 0; }

// A font file of the system and the face in it (a .ttc holds several).
struct SystemFile {
  std::string path;
  int index = 0;
};

// The system's font files that may have a character, the best first: on Linux as fontconfig sorts them (a Chinese character's
// form differs between China, Taiwan and Japan: China's is asked for, Taiwan's in a game in its script, and Japan's or Korea's for their own letters), on a Mac the ones it
// comes with. A player's name may hold any letter, so not only the languages the game has.
std::vector<SystemFile> SystemFilesFor(wchar_t ch, bool bold) {
  std::vector<SystemFile> out;
#if defined(__linux__)
  const unsigned c = static_cast<unsigned>(ch);
  const char* lang = c >= 0x3040 && c <= 0x30FF ? ":lang=ja" : c >= 0x1100 && c <= 0x11FF ? ":lang=ko" : c >= 0xAC00 && c <= 0xD7AF ? ":lang=ko"
                     : c >= 0x2E80 && c <= 0xFFEF ? (g_language == "tw" ? ":lang=zh-tw" : ":lang=zh-cn") : "";
  // (two lists of one shell: "+" the files that have the character, then every font of the system in the order it suits)
  char command[300];
  std::snprintf(command, sizeof command, "fc-list -f '+|%%{index}|%%{variable}|%%{file}\\n' ':charset=%x' 2>/dev/null; fc-match -s -f '%%{index}|%%{variable}|%%{file}\\n' ':charset=%x%s%s' 2>/dev/null",
                c, c, lang, bold ? ":weight=200" : "");
  std::set<std::string> having, varying;
  std::vector<SystemFile> last;
  if (std::FILE* p = popen(command, "r")) {
    char line[1100];
    while (std::fgets(line, sizeof line, p)) {  // (read to its end: the program would be stopped in the middle otherwise)
      std::string s = line;
      while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
      const bool lists = s.rfind("+|", 0) == 0;
      if (lists) s.erase(0, 2);
      const size_t bar = s.find('|'), second = bar == std::string::npos ? bar : s.find('|', bar + 1);
      if (second == std::string::npos) continue;
      const std::string path = s.substr(second + 1);
      const int index = std::atoi(s.c_str());
      if (lists) {
        having.insert(path);
        // (fontconfig names a variable font several times: whole, as "True", and each named style by an index above 16 bits, one of
        // them as plain 0 and "False": the file is known by any of its lines)
        if ((index >> 16) != 0 || s.compare(bar + 1, 4, "True") == 0) varying.insert(path);
        continue;
      }
      if (!having.count(path)) continue;
      // A variable font is drawn in its first style only, often a thin one, and the newest kind cannot be read: such come last.
      std::vector<SystemFile>& to = varying.count(path) ? last : out;
      if (to.size() < 8) to.push_back({path, index & 0xFFFF});
    }
    pclose(p);
  }
  out.insert(out.end(), last.begin(), last.end());
#elif defined(__APPLE__)
  for (const char* name : {"Hiragino Sans GB", "STHeiti Medium", "Arial Unicode"})
    if (const std::string path = SystemFontFile(name); !path.empty()) out.push_back({path, 0});
  (void)ch, (void)bold;
#else
  (void)ch, (void)bold;
#endif
  return out;
}

// The system's face for a character neither the font nor the game's Arial has (Chinese, Japanese, Thai ...); null when there is none.
// A face once found is asked first for the next character, so a text costs one question; after eight questions without an answer no
// more are put (each starts a program): eight for East Asia's letters and eight for the others, so that odd letters in a name do not
// keep a Chinese text from its font.
FileFont* SystemFace(wchar_t ch, bool bold, int size) {
  if (ch < 0x370 || (ch >= 0xD800 && ch <= 0xF8FF)) return nullptr;  // (Latin's: the game has them; halves of characters and private ones: nobody has them)
  struct Found {
    const unsigned char* data;
    int offset;
    bool bold;
  };
  static std::vector<Found> found;
  static std::map<std::pair<const unsigned char*, int>, FileFont> fonts;  // (the face's place in its file, the size)
  static std::set<std::pair<wchar_t, bool>> without;
  static int unansweredOf[2] = {0, 0};
  int& unanswered = unansweredOf[(ch >= 0x2E80 && ch <= 0x9FFF) || (ch >= 0xAC00 && ch <= 0xD7AF) || (ch >= 0xFF00 && ch <= 0xFFEF) ? 1 : 0];
  auto at = [&](const Found& f) -> FileFont& {
    const auto key = std::make_pair(f.data + f.offset, size);
    auto it = fonts.find(key);
    if (it == fonts.end()) it = fonts.emplace(key, MakeFont(f.data, f.offset, size, "of the system")).first;
    return it->second;
  };
  for (const Found& f : found)
    if (f.bold == bold && Has(at(f), ch)) return &at(f);
  if (unanswered >= 8 || without.count({ch, bold})) return nullptr;
  const auto start = std::chrono::steady_clock::now();
  auto took = [&] { return static_cast<int>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()); };
  for (const SystemFile& file : SystemFilesFor(ch, bold)) {
    int offset = 0;
    const size_t held = FontFiles().size();
    if (const unsigned char* data = AddSystemFont(file.path, &offset, file.index)) {
      stbtt_fontinfo info{};
      if (stbtt_InitFont(&info, data, offset) && stbtt_FindGlyphIndex(&info, static_cast<int>(ch)) != 0) {
        found.push_back({data, offset, bold});
        Logf(LogLevel::Info, "moho64ui: U+%04X and its like are drawn from it (%d ms)", static_cast<unsigned>(ch), took());
        return &at(found.back());
      }
      FontFiles().resize(held);  // (not this one: its bytes let go)
    }
  }
  ++unanswered;
  without.insert({ch, bold});
  Logf(LogLevel::Info, "moho64ui: no font of the system has the character U+%04X (%d ms)%s", static_cast<unsigned>(ch), took(), unanswered == 8 ? "; no more of its kind are asked for" : "");
  return nullptr;
}

// The face a character is taken from: the font's own, else a stand-in for a character that face has not (a
// Cyrillic letter in one of the game's decorative faces, which have Latin letters only): the game's Arial, bold
// when the face is bold, as GDI's font linking draws such a face on Windows (2026-12-11: with the game in
// Russian the main menu's captions were blank on a Mac). One Arial has not either (Chinese) comes from a font of the
// system that has it, as Windows does it; without such a font Arial's empty box
// shows that something stands there (the decorative faces' own is blank: a Chinese title was nothing at all, 2026-12-22).
FileFont& FaceFor(FileFont& f, wchar_t ch) {
  if (Has(f, ch)) return f;
  FileFont& standIn = Font(f.bold ? "Arial Bold" : "Arial", f.size);
  if (Has(standIn, ch)) return standIn;
  if (FileFont* system = SystemFace(ch, f.bold, f.size)) return *system;
  const bool unseen = (ch >= 0x2000 && ch <= 0x206F) || ch == 0x3000 || (ch >= 0xFE00 && ch <= 0xFE0F) || ch == 0xFEFF;  // (blanks, joiners: no box)
  return ch >= 0x370 && !(ch >= 0xD800 && ch <= 0xF8FF) && !unseen && standIn.ok ? standIn : f;
}

// A character's advance, cached with its font's (a stand-in's with them: which face a character comes
// from depends on the font and the character only).
float CharAdvance(FileFont& f, wchar_t ch) {
  auto it = f.advances.find(ch);
  if (it != f.advances.end()) return it->second;
  float adv = 0;
  FileFont& face = FaceFor(f, ch);
  if (face.ok) {
    int advance = 0, bearing = 0;
    stbtt_GetCodepointHMetrics(&face.info, static_cast<int>(ch), &advance, &bearing);
    adv = std::floor(static_cast<float>(advance) * face.scale + 0.5f);
  }
  f.advances.emplace(ch, adv);
  return adv;
}

// A character's picture: its coverage at the font's scale, placed as the GDI glyphs are (left from
// the pen position, top from the line's top).
const GlyphMask& Glyph(FileFont& f, wchar_t ch) {
  auto it = f.glyphs.find(ch);
  if (it != f.glyphs.end()) return it->second;
  FileFont& face = FaceFor(f, ch);
  if (&face != &f) {  // (a stand-in's picture, kept with this font's and set on this font's baseline)
    GlyphMask standIn = Glyph(face, ch);
    standIn.top += static_cast<int>(f.metrics.ascent) - static_cast<int>(face.metrics.ascent);
    return f.glyphs.emplace(ch, std::move(standIn)).first->second;
  }
  GlyphMask mask;
  if (f.ok) {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBox(&f.info, static_cast<int>(ch), f.scale, f.scale, &x0, &y0, &x1, &y1);
    if (x1 > x0 && y1 > y0) {
      mask.width = x1 - x0;
      mask.height = y1 - y0;
      mask.left = x0;
      mask.top = static_cast<int>(f.metrics.ascent) + y0;
      mask.coverage.resize(static_cast<size_t>(mask.width) * static_cast<size_t>(mask.height));
      stbtt_MakeCodepointBitmap(&f.info, mask.coverage.data(), mask.width, mask.height, mask.width, f.scale, f.scale,
                                static_cast<int>(ch));
    }
  }
  return f.glyphs.emplace(ch, std::move(mask)).first->second;
}

#endif  // MOHO64UI_GDI_FONTS

}  // namespace

void InitFonts(const Vfs* vfs) {
  static bool done = false;
  if (done) return;
  done = true;
  for (const auto& file : vfs->FindFiles("/fonts", "*.ttf")) {
    Logf(LogLevel::Info, "adding font file %s", file.c_str());
    auto data = vfs->ReadFile(file);
    if (!data) {
      Logf(LogLevel::Warning, "D3D_InitFonts: cannot read %s", file.c_str());
      continue;
    }
#ifdef MOHO64UI_GDI_FONTS
    DWORD count = 0;
    // Private to this process and gone when it ends: nothing is installed on the system.
    if (!AddFontMemResourceEx(data->data(), static_cast<DWORD>(data->size()), nullptr, &count))
      Logf(LogLevel::Warning, "D3D_InitFonts: Error loading font %s", file.c_str());
#else
    if (const std::string fault = FontFileFault(*data); !fault.empty()) {
      Logf(LogLevel::Warning, "D3D_InitFonts: Error loading font %s: %s; it is left out, another stands in", file.c_str(), fault.c_str());
      continue;
    }
    FontFiles().push_back(std::make_unique<std::string>(std::move(*data)));
#endif
  }
}

void SetTextLanguage(const std::string& language) {
  if (language == g_language) return;
  g_language = language;
  for (auto& f : Fonts()) f.second.advances.clear(), f.second.glyphs.clear();
}

FontMetrics GetFontMetrics(const std::string& family, int size) { return Font(family, size).metrics; }

float StringAdvance(const std::string& family, int size, const std::string& text) {
  auto& f = Font(family, size);
  float sum = 0;
  for (wchar_t ch : Decode(text)) sum += CharAdvance(f, ch);
  return sum;
}

void DrawString(DrawTarget& target, const std::string& family, int size, const std::string& text, float x, float baseline,
                uint32_t color, float maxAdvance) {
  auto& f = Font(family, size);
  if (target.ScaleX() != 1 || target.ScaleY() != 1) {  // (a larger interface, maui/ui_scale.h: laid out as at its own size, the letters made at the size they have on the screen)
    const float sx = target.ScaleX(), sy = target.ScaleY();
    auto& big = Font(family, std::max(1, static_cast<int>(std::lround(static_cast<float>(size) * sy))));
    const int top = static_cast<int>(std::floor(baseline * sy - big.metrics.ascent + 0.5f));
    float at = 0;
    for (wchar_t ch : Decode(text)) {
      const float adv = CharAdvance(f, ch);
      if (maxAdvance >= 0 && at + adv > maxAdvance) break;
      const GlyphMask& g = Glyph(big, ch);
      if (g.width) target.DrawGlyph(g, static_cast<int>(std::floor((x + at) * sx + 0.5f)) + g.left, top + g.top, color);
      at += adv;
    }
    return;
  }
  int lineTop = static_cast<int>(std::floor(baseline - f.metrics.ascent + 0.5f));
  float pen = 0;
  for (wchar_t ch : Decode(text)) {
    float adv = CharAdvance(f, ch);
    if (maxAdvance >= 0 && pen + adv > maxAdvance) break;
    const GlyphMask& g = Glyph(f, ch);
    if (g.width) target.DrawGlyph(g, static_cast<int>(std::floor(x + pen + 0.5f)) + g.left, lineTop + g.top, color);
    pen += adv;
  }
}


}  // namespace moho::ui
