// install.cpp - the setup's work: checks, payload, packs, the install transaction and the uninstall.
//
// The install is one transaction. Every new file is first written, checked (CRC-32, and SHA-256 against the
// manifest for the program's files) into a hidden work folder inside the install folder, so that putting it in
// place is a rename on the same drive. Only when every file is written does the commit begin: each file that is
// already at its place is renamed into the work folder as a backup, the new one renamed to its place. Any failure
// or a Cancel before the end undoes those renames in reverse order, deletes the work folder and removes the folders
// this run made, so the install folder is as it was before the run. After the last rename the backups are deleted.
#include "install.h"
#include "../app/install_config.h"

#include "filters.h"
#include "sha256.h"

#include <bcrypt.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>

namespace fas {

namespace {

const std::vector<std::string> kPackFolders = {"maps", "units", "units-faf", "units-mods"};
// The file inside the setup's own work and download folders that says they are the setup's.
const wchar_t kWorkMarker[] = L"FA Remastered setup work folder.marker";
const wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\FARemastered";

std::string LowerA(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

}  // namespace

// ---- FAF and the game ------------------------------------------------------------------------------------------

std::wstring DefaultFafFolder() { return L"C:\\ProgramData\\FAForever"; }

bool ParseFaPath(const std::string& lua, std::wstring& out) {
    // Line by line: `fa_path = "..."` (or 'single quotes', or [[long brackets]]), "local" allowed in front,
    // comment lines skipped. Lua's backslash escapes in quoted strings are undone.
    size_t p = 0;
    while (p < lua.size()) {
        size_t e = lua.find('\n', p);
        if (e == std::string::npos) e = lua.size();
        std::string line = lua.substr(p, e - p);
        p = e + 1;
        size_t i = line.find_first_not_of(" \t\r");
        if (i == std::string::npos || line.compare(i, 2, "--") == 0) continue;
        if (line.compare(i, 6, "local ") == 0) i = line.find_first_not_of(" \t", i + 6);
        if (i == std::string::npos || line.compare(i, 7, "fa_path") != 0) continue;
        i += 7;
        i = line.find_first_not_of(" \t", i);
        if (i == std::string::npos || line[i] != '=') continue;
        i = line.find_first_not_of(" \t", i + 1);
        if (i == std::string::npos) continue;
        std::string v;
        char q = line[i];
        if (q == '"' || q == '\'') {
            bool closed = false;
            for (size_t k = i + 1; k < line.size(); ++k) {
                char c = line[k];
                if (c == q) { closed = true; break; }
                if (c == '\\' && k + 1 < line.size()) {
                    char n = line[++k];
                    v += n == 'n' ? '\n' : n == 't' ? '\t' : n;
                } else {
                    v += c;
                }
            }
            if (!closed) continue;
        } else if (q == '[') {
            size_t lvl = 0, k = i + 1;
            while (k < line.size() && line[k] == '=') { ++lvl; ++k; }
            if (k >= line.size() || line[k] != '[') continue;
            std::string close = "]" + std::string(lvl, '=') + "]";
            size_t end = line.find(close, k + 1);
            if (end == std::string::npos) continue;
            v = line.substr(k + 1, end - k - 1);
        } else {
            continue;
        }
        if (v.empty()) continue;
        out = Widen(v);
        return true;
    }
    return false;
}

FafCheck CheckFaf(const std::wstring& faf_folder) {
    FafCheck c;
    c.faf = FullPath(faf_folder);
    c.faf_ok = IsFile(Join(c.faf, L"bin\\init_faf.lua"));
    std::string lua;
    if (ReadSmallFile(Join(c.faf, L"fa_path.lua"), lua, 1 << 20)) {
        std::wstring g;
        if (ParseFaPath(lua, g)) {
            c.fapath_ok = true;
            c.game = FullPath(g);
        }
    }
    c.game_ok = c.fapath_ok && IsDir(Join(c.game, L"gamedata"));
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(c.faf, L"gamedata\\*.nx2").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++c.nx2_count; } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    c.nx2_ok = c.nx2_count > 0;
    std::string where = Narrow(c.faf);
    if (!c.faf_ok)
        c.problem = IsDir(c.faf) ? "FAF's folder " + where + " has no bin\\init_faf.lua: open any game or replay in FAF once, so that it fetches its game files."
                                 : "FAF was not found in " + where + ".";
    else if (!c.fapath_ok)
        c.problem = "FAF's fa_path.lua (which names the game's folder) is missing or empty: open any game or replay in FAF once, so that it writes it.";
    else if (!c.game_ok)
        c.problem = "The game's folder named by fa_path.lua (" + Narrow(c.game) + ") has no gamedata folder.";
    else if (!c.nx2_ok)
        c.problem = "FAF's gamedata folder has no .nx2 files: open any game or replay in FAF once, so that it downloads them.";
    return c;
}

namespace {

// The game's own packed files (.scd) are there: a game taken off again can leave its folders behind.
bool HasGame(const std::wstring& folder) {
    if (folder.empty()) return false;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(folder, L"gamedata\\*.scd").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f == INVALID_HANDLE_VALUE) return false;
    FindClose(f);
    return true;
}

// Forged Alliance in Steam's libraries: Steam's folder as the registry names it, its usual one, and the folders their
// libraryfolders.vdf names ("path" lines). Only this PC's own drives are looked at.
std::wstring GameInSteam() {
    std::vector<std::wstring> steams;
    for (auto& [root, key, name] : {std::tuple(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                                    std::tuple(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")}) {
        wchar_t v[MAX_PATH] = {};
        DWORD bytes = sizeof v - sizeof v[0];
        if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, v, &bytes) == ERROR_SUCCESS && v[0]) steams.push_back(FullPath(v));
    }
    steams.push_back(L"C:\\Program Files (x86)\\Steam");
    for (const std::wstring& steam : steams) {
        if (IsNetworkPath(steam)) continue;
        std::vector<std::wstring> libraries = {steam};
        std::string vdf;
        if (ReadSmallFile(Join(steam, L"steamapps\\libraryfolders.vdf"), vdf, 1 << 20))
            for (size_t p = 0; (p = vdf.find("\"path\"", p)) != std::string::npos;) {
                const size_t a = vdf.find('"', p + 6), b = a == std::string::npos ? a : vdf.find('"', a + 1);
                if (b == std::string::npos) break;
                std::string folder;
                for (size_t i = a + 1; i < b; ++i) {
                    if (vdf[i] == '\\' && i + 1 < b && vdf[i + 1] == '\\') ++i;
                    folder += vdf[i];
                }
                if (!folder.empty() && !HasControl(folder)) libraries.push_back(FullPath(Widen(folder)));
                p = b + 1;
            }
        for (const std::wstring& library : libraries) {
            const std::wstring game = Join(library, L"steamapps\\common\\Supreme Commander Forged Alliance");
            if (!IsNetworkPath(library) && HasGame(game)) return game;
        }
    }
    return L"";
}

}  // namespace

FafCheck CheckFiles(const FilesAsk& ask) {
    FafCheck c = CheckFaf(ask.faf);
    c.asked = ask;
    if (ask.files == Files::Faf || (ask.files == Files::Auto && c.AllOk())) return c;
    FafCheck p = c;
    p.plain = true;
    // (a folder the player named is the one that counts: another one is never taken in its place without a word)
    if (!ask.game.empty()) p.game = FullPath(ask.game);
    else if (!HasGame(p.game)) p.game = GameInSteam();
    p.game_ok = HasGame(p.game);
    p.problem = p.game_ok ? "" : p.game.empty() ? "Supreme Commander: Forged Alliance was not found on this PC."
                                                : "The folder " + Narrow(p.game) + " has no game files (gamedata\\*.scd).";
    // (nothing found at all, and nothing chosen: FAF's own checks say more)
    return ask.files == Files::Auto && !p.game_ok ? c : p;
}

FilesAsk InstalledFiles(const std::wstring& target) {
    // (read as the program reads it: ui/app/install_config.h)
    FilesAsk ask;
    std::string cfg;
    if (!ReadSmallFile(Join(target, L"install.cfg"), cfg, 1 << 20)) return ask;
    const moho::ui::InstallConfig c = moho::ui::ReadInstallConfig(cfg);
    ask.files = c.Choice() == "faf" ? Files::Faf : c.Choice() == "plain" ? Files::Plain : Files::Auto;
    if (!HasControl(c.faf)) ask.faf = Widen(c.faf);
    if (!HasControl(c.game)) ask.game = Widen(c.game);
    return ask;
}

// ---- Paths -------------------------------------------------------------------------------------------------------

bool SafeRelPath(const std::string& name, const std::vector<std::string>& top, std::string& norm, std::string& why) {
    std::string s = name;
    for (auto& c : s) if (c == '\\') c = '/';
    bool dir = !s.empty() && s.back() == '/';
    if (dir) s.pop_back();
    if (s.empty()) { why = "an empty path"; return false; }
    if (s[0] == '/') { why = "an absolute path (" + name + ")"; return false; }
    if (s.find(':') != std::string::npos) { why = "a drive letter or stream name (" + name + ")"; return false; }
    size_t p = 0;
    int part = 0;
    while (p <= s.size()) {
        size_t e = s.find('/', p);
        if (e == std::string::npos) e = s.size();
        std::string seg = s.substr(p, e - p);
        if (seg.empty()) { why = "an empty folder name (" + name + ")"; return false; }
        if (seg == "." || seg == "..") { why = "a '" + seg + "' part (" + name + ")"; return false; }
        for (unsigned char c : seg)
            if (c < 0x20 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') { why = "a character Windows does not allow (" + name + ")"; return false; }
        if (seg.back() == ' ' || seg.back() == '.') { why = "a name ending in a space or dot (" + name + ")"; return false; }
        if (IsDeviceName(seg)) { why = "a device name (" + name + ")"; return false; }
        // (an 8.3 alias such as ABCDEF~1 may name another folder than its letters; no art file has one)
        if (HasShortAlias(seg)) { why = "a short-name alias '~<digit>' (" + name + ")"; return false; }
        if (part == 0 && !top.empty()) {
            bool ok = false;
            for (auto& t : top) ok = ok || LowerA(seg) == t;
            if (!ok) { why = "a path outside maps/, units/, units-faf/ and units-mods/ (" + name + ")"; return false; }
        }
        ++part;
        p = e + 1;
    }
    if (!top.empty() && part < 2 && !dir) { why = "a file directly in a pack folder's place (" + name + ")"; return false; }
    norm = s + (dir ? "/" : "");
    return true;
}

// ---- The payload -------------------------------------------------------------------------------------------------

static bool ReadManifest(const std::string& text, Payload& p, std::map<std::string, size_t>& by_name);

bool ReadPayload(const std::wstring& exe, Payload& p) {
    p = Payload{};
    p.exe = exe;
    HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { p.problem = "the setup cannot read itself"; return false; }
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    p.exe_size = (uint64_t)sz.QuadPart;
    uint8_t t[16] = {};
    bool tagged = false;
    if (p.exe_size >= 16) {
        OVERLAPPED ov{};
        uint64_t at = p.exe_size - 16;
        ov.Offset = (DWORD)at;
        ov.OffsetHigh = (DWORD)(at >> 32);
        DWORD got = 0;
        tagged = ReadFile(h, t, 16, &got, &ov) && got == 16 && memcmp(t, "FARSETUP", 8) == 0;
    }
    CloseHandle(h);
    if (!tagged) return true;  // a setup without program files (a development build)
    uint64_t off = 0;
    for (int k = 7; k >= 0; --k) off = (off << 8) | t[8 + k];
    if (off == 0 || off >= p.exe_size - 16) { p.problem = "its payload trailer is damaged"; return false; }
    p.present = true;
    p.offset = off;
    ZipReader z;
    std::string err;
    if (!z.Open(exe, off, p.exe_size - 16, err)) { p.problem = "its payload " + err; return false; }
    const ZipEntry* m = z.Find("manifest.json");
    std::string text;
    if (!m) { p.problem = "its payload has no manifest.json"; return false; }
    if (!z.ReadSmall(*m, text, 64u << 20, err)) { p.problem = "its manifest cannot be read: " + err; return false; }
    std::map<std::string, size_t> by_name;
    if (!ReadManifest(text, p, by_name)) return false;
    // Every file of the manifest is in the zip with its size, and the zip holds nothing else.
    size_t seen = 0;
    for (auto& e : z.Entries()) {
        if (e.IsDir() || e.name == "manifest.json") continue;
        auto it = by_name.find(FoldKey(e.name));
        if (it == by_name.end()) { p.problem = "its payload holds " + e.name + ", which the manifest does not name"; return false; }
        if (p.files[it->second].bytes != e.usize) { p.problem = "its payload's " + e.name + " differs in size from the manifest"; return false; }
        ++seen;
    }
    if (seen != p.files.size()) { p.problem = "its payload lacks files the manifest names"; return false; }
    return true;
}

// A manifest.json of ours, as package.py `program` writes it, into the payload's fields; false with `problem`.
static bool ReadManifest(const std::string& text, Payload& p, std::map<std::string, size_t>& by_name) {
    std::string err;
    Json j;
    if (!ParseJson(text, j, err) || j.type != Json::Object) { p.problem = "its manifest.json is not valid JSON (" + err + ")"; return false; }
    // ui/tools/package.py `program`: the build's date is the commit's ("commit_date"); "date" in older test stages.
    p.date = j.Str("commit_date", j.Str("date"));
    p.commit = j.Str("commit");
    p.made = j.Str("made");
    p.program = std::max<int64_t>(0, j.Int("program", 0));
    const Json* files = j.Find("files");
    if (!files || files->type != Json::Array) { p.problem = "its manifest has no file list"; return false; }
    for (auto& f : files->arr) {
        ManifestFile mf;
        mf.path = f.Str("path");
        mf.bytes = (uint64_t)std::max<int64_t>(0, f.Int("bytes", 0));
        mf.sha256 = LowerA(f.Str("sha256"));
        // Every program file must carry its sha256 (64 hex digits): a payload file checked by CRC only is refused.
        bool hex = mf.sha256.size() == 64;
        for (char c : mf.sha256) hex = hex && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
        if (!hex) { p.problem = "its manifest gives no sha256 for " + mf.path; return false; }
        std::string norm, why;
        if (!SafeRelPath(mf.path, {}, norm, why) || norm.back() == '/') { p.problem = "its manifest names " + why; return false; }
        mf.path = norm;
        std::string key = FoldKey(norm);
        if (key == FoldKey("manifest.json")) continue;  // the manifest names itself in some builds: it is always ours anyway
        if (key == FoldKey("install.cfg") || key == FoldKey("setup.json") || key == FoldKey("uninstall.exe") || key == FoldKey(Narrow(kLauncherName)) ||
            key.rfind(FoldKey("packs/"), 0) == 0 || key.rfind(FoldKey(kYours), 0) == 0 || IsPrevious(key)) {
            p.problem = "its manifest names " + norm + ", which the setup writes itself";
            return false;
        }
        if (by_name.count(key)) { p.problem = "its manifest names " + norm + " twice"; return false; }
        by_name[key] = p.files.size();
        p.bytes += mf.bytes;
        p.files.push_back(std::move(mf));
    }
    p.count = p.files.size();
    int64_t said = j.Int("file_count", j.Int("count", -1));
    if (said >= 0 && (uint64_t)said != p.count) { p.problem = "its manifest says " + std::to_string(said) + " files but lists " + std::to_string(p.count); return false; }
    int64_t said_bytes = j.Int("bytes", -1);
    if (said_bytes >= 0 && (uint64_t)said_bytes != p.bytes) { p.problem = "its manifest's byte count differs from its files'"; return false; }
    return true;
}

bool SameFile(const std::wstring& p, uint64_t size, const std::string& sha256) {
    PathFacts pf = LookAtPath(p);
    if (!pf.exists || pf.dir || pf.reparse || pf.size != size) return false;
    HANDLE in = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) return false;
    Sha256 h;
    std::vector<uint8_t> b(1u << 20);
    bool ok = true;
    for (DWORD got = 0;;) {
        if (!ReadFile(in, b.data(), (DWORD)b.size(), &got, nullptr)) { ok = false; break; }
        if (got == 0) break;
        h.Update(b.data(), got);
    }
    CloseHandle(in);
    return ok && h.Hex() == sha256;
}

bool InstalledVersion(const std::wstring& target, Payload& out) {
    std::string text;
    std::map<std::string, size_t> names;
    out = Payload{};
    return HasMarker(target) && ReadSmallFile(Join(target, L"manifest.json"), text, 64u << 20) && ReadManifest(text, out, names);
}

bool KeptVersion(const std::wstring& target, Payload& out, std::string& why) {
    out = Payload{};
    why.clear();
    const std::wstring dir = Join(target, L"previous");
    std::string text;
    Payload now, self;
    if (!InstalledVersion(target, now) || !ReadSmallFile(Join(dir, L"manifest.json"), text, 64u << 20)) return false;
    std::map<std::string, size_t> names;
    if (!ReadManifest(text, out, names)) { why = "the kept version is damaged: " + out.problem; return false; }
    // Each of its files lies in the folder, or is the same in the version installed now.
    std::map<std::string, const ManifestFile*> here;
    for (auto& f : now.files) here[FoldKey(f.path)] = &f;
    for (auto& f : out.files) {
        auto h = here.find(FoldKey(f.path));
        if (h != here.end() && h->second->sha256 == f.sha256) continue;
        PathFacts pf = LookAtPath(Join(dir, Widen(f.path)));
        if (!pf.exists || pf.dir || pf.size != f.bytes) { why = "the kept version is not complete (" + f.path + ")"; return false; }
        out.to_write += f.bytes;
    }
    // (the setup's own files, uninstall.exe and the launcher, stay those of the program that runs)
    ReadPayload(ExePath(), self);
    out.exe = ExePath();
    out.exe_size = self.present ? self.offset : self.exe_size;
    out.folder = dir;
    out.present = true;
    return true;
}

std::vector<std::pair<std::string, std::string>> PartsAhead(const std::wstring& target, int64_t program, const std::set<std::string>& replaced) {
    std::map<std::string, Json> all;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(target, L"packs\\*.json").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            std::string text, err;
            Json j;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !ReadSmallFile(Join(target, L"packs\\" + std::wstring(fd.cFileName)), text, 256u << 20) ||
                !ParseJson(text, j, err) || j.type != Json::Object || j.Str("name").empty()) continue;
            const std::string name = j.Str("name");
            all[name] = std::move(j);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    std::set<std::string> ahead;
    for (bool more = true; more;) {
        more = false;
        for (auto& [name, r] : all) {
            if (ahead.count(name) || replaced.count(name) || r.Str("kind") == "units-mods") continue;
            bool it = r.Int("needs_program", 0) > program || (r.Str("group") == "hd" && ahead.count(r.Str("base")));
            if (const Json* q = r.Find("requires"); q && q->type == Json::Array)
                for (auto& x : q->arr) it = it || (x.type == Json::String && ahead.count(x.str));
            if (it) ahead.insert(name), more = true;
        }
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& n : ahead) out.emplace_back(n, Printable(all[n].Str("title", n)));
    return out;
}

// ---- Packs -------------------------------------------------------------------------------------------------------

// The largest file the setup holds in memory to undo a filter (the largest of the real set is about 90 MB).
constexpr uint64_t kMaxFilteredFile = 1ull << 30;

// The fields of pack.json this setup knows (format 1 and 2); any other is ignored and named once in the log.
const char* const kPackJsonFields[] = {"format", "name", "kind", "root", "made", "commit", "commit_date", "file_count", "bytes",
                                       "compression", "deflate_level", "filters", "group", "requires", "textures", "hd_pack",
                                       "full_bytes", "base", "units", "shared", "faction", "checked", "maps", "left_out", "mods",
                                       "files", "except_files", "product", "date", "source", "note", "notes", "count", "title", "label",
                                       // (what the packer checked or left to be made on the player's PC: for a reader of the pack)
                                       "game_models", "game_moves", "effect_pictures", "effect_builds", "stock_builds",
                                       "game_ground_checked", "maps_licence_checked", "maps_stock_heights", "maps_stock_data",
                                       "maps_stock_skeleton", "lab_only", "side_maps", "scenery", "ground_table", "ground_table_core",
                                       "ground_materials", "ground_materials_needed", "needs_program"};

// Reads and checks a pack as ui/tools/package.py `pack` writes it and `unpack` (install_zip, the reference) reads it:
// pack.json ("fapack 1" or "fapack 2", a known kind whose "root" is the kind's folder, a name usable as a file name,
// a known group), pack-files.json (every file with its size and sha256; in form 2 its filter, copy, reduced and hd
// fields), and the entries: below the root, safe names, exactly the listed files that are not copies, each of the
// listed size. `files` (may be null) receives every listed file in the listing's order (units-mods/MODS.json left
// out); `mods_json` (may be null) the text of a units-mods pack's MODS.json, which is merged rather than extracted.
static bool ValidatePack(ZipReader& z, PackInfo& info, Json* pack_json, std::vector<PackFile>* files, std::string* mods_json) {
    std::string err, text;
    const ZipEntry* pj = z.Find("pack.json");
    if (!pj) { info.problem = "It has no pack.json."; return false; }
    Json j;
    if (!z.ReadSmall(*pj, text, 1u << 20, err) || !ParseJson(text, j, err) || j.type != Json::Object) {
        info.problem = "Its pack.json cannot be read (" + err + ").";
        return false;
    }
    std::string format = j.Str("format");
    // ("fapack 3": form 2, and the least program it may lie beside. A setup before 1.2 knows no such field and would put it
    // beside an older program; the form it refuses.)
    if (format != "fapack 1" && format != "fapack 2" && format != "fapack 3") {
        info.problem = "Its format \"" + Printable(format) + "\" is not one this setup knows (fapack 1, 2, 3).";
        return false;
    }
    info.format = format == "fapack 1" ? 1 : 2;
    info.group = info.format == 2 ? j.Str("group") : "";
    if (info.group != "" && info.group != "hd" && info.group != "ultra") { info.problem = "Its group \"" + Printable(info.group) + "\" is not one this setup knows."; return false; }
    if (j.Find("needs_program") && (j.Int("needs_program", -1) < 0 || j.Int("needs_program", -1) > kProgram)) {
        info.problem = "It needs a newer FA Remastered than this one.";
        return false;
    }
    info.needs_program = j.Int("needs_program", 0);
    if ((format == "fapack 3") != (info.needs_program > 0)) { info.problem = "Its format and the program it needs do not fit."; return false; }
    info.base = j.Str("base");
    info.hd_pack = j.Str("hd_pack");
    // (words for a page: printable, cut short; the window falls back to the name, and to the kind's word)
    info.title = j.Str("title").size() <= 400 && !HasControl(j.Str("title")) ? j.Str("title") : "";
    info.label = Printable(j.Str("label"), 24);
    {
        std::string unknown;
        for (auto& kv : j.obj) {
            bool known = false;
            for (const char* k : kPackJsonFields) known = known || kv.first == k;
            if (!known) unknown += (unknown.empty() ? "" : ", ") + Printable(kv.first, 40);
        }
        if (!unknown.empty()) {
            // (once per pack and run: a pack is read when it is found and again when it is installed)
            static std::mutex m;
            static std::set<std::string> said;
            std::lock_guard<std::mutex> g(m);
            if (said.insert(j.Str("name") + "|" + unknown).second)
                Log("pack %s: pack.json fields this setup does not know (ignored): %s", Printable(j.Str("name")).c_str(), unknown.c_str());
        }
    }
    info.name = j.Str("name");
    info.kind = j.Str("kind");
    info.made = j.Str("made");
    info.commit = j.Str("commit");
    // The name becomes packs/<name>.json: package.py's rule, [A-Za-z0-9._ -]{1,80}, not starting or ending with a
    // space or a dot.
    bool name_ok = !info.name.empty() && info.name.size() <= 80 && info.name.front() != ' ' && info.name.front() != '.' &&
                   info.name.back() != ' ' && info.name.back() != '.';
    for (char c : info.name) name_ok = name_ok && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ' ');
    if (!name_ok) { info.problem = "Its name cannot be a file name (letters, digits, '-', '_', '.', space)."; return false; }
    // (packs/CON.json would be the console, not a file)
    if (IsDeviceName(info.name) || HasShortAlias(info.name)) { info.problem = "Its name is one Windows keeps for a device (" + info.name + ")."; return false; }
    if (std::find(kPackFolders.begin(), kPackFolders.end(), info.kind) == kPackFolders.end()) {
        info.problem = "Its kind \"" + info.kind + "\" is not one this setup knows.";
        return false;
    }
    const std::string root = j.Str("root");
    if (root != info.kind) { info.problem = "Its root \"" + root + "\" is not its kind's folder (" + info.kind + ")."; return false; }
    // pack-files.json: what each file must be.
    const ZipEntry* lf = z.Find("pack-files.json");
    if (!lf) { info.problem = "It has no pack-files.json."; return false; }
    Json lj;
    if (!z.ReadSmall(*lf, text, 32u << 20, err) || !ParseJson(text, lj, err) || lj.type != Json::Object || !lj.Find("files") ||
        lj.Find("files")->type != Json::Array) {
        info.problem = "Its pack-files.json cannot be read (" + err + ").";
        return false;
    }
    const bool form2 = info.format == 2, hd = info.group == "hd";
    const std::string mods_name = "units-mods/MODS.json";
    auto hex64 = [](const std::string& s) {
        if (s.size() != 64) return false;
        for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
        return true;
    };
    auto runnable = [](const std::string& norm) {
        // Art packs hold art and scripts of the game, never a program: a file that Windows would run is refused.
        static const char* ext[] = {".exe", ".dll", ".com", ".scr", ".bat", ".cmd", ".ps1", ".vbs", ".js", ".msi", ".lnk",
                                    ".pif", ".hta", ".cpl", ".wsf", ".wsh", ".jse", ".vbe", ".msc", ".url", ".reg"};
        std::string low = LowerA(norm);
        for (const char* x : ext) {
            size_t n = strlen(x);
            if (low.size() >= n && low.compare(low.size() - n, n, x) == 0) return true;
        }
        return false;
    };
    // 1. The listing, in its order; every check that needs no file's bytes (install_zip's order).
    std::vector<PackFile> all;
    std::map<std::string, size_t> by;        // exact path -> index in `all`
    std::set<std::string> folded;
    for (auto& f : lj.Find("files")->arr) {
        PackFile pf;
        pf.rel = f.Str("path");
        if (f.type != Json::Object || pf.rel.empty()) { info.problem = "A file of its pack-files.json has no path."; return false; }
        std::string norm, why;
        if (pf.rel.find('\\') != std::string::npos || HasControl(pf.rel) || !SafeRelPath(pf.rel, {root}, norm, why) || norm != pf.rel || norm.back() == '/') {
            info.problem = "It lists " + (why.empty() || why.find("outside maps/") != std::string::npos ? "a path outside its own folder " + root + "/ (" + Printable(pf.rel) + ")" : why) + ".";
            return false;
        }
        if (runnable(norm)) { info.problem = "It holds a program or script Windows would run (" + norm + ")."; return false; }
        if (!folded.insert(FoldKey(norm)).second) { info.problem = "It lists " + norm + " twice (perhaps only by upper and lower case)."; return false; }
        int64_t b = f.Int("bytes", -1);
        pf.sha256 = f.Str("sha256");
        if (b < 0 || !hex64(pf.sha256)) { info.problem = "Its pack-files.json gives " + norm + " no right bytes or sha256."; return false; }
        pf.bytes = (uint64_t)b;
        const bool f2 = f.Find("filter") || f.Find("copy_of") || f.Find("top_of") || f.Find("reduced");
        if (!form2 && f2) { info.problem = "Its " + norm + " carries fields of fapack 2 in a pack of fapack 1."; return false; }
        if (f.Find("filter")) {
            if (!FilterByName(f.Str("filter"), pf.filter)) { info.problem = "Its " + norm + " names the filter \"" + Printable(f.Str("filter"), 20) + "\", which this setup does not know."; return false; }
            int64_t h = f.Int("filter_header", -1);
            if ((h != 128 && h != 148) || (uint64_t)h > pf.bytes) { info.problem = "Its " + norm + ": filter_header is not a DDS header's length (128 or 148) within the file."; return false; }
            if (pf.bytes > kMaxFilteredFile) { info.problem = "Its " + norm + " is a filtered file larger than 1 GB."; return false; }
            pf.header = (uint32_t)h;
            if (f.Find("copy_of")) { info.problem = "Its " + norm + " is a copy with a filter."; return false; }
        }
        if (const Json* c = f.Find("copy_of")) {
            if (c->type != Json::String) { info.problem = "Its " + norm + ": copy_of is not a path."; return false; }
            pf.copy_of = c->str;
        }
        if (const Json* r = f.Find("reduced")) {
            if (hd || r->type != Json::Object || r->Int("full_bytes", -1) < 0 || !hex64(r->Str("full_sha256")) || r->Str("hd_pack").empty()) {
                info.problem = "Its " + norm + ": its reduced field is not right.";
                return false;
            }
            pf.reduced = true;
            pf.reduced_json = *r;
            pf.full_bytes = (uint64_t)r->Int("full_bytes", 0);
            pf.full_sha256 = r->Str("full_sha256");
        }
        if (f.Find("top_of") && !hd) { info.problem = "Its " + norm + ": top_of in a pack that is not an hd pack."; return false; }
        if (hd) {
            // <the file's path>.fatop, naming that file; the blob + the reduced file without its header = the original.
            pf.top_of = f.Str("top_of");
            std::string tn, tw;
            int64_t hb = f.Int("header_bytes", -1), rb = f.Int("reduced_bytes", -1), fb = f.Int("full_bytes", -1);
            pf.reduced_sha256 = f.Str("reduced_sha256");
            pf.full_sha256 = f.Str("full_sha256");
            if (pf.top_of.empty() || norm != pf.top_of + ".fatop" || !SafeRelPath(pf.top_of, {root}, tn, tw) || tn != pf.top_of) {
                info.problem = "Its " + norm + ": an hd entry is named <its file>.fatop and names that file in top_of.";
                return false;
            }
            if ((hb != 128 && hb != 148) || rb < 0 || fb < 0 || !hex64(pf.reduced_sha256) || !hex64(pf.full_sha256) || pf.bytes < (uint64_t)hb ||
                (uint64_t)fb != pf.bytes + (uint64_t)rb - (uint64_t)hb) {
                info.problem = "Its " + pf.top_of + ": its blob (" + std::to_string(pf.bytes) + " bytes) and its reduced file do not make the original's size.";
                return false;
            }
            if (pf.bytes > kMaxFilteredFile) { info.problem = "Its " + norm + " is a blob larger than 1 GB."; return false; }
            pf.header_bytes = (uint32_t)hb;
            pf.reduced_bytes = (uint64_t)rb;
            pf.full_bytes = (uint64_t)fb;
        }
        by[pf.rel] = all.size();
        all.push_back(std::move(pf));
    }
    // A copy names another file of this pack that has bytes of its own (not a copy, not itself), of the same size and
    // sha256; it is written from that file.
    for (auto& pf : all) {
        if (pf.copy_of.empty()) continue;
        auto it = by.find(pf.copy_of);
        if (it == by.end() || !all[it->second].copy_of.empty() || pf.copy_of == pf.rel) {
            info.problem = "Its " + pf.rel + ": copy_of \"" + Printable(pf.copy_of) + "\" names no file of this pack with bytes of its own.";
            return false;
        }
        const PackFile& src = all[it->second];
        if (src.bytes != pf.bytes || src.sha256 != pf.sha256) { info.problem = "Its " + pf.rel + ": copy_of " + pf.copy_of + " has another size or sha256."; return false; }
    }
    // 2. The entries: exactly the listed files that are not copies, each of the listed size.
    std::set<std::string> names;
    size_t holders = 0;
    for (auto& pf : all) holders += pf.copy_of.empty() ? 1 : 0;
    const auto& es = z.Entries();
    for (size_t k = 0; k < es.size(); ++k) {
        const ZipEntry& e = es[k];
        if (e.name == "pack.json" || e.name == "pack-files.json") continue;
        std::string norm, why;
        if (e.name.find('\\') != std::string::npos) { info.problem = "It holds a name with a backslash (" + Printable(e.name) + ")."; return false; }
        if (!SafeRelPath(e.name, {root}, norm, why)) {
            info.problem = "It holds " + (why.find("outside maps/") != std::string::npos ? "a path outside its own folder " + root + "/ (" + Printable(e.name) + ")" : why) + ".";
            return false;
        }
        if (e.flags & 1) { info.problem = "It holds an encrypted file (" + e.name + ")."; return false; }
        if (runnable(norm)) { info.problem = "It holds a program or script Windows would run (" + e.name + ")."; return false; }
        if (e.method != 0 && e.method != 8) { info.problem = "It holds a file compressed in a way the setup does not read (" + e.name + ")."; return false; }
        if (e.IsDir()) continue;
        if (!names.insert(FoldKey(norm)).second) { info.problem = "It holds " + norm + " twice."; return false; }
        auto it = by.find(e.name);
        if (it == by.end() || !all[it->second].copy_of.empty()) { info.problem = "Its entries are not the ones pack-files.json lists (" + Printable(e.name) + " is not listed)."; return false; }
        PackFile& pf = all[it->second];
        if (pf.bytes != e.usize) { info.problem = "Its " + e.name + " differs in size from pack-files.json."; return false; }
        pf.entry = k;
    }
    if (names.size() != holders) { info.problem = "Its entries are not the ones pack-files.json lists (a listed file is missing)."; return false; }
    // 3. MODS.json (merged, not extracted: its sha256 checked here); the counts; what is handed on.
    uint64_t count = 0, bytes = 0;
    for (auto& pf : all) {
        if (pf.rel == mods_name) {
            if (info.kind != "units-mods" || pf.entry == SIZE_MAX || pf.filter != FilterKind::None) { info.problem = "It holds a MODS.json that is not a units-mods pack's own file."; return false; }
            // (merged rather than extracted, so its sha256 is checked here: the text merged is the one listed)
            std::string mtext;
            if (!z.ReadSmall(es[pf.entry], mtext, 64u << 20, err)) { info.problem = "Its MODS.json cannot be read (" + err + ")."; return false; }
            Sha256 mh;
            mh.Update((const uint8_t*)mtext.data(), mtext.size());
            if (mh.Hex() != pf.sha256) { info.problem = "Its MODS.json is not the one pack-files.json lists (sha256)."; return false; }
            if (mods_json) *mods_json = std::move(mtext);
            continue;
        }
        ++count;
        bytes += hd ? pf.full_bytes : pf.bytes;
    }
    // pack.json's own counts, for format 1 as package.py writes them (file_count counts MODS.json, bytes does not).
    // (Format 2's reference, install_zip, does not check them: neither does the setup.)
    if (!form2) {
        int64_t want_count = j.Int("file_count", -1), want_bytes = j.Int("bytes", -1);
        if (want_count >= 0 && (uint64_t)want_count != all.size()) {
            info.problem = "Its pack.json says " + std::to_string(want_count) + " files, but it holds " + std::to_string(all.size()) + ".";
            return false;
        }
        if (want_bytes >= 0 && (uint64_t)want_bytes != bytes) {
            info.problem = "Its pack.json says " + std::to_string(want_bytes) + " bytes, but its files hold " + std::to_string(bytes) + ".";
            return false;
        }
    }
    if (hd && !PackName(info.base)) { info.problem = "It is an hd pack that names no base pack."; return false; }
    info.count = count;
    info.bytes = bytes;
    if (files) {
        files->clear();
        for (auto& pf : all)
            if (pf.rel != mods_name) files->push_back(std::move(pf));
    }
    if (pack_json) *pack_json = std::move(j);
    return true;
}

// A pack's name (pack.json's), by unpack's rule: letters, digits, '.', '_', '-' and space, 1 to 80, not beginning or
// ending with a space or a dot. It may hold spaces ("Maps SETONS_R").
bool PackName(const std::string& n) {
    if (n.empty() || n.size() > 80 || n.front() == ' ' || n.front() == '.' || n.back() == ' ' || n.back() == '.') return false;
    for (char c : n) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) && c != '.' && c != '_' && c != '-' && c != ' ') return false;
    // (packs/CON.json would be the console)
    return !IsDeviceName(n) && !HasShortAlias(n);
}

std::wstring KindWords(const std::string& kind) {
    if (kind == "maps") return L"Maps";
    if (kind == "units") return L"Units";
    if (kind == "units-faf") return L"FAF units";
    if (kind == "units-mods") return L"Mod units";
    return Widen(kind);
}

bool ReadPackFiles(ZipReader& z, PackInfo& info, std::vector<PackFile>& files) { return ValidatePack(z, info, nullptr, &files, nullptr); }

bool EntryIsRight(ZipReader& z, const PackFile& f, std::vector<uint8_t>& buf) {
    Sha256 h;
    std::string why;
    const ZipEntry& e = z.Entries()[f.entry];
    if (f.filter == FilterKind::None) return z.Extract(e, [&](const uint8_t* d, size_t n) { h.Update(d, n); return true; }, why) && h.Hex() == f.sha256;
    Unfilter u;
    u.Begin(f.filter, f.header, f.bytes, buf);
    if (!z.Extract(e, [&](const uint8_t* d, size_t n) { return u.Feed(d, n); }, why) || !u.Complete()) return false;
    h.Update(buf.data(), (size_t)f.bytes);
    return h.Hex() == f.sha256;
}

bool StampOf(const std::wstring& p, FileStamp& s) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
    s.bytes = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    s.written = ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    return true;
}

PackInfo ScanPack(const std::wstring& path) {
    PackInfo info;
    info.path = path;
    info.file = Narrow(LeafName(path));
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) info.file_size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    ZipReader z;
    std::string err;
    if (!z.Open(path, 0, 0, err)) { info.problem = "The file " + err + "."; return info; }
    info.ok = ValidatePack(z, info, nullptr, nullptr, nullptr);
    return info;
}

std::vector<PackInfo> FindPacks(const std::wstring& folder) {
    std::vector<std::wstring> paths;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(folder, L"*.fapack").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) paths.push_back(Join(folder, fd.cFileName)); } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    std::sort(paths.begin(), paths.end());
    std::vector<PackInfo> r;
    for (auto& p : paths) r.push_back(ScanPack(p));
    return r;
}

// ---- The install folder ------------------------------------------------------------------------------------------

std::wstring DefaultInstallFolder() { return Join(KnownFolder(0), L"Programs\\FA Remastered"); }
std::wstring DefaultSettingsFolder() { return Join(KnownFolder(0), L"FA Remastered"); }

namespace {

// The real location of an existing folder, links and junctions followed, without the \\?\ prefix.
std::wstring FinalPathOf(const std::wstring& dir) {
    HANDLE h = CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::wstring buf(32768, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, buf.data(), (DWORD)buf.size(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (n == 0 || n >= buf.size()) return {};
    buf.resize(n);
    return FullPath(buf);  // (FullPath takes the \\?\ and \\?\UNC\ prefixes off)
}

std::wstring KnownFolderPath(const KNOWNFOLDERID& id) {
    PWSTR s = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &s)) && s) r = s;
    if (s) CoTaskMemFree(s);
    return FullPath(r);
}

// A path as Windows will reach it: the deepest part that exists resolved through its links (a junction, a subst'ed
// drive) and the rest added again, so that every refusal compares real places.
std::wstring RealPath(const std::wstring& p) {
    std::wstring full = FullPath(p), d = full, rest;
    while (!d.empty() && !IsDir(d)) {
        std::wstring up = Parent(d);
        if (up == d || up.empty()) return full;
        rest = LeafName(d) + (rest.empty() ? L"" : L"\\" + rest);
        d = up;
    }
    std::wstring f = FinalPathOf(d);
    if (f.empty()) return full;
    return rest.empty() ? f : Join(f, rest);
}

}  // namespace

std::string CheckTarget(const std::wstring& target_in, const FafCheck& faf) {
    if (target_in.empty()) return "Choose a folder to install into.";
    std::wstring raw = target_in;
    for (auto& c : raw) if (c == L'/') c = L'\\';
    if (raw.rfind(L"\\\\.\\", 0) == 0 || Lower(raw).rfind(L"\\\\?\\globalroot", 0) == 0) return "Choose a folder, not a device path.";
    if (target_in.find(L'\0') != std::wstring::npos) return "Choose a full folder path, with its drive.";
    const std::wstring t = RealPath(target_in);
    bool drive = t.size() >= 3 && t[1] == L':' && t[2] == L'\\';
    bool unc = t.size() > 2 && t[0] == L'\\' && t[1] == L'\\';
    if (!drive && !unc) return "Choose a full folder path, with its drive.";
    if (drive && t.size() <= 3) return "Choose a folder, not the root of a drive.";
    if (unc) {
        // (\\server\share is the root of a share: a folder inside it is needed)
        size_t parts = 0;
        for (size_t i = 2; i < t.size(); ++i) if (t[i] == L'\\') ++parts;
        if (parts < 2) return "Choose a folder, not the root of a network share.";
    }
    if (IsFile(t)) return "That is a file, not a folder.";
    if (!faf.game.empty() && IsInside(t, RealPath(faf.game))) return "This folder is inside the game's folder, which FA Remastered never writes to.";
    if (!faf.faf.empty() && IsInside(t, RealPath(faf.faf))) return "This folder is inside FAF's folder, which FA Remastered never writes to.";
    if (IsInside(t, KnownFolderPath(FOLDERID_Windows))) return "This folder is inside Windows' own folder.";
    if (IsInside(t, RealPath(DefaultSettingsFolder()))) return "This is FA Remastered's settings folder; choose another for the program.";
    // The setup runs with the user's own rights and never asks for more: Program Files cannot be written that way.
    for (auto* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86}) {
        std::wstring pf = KnownFolderPath(*id);
        if (!pf.empty() && IsInside(t, pf) && !IsElevated())
            return "Program Files needs administrator rights, and this setup installs for you alone: choose a folder of your own, such as the one proposed.";
    }
    // The user's own folders are not a program's folder themselves (a folder inside one is fine).
    for (auto* id : {&FOLDERID_Profile, &FOLDERID_Documents, &FOLDERID_Desktop, &FOLDERID_Downloads, &FOLDERID_LocalAppData,
                     &FOLDERID_RoamingAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_UserProgramFiles, &FOLDERID_SkyDrive, &FOLDERID_Public}) {
        std::wstring k = KnownFolderPath(*id);
        if (!k.empty() && Lower(k) == Lower(t)) return "This is one of your own folders (" + Narrow(LeafName(k)) + "): choose a folder of its own for FA Remastered inside it.";
    }
    // A folder with other things in it, and no install of FA Remastered, is not used: nothing in it could be told
    // apart from what an install would replace. (The window adds a folder "FA Remastered" when you browse.)
    // A folder an earlier run of the setup left half done (its work folder with a journal) is the setup's to put right
    // first: the caller recovers it under the lock, then asks again (AfterRecovery).
    TargetState st = LookAtTarget(t);
    if (st.exists && !st.empty && !st.ours && !st.needs_recovery)
        return "This folder holds other things and no install of FA Remastered: choose an empty or new folder.";
    return {};
}

// An earlier install is ONLY a folder whose setup.json parses and carries the setup's own marker ("setup": 1 and
// "product": "FA Remastered", which SetupRecord writes). A manifest.json or packs\*.json alone proves nothing: many
// programs write files of those names.
bool HasMarker(const std::wstring& target, std::string* date) {
    std::string text, err;
    Json j;
    if (!ReadSmallFile(Join(target, L"setup.json"), text, 16u << 20) || !ParseJson(text, j, err) || j.type != Json::Object) return false;
    if (j.Int("setup", 0) != 1 || j.Str("product") != "FA Remastered") return false;
    if (date) *date = j.Str("date");
    return true;
}

// The setup's own leftovers in a folder that is otherwise empty: its work folder and its download folder, each known
// by the marker file the setup writes into it.
bool OwnWorkFolder(const std::wstring& dir) { return IsFile(Join(dir, kWorkMarker)); }

// (`but`: a file of this name does not count)
static bool EmptyFolder(const std::wstring& dir, const std::wstring& but = {}) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(dir, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool empty = true;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (but.empty() || Lower(fd.cFileName) != Lower(but) || (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) empty = false;
    } while (empty && FindNextFileW(f, &fd));
    FindClose(f);
    return empty;
}

// The name under which this program's own file is put aside where a recovery replaces it while it runs (RecoverWork).
const wchar_t kOldSelf[] = L".fa-setup-old.exe";
// Whether a file is the setup's own program, of any version: what an uninstaller leaves behind, since it cannot delete itself
// while it runs. Known by the original file name in its version information.
static bool OwnProgram(const std::wstring& p) {
    const PathFacts f = LookAtPath(p);
    std::string b;
    if (!f.exists || f.dir || f.reparse || f.size < 4096 || !ReadSmallFile(p, b, 8u << 20) || b.compare(0, 2, "MZ") != 0) return false;
    const wchar_t name[] = L"OriginalFilename\0FARemasteredSetup.exe";  // (the key and its value, as the resource holds them)
    return b.find(std::string((const char*)name, sizeof name)) != std::string::npos;
}
// The names it has in an install.
static bool OwnProgramName(const std::wstring& n) { return Lower(n) == L"uninstall.exe" || Lower(n) == Lower(kLauncherName); }

// The work folder's marker while it is being written (WriteSmallFile): alone in the folder, the run ended right there.
static std::wstring MarkerBegun() { return std::wstring(kWorkMarker) + L".fa-setup-new"; }

TargetState LookAtTarget(const std::wstring& target) {
    TargetState s;
    s.exists = IsDir(target);
    if (!s.exists) return s;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(target, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            std::wstring p = Join(target, n);
            if (Lower(n) == L".fa-setup-work" && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                OwnWorkFolder(p)) {
                // (the setup's own work folder; with a journal, an earlier run was stopped while putting files in place)
                if (IsFile(Join(p, L"journal"))) s.needs_recovery = true;
                continue;
            }
            if (Lower(n) == L".fa-setup-work.lock") continue;
            // (an empty one, or one whose marker was being written: the power went there; it is cleared with the run)
            if (Lower(n) == L".fa-setup-work" && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && EmptyFolder(p, MarkerBegun())) continue;
            if (Lower(n) == kOldSelf && !(fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) continue;
            // (the uninstaller of an earlier install, left behind by its own removal)
            if (OwnProgramName(n) && OwnProgram(p)) continue;
            // (the player's own files an earlier install put aside: they stay after its removal, and do not stand in the way)
            if (Lower(n) + L"/" == Widen(kYours) && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (Lower(n) == L"packs" && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                // (a packs folder that holds only the setup's own download folder)
                bool only = true;
                WIN32_FIND_DATAW g;
                HANDLE h = FindFirstFileExW(Join(p, L"*").c_str(), FindExInfoBasic, &g, FindExSearchNameMatch, nullptr, 0);
                if (h != INVALID_HANDLE_VALUE) {
                    do {
                        std::wstring m = g.cFileName;
                        if (m == L"." || m == L"..") continue;
                        if (!(Lower(m) == L"download" && OwnWorkFolder(Join(p, m)))) only = false;
                    } while (only && FindNextFileW(h, &g));
                    FindClose(h);
                }
                if (only) continue;
            }
            s.empty = false;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    s.ours = HasMarker(target, &s.old_date);
    return s;
}

uint64_t FreeBytes(const std::wstring& target) {
    std::wstring d = FullPath(target);
    while (!d.empty() && !IsDir(d)) {
        std::wstring p = Parent(d);
        if (p == d) break;
        d = p;
    }
    ULARGE_INTEGER avail{}, total{}, free{};
    if (d.empty()) return 0;
    std::wstring q = d;
    if (q.back() != L'\\') q += L'\\';
    if (!GetDiskFreeSpaceExW(q.c_str(), &avail, &total, &free)) return 0;
    return avail.QuadPart;
}

// ---- What an earlier install of the folder wrote -----------------------------------------------------------------

namespace {

struct Known {
    std::map<std::string, std::string> ours;                    // FoldKey(path) -> path, every file the setup wrote before
    std::map<std::string, std::set<std::string>> owners;        // FoldKey(path) -> which records list it ("payload", "pack:<name>", "setup")
    std::vector<std::string> old_payload;                       // the earlier manifest's files
    std::map<std::string, std::vector<std::string>> old_packs;  // pack name -> its files
    std::vector<std::string> pack_records;                      // packs/<name>.json files there now
    std::vector<std::wstring> shortcuts;
    bool registry = false;
    bool any = false;
    bool removing = false;                                      // an uninstall stopped half way: setup.json lists what may still be there
    uint64_t ignored = 0;  // record entries that fail the path checks: never touched
};

void AddKnown(Known& k, const std::string& p, const std::string& owner) {
    std::string norm, why;
    if (SafeRelPath(p, {}, norm, why) && norm.back() != '/') {
        k.ours[FoldKey(norm)] = norm;
        k.owners[FoldKey(norm)].insert(owner);
    }
}

// The files a record names, each passing the same checks as a pack's entry (relative, no "..", no drive, no device
// name, no empty part); any other is logged, counted and never touched.
std::vector<std::string> FileList(const Json* a, uint64_t& ignored) {
    std::vector<std::string> r;
    if (!a || a->type != Json::Array) return r;
    for (auto& f : a->arr) {
        std::string p = f.type == Json::String ? f.str : f.Str("path");
        std::string norm, why;
        if (!HasControl(p) && SafeRelPath(p, {}, norm, why) && norm.back() != '/') r.push_back(norm);
        else if (!p.empty()) { ++ignored; Log("record entry ignored: %s (%s)", p.c_str(), why.c_str()); }
    }
    return r;
}

// A program or library of an install that runs now (or is held so that it cannot be replaced); "" when none does.
std::string RunningHere(const std::wstring& target, const Known& k) {
    const std::wstring self = Lower(FullPath(ExePath()));
    for (auto& [key, rel] : k.ours) {
        const std::wstring p = FullPath(Join(target, Widen(rel))), low = Lower(p);
        if (low.size() < 4 || (low.compare(low.size() - 4, 4, L".exe") != 0 && low.compare(low.size() - 4, 4, L".dll") != 0) || low == self) continue;
        if (IsFile(p) && RunsNow(p)) return rel;
    }
    return {};
}

Known ReadKnown(const std::wstring& target) {
    Known k;
    std::string text, err;
    Json j;
    // Nothing is ours unless setup.json carries the marker: then its own lists, the manifest of our product and the
    // packs' records are read.
    if (!ReadSmallFile(Join(target, L"setup.json"), text, 16u << 20) || !ParseJson(text, j, err) || j.type != Json::Object ||
        j.Int("setup", 0) != 1 || j.Str("product") != "FA Remastered") {
        if (IsFile(Join(target, L"manifest.json")) || IsFile(Join(target, L"setup.json")))
            Log("%s holds a manifest.json or setup.json without the setup's marker: not an install of FA Remastered, nothing of it is touched",
                Narrow(target).c_str());
        // (an uninstaller left behind by its own removal: ours to replace, though no install is here any more)
        for (const wchar_t* n : {L"uninstall.exe", kLauncherName})
            if (OwnProgram(Join(target, n))) AddKnown(k, Narrow(n), "setup");
        return k;
    }
    k.any = true;
    for (auto& p : FileList(j.Find("files"), k.ignored)) AddKnown(k, p, "setup");
    AddKnown(k, "setup.json", "setup");
    if (const Json* s = j.Find("shortcuts"); s && s->type == Json::Array)
        for (auto& v : s->arr) {
            if (v.type != Json::String || HasControl(v.str)) { ++k.ignored; Log("record entry ignored: a shortcut with a control character"); continue; }
            k.shortcuts.push_back(Widen(v.str));
        }
    if (const Json* r = j.Find("registry"); r && r->type == Json::Bool) k.registry = r->b;
    // (an uninstall that stopped half way: its list has every file; the manifest and the packs' records say nothing now)
    if (const Json* r = j.Find("removing"); r && r->type == Json::Bool && r->b) {
        k.removing = true;
        Log("%s: an uninstall was stopped half way: no pack counts as installed", Narrow(target).c_str());
        return k;
    }
    Json m;
    if (ReadSmallFile(Join(target, L"manifest.json"), text, 64u << 20) && ParseJson(text, m, err) && m.type == Json::Object) {
        if (m.Str("product") == "FA Remastered") {
            k.old_payload = FileList(m.Find("files"), k.ignored);
            for (auto& f : k.old_payload) AddKnown(k, f, "payload");
        } else {
            Log("manifest.json is not FA Remastered's (no \"product\"): its list is not used");
        }
        AddKnown(k, "manifest.json", "payload");
        AddKnown(k, "install.cfg", "setup");
        AddKnown(k, "uninstall.exe", "setup");
        AddKnown(k, Narrow(kLauncherName), "setup");
    }
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(target, L"packs\\*.json").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::string file = Narrow(fd.cFileName);
            Json pj;
            if (!ReadSmallFile(Join(target, L"packs\\" + std::wstring(fd.cFileName)), text, 64u << 20) || !ParseJson(text, pj, err) ||
                pj.type != Json::Object || (pj.Str("format") != "fapack 1" && pj.Str("format") != "fapack 2")) {
                Log("packs/%s is not a pack's record: not used", file.c_str());
                continue;
            }
            std::string name = pj.Str("name", file.substr(0, file.size() - 5));
            k.old_packs[name] = FileList(pj.Find("files"), k.ignored);
            for (auto& p : k.old_packs[name]) AddKnown(k, p, "pack:" + name);
            k.pack_records.push_back("packs/" + file);
            AddKnown(k, "packs/" + file, "setup");
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return k;
}

struct Item {
    // CopyOf: a pack's copy, written from another item's new file. Rebuild: an hd pack's file, its blob + the reduced
    // file without its header (from another item's new file, or from the installed file at its place). FromDisk: a
    // program file from another place of the install folder (`src`): the kept version's, or into it.
    enum Kind { FromPayload, FromPack, Generated, CopySelf, Remove, CopyOf, Rebuild, FromDisk } kind = Generated;
    int source = -1;           // -1 the payload, else the pack's index
    size_t entry = 0;          // the entry's index in its zip
    std::string rel;           // forward slashes
    std::string sha256;        // the manifest's or pack-files.json's hash (a Rebuild: the original's)
    std::string content;       // generated files
    uint64_t bytes = 0;
    std::wstring dest, tmp, backup, src;
    bool placed = false;       // the new file is at its place
    FilterKind filter = FilterKind::None;
    uint32_t header = 0;       // the filter's DDS header length
    size_t from = SIZE_MAX;    // CopyOf: the item it copies; Rebuild: the item holding the reduced file (SIZE_MAX: the
                               // installed file at its place)
    bool no_place = false;     // written as a source only (a reduced file rebuilt in the same run): never put in place
    // Rebuild: the blob's size and sha256, the DDS header's length, the reduced file's size and sha256.
    uint64_t blob_bytes = 0, reduced_bytes = 0;
    std::string blob_sha256, reduced_sha256;
    uint32_t header_bytes = 0;
};

Json JStr(const std::string& s) { Json j; j.type = Json::String; j.str = s; return j; }
Json JNum(uint64_t v) { Json j; j.type = Json::Number; j.whole = true; j.i = (int64_t)v; j.num = (double)v; return j; }
// An object's field set: the last of its name replaced (the one a reader takes), else added at the end.
void SetField(Json& o, const std::string& k, Json v) {
    for (auto it = o.obj.rbegin(); it != o.obj.rend(); ++it)
        if (it->first == k) { it->second = std::move(v); return; }
    o.obj.emplace_back(k, std::move(v));
}

// ---- One run per folder; the work folder and its journal ---------------------------------------------------------
//
// A run works in <target>\.fa-setup-work (marked by a file inside it, so that a later run knows it is the setup's).
// The commit's journal there is a record of what was done, one step at a time, never a plan to infer from:
//   FA Remastered setup journal 2         (the first line: another form is not followed)
//   root\t<folder>                        the install folder, second line (it may lie elsewhere when the journal is read)
//   mkdir\t<folder>                       a folder the run made (inside the install folder)
//   backup\t<k>\t<dest>\t<work>\o<i>      step k is about to move the old file into the work folder
//   place\t<k>\t<work>\n<i>\t<dest>       step k is about to move the new file to its place
//   done\t<k>                             step k happened
//   undone\t<k>                           step k was undone (or did not happen: its rename failed)
//   complete                              every step happened: the backups may go
// Each step's line is on disk (flushed) before its rename, and with it the "done" of the step before, so that at
// most the last step is in flight. A rollback in the process writes "undone" for each step it undoes. A later run
// that finds a journal without "complete" undoes exactly the steps that are done and not undone, newest first, and
// the one in flight by what is on disk for that step alone; it writes "undone" too, so that a second recovery after
// a failed one goes on where it stopped. Every path in a line is checked first: the work folder's own files are
// n<digits> and o<digits> directly in it, every other path lies really inside the install folder (no link or
// junction on its way) and outside the work folder; a line that fails is ignored and logged. A work folder without a
// journal is from before the commit (new files only), and is cleared.

const wchar_t kWorkName[] = L".fa-setup-work";
const char kJournalHead[] = "FA Remastered setup journal 2";
const char kBusy[] = "Another FA Remastered setup is working on this folder: let it finish, then run this one again.";

}  // namespace

FolderLock::~FolderLock() { Release(); }

bool FolderLock::Take(const std::wstring& target) {
    // (the name is the folder's real place: two spellings of one folder, a junction or a subst'ed drive, are one lock)
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : Lower(RealPath(target))) { h ^= (uint64_t)c; h *= 1099511628211ull; }
    wchar_t name[96];
    swprintf(name, 96, L"Global\\FARemasteredSetup-%016llx", (unsigned long long)h);
    mutex_ = CreateMutexW(nullptr, FALSE, name);
    if (!mutex_) {
        swprintf(name, 96, L"Local\\FARemasteredSetup-%016llx", (unsigned long long)h);
        mutex_ = CreateMutexW(nullptr, FALSE, name);
    }
    if (mutex_) {
        DWORD w = WaitForSingleObject(mutex_, 0);
        if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) { CloseHandle(mutex_); mutex_ = nullptr; return Refuse(true, kBusy); }
        owned_ = true;
    }
    return TakeFile(target);
}

bool FolderLock::TakeFile(const std::wstring& target) {
    if (file_ != INVALID_HANDLE_VALUE || !IsDir(target)) return true;
    const std::wstring p = Join(target, kLockName);
    // A lock file that is a link, a junction, a folder or a second name of another file is never opened: it is not the
    // setup's (a link opened with DELETE_ON_CLOSE could take what it names along).
    PathFacts f = LookAtPath(p);
    if (f.exists && (f.reparse || f.dir || f.links > 1)) {
        Log("lock: %s is a link, a folder or a second name of a file: not the setup's own lock file; the folder is not used", Narrow(p).c_str());
        return Refuse(false, "The folder " + Narrow(target) + " cannot be used: its " + Narrow(kLockName) + " is a link or a folder, not the setup's own file.");
    }
    file_ = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    // Any failure is a refusal: never a run without the lock.
    if (file_ == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        Log("lock: %s cannot be opened (error %lu)", Narrow(p).c_str(), e);
        if (e == ERROR_SHARING_VIOLATION) return Refuse(true, kBusy);
        return Refuse(false, "The folder " + Narrow(target) + " cannot be written (error " + std::to_string(e) + "): look whether the drive is full or write-protected, or a virus scanner blocks it.");
    }
    return true;
}

void FolderLock::Release() {
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    file_ = INVALID_HANDLE_VALUE;
    if (mutex_) {
        if (owned_) ReleaseMutex(mutex_);
        CloseHandle(mutex_);
    }
    mutex_ = nullptr;
    owned_ = false;
}

namespace {

class Journal {
public:
    ~Journal() { Close(); }
    // A new journal (CREATE_NEW: never over another), or an existing one to append to (a recovery's "undone" lines).
    bool Open(const std::wstring& path, bool append = false) {
        h_ = CreateFileW(path.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr, append ? OPEN_EXISTING : CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        return h_ != INVALID_HANDLE_VALUE;
    }
    bool IsOpen() const { return h_ != INVALID_HANDLE_VALUE; }
    // false when the line could not be written (and, with flush, put on the disk).
    bool Line(const std::string& s, bool flush = false) {
        if (h_ == INVALID_HANDLE_VALUE) return false;
#ifdef FAS_TEST_HOOKS
        // FAR_SETUP_TEST_JOURNAL=<line's beginning>|lost (it cannot be written) or |kept (written, and the drive says it was not)
        wchar_t v[256] = {};
        const DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_TEST_JOURNAL", v, 256);
        const std::string t_ = n && n < 256 ? Narrow(std::wstring(v, n)) : "";
        const size_t bar = t_.find('|');
        const bool planned = bar != std::string::npos && s.compare(0, bar, t_, 0, bar) == 0;
        if (planned && t_.substr(bar + 1) == "lost") { Log("TEST (FAR_SETUP_TEST_JOURNAL): not written: %s", s.c_str()); SetLastError(ERROR_WRITE_FAULT); return false; }
#endif
        // (a line that failed half way is spoiled first, so that this one is not joined to it and lost)
        std::string t = (broken_ ? "\tcut\n" : "") + s + "\n";
        DWORD w = 0;
        bool ok = WriteFile(h_, t.data(), (DWORD)t.size(), &w, nullptr) && w == t.size();
        broken_ = !ok;
        if (flush) ok = FlushFileBuffers(h_) && ok;
#ifdef FAS_TEST_HOOKS
        if (planned) { Log("TEST (FAR_SETUP_TEST_JOURNAL): written, and said not to be: %s", s.c_str()); SetLastError(ERROR_WRITE_FAULT); return false; }
#endif
        return ok;
    }
    void Close() {
        if (h_ != INVALID_HANDLE_VALUE) { FlushFileBuffers(h_); CloseHandle(h_); }
        h_ = INVALID_HANDLE_VALUE;
    }

private:
    bool broken_ = false;  // (the last line could not be written whole)
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

// A file of the work folder by its own rule: directly in it, named <letter><digits>.
bool WorkChild(const std::wstring& p, const std::wstring& work, wchar_t letter) {
    if (Lower(Parent(FullPath(p))) != Lower(FullPath(work))) return false;
    std::wstring n = LeafName(p);
    if (n.size() < 2 || n.size() > 12 || n[0] != letter) return false;
    for (size_t i = 1; i < n.size(); ++i) if (n[i] < L'0' || n[i] > L'9') return false;
    return true;
}

// A path of the install folder a journal line may touch: really inside it (no link or junction on the way, none at the
// end), not the work folder or in it, not the lock file.
bool JournalPathOk(const std::wstring& p, const std::wstring& target, const std::wstring& work) {
    if (p.empty() || HasControl(Narrow(p))) return false;
    std::wstring f = FullPath(p);
    if (!IsInside(f, target) || Lower(f) == Lower(FullPath(target)) || IsInside(f, work)) return false;
    if (Lower(LeafName(f)) == Lower(std::wstring(kLockName))) return false;
    return ReallyInside(f, target);
}

struct JournalStep {
    std::string kind;          // "backup" or "place"; "mkdir" for a folder (k = 0)
    uint64_t k = 0;
    std::wstring a, b;         // backup: dest, copy; place: new, dest; mkdir: the folder
    int state = 0;             // 0 in flight, 1 done, 2 undone
};

// Reads a journal into its records, in the order written. Only whole lines count (a line cut by a crash is not one);
// any line that fails the checks is ignored and logged. False: not a journal of this form.
bool ReadJournal(const std::string& text, const std::wstring& target, const std::wstring& work, std::vector<JournalStep>& out, bool& complete) {
    complete = false;
    out.clear();
    std::map<uint64_t, size_t> by_k;
    size_t p = 0, n = 0;
    bool head = false;
    // (the install may lie elsewhere now: another drive letter, a renamed folder. What lay in it then is looked for in it
    // now; the checks below hold for the path that comes of it)
    std::wstring root;
    auto here = [&](const std::string& path) {
        const std::wstring f = FullPath(Widen(path));
        if (root.empty() || f.size() <= root.size() || Lower(f.substr(0, root.size())) != Lower(root) || f[root.size()] != L'\\') return Lower(f) == Lower(root) ? FullPath(target) : f;
        return Join(FullPath(target), f.substr(root.size() + 1));
    };
    // (the first step's copy lies in the work folder, and that in the folder meant; the journal's second line says it too, for
    // one that stopped before any step)
    auto root_of_steps = [&] {
        for (size_t q = 0, e; (e = text.find('\n', q)) != std::string::npos; q = e + 1) {
            const bool b = text.compare(q, 7, "backup\t") == 0;
            if (!b && text.compare(q, 6, "place\t") != 0) continue;
            const size_t t2 = text.find('\t', q + (b ? 7 : 6)), t3 = t2 < e ? text.find('\t', t2 + 1) : std::string::npos;
            if (t3 == std::string::npos || t3 > e) return;
            const std::wstring w = Parent(FullPath(Widen(b ? text.substr(t3 + 1, e - t3 - 1) : text.substr(t2 + 1, t3 - t2 - 1))));
            if (Lower(LeafName(w)) == Lower(std::wstring(kWorkName))) root = Parent(w);
            return;
        }
    };
    root_of_steps();
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) break;  // (the last line has no end: it was being written)
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (n++ == 0) {
            if (line != kJournalHead) return false;
            head = true;
            continue;
        }
        if (n == 2 && line.rfind("root\t", 0) == 0) {
            if (root.empty()) root = FullPath(Widen(line.substr(5)));
            while (!root.empty() && root.back() == L'\\') root.pop_back();
            if (Lower(root) != Lower(FullPath(target))) Log("recovery: the install lay in %s when its last run stopped", Printable(Narrow(root), 200).c_str());
            continue;
        }
        std::vector<std::string> f;
        for (size_t q = 0;;) {
            size_t t = line.find('\t', q);
            f.push_back(line.substr(q, t == std::string::npos ? std::string::npos : t - q));
            if (t == std::string::npos) break;
            q = t + 1;
        }
        auto num = [](const std::string& s, uint64_t& v) {
            if (s.empty() || s.size() > 18) return false;
            v = 0;
            for (char c : s) { if (c < '0' || c > '9') return false; v = v * 10 + (uint64_t)(c - '0'); }
            return v > 0;
        };
        uint64_t k = 0;
        bool ok = false;
        if (f.size() == 1 && f[0] == "complete") { complete = true; continue; }
        if (f.size() == 2 && (f[0] == "mkdir")) {
            std::wstring d = here(f[1]);
            ok = (Lower(d) == Lower(FullPath(target)) || JournalPathOk(d, target, work));
            if (ok) out.push_back({"mkdir", 0, d, L"", 1});
        } else if (f.size() == 4 && (f[0] == "backup" || f[0] == "place") && num(f[1], k) && !by_k.count(k)) {
            std::wstring a = here(f[2]), b = here(f[3]);
            ok = f[0] == "backup" ? JournalPathOk(a, target, work) && WorkChild(b, work, L'o')
                                  : WorkChild(a, work, L'n') && JournalPathOk(b, target, work);
            if (ok) {
                by_k[k] = out.size();
                out.push_back({f[0], k, a, b, 0});
            }
        } else if (f.size() == 2 && (f[0] == "done" || f[0] == "undone") && num(f[1], k) && by_k.count(k)) {
            JournalStep& s = out[by_k[k]];
            if (f[0] == "undone") s.state = 2;
            else if (s.state == 0) s.state = 1;
            ok = true;
        }
        if (!ok) Log("recovery: journal line ignored (not one the setup writes, or a path outside the install folder): %s", Printable(line, 200).c_str());
    }
    return head;
}

// Clears the work folder at a run's end. The backups go first, then the journal, the marker last, and the last two only
// when nothing else is left: a file somebody still holds (the old program while it runs, a virus scanner) then stays with
// the marker and the journal's "complete" beside it, and the next run knows the folder and clears it. (Until 12-22 the
// marker went first, and such a folder could never be updated or uninstalled again.) False: something stayed.
bool ClearWork(const std::wstring& work) {
    if (!IsDir(work)) return true;
    bool all = true;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(work, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring n = fd.cFileName;
            if (n == L"." || n == L".." || Lower(n) == L"journal" || Lower(n) == Lower(std::wstring(kWorkMarker))) continue;
            if (!RemoveTree(Join(work, n))) { all = false; Log("the work folder: %s is still held by another program", Narrow(n).c_str()); }
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return all && RemoveTree(Join(work, L"journal")) && RemoveTree(Join(work, kWorkMarker)) && RemoveTree(work);
}
const char* const kStillHeld = "a file an earlier run replaced is still held by another program: close FA Remastered (or wait a moment, if a virus scanner is at work) and try again";

// Whether a journal ends before its first line does (it is on the disk before any file is moved): cut short, or the length
// alone written and its bytes still zeros after a power cut.
bool JournalNotBegun(const std::string& text) {
    const std::string head = std::string(kJournalHead) + "\n";
    return text.find_first_not_of('\0') == std::string::npos || (text.size() < head.size() && head.compare(0, text.size(), text) == 0);
}

// The program that runs now, where a recovery had to move it out of the way (kOldSelf): gone once it has ended.
bool g_self_moved = false;
void ClearOldSelf(const std::wstring& target) {
    const std::wstring p = Join(target, kOldSelf);
    const PathFacts f = LookAtPath(p);
    if (f.exists && !f.dir && !f.reparse && f.links == 1 && ReallyInside(p, target)) DeleteFileW(p.c_str());
}

// A file that somebody put where an old one has to go back to (a sync program, the player) goes into kYours, under the first
// name that is free there.
bool PutAside(const std::wstring& p, const std::wstring& target) {
    const std::wstring f = FullPath(p), t = FullPath(target);
    if (!IsInside(f, t) || f.size() <= t.size() + 1) return false;
    const std::string rel = Narrow(Slashes(f.substr(t.size() + 1), L'/'));
    std::string to = kYours + rel;
    for (int n = 2; LookAtPath(Join(target, Widen(to))).exists; ++n) to = kYours + std::to_string(n) + "/" + rel;
    const std::wstring dest = Join(target, Widen(to));
    std::vector<std::wstring> up;
    for (std::wstring d = Parent(dest); IsInside(d, t) && Lower(d) != Lower(t); d = Parent(d)) up.push_back(d);
    for (auto it = up.rbegin(); it != up.rend(); ++it)
        if (!IsDir(*it) && !CreateDirectoryW(it->c_str(), nullptr)) return false;
    if (!ReallyInside(dest, target) || !MoveFileExW(f.c_str(), dest.c_str(), 0)) return false;
    Log("recovery: a file at the place of %s was put aside as %s", rel.c_str(), to.c_str());
    return true;
}

const char kRolledBack[] = "an earlier run stopped while putting files in place: it was rolled back";

// Puts back what an earlier, interrupted run left (see above). Returns false when it cannot, and the run stops. `did`: what
// it means for the install itself, which is whole where only leftovers could not be cleared.
bool RecoverWork(const std::wstring& target, std::string& note, Tidied* did = nullptr, size_t* taken = nullptr) {
    Tidied unused;
    Tidied& d = did ? *did : unused;
    d = Tidied::Nothing;
    ClearOldSelf(target);
    const std::wstring work = Join(target, kWorkName);
    PathFacts wf = LookAtPath(work);
    if (!wf.exists) return true;
    // The work folder itself: a real folder of the install folder, never a link or a junction to elsewhere.
    if (!wf.dir || wf.reparse || !ReallyInside(work, target)) {
        note = "a " + std::string(wf.dir ? "link or junction" : "file") + " named " + Narrow(LeafName(work)) + " is in the way (not the setup's own work folder)";
        return false;
    }
    // (an empty one, or one whose marker was being written: the power went there, and nothing had been done)
    if (!IsFile(Join(work, kWorkMarker)) && EmptyFolder(work, MarkerBegun())) {
        DeleteFileW(Join(work, MarkerBegun()).c_str());
        if (RemoveDirectoryW(work.c_str())) return true;
    }
    if (!IsFile(Join(work, kWorkMarker))) {
        note = "a folder " + Narrow(work) + " that is not the setup's own is in the way";
        return false;
    }
    const std::wstring jpath = Join(work, L"journal");
    std::string text;
    PathFacts jf = LookAtPath(jpath);
    if (jf.exists && !jf.dir && !jf.reparse && jf.links == 1 && !ReadSmallFile(jpath, text, 256u << 20)) {
        note = kStillHeld, d = Tidied::Failed;
        return false;
    }
    if (!jf.exists || (!jf.dir && !jf.reparse && jf.links == 1 && JournalNotBegun(text))) {
        if (!ClearWork(work)) { note = kStillHeld; return false; }
        note = "the files an earlier run left before it began to put files in place were cleared";
        Log("recovery: %s", note.c_str());
        return true;
    }
    std::vector<JournalStep> steps;
    bool complete = false;
    if (jf.reparse || jf.links > 1 || jf.dir || !ReadJournal(text, target, work, steps, complete)) {
        note = "the journal in " + Narrow(work) + " is not one this setup writes (or cannot be read): nothing of it was followed, the folder is left as it is";
        Log("recovery REFUSED: %s", note.c_str());
        return false;
    }
    // (each place's two steps, by the place: the old file moved out, the new one moved in)
    std::map<std::wstring, JournalStep*> out_of, into;
    for (auto& s : steps) {
        if (s.kind == "backup") out_of[Lower(FullPath(s.a))] = &s;
        else if (s.kind == "place") into[Lower(FullPath(s.b))] = &s;
    }
    // The old files' copies are only cleared once a run is complete, and an undoing writes a new file down as undone before its
    // old one goes back. So a new file in place whose old one's copy is gone means a finished run whose last word the drive
    // lost (a power cut while the copies went): undoing it would leave a mix of both versions.
    for (auto& [at, s] : into) {
        if (complete) break;
        const auto old = out_of.find(at);
        if (s->state == 2 || old == out_of.end() || old->second->state != 1 || IsFile(old->second->b) || IsFile(s->a) || !IsFile(s->b)) continue;
        Log("recovery: the copy of the old %s is gone and the new one in place: the run had finished", Narrow(s->b).c_str());
        complete = true;
    }
    if (complete) {
        if (!ClearWork(work)) { note = kStillHeld; return false; }
        note = "an earlier run had finished putting its files in place: its backups were removed";
        Log("recovery: %s", note.c_str());
        return true;
    }
    Journal j;
    // (without it no step could be written down as undone, and a second try would undo what the first put back)
    if (!j.Open(jpath, true)) { note = kStillHeld; d = Tidied::Failed; return false; }
    // (a last line that was cut gets an end, so that the next one is not joined to it and lost; one that spoils it: cut, a
    // "complete" or an "undone 12" could read as a whole line afterwards, and an old file's only copy would be cleared)
    if (!text.empty() && text.back() != '\n' && !j.Line("\tcut", true)) { note = kStillHeld; d = Tidied::Failed; return false; }
    int undone = 0;
    bool ok = true;
    for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
        JournalStep& s = *it;
        if (s.kind == "mkdir") {
            // (only an empty folder goes; a link or junction never)
            PathFacts d = LookAtPath(s.a);
            if (d.exists && d.dir && !d.reparse) RemoveDirectoryW(s.a.c_str());
            continue;
        }
        if (s.state == 2) continue;
        bool happened = s.state == 1;
        if (s.state == 0) {
            // The one step in flight: did its rename take place? Only this step is read from the disk.
            happened = s.kind == "backup" ? IsFile(s.b) : (!IsFile(s.a) && IsFile(s.b));
            if (!happened) { s.state = 2; j.Line("undone\t" + std::to_string(s.k), true); continue; }
        }
        bool done = false;
        if (s.kind == "place") {
            // The new file at its place goes (its temporary is gone: it was moved there).
            if (IsFile(s.a)) {
                Log("recovery: step %llu: the new file is still in the work folder: its place is left alone", (unsigned long long)s.k);
                done = true;
            } else if (!IsFile(s.b)) {
                done = true;
            } else {
                SetFileAttributesW(s.b.c_str(), FILE_ATTRIBUTE_NORMAL);
                done = DeleteFileW(s.b.c_str()) != 0;
                // (a new launcher that a stopped update had put in place, and that now undoes it: a program that runs
                // cannot be deleted, but renamed)
                if (!done && Lower(FullPath(s.b)) == Lower(FullPath(ExePath()))) {
                    const std::wstring old = Join(target, kOldSelf);
                    done = MoveFileExW(s.b.c_str(), old.c_str(), 0) != 0;
                    if (done) SetFileAttributesW(old.c_str(), FILE_ATTRIBUTE_HIDDEN), g_self_moved = true;
                }
                if (!done) Log("recovery: step %llu: %s cannot be removed (error %lu)", (unsigned long long)s.k, Narrow(s.b).c_str(), GetLastError());
            }
        } else {
            // The old file goes back from the work folder.
            if (!IsFile(s.b)) {
                Log("recovery: step %llu: the copy %s is not there: %s is left as it is", (unsigned long long)s.k, Narrow(s.b).c_str(), Narrow(s.a).c_str());
                done = true;
            } else if (auto now = into.find(Lower(FullPath(s.a))); IsFile(s.a) && now != into.end() && now->second->state != 2) {
                Log("recovery: step %llu: the new %s is still in place: the old one stays in the work folder", (unsigned long long)s.k, Narrow(s.a).c_str());
            } else if (IsFile(s.a) && !PutAside(s.a, target)) {
                Log("recovery: step %llu: %s is taken again: its copy stays in the work folder", (unsigned long long)s.k, Narrow(s.a).c_str());
            } else {
                done = MoveFileExW(s.b.c_str(), s.a.c_str(), 0) != 0;
                if (!done) Log("recovery: step %llu: %s cannot be put back (error %lu)", (unsigned long long)s.k, Narrow(s.a).c_str(), GetLastError());
            }
        }
        if (done) {
            ++undone;
            s.state = 2;
            if (taken && s.kind == "place") ++*taken;
            // (a step undone and not written down would be undone a second time by the next start, and the old file that is
            // back at its place would be taken for the new one: nothing more is touched)
            if (!j.Line("undone\t" + std::to_string(s.k), true)) { Log("recovery: the journal cannot be written (error %lu)", GetLastError()); ok = false; break; }
            TestPause("undone-" + std::to_string(undone));
        } else {
            ok = false;
        }
    }
    j.Close();
    // (an old file still in the work folder has a line that could not be followed: it is somebody's only copy)
    if (ok) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileExW(Join(work, L"o*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (f != INVALID_HANDLE_VALUE) {
            do {
                if (!WorkChild(Join(work, fd.cFileName), work, L'o')) continue;
                Log("recovery: %s has not gone back to its place", Narrow(fd.cFileName).c_str());
                ok = false;
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    if (!ok) {
        note = "an earlier run stopped while putting files in place, and not all of it could be undone (a file in use?); the copies stay in " +
               Narrow(work) + " and the next run tries again";
        Log("recovery FAILED: %s", note.c_str());
        d = Tidied::Failed;
        return false;
    }
    d = Tidied::RolledBack;
    if (!ClearWork(work)) { note = kStillHeld; return false; }
    note = std::string(kRolledBack) + " to the install before it (" + std::to_string(undone) + " steps undone)";
    Log("recovery: %s", note.c_str());
    return true;
}

}  // namespace

// (the game holds its files: nothing is begun, and nothing downloaded for it)
static std::string RunningText(const std::string& rel) {
    return "FA Remastered is running from this folder (" + rel + "): close it and try again. Nothing was changed.";
}

bool IsPrevious(const std::string& key) {
    static const std::string at = FoldKey(kPrevious);
    return key.rfind(at, 0) == 0;
}

bool SelfMoved() { return g_self_moved; }

bool MayHoldInstall(const std::wstring& target) { return HasMarker(target) || IsFile(Join(Join(target, kWorkName), kWorkMarker)); }

Tidied TidyFolder(const std::wstring& target) {
    std::string note;
    FolderLock lock;
    if (!MayHoldInstall(target)) return Tidied::Nothing;
    if (!IsDir(Join(target, kWorkName))) {
        ClearOldSelf(target);
        return Tidied::Nothing;
    }
    // (another setup at work, or the lock held: with a journal there the install may be half changed at this moment)
    if (!lock.Take(target)) return IsFile(Join(Join(target, kWorkName), L"journal")) ? Tidied::Failed : Tidied::Nothing;
    Tidied did;
    RecoverWork(target, note, &did);
    if (!note.empty()) Log("launcher: %s", note.c_str());
    return did;
}

std::string ConfigText(const std::wstring& faf, bool plain, const std::wstring& game) {
    std::string t = "faf = " + Narrow(Slashes(FullPath(faf), L'/')) + "\n";
    // (with FAF its fa_path.lua names the game, as it always did; FAF's folder stays written without FAF as well,
    // so that the choice can be changed later without asking for it again)
    if (plain) t += "game = " + Narrow(Slashes(game, L'/')) + "\n";
    return t + (plain ? "files = plain\n" : "files = faf\n");
}

std::string WriteFilesChoice(const std::wstring& target, const FafCheck& faf) {
    if (!faf.AllOk()) return faf.problem;
    if (!HasMarker(target)) return "No install of FA Remastered was found in " + Narrow(target) + ".";
    FolderLock lock;
    if (!lock.Take(target)) return lock.Why();
    // (a new install.cfg would stand where the old one still has to go back to)
    Tidied did = Tidied::Nothing;
    if (std::string note; IsDir(Join(target, kWorkName))) RecoverWork(target, note, &did);
    if (!HasMarker(target)) return "No install of FA Remastered was found in " + Narrow(target) + ".";  // (undone: it had never been finished)
    if (did == Tidied::Failed) return "The last change is not put in order yet: close whatever holds the game's files, then open the launcher again.";
    const std::wstring p = Join(target, L"install.cfg");
    PathFacts pf = LookAtPath(p);
    if (pf.dir || pf.reparse || !ReallyInside(p, target)) return "install.cfg is a link or a folder: not written.";
    if (!WriteSmallFile(p, ConfigText(faf.asked.faf, faf.plain, faf.game)))
        return "install.cfg could not be written (error " + std::to_string(GetLastError()) + ").";
    Log("install.cfg: %s", faf.plain ? "without FAF" : "with FAF");
    return {};
}

int PrepareFolder(const std::wstring& target, const FafCheck& faf, std::string& note) {
    note.clear();
    if (!IsDir(target)) return kExitOk;
    if (!RecoverWork(target, note)) { note = "The folder cannot be used: " + note + "."; return kExitFailed; }
    if (!note.empty())
        if (std::string why = CheckTarget(target, faf); !why.empty()) { note = why; return kExitTargetRefused; }
    if (std::string p = RunningHere(target, ReadKnown(target)); !p.empty()) { note = RunningText(p); return kExitFailed; }
    return kExitOk;
}

namespace {

// Whether a file of the install folder may be written, replaced or deleted: no link or junction from the folder down
// to it, and it is none itself. The folders' answers are kept in `cache`.
bool PathSafe(const std::wstring& p, const std::wstring& target, std::map<std::wstring, bool>& cache) {
    std::wstring folder = Parent(FullPath(p)), key = Lower(folder);
    auto f = cache.find(key);
    bool ok = f != cache.end() ? f->second : (cache[key] = key == Lower(FullPath(target)) || ReallyInside(folder, target));
    if (!ok) return false;
    DWORD a = GetFileAttributesW(p.c_str());
    return a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

// The json record of an install's own files and of what it made outside the folder.
std::string SetupRecord(const Payload& pay, const std::wstring& faf, const std::vector<std::string>& files,
                        const std::vector<std::wstring>& shortcuts, bool registry) {
    std::string o = "{\n  \"setup\": 1,\n  \"product\": \"FA Remastered\",\n  \"date\": " + Quote(pay.date) + ",\n  \"commit\": " + Quote(pay.commit) +
                    ",\n  \"installed\": " + Quote(Today()) + ",\n  \"faf\": " + Quote(Narrow(Slashes(faf, L'/'))) + ",\n  \"files\": [";
    for (size_t k = 0; k < files.size(); ++k) o += (k ? ", " : "") + Quote(files[k]);
    o += "],\n  \"shortcuts\": [";
    for (size_t k = 0; k < shortcuts.size(); ++k) o += (k ? ", " : "") + Quote(Narrow(shortcuts[k]));
    o += std::string("],\n  \"registry\": ") + (registry ? "true" : "false") + "\n}\n";
    return o;
}

}  // namespace

// ---- Installing --------------------------------------------------------------------------------------------------

InstallResult RunInstall(const Payload& pay, const InstallOptions& opt, Progress& prog) {
    InstallResult res;
    const double t0 = Now();
    prog.phase = 0;
    prog.done = 0;
    auto fail = [&](int code, const std::string& msg) {
        res.code = code;
        res.error = msg;
        res.seconds = Now() - t0;
        Log("install FAILED (exit %d): %s", code, msg.c_str());
        prog.phase = 5;
        return res;
    };
    const std::wstring target = FullPath(opt.target);
    Log("install into %s, FAF %s, %zu pack(s), payload %s", Narrow(target).c_str(), Narrow(opt.faf).c_str(), opt.packs.size(),
        pay.present ? "present" : "absent");

    FafCheck faf = CheckFiles(opt.Ask());
    if (!faf.AllOk()) return fail(kExitChecksFailed, faf.problem);
    if (std::string why = CheckTarget(target, faf); !why.empty()) return fail(kExitTargetRefused, why);
    if (!pay.problem.empty()) return fail(kExitFailed, "The setup's own program files are damaged: " + pay.problem);
    FolderLock own_lock;
    FolderLock& lock = opt.lock ? *opt.lock : own_lock;
    if (!opt.lock && !lock.Take(target)) return fail(lock.Code(), lock.Why());
    if (IsDir(target)) {
        std::string note;
        if (!RecoverWork(target, note)) return fail(kExitFailed, "The folder cannot be used: " + note + ".");
        res.recovery = note;
        // (what the folder holds once an interrupted run is put right decides, as for any folder)
        if (!note.empty())
            if (std::string why = CheckTarget(target, faf); !why.empty()) return fail(kExitTargetRefused, why);
    }

    Known known = ReadKnown(target);
    if (std::string p = RunningHere(target, known); !p.empty()) return fail(kExitFailed, RunningText(p));
    std::vector<Item> items;
    std::map<std::string, size_t> planned;  // lower-case path -> item
    std::set<std::string> kept;  // (FoldKey of the files kept: never planned, for removal neither)
    std::string err;
    auto plan = [&](Item it) {
        std::string key = FoldKey(it.rel);
        if (planned.count(key) || kept.count(key)) { err = it.rel + " would be written twice (by two sources)"; return false; }
        it.dest = Join(target, Widen(it.rel));
        planned[key] = items.size();
        items.push_back(std::move(it));
        return true;
    };

    // The program's files. One already at its place byte for byte (its size, then its sha256 against the manifest's)
    // is kept as it is: not written again, not renamed (Chris's first real install, 2026-12-04: an "Add full
    // textures" run wrote all 1,991 program files again, unchanged).
    ZipReader pz;
    uint64_t kept_bytes = 0;
    const double t_keep = Now();
    // Files of the setup's own that go or stay with <target>\previous (below).
    std::vector<std::string> previous_files;
    bool program_changes = false;
    if (pay.present) {
        const bool from_folder = !pay.folder.empty();  // (the kept version: its files lie in the folder)
        if (!from_folder && !pz.Open(pay.exe, pay.offset, pay.exe_size - 16, err)) return fail(kExitFailed, "The setup's payload " + err + ".");
        std::map<std::string, const ZipEntry*> entries;
        for (auto& x : pz.Entries()) entries[FoldKey(x.name)] = &x;
        for (auto& f : pay.files) {
            const ZipEntry* e = nullptr;
            if (!from_folder) {
                if (auto x = entries.find(FoldKey(f.path)); x != entries.end()) e = x->second;
                if (!e) return fail(kExitFailed, "The setup's payload lacks " + f.path + ".");
            }
            if (IsDir(target) && SameFile(Join(target, Widen(f.path)), f.bytes, f.sha256)) {
                kept.insert(FoldKey(f.path));
                kept_bytes += f.bytes;
                continue;
            }
            Item it;
            it.kind = from_folder ? Item::FromDisk : Item::FromPayload;
            if (from_folder) it.src = Join(pay.folder, Widen(f.path));
            else it.entry = (size_t)(e - pz.Entries().data());
            it.rel = f.path;
            it.sha256 = f.sha256;
            it.bytes = f.bytes;
            if (!plan(std::move(it))) return fail(kExitFailed, err);
        }
        // (the manifest too, when the one in place is the same text)
        std::string mt, have;
        bool read = false;
        if (from_folder) read = ReadSmallFile(Join(pay.folder, L"manifest.json"), mt, 64u << 20);
        else if (const ZipEntry* m = pz.Find("manifest.json")) read = pz.ReadSmall(*m, mt, 64u << 20, err);
        if (!read) return fail(kExitFailed, "The new version's manifest.json cannot be read.");
        const bool have_old = ReadSmallFile(Join(target, L"manifest.json"), have, 64u << 20);
        if (have_old && have == mt) {
            kept.insert(FoldKey("manifest.json"));
        } else {
            Item it;
            it.rel = "manifest.json";
            it.content = mt;
            it.bytes = mt.size();
            if (!plan(std::move(it))) return fail(kExitFailed, err);
            program_changes = true;
        }
        // The version that is replaced, kept in <target>\previous: its manifest and each of its files that this run
        // changes or takes away, copied before the commit. Only a whole one: with a file of it damaged or gone, none.
        Payload old;
        if (program_changes && opt.keep_previous && have_old && !known.removing && InstalledVersion(target, old)) {
            std::map<std::string, std::string> now;
            for (auto& f : pay.files) now[FoldKey(f.path)] = f.sha256;
            std::vector<Item> keep;
            bool whole = true;
            for (auto& f : old.files) {
                if (auto n = now.find(FoldKey(f.path)); n != now.end() && n->second == f.sha256) continue;
                Item it;
                it.kind = Item::FromDisk;
                it.src = Join(target, Widen(f.path));
                it.rel = kPrevious + f.path;
                it.sha256 = f.sha256;
                it.bytes = f.bytes;
                // (Windows' own limits for a path, 259 letters for a file and 247 for its folder: the update goes before the copy)
                const std::wstring at = Join(target, Widen(it.rel));
                if (at.size() > 259 || Parent(at).size() > 247) { whole = false; res.not_kept = "its folder lies too deep for a second copy"; }
                else if (!SameFile(it.src, f.bytes, f.sha256)) { whole = false; res.not_kept = f.path + " was not as it was installed"; }
                if (!whole) { Log("the version of %s is not kept: %s", old.date.c_str(), res.not_kept.c_str()); break; }
                keep.push_back(std::move(it));
            }
            if (whole) {
                Item m;
                m.rel = std::string(kPrevious) + "manifest.json";
                m.content = have;
                m.bytes = have.size();
                keep.push_back(std::move(m));
                for (auto& it : keep) {
                    previous_files.push_back(it.rel);
                    if (!plan(std::move(it))) return fail(kExitFailed, err);
                }
                res.kept_version = old.date;
                Log("the version of %s (%s) is kept: %zu files", old.date.c_str(), old.commit.c_str(), keep.size() - 1);
            }
        }
        res.payload_kept = kept.size() - (kept.count(FoldKey("manifest.json")) ? 1 : 0);
        prog.payload_files = pay.files.size();
        prog.payload_kept = res.payload_kept;
        if (!kept.empty())
            Log("program: %llu of %zu files already in place byte for byte (%s, checked in %.2f s): kept, not written again%s",
                (unsigned long long)res.payload_kept, pay.files.size(), HumanBytes(kept_bytes).c_str(), Now() - t_keep,
                kept.count(FoldKey("manifest.json")) ? "; manifest.json the same" : "");
    }

    // The art packs, each read and checked again (the file may have changed since the Options page).
    std::vector<std::unique_ptr<ZipReader>> zips;
    std::vector<std::string> pack_records = known.pack_records;
    std::vector<std::string> mods_texts;  // the units-mods packs' MODS.json, merged below
    // Each pack read and checked first (all of them before any is planned: an hd pack needs to know its base's plan).
    struct PackPlan {
        PackInfo info;
        Json pj;
        std::vector<PackFile> files;
        std::map<std::string, size_t> item_of;  // a file's path -> its item (a Rebuild item for an hd pack)
        Json rebuilt;                           // (an hd pack) what it rebuilt, for its record
        uint64_t already = 0;                   // (an hd pack) files already the originals
        int hd_in_run = -1;                     // (a base pack) its hd pack's index in this run
    };
    std::vector<PackPlan> plans;
    for (size_t pi = 0; pi < opt.packs.size(); ++pi) {
        auto z = std::make_unique<ZipReader>();
        PackPlan P;
        P.info = opt.packs[pi];
        PackInfo& info = P.info;
        // A downloaded pack is read across its part files; one beside the setup from its own file.
        bool opened = !info.held.empty()   ? z->OpenHandles(info.held, info.held_sizes, err)
                      : info.parts.empty() ? z->Open(info.path, 0, 0, err)
                                           : z->OpenParts(info.parts, {}, err);
        if (!opened) return fail(kExitPackRefused, "The pack " + info.file + " " + err + ".");
        std::string mods;
        if (!ValidatePack(*z, info, &P.pj, &P.files, &mods)) return fail(kExitPackRefused, "The pack " + info.file + " was refused: " + info.problem);
        // (the program it will lie beside: this run's, or the one installed, which may have gone back to an older one)
        if (Payload here; info.needs_program > (pay.present ? pay.program : InstalledVersion(target, here) ? here.program : HasMarker(target) ? 0 : kProgram))
            return fail(kExitPackRefused, "The part " + info.name + " needs a newer version of FA Remastered than the one installed here: update first.");
        if (!info.list_name.empty() && (info.name != info.list_name || info.kind != info.list_kind))
            return fail(kExitPackRefused, "The pack " + info.file + " names itself " + info.name + " (" + info.kind + "), the list " +
                                              info.list_name + " (" + info.list_kind + ").");
        for (auto& q : plans)
            if (q.info.name == info.name) return fail(kExitPackRefused, "The pack " + info.name + " is chosen twice.");
        if (!mods.empty()) mods_texts.push_back(mods);
        plans.push_back(std::move(P));
        zips.push_back(std::move(z));
    }
    auto plan_index = [&](const std::string& name) -> int {
        for (size_t i = 0; i < plans.size(); ++i) if (plans[i].info.name == name) return (int)i;
        return -1;
    };
    // The files. A whole or base pack: each file from its entry, then each copy from its file. An hd pack: each file
    // rebuilt from its blob and the base's reduced file, which is this run's new file when the base comes in the same
    // run (that file is then only a source: the original takes its place), else the installed one.
    std::map<std::string, Json> base_recs;  // installed base records that an hd pack of this run completes: rewritten
    for (size_t pi = 0; pi < plans.size(); ++pi) {
        PackPlan& P = plans[pi];
        if (P.info.group != "hd") {
            std::map<std::string, const PackFile*> holders;  // (the files with an entry of their own)
            for (auto& f : P.files) if (f.copy_of.empty()) holders[f.rel] = &f;
            std::map<std::wstring, bool> safe;
            uint64_t here = 0;
            for (int pass = 0; pass < 2; ++pass)
                for (auto& f : P.files) {
                    if ((pass == 0) != f.copy_of.empty()) continue;
                    if (auto h = P.info.have.find(FoldKey(f.rel)); h != P.info.have.end()) {
                        // (found right before the downloads, in this run: it must be that file still)
                        const std::wstring at = Join(target, Widen(f.rel));
                        FileStamp now;
                        if (!PathSafe(at, target, safe)) return fail(kExitFailed, "A folder inside " + Narrow(target) + " leads outside it (a link or junction), on the way to " + f.rel + ".");
                        if (!StampOf(at, now) || !(now == h->second)) return fail(kExitFailed, "The file " + f.rel + " changed while the update ran: start it again.");
                        if (planned.count(h->first) || !kept.insert(h->first).second) return fail(kExitPackRefused, f.rel + " would be written twice (by two sources)");
                        ++here;
                        continue;
                    }
                    // (a copy whose file is kept is written from that file's entry itself)
                    const PackFile& own = f.copy_of.empty() ? f : *holders.at(f.copy_of);
                    const auto from = f.copy_of.empty() ? P.item_of.end() : P.item_of.find(f.copy_of);
                    Item it;
                    it.kind = from == P.item_of.end() ? Item::FromPack : Item::CopyOf;
                    it.source = (int)pi;
                    it.entry = it.kind == Item::FromPack ? own.entry : f.entry;
                    it.filter = it.kind == Item::FromPack ? own.filter : f.filter;
                    it.header = it.kind == Item::FromPack ? own.header : f.header;
                    if (it.kind == Item::CopyOf) it.from = from->second;
                    it.rel = f.rel;
                    it.sha256 = f.sha256;
                    it.bytes = f.bytes;
                    P.item_of[f.rel] = items.size();
                    if (!plan(std::move(it))) return fail(kExitPackRefused, err);
                }
            if (here) Log("pack %s: %llu of its %zu files are here already, byte for byte: kept", P.info.name.c_str(), (unsigned long long)here, P.files.size());
            continue;
        }
        // An hd pack: its base in this run (before it), or installed here with a record naming this hd pack.
        const std::string& base = P.info.base;
        const int bi = plan_index(base);
        if (bi > (int)pi) return fail(kExitPackRefused, "The pack " + P.info.name + " comes before its base " + base + ".");
        std::map<std::string, const Json*> installed;  // (base installed) path -> its record entry
        Json* brec = nullptr;
        if (bi >= 0) {
            if (plans[bi].info.hd_pack != P.info.name)
                return fail(kExitPackRefused, "The pack " + P.info.name + ": its base " + base + " names the hd pack \"" + Printable(plans[bi].info.hd_pack) + "\", not this one.");
            plans[bi].hd_in_run = (int)pi;
        } else {
            std::string text, why;
            Json r;
            if (!ReadSmallFile(Join(target, L"packs\\" + Widen(base) + L".json"), text, 256u << 20))
                return fail(kExitPackRefused, "The pack " + P.info.name + " holds the full textures of " + base +
                                                  ", which is neither installed here nor chosen: choose " + base + " too.");
            if (!ParseJson(text, r, why) || r.type != Json::Object) return fail(kExitPackRefused, "packs/" + base + ".json cannot be read (" + why + ").");
            if (r.Str("hd_pack") != P.info.name)
                return fail(kExitPackRefused, "packs/" + base + ".json names the hd pack \"" + Printable(r.Str("hd_pack")) + "\", not " + P.info.name + ".");
            base_recs[base] = std::move(r);
            brec = &base_recs[base];
            if (const Json* fl = brec->Find("files"); fl && fl->type == Json::Array)
                for (auto& e : fl->arr) if (e.type == Json::Object) installed[e.Str("path")] = &e;
        }
        std::map<std::string, const PackFile*> blobs;
        for (auto& f : P.files) blobs[f.rel] = &f;
        P.rebuilt.type = Json::Array;
        for (auto& f : P.files) {
            const std::string& t = f.top_of;
            // The file it completes: a reduced file of the base that names this hd pack, the same original.
            const Json* red = nullptr;
            if (bi >= 0) {
                for (auto& bf : plans[bi].files)
                    if (bf.rel == t && bf.reduced) red = &bf.reduced_json;
            } else if (auto e = installed.find(t); e != installed.end()) {
                red = e->second->Find("reduced");
            }
            if (!red || red->type != Json::Object || red->Str("hd_pack") != P.info.name || red->Str("full_sha256") != f.full_sha256 ||
                red->Int("full_bytes", -1) != (int64_t)f.full_bytes)
                return fail(kExitPackRefused, "The pack " + P.info.name + ": " + t + " is not a reduced file of " + base + " that this hd pack completes.");
            Json rb;
            rb.type = Json::Object;
            rb.obj.emplace_back("path", JStr(t));
            rb.obj.emplace_back("bytes", JNum(f.full_bytes));
            rb.obj.emplace_back("sha256", JStr(f.full_sha256));
            P.rebuilt.arr.push_back(std::move(rb));
            if (bi >= 0 && plans[bi].info.have.count(FoldKey(t))) { ++P.already; continue; }  // (the original is there, and kept)
            const PackFile& holder = f.copy_of.empty() ? f : *blobs.at(f.copy_of);
            Item it;
            it.kind = Item::Rebuild;
            it.source = (int)pi;
            it.entry = holder.entry;
            it.filter = holder.filter;
            it.header = holder.header;
            it.rel = t;
            it.sha256 = f.full_sha256;
            it.bytes = f.full_bytes;
            it.blob_bytes = f.bytes;
            it.blob_sha256 = f.sha256;
            it.header_bytes = f.header_bytes;
            it.reduced_bytes = f.reduced_bytes;
            it.reduced_sha256 = f.reduced_sha256;
            if (bi >= 0) {
                // (the base's new reduced file is the source, and only that: the original goes in its place)
                size_t src = plans[bi].item_of.at(t);
                items[src].no_place = true;
                it.from = src;
                it.dest = items[src].dest;
                P.item_of[t] = items.size();
                planned[FoldKey(t)] = items.size();
                items.push_back(std::move(it));
                continue;
            }
            // The installed file: already the original (left as it is), or the base's reduced file; nothing else.
            const std::wstring dest = Join(target, Widen(t));
            PathFacts df = LookAtPath(dest);
            if (!df.exists || df.dir) return fail(kExitPackRefused, "The pack " + P.info.name + ": " + t + " is not installed (install " + base + " again).");
            if (df.size == f.full_bytes) {
                Sha256 h;
                HANDLE in = CreateFileW(dest.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                std::vector<uint8_t> b(4u << 20);
                bool ok = in != INVALID_HANDLE_VALUE;
                for (DWORD got = 0; ok;) {
                    ok = ReadFile(in, b.data(), (DWORD)b.size(), &got, nullptr) != 0;
                    if (!ok || got == 0) break;
                    h.Update(b.data(), got);
                }
                if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
                if (ok && h.Hex() == f.full_sha256) { ++P.already; continue; }
            }
            if (df.size != f.reduced_bytes)
                return fail(kExitPackRefused, "The pack " + P.info.name + ": " + t + " is neither " + base + "'s reduced file nor the original (" + std::to_string(df.size) + " bytes).");
            if (!plan(std::move(it))) return fail(kExitPackRefused, err);
            P.item_of[t] = items.size() - 1;
        }
    }
    // The records, as package.py writes them (install_zip and install_hd): pack.json's fields, "installed",
    // "pack_sha256" (from a list), "pack_file" (the setup's own: which file it came from), "files"; a base pack's
    // reduced files with "state" and their "reduced" block, and "textures"; when its hd pack comes in the same run, the
    // files' full size and sha256, state "full", textures "full" and "hd_installed". An hd pack's own record: "files"
    // [], "rebuilt" and "already_full".
    for (size_t pi = 0; pi < plans.size(); ++pi) {
        PackPlan& P = plans[pi];
        Json pj = P.pj;
        pj.obj.emplace_back("installed", JStr(NowText()));
        if (!P.info.pack_sha256.empty()) pj.obj.emplace_back("pack_sha256", JStr(P.info.pack_sha256));  // (as package.py fetch: "installed" / "update")
        pj.obj.emplace_back("pack_file", JStr(P.info.file));
        if (P.info.group == "hd") {
            Json none;
            none.type = Json::Array;
            pj.obj.emplace_back("files", std::move(none));
            pj.obj.emplace_back("rebuilt", P.rebuilt);
            pj.obj.emplace_back("already_full", JNum(P.already));
        } else {
            Json list;
            list.type = Json::Array;
            size_t reduced = 0;
            for (auto& f : P.files) {
                Json o;
                o.type = Json::Object;
                const bool full = f.reduced && P.hd_in_run >= 0;
                o.obj.emplace_back("path", JStr(f.rel));
                o.obj.emplace_back("bytes", JNum(full ? f.full_bytes : f.bytes));
                o.obj.emplace_back("sha256", JStr(full ? f.full_sha256 : f.sha256));
                if (f.reduced) {
                    o.obj.emplace_back("state", JStr(full ? "full" : "standard"));
                    o.obj.emplace_back("reduced", f.reduced_json);
                    ++reduced;
                }
                list.arr.push_back(std::move(o));
            }
            pj.obj.emplace_back("files", std::move(list));
            if (reduced) SetField(pj, "textures", JStr(P.hd_in_run >= 0 ? "full" : "standard"));
            if (P.hd_in_run >= 0) pj.obj.emplace_back("hd_installed", JStr(plans[P.hd_in_run].info.name));
            // A base installed again without its hd pack over a full install: its files are standard again, and the hd
            // pack's record would claim what is no longer so (verify names it stale): that record goes.
            std::string text, why;
            Json old;
            if (P.hd_in_run < 0 && ReadSmallFile(Join(target, L"packs\\" + Widen(P.info.name) + L".json"), text, 256u << 20) &&
                ParseJson(text, old, why) && old.type == Json::Object && !old.Str("hd_installed").empty()) {
                std::string stale = "packs/" + old.Str("hd_installed") + ".json", n2, w2;
                Item rm;
                rm.kind = Item::Remove;
                rm.rel = stale;
                rm.dest = Join(target, Widen(stale));
                if (SafeRelPath(stale, {}, n2, w2) && IsFile(rm.dest) && !planned.count(FoldKey(stale)) && plan_index(old.Str("hd_installed")) < 0) {
                    Log("packs/%s.json: its hd record %s goes (the base is installed standard again)", P.info.name.c_str(), stale.c_str());
                    planned[FoldKey(stale)] = items.size();
                    items.push_back(std::move(rm));
                    pack_records.erase(std::remove(pack_records.begin(), pack_records.end(), stale), pack_records.end());
                }
            }
        }
        Item rec;
        rec.kind = Item::Generated;
        rec.rel = "packs/" + P.info.name + ".json";
        if (pj.Str("format") == "fapack 3") SetField(pj, "format", JStr("fapack 2"));  // (a record every launcher reads)
        rec.content = WriteJson(pj) + "\n";
        rec.bytes = rec.content.size();
        if (std::find(pack_records.begin(), pack_records.end(), rec.rel) == pack_records.end()) pack_records.push_back(rec.rel);
        if (!plan(std::move(rec))) return fail(kExitPackRefused, err);
    }
    // An installed base completed by an hd pack of this run: its record rewritten (install_hd): each file's full size
    // and sha256, state "full", textures, hd_installed.
    for (auto& [base, r] : base_recs) {
        const PackPlan* hp = nullptr;
        for (auto& P : plans) if (P.info.group == "hd" && P.info.base == base) hp = &P;
        std::set<std::string> done;
        for (auto& e : hp->rebuilt.arr) done.insert(e.Str("path"));
        Json* fl = nullptr;
        for (auto it = r.obj.rbegin(); it != r.obj.rend(); ++it) if (it->first == "files") { fl = &it->second; break; }
        size_t red = 0, full = 0;
        if (fl && fl->type == Json::Array)
            for (auto& e : fl->arr) {
                if (e.type != Json::Object) continue;
                const Json* rj = e.Find("reduced");
                if (done.count(e.Str("path")) && rj) {
                    SetField(e, "bytes", JNum((uint64_t)rj->Int("full_bytes", 0)));
                    SetField(e, "sha256", JStr(rj->Str("full_sha256")));
                    SetField(e, "state", JStr("full"));
                }
                if (e.Find("reduced")) { ++red; full += e.Str("state") == "full" ? 1 : 0; }
            }
        SetField(r, "textures", JStr(red && full == red ? "full" : "standard"));
        SetField(r, "hd_installed", JStr(hp->info.name));
        Item rec;
        rec.kind = Item::Generated;
        rec.rel = "packs/" + base + ".json";
        rec.content = WriteJson(r) + "\n";
        rec.bytes = rec.content.size();
        if (std::find(pack_records.begin(), pack_records.end(), rec.rel) == pack_records.end()) pack_records.push_back(rec.rel);
        if (!plan(std::move(rec))) return fail(kExitPackRefused, err);
    }

    // The setup's own files: install.cfg, setup.json, uninstall.exe and the launcher. (setup.json says which version is
    // installed: a run that brings parts alone leaves that as it was.)
    Payload says = pay;
    if (!pay.present) {
        Payload have;
        if (InstalledVersion(target, have)) says.date = have.date, says.commit = have.commit;
    }
    const std::string launcher = Narrow(kLauncherName);
    std::vector<std::wstring> shortcuts;
    if (opt.start_menu || opt.desktop) {
        std::vector<std::wstring> places = ShortcutPaths();
        if (opt.start_menu) shortcuts.push_back(places[0]);
        if (opt.desktop) shortcuts.push_back(places[1]);
        if (opt.start_menu) shortcuts.push_back(places[2]);
    }
    // The packs to take away: each installed, not chosen in this run, and needed by no pack that stays. The full
    // textures go with the pack they belong to.
    std::set<std::string> removing;
    {
        auto record = [&](const std::string& name) {
            std::string text, why;
            Json r;
            if (ReadSmallFile(Join(target, L"packs\\" + Widen(name) + L".json"), text, 256u << 20)) ParseJson(text, r, why);
            return r;
        };
        for (auto& n : opt.remove) {
            if (!known.old_packs.count(n)) return fail(kExitPackRefused, "The part " + Printable(n) + " is not installed here.");
            const Json r = record(n);
            if (r.Str("kind") == "units-mods") return fail(kExitPackRefused, "The part " + n + " goes only with the whole install.");
            if (r.Str("group") == "hd") return fail(kExitPackRefused, "The part " + n + " holds the full textures of " + r.Str("base") + ": install that again to go back to the standard ones.");
            removing.insert(n);
        }
        if (!removing.empty())
            for (auto& [name, files] : known.old_packs) {
                const Json r = record(name);
                if (r.Str("group") == "hd" && removing.count(r.Str("base"))) { removing.insert(name); continue; }
                if (removing.count(name)) continue;
                if (const Json* q = r.Find("requires"); q && q->type == Json::Array)
                    for (auto& x : q->arr)
                        if (x.type == Json::String && removing.count(x.str))
                            return fail(kExitPackRefused, "The part " + x.str + " is needed by " + name + ": take that away first.");
            }
        for (size_t i = 0; i < plans.size(); ++i) {
            const PackInfo& in = plans[i].info;
            if (removing.count(in.name) || removing.count(in.base))
                return fail(kExitPackRefused, "The part " + in.name + " is to be installed and taken away in one run.");
        }
        // (a program is put in place that some parts here are too new for: going back. They go with the newer one.)
        if (pay.present) {
            std::string names;
            std::set<std::string> anew;
            for (auto& P : plans) anew.insert(P.info.name);
            for (auto& [n, title] : PartsAhead(target, pay.program, anew)) {
                if (!known.old_packs.count(n) || removing.count(n)) continue;
                removing.insert(n);
                Log("the part %s needs a newer program than the one put in place: taken away", n.c_str());
                if (record(n).Str("group") != "hd") names += (names.empty() ? "" : ", ") + title;
            }
            if (!names.empty()) res.left_out = "Taken away, as it needs the newer version: " + names + ". It can be added again there.";
            if (!names.empty()) Log("%s", res.left_out.c_str());
            // (and no part of this run without one it requires)
            for (auto& P : plans) {
                std::string lost = removing.count(P.info.base) ? P.info.base : "";
                if (const Json* q = P.pj.Find("requires"); q && q->type == Json::Array)
                    for (auto& x : q->arr) if (x.type == Json::String && removing.count(x.str)) lost = x.str;
                if (!lost.empty()) return fail(kExitPackRefused, "The part " + P.info.name + " needs " + lost + ", and the one installed here needs a newer version of FA Remastered than this setup's.");
            }
        }
        for (auto& n : removing) pack_records.erase(std::remove(pack_records.begin(), pack_records.end(), "packs/" + n + ".json"), pack_records.end());
    }
    std::vector<std::wstring> kept_shortcuts;
    for (auto& s : known.shortcuts)
        if (IsFile(s)) kept_shortcuts.push_back(s);
    std::vector<std::string> own = {"install.cfg", "setup.json", "uninstall.exe", launcher};
    own.insert(own.end(), pack_records.begin(), pack_records.end());
    // (the version kept before stays while the program does; one that has changed since cannot be completed from it)
    if (!program_changes && !known.removing) {
        for (auto& [key, rel] : known.ours) if (IsPrevious(key)) previous_files.push_back(rel);
    }
    own.insert(own.end(), previous_files.begin(), previous_files.end());
    // units-mods/MODS.json: one file for every mods pack, each pack's mods merged into what is installed (as
    // package.py unpack does): a mod of the same folder name is replaced, the others are kept.
    if (!mods_texts.empty()) {
        Json have;
        std::string text, why;
        if (known.removing || !ReadSmallFile(Join(target, L"units-mods\\MODS.json"), text, 64u << 20) || !ParseJson(text, have, why) || have.type != Json::Object)
            have = Json{}, have.type = Json::Object;
        auto slot = [](Json& o, const std::string& k) -> Json& {
            for (auto it = o.obj.rbegin(); it != o.obj.rend(); ++it) if (it->first == k) return it->second;  // (the last counts)
            o.obj.emplace_back(k, Json{});
            return o.obj.back().second;
        };
        Json& mods = slot(have, "mods");
        if (mods.type != Json::Object) mods = Json{}, mods.type = Json::Object;
        for (auto& t : mods_texts) {
            Json add;
            if (!ParseJson(t, add, why) || add.type != Json::Object) return fail(kExitPackRefused, "A units-mods pack's MODS.json is not valid JSON (" + why + ").");
            if (const Json* m = add.Find("mods"); m && m->type == Json::Object)
                for (auto& kv : m->obj) slot(mods, kv.first) = kv.second;
        }
        Json made; made.type = Json::String; made.str = NowText();
        Json said; said.type = Json::String; said.str = "the mods' remasters installed from packs (FA Remastered's setup)";
        slot(have, "made") = made;
        slot(have, "why") = said;
        Item mj;
        mj.rel = "units-mods/MODS.json";
        mj.content = WriteJson(have) + "\n";
        mj.bytes = mj.content.size();
        if (!plan(std::move(mj))) return fail(kExitPackRefused, err);
        own.push_back("units-mods/MODS.json");
    } else if (!known.removing && known.ours.count(FoldKey("units-mods/MODS.json"))) {
        own.push_back("units-mods/MODS.json");  // an earlier install's merged file stays ours
    }
    {
        Item cfg;
        cfg.rel = "install.cfg";
        cfg.content = ConfigText(opt.faf, faf.plain, faf.game);
        cfg.bytes = cfg.content.size();
        Item rec;
        rec.rel = "setup.json";
        // (shortcuts and the Apps entry are recorded only once they exist: those of an earlier install that still
        // exist now, and each new one after it is made, below)
        rec.content = SetupRecord(says, FullPath(opt.faf), own, kept_shortcuts, known.registry);
        rec.bytes = rec.content.size();
        if (!plan(std::move(cfg)) || !plan(std::move(rec))) return fail(kExitFailed, err);
        // uninstall.exe and the launcher: this program without its payload. One that is there already, byte for byte,
        // is left alone (the launcher adds and removes parts while it runs from that very file).
        const uint64_t base = pay.offset ? pay.offset : pay.exe_size;
        std::string base_sha;
        {
            HANDLE in = CreateFileW(pay.exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            Sha256 h;
            std::vector<uint8_t> b(1u << 20);
            uint64_t left = in == INVALID_HANDLE_VALUE ? 0 : base;
            for (DWORD got = 0; left > 0; left -= got) {
                if (!ReadFile(in, b.data(), (DWORD)std::min<uint64_t>(left, b.size()), &got, nullptr) || got == 0) break;
                h.Update(b.data(), got);
            }
            if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
            if (in == INVALID_HANDLE_VALUE || left) return fail(kExitFailed, "The setup cannot read itself.");
            base_sha = h.Hex();
        }
        for (const std::string& name : {std::string("uninstall.exe"), launcher}) {
            const std::wstring at = Join(target, Widen(name));
            if (IsDir(target) && known.ours.count(FoldKey(name)) && SameFile(at, base, base_sha)) { kept.insert(FoldKey(name)); continue; }
            if (name == launcher && IsFile(at)) res.launcher_changed = true;
            Item it;
            it.kind = Item::CopySelf;
            it.rel = name;
            it.sha256 = base_sha;
            it.bytes = base;
            if (!plan(std::move(it))) return fail(kExitFailed, err);
        }
    }

    // Files of an earlier install that this one no longer has: removed with the commit (and put back on a rollback).
    // A file of an earlier version is removed only if no OTHER record (the program's manifest or another pack) lists
    // it too: a file two packs share stays while either still names it.
    auto plan_remove = [&](const std::string& rel, const std::string& owner) {
        if (planned.count(FoldKey(rel)) || kept.count(FoldKey(rel))) return;
        if (auto o = known.owners.find(FoldKey(rel)); o != known.owners.end())
            for (auto& who : o->second)
                if (who != owner && !(who.rfind("pack:", 0) == 0 && removing.count(who.substr(5)))) { Log("kept %s: %s lists it too", rel.c_str(), who.c_str()); return; }
        Item it;
        it.kind = Item::Remove;
        it.rel = rel;
        it.dest = Join(target, Widen(rel));
        if (!IsFile(it.dest)) return;
        planned[FoldKey(rel)] = items.size();
        items.push_back(std::move(it));
    };
    if (pay.present)
        for (auto& f : known.old_payload) plan_remove(f, "payload");
    for (auto& p : opt.packs)
        if (auto it = known.old_packs.find(p.name); it != known.old_packs.end())
            for (auto& f : it->second) plan_remove(f, "pack:" + p.name);
    for (auto& n : removing) {
        for (auto& f : known.old_packs[n]) plan_remove(f, "pack:" + n);
        plan_remove("packs/" + n + ".json", "setup");
        res.removed.push_back(n);
    }
    if (program_changes)  // (an older kept version's files that the new one does not have)
        for (auto& [key, rel] : known.ours) if (IsPrevious(key)) plan_remove(rel, "setup");
    if (known.removing)  // (what the stopped uninstall left and this run does not write)
        for (auto& [key, rel] : known.ours) plan_remove(rel, "setup");

    // A link or junction inside the install folder may lead elsewhere: nothing is written, replaced or removed through
    // one. An earlier file that would be reached that way is left alone; a new file that would land there stops the
    // install before anything is written.
    if (IsDir(target)) {
        std::map<std::wstring, bool> inside;
        std::vector<Item> kept;
        for (auto& it : items) {
            bool in = PathSafe(it.dest, target, inside);
            if (in) { kept.push_back(std::move(it)); continue; }
            if (it.kind == Item::Remove) {
                Log("record entry ignored: %s has a link or junction on its way (or is one): not touched", it.rel.c_str());
                continue;
            }
            return fail(kExitFailed, "A folder inside " + Narrow(target) + " leads outside it (a link or junction), on the way to " + it.rel + ".");
        }
        items = std::move(kept);
        planned.clear();
        for (size_t i = 0; i < items.size(); ++i) planned[FoldKey(items[i].rel)] = i;
    }

    // Files already at a place we write: ours from an earlier install are replaced quietly; any other is named.
    // Such a file is the player's: a copy of it stays in kYours, under the first name that is free there.
    uint64_t need = 0;
    std::vector<Item> yours;
    std::map<std::wstring, bool> yours_safe;
    for (auto& it : items) {
        if (it.kind == Item::Remove) continue;
        need += it.bytes;
        if (it.no_place) continue;  // (a source only: what is at its place is looked at for the file that goes there)
        DWORD a = GetFileAttributesW(it.dest.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if (a & FILE_ATTRIBUTE_DIRECTORY) return fail(kExitFailed, "A folder is in the way of the file " + it.rel + ".");
        if (!known.ours.count(FoldKey(it.rel)) && (it.sha256.empty() || !SameFile(it.dest, it.bytes, it.sha256))) {
            Item y;
            y.kind = Item::FromDisk;
            y.src = it.dest;
            y.bytes = LookAtPath(it.dest).size;
            y.rel = kYours + it.rel;
            for (int n = 2; LookAtPath(Join(target, Widen(y.rel))).exists; ++n) y.rel = kYours + std::to_string(n) + "/" + it.rel;
            y.dest = Join(target, Widen(y.rel));
            if (!PathSafe(y.dest, target, yours_safe)) return fail(kExitFailed, "A folder inside " + Narrow(target) + " leads outside it (a link or junction), on the way to " + y.rel + ".");
            need += y.bytes;
            ++res.foreign_replaced;
            Log("replacing a file this setup did not write: %s (kept as %s)", it.rel.c_str(), y.rel.c_str());
            yours.push_back(std::move(y));
        }
    }
    for (auto& y : yours) items.push_back(std::move(y));
    // The launcher last of all: a run stopped before that leaves the one that belongs to the version that comes back.
    for (size_t i = 0; i + 1 < items.size(); ++i)
        if (items[i].kind == Item::CopySelf && items[i].rel == launcher) {
            std::rotate(items.begin() + (ptrdiff_t)i, items.begin() + (ptrdiff_t)i + 1, items.end());
            break;
        }
    uint64_t free = opt.test_free ? opt.test_free : FreeBytes(target);
    if (free < need + (16u << 20))
        return fail(kExitNoSpace, "The drive has " + HumanBytes(free) + " free, and the install needs " + HumanBytes(need) + ".");
    prog.total = need;
    Log("plan: %zu items, %s to write, %s free; %llu earlier file(s) to remove, %llu foreign file(s) replaced",
        items.size(), HumanBytes(need).c_str(), HumanBytes(free).c_str(),
        (unsigned long long)std::count_if(items.begin(), items.end(), [](const Item& i) { return i.kind == Item::Remove; }),
        (unsigned long long)res.foreign_replaced);

    // Folders this run makes, in the order made, so a rollback removes them again.
    std::vector<std::wstring> made;
    std::function<bool(const std::wstring&)> ensure = [&](const std::wstring& d) -> bool {
        if (IsDir(d)) return true;
        std::wstring p = Parent(d);
        if (p.empty() || p == d || !ensure(p)) return false;
        if (CreateDirectoryW(d.c_str(), nullptr)) { made.push_back(d); return true; }
        return IsDir(d);
    };
    const std::wstring work = Join(target, kWorkName);
    if (!ensure(work) || !WriteSmallFile(Join(work, kWorkMarker), "FA Remastered setup: the work folder of a run (removed at its end)\n")) {
        for (auto it = made.rbegin(); it != made.rend(); ++it) RemoveDirectoryW(it->c_str());
        return fail(kExitFailed, "The folder " + Narrow(target) + " cannot be made or written to (error " + std::to_string(GetLastError()) + ").");
    }
    SetFileAttributesW(work.c_str(), FILE_ATTRIBUTE_HIDDEN);
    if (!lock.TakeFile(target)) { ClearWork(work); return fail(lock.Code(), lock.Why()); }
    Journal journal;
    // The commit's steps as they were done (k from 1): which item, backup or place. A rollback undoes exactly these,
    // newest first, and writes "undone" for each one it undid; a step it cannot undo keeps its record for the next run.
    struct DoneStep { uint64_t k; size_t item; bool backup; };
    std::vector<DoneStep> done_steps;

    auto rollback = [&](int code, const std::string& msg) {
        prog.phase = 4;
        bool restored = true;
        for (auto it = done_steps.rbegin(); it != done_steps.rend(); ++it) {
            Item& x = items[it->item];
            bool undone = false;
            if (!it->backup) {
                // The new file at its place goes.
                SetFileAttributesW(x.dest.c_str(), FILE_ATTRIBUTE_NORMAL);
                undone = DeleteFileW(x.dest.c_str()) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
                if (undone) x.placed = false;
                else Log("rollback: cannot remove %s (error %lu)", x.rel.c_str(), GetLastError());
            } else if (!x.placed) {
                // The old file goes back (only once its place is free: a new file that could not be removed stays).
                undone = MoveFileExW(x.backup.c_str(), x.dest.c_str(), 0) != 0;
                if (undone) x.backup.clear();
                else Log("rollback: cannot put back %s (error %lu; its copy stays in %s)", x.rel.c_str(), GetLastError(), Narrow(x.backup).c_str());
            } else {
                Log("rollback: cannot put back %s: the new file could not be removed (its copy stays in %s)", x.rel.c_str(), Narrow(x.backup).c_str());
            }
            if (!undone) restored = false;
            else if (!journal.Line("undone\t" + std::to_string(it->k), true)) { restored = false; Log("rollback: the journal cannot be written (error %lu): the rest is left to the next start", GetLastError()); break; }
        }
        journal.Close();
        if (restored) ClearWork(work);
        lock.Release();  // (its file goes with it, so that a folder this run made can go too)
        for (auto it = made.rbegin(); it != made.rend(); ++it) RemoveDirectoryW(it->c_str());
        Log("rollback %s: the folder is as before the run", restored ? "complete" : "INCOMPLETE");
        res.cancelled = code == kExitCancelled && restored;
        res.restored = restored;
        return fail(code, restored ? msg : msg + " Some files could not be put back; see the log.");
    };

    const double t_write = Now();
    // 1. Write every new file into the work folder, checked.
    prog.phase = 1;
    std::vector<uint8_t> copybuf;
    // One buffer for a filtered file or an hd blob (the filters regroup bytes across the whole file): at most the
    // largest such file (about 90 MB in the real set), its capacity kept from file to file.
    std::vector<uint8_t> fbuf;
    Unfilter unfilter;
    std::vector<double> pack_seconds(opt.packs.size(), 0.0);
    std::vector<uint64_t> pack_files(opt.packs.size(), 0), pack_bytes(opt.packs.size(), 0), pack_rebuilt(opt.packs.size(), 0);
    double t_inflate = 0, t_rebuild = 0;  // (the time of filtered files, and of rebuilds: their own MB/s in the log)
    uint64_t b_inflate = 0, b_rebuild = 0;
    bool cancelled = false;
    // An entry's bytes into fbuf, the filter undone (`size` the file's): false with `why` on damage.
    auto decode = [&](ZipReader& z, size_t entry, FilterKind f, uint32_t header, uint64_t size, std::string& why) {
        unfilter.Begin(f, header, size, fbuf);
        bool over = false;
        bool ok = z.Extract(z.Entries()[entry], [&](const uint8_t* d, size_t n) {
            if (!unfilter.Feed(d, n)) { over = true; return false; }
            return true;
        }, why);
        if (over) why = z.Entries()[entry].name + ": more data than the file's size";
        if (ok && !unfilter.Complete()) { ok = false; why = z.Entries()[entry].name + ": less data than the file's size"; }
        return ok && !over;
    };
    for (size_t i = 0; i < items.size(); ++i) {
        Item& it = items[i];
        if (it.kind == Item::Remove) continue;
        if (prog.cancel) { cancelled = true; break; }
        prog.SetItem(it.rel);
        const bool from_pack = it.kind == Item::FromPack || it.kind == Item::CopyOf || it.kind == Item::Rebuild;
        prog.source = it.kind == Item::FromPayload ? -1 : from_pack ? it.source : 1000;
        prog.rebuilding = it.kind == Item::Rebuild;
        it.tmp = Join(work, L"n" + std::to_wstring(i));
        const double ts = Now();
        HANDLE out = CreateFileW(it.tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (out == INVALID_HANDLE_VALUE) return rollback(kExitFailed, "Could not write into " + Narrow(target) + " (error " + std::to_string(GetLastError()) + ").");
        if (it.bytes >= (1u << 20)) {
            FILE_ALLOCATION_INFO fa{};
            fa.AllocationSize.QuadPart = (LONGLONG)it.bytes;
            SetFileInformationByHandle(out, FileAllocationInfo, &fa, sizeof fa);
        }
        Sha256 sha;
        bool write_failed = false;
        DWORD write_error = 0;
        auto sink = [&](const uint8_t* d, size_t n) {
            DWORD put = 0;
            if (!WriteFile(out, d, (DWORD)n, &put, nullptr) || put != n) { write_failed = true; write_error = GetLastError(); return false; }
            if (!it.sha256.empty()) sha.Update(d, n);
            uint64_t now = prog.done.fetch_add(n) + n;
            if (opt.test_cancel_after && now >= opt.test_cancel_after) prog.cancel = true;
            return !prog.cancel.load();
        };
        // fbuf to the file, a buffer at a time (each through the sink: hashed, counted, a Cancel seen)
        auto put_buf = [&](const uint8_t* d, uint64_t n) {
            for (uint64_t at = 0; at < n;) {
                size_t k = (size_t)std::min<uint64_t>(n - at, 1u << 20);
                if (!sink(d + at, k)) return false;
                at += k;
            }
            return true;
        };
        bool ok = true;
        std::string why;
        if (it.kind == Item::FromPayload) {
            ok = pz.Extract(pz.Entries()[it.entry], sink, why);
        } else if (it.kind == Item::FromPack && it.filter == FilterKind::None) {
            ZipReader& z = *zips[it.source];
            ok = z.Extract(z.Entries()[it.entry], sink, why);
        } else if (it.kind == Item::FromPack) {
            // A filtered file: inflated into the buffer with the filter undone on the way, then written.
            ZipReader& z = *zips[it.source];
            const double td = Now();
            ok = decode(z, it.entry, it.filter, it.header, it.bytes, why) && put_buf(fbuf.data(), it.bytes);
            t_inflate += Now() - td;
            b_inflate += it.bytes;
        } else if (it.kind == Item::CopyOf || it.kind == Item::FromDisk) {
            // A copy: the bytes of the file it copies, as just written into the work folder; or a program file of the
            // install folder, into the kept version or out of it.
            const std::wstring& src = it.kind == Item::CopyOf ? items[it.from].tmp : it.src;
            HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (in == INVALID_HANDLE_VALUE) { ok = false; why = it.rel + ": the file it copies cannot be read"; }
            copybuf.resize(1u << 20);
            for (uint64_t left = it.bytes; ok && left > 0;) {
                DWORD want = (DWORD)std::min<uint64_t>(left, copybuf.size()), got = 0;
                if (!ReadFile(in, copybuf.data(), want, &got, nullptr) || got == 0) { ok = false; why = it.rel + ": the file it copies is shorter"; break; }
                ok = sink(copybuf.data(), got);
                left -= got;
            }
            if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
        } else if (it.kind == Item::Rebuild) {
            // The original again: the blob (its header and its largest level, checked) + the reduced file without its
            // own header (this run's new file, or the installed one; its sha256 checked as it is read).
            ZipReader& z = *zips[it.source];
            const double tr = Now();
            ok = decode(z, it.entry, it.filter, it.header, it.blob_bytes, why);
            if (ok) {
                Sha256 bh;
                bh.Update(fbuf.data(), (size_t)it.blob_bytes);
                if (bh.Hex() != it.blob_sha256) { ok = false; why = it.rel + ".fatop: its sha256 is not the one pack-files.json lists"; }
            }
            const std::wstring src = it.from != SIZE_MAX ? items[it.from].tmp : it.dest;
            HANDLE in = ok ? CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr) : INVALID_HANDLE_VALUE;
            if (ok && in == INVALID_HANDLE_VALUE) { ok = false; why = it.rel + ": the reduced file cannot be read (error " + std::to_string(GetLastError()) + ")"; }
            Sha256 rh;
            uint64_t rsize = 0;
            if (ok) ok = put_buf(fbuf.data(), it.blob_bytes);
            copybuf.resize(4u << 20);
            for (bool first = true; ok;) {
                DWORD got = 0;
                DWORD want = first ? it.header_bytes : (DWORD)copybuf.size();
                if (!ReadFile(in, copybuf.data(), want, &got, nullptr)) { ok = false; why = it.rel + ": the reduced file cannot be read"; break; }
                if (got == 0) break;
                rh.Update(copybuf.data(), got);
                rsize += got;
                if (rsize > it.reduced_bytes) { ok = false; why = it.rel + " is neither the reduced file nor the original (its size)"; break; }
                if (!first) ok = sink(copybuf.data(), got);
                else if (got != it.header_bytes) { ok = false; why = it.rel + ": the reduced file is shorter than its header"; break; }
                first = false;
            }
            if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
            if (ok && (rsize != it.reduced_bytes || rh.Hex() != it.reduced_sha256)) { ok = false; why = it.rel + " is neither the base's reduced file nor the original (its sha256)"; }
            t_rebuild += Now() - tr;
            b_rebuild += it.bytes;
            if (ok) ++pack_rebuilt[it.source];
        } else if (it.kind == Item::Generated) {
            ok = sink((const uint8_t*)it.content.data(), it.content.size());
        } else if (it.kind == Item::CopySelf) {
            HANDLE in = CreateFileW(pay.exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (in == INVALID_HANDLE_VALUE) { ok = false; why = "the setup cannot read itself"; }
            copybuf.resize(1u << 20);
            uint64_t left = it.bytes;
            while (ok && left > 0) {
                DWORD want = (DWORD)std::min<uint64_t>(left, copybuf.size()), got = 0;
                if (!ReadFile(in, copybuf.data(), want, &got, nullptr) || got == 0) { ok = false; why = "the setup cannot read itself"; break; }
                ok = sink(copybuf.data(), got);
                left -= got;
            }
            if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
        }
        // (on the disk before they take their place, for the backups go at the run's end: the player's files put aside, the
        // setup's records, without which nobody knows the folder as an install, and the program. A part's file that a
        // power cut spoils is found by the launcher's check and fetched again; there are thousands of them.)
        if (ok && !from_pack && !FlushFileBuffers(out)) { ok = false; write_failed = true; write_error = GetLastError(); }
        CloseHandle(out);
        it.placed = false;
        if (!ok && prog.cancel && why.empty() && !write_failed) { cancelled = true; break; }
        if (write_failed) return rollback(kExitFailed, "Could not write " + it.rel + " (error " + std::to_string(write_error) + (write_error == ERROR_DISK_FULL ? ": the drive is full" : "") + ").");
        if (!ok) {
            if (it.kind == Item::FromDisk) return rollback(kExitFailed, "A file of the install could not be copied: " + why + ".");
            std::string from = from_pack ? "the pack " + opt.packs[it.source].file : "the setup's payload";
            return rollback(kExitFailed, "A file in " + from + " is damaged: " + why + ".");
        }
        if (!it.sha256.empty() && sha.Hex() != it.sha256) {
            if (it.kind == Item::FromDisk) return rollback(kExitFailed, "The file " + it.rel + " is not as it was installed (SHA-256 differs).");
            if (it.kind == Item::CopySelf) return rollback(kExitFailed, "The setup's own file changed while it was read.");
            if (it.kind == Item::FromPayload) return rollback(kExitFailed, "The program file " + it.rel + " does not match its manifest (SHA-256 differs).");
            if (it.kind == Item::Rebuild) return rollback(kExitFailed, "The pack " + opt.packs[it.source].file + ": " + it.rel + ": the rebuild is not the original (sha256).");
            return rollback(kExitFailed, "A file in the pack " + opt.packs[it.source].file + " is damaged: " + it.rel + ": its sha256 is not the one pack-files.json lists.");
        }
        const double dt = Now() - ts;
        if (it.kind == Item::FromPayload) { res.payload_seconds += dt; ++res.payload_files; res.payload_bytes += it.bytes; }
        if (from_pack) { pack_seconds[it.source] += dt; ++pack_files[it.source]; pack_bytes[it.source] += it.bytes; }
        ++res.files;
        res.bytes += it.bytes;
    }
    if (cancelled) return rollback(kExitCancelled, "The install was cancelled.");
    prog.rebuilding = false;
    if (b_inflate)
        Log("filtered files: %s inflated and unfiltered in %.2f s = %.0f MB/s (a buffer of %s at most)", HumanBytes(b_inflate).c_str(), t_inflate,
            t_inflate > 0 ? b_inflate / 1e6 / t_inflate : 0.0, HumanBytes(fbuf.capacity()).c_str());
    if (b_rebuild)
        Log("rebuilt: %s of originals in %.2f s = %.0f MB/s (blob decoded, reduced file read, both checked)", HumanBytes(b_rebuild).c_str(), t_rebuild,
            t_rebuild > 0 ? b_rebuild / 1e6 / t_rebuild : 0.0);
    {
        // (the buffer back to the system before the commit)
        std::vector<uint8_t>().swap(fbuf);
    }

    const double t_place = Now();
    // 2. Put everything in place: the old file (if any) to a backup, the new one to its place. Each step's line is on
    // disk before its rename, with the "done" of the step before it (see RecoverWork).
    prog.phase = 2;
    prog.SetItem("");
    TestPause("commit");
    if (!journal.Open(Join(work, L"journal")) || !journal.Line(std::string(kJournalHead) + "\nroot\t" + Narrow(target), true)) return rollback(kExitFailed, "Could not write the journal in " + Narrow(work) + ".");
    // (the install folder itself, when this run made it: an interrupted first install leaves no folder behind)
    for (auto& d : made)
        if (!IsInside(d, work)) journal.Line("mkdir\t" + Narrow(d));
    std::vector<bool> has_old(items.size());
    for (size_t i = 0; i < items.size(); ++i) has_old[i] = IsFile(items[i].dest);
    {
        uint64_t n = 0;
        for (auto& x : items) n += x.kind != Item::Remove && !x.no_place ? 1 : 0;
        prog.placed = 0;
        prog.to_place = n;
    }
    uint64_t step = 0;
    double t_journal = 0, t_rename = 0, t_folders = 0;  // (where the commit's time goes, for the log)
    // One step: its line on disk, the rename, its "done"; a rename that fails is recorded as undone at once.
    auto rename_step = [&](size_t i, bool backup, const std::wstring& from, const std::wstring& to) -> bool {
        const uint64_t k = ++step;
        double tj = Now();
        bool written = journal.Line(std::string(backup ? "backup\t" : "place\t") + std::to_string(k) + "\t" +
                                        Narrow(backup ? items[i].dest : from) + "\t" + Narrow(backup ? to : items[i].dest), true);
        t_journal += Now() - tj;
        if (!written) { SetLastError(ERROR_WRITE_FAULT); return false; }
        double tr = Now();
        if (!MoveFileExW(from.c_str(), to.c_str(), 0)) {
            DWORD e = GetLastError();
            journal.Line("undone\t" + std::to_string(k), true);
            SetLastError(e);
            return false;
        }
        t_rename += Now() - tr;
        done_steps.push_back({k, i, backup});
        journal.Line("done\t" + std::to_string(k));
#ifdef FAS_TEST_HOOKS
        if (opt.test_crash_at && k == opt.test_crash_at) {
            Log("TEST (/crashat=%llu): the process ends hard in the middle of the commit", (unsigned long long)k);
            TerminateProcess(GetCurrentProcess(), 99);
        }
        TestPause("commit-" + std::to_string(k));
#endif
        return true;
    };
    for (size_t i = 0; i < items.size(); ++i) {
        Item& it = items[i];
        if (prog.cancel) return rollback(kExitCancelled, "The install was cancelled.");
        if (it.no_place) continue;  // (a reduced file rebuilt in this run: a source only, gone with the work folder)
        size_t before = made.size();
        double tf = Now();
        if (!ensure(Parent(it.dest))) return rollback(kExitFailed, "Could not make the folder for " + it.rel + ".");
        t_folders += Now() - tf;
        for (size_t m = before; m < made.size(); ++m) journal.Line("mkdir\t" + Narrow(made[m]));
        if (has_old[i]) {
            std::wstring b = Join(work, L"o" + std::to_wstring(i));
            if (!rename_step(i, true, it.dest, b))
                return rollback(kExitFailed, "Could not replace " + it.rel + " (in use? error " + std::to_string(GetLastError()) + ").");
            it.backup = b;
        }
        if (it.kind == Item::Remove) { ++res.stale_removed; continue; }
        prog.SetItem(it.rel);  // (the file being put in place, as the other phases show theirs)
        if (!rename_step(i, false, it.tmp, it.dest))
            return rollback(kExitFailed, "Could not put " + it.rel + " in place (error " + std::to_string(GetLastError()) + ").");
        it.placed = true;
        prog.placed.fetch_add(1);
    }
    Log("commit: %llu renames %.2f s, journal %.2f s (a flush per step), folders %.2f s", (unsigned long long)step, t_rename, t_journal, t_folders);

    const double t_after = Now();
    // 3. The point of no return: the journal says so, the backups go; the folders the removed files leave empty go too.
    prog.phase = 3;
    if (!journal.Line("complete", true)) {
        // (whether the word is on the disk nobody can say now. Nothing is touched any more, neither the new files nor the old ones'
        // copies: read at the next start, it means the new version, and without it all goes back. Either is whole)
        const std::string why = std::to_string(GetLastError());
        journal.Close();
        res.restored = false;
        return fail(kExitFailed, "The last step could not be written to the drive (error " + why + "). The next start puts this in order.");
    }
    journal.Close();
    if (!ClearWork(work)) Log("the install is complete; the rest of its work folder is cleared by the next run");
    for (auto& it : items) {
        if (it.kind != Item::Remove) continue;
        for (std::wstring d = Parent(it.dest); IsInside(d, target) && Lower(d) != Lower(target); d = Parent(d))
            if (!RemoveDirectoryW(d.c_str())) break;
    }
    if (known.removing) {  // (and the empty folders of what the stopped uninstall had taken away)
        std::map<std::wstring, bool> inside;
        for (auto& [key, rel] : known.ours) {
            const std::wstring p = Join(target, Widen(rel));
            if (!IsDir(Parent(p)) || !PathSafe(p, target, inside)) continue;
            for (std::wstring d = Parent(p); IsInside(d, target) && Lower(d) != Lower(target); d = Parent(d))
                if (!RemoveDirectoryW(d.c_str())) break;
        }
    }
    Log("phases: planning %.2f s, writing and checking %.2f s, putting in place %.2f s, clearing %.2f s", t_write - t0, t_place - t_write,
        t_after - t_place, Now() - t_after);
    for (size_t pi = 0; pi < opt.packs.size(); ++pi) {
        const PackPlan& P = plans[pi];
        std::string tex = P.info.group == "hd" ? "full" : !P.info.hd_pack.empty() ? (P.hd_in_run >= 0 ? "full" : "standard") : "";
        res.packs.push_back({P.info.name, P.info.kind, pack_files[pi], pack_bytes[pi], pack_seconds[pi], P.info.group, tex, pack_rebuilt[pi], P.already});
        double mbs = pack_seconds[pi] > 0 ? pack_bytes[pi] / 1048576.0 / pack_seconds[pi] : 0;
        Log("pack %s: %llu files, %s in %.3f s = %.0f MB/s%s%s", P.info.name.c_str(), (unsigned long long)pack_files[pi],
            HumanBytes(pack_bytes[pi]).c_str(), pack_seconds[pi], mbs,
            P.info.group == "hd" ? (", " + std::to_string(pack_rebuilt[pi]) + " rebuilt, " + std::to_string(P.already) + " already full").c_str() : "",
            tex.empty() ? "" : ("; textures " + tex).c_str());
    }
    if (pay.present) {
        double mbs = res.payload_seconds > 0 ? res.payload_bytes / 1048576.0 / res.payload_seconds : 0;
        Log("payload: %llu files, %s in %.3f s = %.0f MB/s", (unsigned long long)res.payload_files, HumanBytes(res.payload_bytes).c_str(),
            res.payload_seconds, mbs);
    }

    // Outside the folder, only when asked: shortcuts and the Apps list entry. A failure here is reported, the
    // install stands.
    if (!shortcuts.empty() || opt.registry) {
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const std::wstring game = Join(target, L"FA Remastered.exe"), starter = Join(target, kLauncherName);
        const std::wstring alone = Lower(ShortcutPaths()[2]);
        std::vector<std::wstring> recorded = kept_shortcuts;
        bool registry = known.registry;
        for (auto& s : shortcuts) {
            const std::wstring& exe = Lower(s) == alone ? game : starter;
            // One install a user is the model: a shortcut of the same name that starts another install is taken over
            // (and said so); that install's uninstall then leaves it alone (it checks what the shortcut starts).
            if (IsFile(s)) {
                std::wstring was = ShortcutTarget(s);
                if (!IsInside(FullPath(was), target)) Log("shortcut %s taken over: it started %s", Narrow(s).c_str(), Narrow(was).c_str());
            }
            if (!MakeShortcut(s, exe, target, starter, Lower(s) == alone ? 1 : 0)) { Log("shortcut not made: %s", Narrow(s).c_str()); continue; }
            res.shortcuts.push_back(s);
            if (std::none_of(recorded.begin(), recorded.end(), [&](const std::wstring& r) { return Lower(r) == Lower(s); })) recorded.push_back(s);
            WriteSmallFile(Join(target, L"setup.json"), SetupRecord(says, FullPath(opt.faf), own, recorded, registry));
        }
        if (opt.registry) {
            std::wstring other = UninstallEntryLocation();
            if (!other.empty() && Lower(FullPath(other)) != Lower(target)) Log("the Apps list entry taken over: it named %s", Narrow(other).c_str());
            // (its size: everything of ours that is there now, not what this run wrote)
            uint64_t size = 0;
            for (auto& [key, rel] : ReadKnown(target).ours) {
                PathFacts pf = LookAtPath(Join(target, Widen(rel)));
                if (pf.exists && !pf.dir) size += pf.size;
            }
            res.registry = WriteUninstallEntry(target, says.date, size);
            if (!res.registry) Log("the Apps list entry was not written");
            else {
                registry = true;
                WriteSmallFile(Join(target, L"setup.json"), SetupRecord(says, FullPath(opt.faf), own, recorded, registry));
            }
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }
    res.seconds = Now() - t0;
    Log("install done: %llu files, %s in %.2f s; %llu foreign file(s) replaced, %llu earlier file(s) removed", (unsigned long long)res.files,
        HumanBytes(res.bytes).c_str(), res.seconds, (unsigned long long)res.foreign_replaced, (unsigned long long)res.stale_removed);
    prog.phase = 5;
    return res;
}

// ---- Safety of what is deleted -----------------------------------------------------------------------------------

bool ReallyInside(const std::wstring& path, const std::wstring& target) {
    // Inside by its letters, and no link or junction (a reparse point) on the way from the install folder down to the
    // file, the file itself included: as package.py unpack refuses them, nothing is written, backed up or deleted
    // through one, wherever it leads.
    const std::wstring t = FullPath(target), p = FullPath(path);
    if (!IsInside(p, t) || Lower(p) == Lower(t)) return false;
    std::wstring at = t;
    size_t i = t.size() + (t.back() == L'\\' ? 0 : 1);
    while (i <= p.size()) {
        size_t e = p.find(L'\\', i);
        if (e == std::wstring::npos) e = p.size();
        at = p.substr(0, e);
        DWORD a = GetFileAttributesW(at.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) return true;  // (nothing more exists on the way: nothing to follow)
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) return false;
        i = e + 1;
    }
    return true;
}

std::vector<std::wstring> ShortcutPaths() {
    std::wstring start = KnownFolder(1), desk = KnownFolder(2);
#ifdef FAS_TEST_HOOKS
    wchar_t buf[4096];
    DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_TEST_SHORTCUT_DIRS", buf, 4096);
    if (n > 0 && n < 4096) {
        std::wstring v(buf, n);
        size_t bar = v.find(L'|');
        if (bar != std::wstring::npos && bar > 0 && bar + 1 < v.size()) {
            start = FullPath(v.substr(0, bar));
            desk = FullPath(v.substr(bar + 1));
            Log("TEST OVERRIDE (FAR_SETUP_TEST_SHORTCUT_DIRS): shortcuts go to %s and %s, NOT the Start menu or the Desktop",
                Narrow(start).c_str(), Narrow(desk).c_str());
        }
    }
#endif
    return {Join(start, L"FA Remastered.lnk"), Join(desk, L"FA Remastered.lnk"), Join(start, L"FA Remastered (without the launcher).lnk")};
}

std::string SettingsRemovable(const std::wstring& settings, const std::wstring& target) {
    std::wstring s = FullPath(settings);
    if (s.size() <= 3) return "it is a drive's root";
    if (Lower(LeafName(s)) != L"fa remastered") return "its name is not \"FA Remastered\"";
    if (!target.empty() && IsInside(target, s)) return "it is the install folder, or holds it";
    const KNOWNFOLDERID* ids[] = {&FOLDERID_Profile, &FOLDERID_LocalAppData, &FOLDERID_RoamingAppData, &FOLDERID_LocalAppDataLow,
                                  &FOLDERID_Documents, &FOLDERID_Desktop, &FOLDERID_Programs, &FOLDERID_Windows,
                                  &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_Downloads};
    std::vector<std::wstring> known;
    for (auto* id : ids) known.push_back(KnownFolderPath(*id));
    known.push_back(TempFolder());
    for (auto& k : known)
        if (!k.empty() && IsInside(k, s)) return "it is, or holds, one of Windows' own folders (" + Narrow(k) + ")";
    // Not an install of the program (a second install's folder of the same name), and only a folder the program itself
    // has written into: its preferences (Game.prefs), the folder its starts make for FAF's init file (faf-init), or its
    // own logs (logs\moho64ui_*.log). A folder of that name with none of these is someone else's.
    if (HasMarker(s)) return "it holds an install of FA Remastered (its setup.json), not the settings";
    bool written = IsFile(Join(s, L"Game.prefs")) || IsDir(Join(s, L"faf-init")) || IsFile(Join(s, L"launcher.cfg"));
    if (!written) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileExW(Join(s, L"logs\\moho64ui_*.log").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (f != INVALID_HANDLE_VALUE) { written = true; FindClose(f); }
    }
    if (!written) return "it holds nothing the program writes (no Game.prefs, faf-init, launcher.cfg or logs\\moho64ui_*.log): not its settings folder";
    return {};
}

// ---- Uninstalling ------------------------------------------------------------------------------------------------

// The effects' pictures that the program made at its first start (ui/app/stock_pictures.cpp): the files that bear its mark
// behind byte 32, and the folders that are empty then. Nothing else, and never through a link.
static void RemoveMadePictures(const std::wstring& folder, uint64_t& files, uint64_t& bytes) {
    const DWORD fa = GetFileAttributesW(folder.c_str());
    if (fa == INVALID_FILE_ATTRIBUTES || !(fa & FILE_ATTRIBUTE_DIRECTORY) || (fa & FILE_ATTRIBUTE_REPARSE_POINT)) return;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(Join(folder, L"*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        const std::wstring p = Join(folder, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { RemoveMadePictures(p, files, bytes); continue; }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        char head[48] = {};
        DWORD got = 0;
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        const bool ours = ReadFile(h, head, sizeof head, &got, nullptr) && got == sizeof head && memcmp(head, "DDS ", 4) == 0 && memcmp(head + 32, "FA Remastered   ", 16) == 0;
        CloseHandle(h);
        if (ours && DeleteFileW(p.c_str())) ++files, bytes += ((uint64_t)fd.nFileSizeHigh << 32) + fd.nFileSizeLow;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    RemoveDirectoryW(folder.c_str());  // (only when it is empty)
}

UninstallResult RunUninstall(const UninstallOptions& opt, Progress& prog) {
    UninstallResult r;
    const std::wstring target = FullPath(opt.target);
    Log("uninstall from %s (remove settings: %s, settings folder %s)", Narrow(target).c_str(), opt.remove_settings ? "yes" : "no",
        Narrow(opt.settings).c_str());
    auto fail = [&](const std::string& m) {
        r.code = kExitUninstallFailed;
        r.error = m;
        Log("uninstall FAILED: %s", m.c_str());
        prog.phase = 5;
        return r;
    };
    if (!IsDir(target)) return fail("There is no folder " + Narrow(target) + ".");
    if (!MayHoldInstall(target)) return fail("No install of FA Remastered was found in " + Narrow(target) + " (no setup.json with the setup's marker): nothing was touched.");
    FolderLock lock;
    if (!lock.Take(target)) return fail(lock.Why());
    // (a first install that had stopped half way, while it wrote or while it put files in place: undoing it takes its files away,
    // its downloads and the rest go below)
    const std::wstring record = Join(target, L"setup.json");
    const bool begun = IsFile(Join(Join(target, kWorkName), kWorkMarker));
    size_t taken = 0;
    {
        std::string note;
        if (!RecoverWork(target, note, nullptr, &taken)) return fail("The folder cannot be used: " + note + "." + (SelfMoved() ? " Run the setup again: it puts the rest right." : ""));
    }
    const bool never = begun && !LookAtPath(record).exists;
    if (never) {
        r.removed += taken;
        Log("uninstall: the install here had never been finished, and was taken away");
    }
    Known k = ReadKnown(target);
    if (!k.any && !never) return fail("No install of FA Remastered was found in " + Narrow(target) + ".");
    // (install.cfg names FAF's folder: read now, before it is removed with the rest, for the settings check below)
    const FilesAsk installed = InstalledFiles(target);
    r.ignored = k.ignored;

    std::vector<std::string> files;
    for (auto& [key, rel] : k.ours) files.push_back(rel);
    prog.total = files.size();
    prog.phase = 1;
    const std::wstring self = Lower(FullPath(ExePath()));
    std::set<std::wstring> dirs;
    std::vector<std::string> stuck;
    std::map<std::wstring, bool> inside;  // folder -> it really lies in the install folder (asked once per folder)
    if (std::string p = RunningHere(target, k); !p.empty()) return fail("FA Remastered is running (" + p + "): close it and try again. Nothing was removed.");
    // From here to the end the folder is an install being removed: setup.json says so, and lists every file of ours, those
    // the packs' records and the manifest name too. It goes last, after uninstall.exe and install.cfg, and only when every
    // other file has gone. So a removal that stops half way (a file held by another program, the power) can be finished by
    // removing again, or put right by installing again, which then takes no pack for installed (RefreshChoices, ReadKnown).
    // (Until 12-22 the records went with the rest, and such a folder could be neither uninstalled nor installed into.)
    if (!never) {
        std::string text, err;
        Json j;
        if (!ReadSmallFile(Join(target, L"setup.json"), text, 16u << 20) || !ParseJson(text, j, err) || j.type != Json::Object)
            return fail("setup.json cannot be read. Nothing was removed.");
        auto set = [&](const char* key, Json v) {
            for (auto& kv : j.obj) if (kv.first == key) { kv.second = std::move(v); return; }
            j.obj.emplace_back(key, std::move(v));
        };
        Json list, yes;
        list.type = Json::Array, yes.type = Json::Bool, yes.b = true;
        for (auto& rel : files) { Json f; f.type = Json::String; f.str = rel; list.arr.push_back(std::move(f)); }
        set("files", std::move(list));
        set("removing", std::move(yes));
        if (!PathSafe(Join(target, L"setup.json"), target, inside) || !WriteSmallFile(Join(target, L"setup.json"), WriteJson(j) + "\n"))
            return fail("setup.json cannot be written (error " + std::to_string(GetLastError()) + "; held by another program?). Nothing was removed.");
    }
    auto rank = [](const std::string& rel) {
        const std::string l = Narrow(Lower(Widen(rel)));
        return l == "setup.json" ? 2 : l == "install.cfg" || l == "uninstall.exe" ? 1 : 0;
    };
    std::stable_sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) { return rank(a) < rank(b); });
    for (auto& rel : files) {
        if (!stuck.empty() && rank(rel) > 0) break;
        std::wstring p = Join(target, Widen(rel));
        prog.SetItem(rel);
        prog.done++;
        // A path that passed the record checks may still lead outside through a link or junction inside the folder:
        // only what really lies in the install folder is touched.
        bool in = PathSafe(p, target, inside);
        if (!in) {
            ++r.ignored;
            Log("record entry ignored: %s has a link or junction on its way (or is one): not touched", rel.c_str());
            continue;
        }
        for (std::wstring d = Parent(p); IsInside(d, target) && Lower(d) != Lower(target); d = Parent(d)) dirs.insert(d);
        // (where a recovery had to move this program aside, the file at its old place is another one, and goes)
        if (Lower(FullPath(p)) == self && !SelfMoved()) { r.stays = LeafName(p); continue; }
        if (!IsFile(p)) { ++r.missing; continue; }
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(p.c_str())) ++r.removed;
        else stuck.push_back(rel);
    }
    if (!stuck.empty()) {
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) RemoveDirectoryW(it->c_str());  // (the empty ones)
        return fail(std::to_string(stuck.size()) + " file(s) are held by another program, the first " + stuck[0] +
                    ". Close FA Remastered (or wait a moment, if a virus scanner is at work) and remove it again: the rest goes then.");
    }
    // The setup's own downloads (packs\download, known by its marker): its part files and partial files go too.
    {
        const std::wstring dl = Join(target, L"packs\\download");
        // (packs and download both real folders of the install folder: through a link or junction on either, nothing)
        DWORD a = GetFileAttributesW(dl.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && ReallyInside(dl, target) && OwnWorkFolder(dl)) {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW(Join(dl, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    std::wstring n = Lower(fd.cFileName);
                    if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                    // (<file>.fapack.NNN, and with .partial or .pieces after it, only)
                    std::wstring base = n;
                    for (std::wstring_view end : {L".partial", L".pieces"}) if (n.size() > end.size() && n.ends_with(end)) base = n.substr(0, n.size() - end.size());
                    bool part = base.size() > 11 && base.compare(base.size() - 11, 8, L".fapack.") == 0 && iswdigit(base[base.size() - 1]) &&
                                iswdigit(base[base.size() - 2]) && iswdigit(base[base.size() - 3]);
                    // (and the program's own piece of an update: download.h kCoreFile)
                    part = part || n == L"program-update.bin";
                    // (a part file with a second name elsewhere loses only this name, as any file deleted here)
                    if (part && DeleteFileW(Join(dl, fd.cFileName).c_str())) ++r.removed;
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            DeleteFileW(Join(dl, kWorkMarker).c_str());
            RemoveDirectoryW(dl.c_str());
            dirs.insert(Join(target, L"packs"));
        }
    }
    dirs.insert(Join(target, L"packs"));  // (an update's downloads were in it: empty where no part is installed)
    // Deepest folders first, each only when empty: a folder holding a file of the player's stays; a link or junction
    // is never removed.
    std::vector<std::wstring> ds(dirs.begin(), dirs.end());
    std::sort(ds.begin(), ds.end(), [](const std::wstring& a, const std::wstring& b) {
        return std::count(a.begin(), a.end(), L'\\') > std::count(b.begin(), b.end(), L'\\');
    });
    for (auto& d : ds) {
        DWORD a = GetFileAttributesW(d.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_REPARSE_POINT)) RemoveDirectoryW(d.c_str());
    }

    // Shortcuts: only a file that is exactly one of those the setup itself makes.
    if (opt.allow_shortcuts && !k.shortcuts.empty()) {
        std::vector<std::wstring> mine = ShortcutPaths();
        for (auto& s : k.shortcuts) {
            std::wstring full = Lower(FullPath(s));
            bool ours = std::any_of(mine.begin(), mine.end(), [&](const std::wstring& m) { return Lower(FullPath(m)) == full; });
            if (!ours) {
                ++r.ignored;
                Log("record entry ignored: the shortcut %s is not one the setup makes", Narrow(s).c_str());
                continue;
            }
            if (!IsFile(s)) continue;
            // Only while it still starts this install: a later install into another folder may have taken it over.
            std::wstring points = ShortcutTarget(s);
            if (Lower(FullPath(points)) != Lower(Join(target, L"FA Remastered.exe")) && Lower(FullPath(points)) != Lower(Join(target, kLauncherName))) {
                Log("shortcut %s kept: it starts %s now, not this install", Narrow(s).c_str(), Narrow(points).c_str());
                continue;
            }
            if (DeleteFileW(s.c_str())) Log("shortcut removed: %s", Narrow(s).c_str());
        }
    }
    if (opt.allow_registry && k.registry) {
        HKEY key;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
            wchar_t loc[4096] = {};
            DWORD sz = sizeof loc - sizeof(wchar_t), type = 0;
            bool mine = RegQueryValueExW(key, L"InstallLocation", nullptr, &type, (BYTE*)loc, &sz) == ERROR_SUCCESS && type == REG_SZ &&
                        Lower(FullPath(loc)) == Lower(target);
            RegCloseKey(key);
            // Only the entry that names this folder: another install's entry is left alone.
            if (mine) RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
        }
    }

    // What is left in the folder is the player's (links and junctions are counted, not followed).
    std::function<void(const std::wstring&)> count = [&](const std::wstring& d) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileExW(Join(d, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (f == INVALID_HANDLE_VALUE) return;
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            std::wstring p = Join(d, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) count(p);
            else if (Lower(FullPath(p)) != self && Lower(std::wstring(fd.cFileName)) != Lower(std::wstring(kLockName)) && Lower(fd.cFileName) != kOldSelf) ++r.left;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    };
    count(target);

    if (!opt.settings.empty()) {  // (made by the program from the game's files, ~460 MB, and made again by a copy that needs them: no setting)
        uint64_t files = 0, bytes = 0;
        RemoveMadePictures(Join(FullPath(opt.settings), L"effect pictures"), files, bytes);
        if (files) Log("effect pictures: %llu removed, %s", (unsigned long long)files, HumanBytes(bytes).c_str());
    }
    if (opt.remove_settings && !opt.settings.empty()) {
        std::wstring s = FullPath(opt.settings);
        std::string why = SettingsRemovable(s, target);
        // Nor FAF's folder or the game's, or anything inside or around them (install.cfg names FAF).
        if (why.empty()) {
            std::vector<std::wstring> theirs = {DefaultFafFolder()};
            if (!installed.faf.empty()) theirs.push_back(installed.faf);
            if (!installed.game.empty()) theirs.push_back(installed.game);
            for (size_t n = theirs.size(), i = 0; i < n; ++i) {
                FafCheck fc = CheckFaf(theirs[i]);
                if (!fc.game.empty()) theirs.push_back(fc.game);
            }
            for (auto& x : theirs)
                if (IsInside(s, x) || IsInside(x, s)) { why = "it is, holds or lies in FAF's or the game's folder (" + Narrow(x) + ")"; break; }
        }
        if (!IsDir(s)) {
            Log("settings folder %s: not there, nothing to remove", Narrow(s).c_str());
        } else if (!why.empty()) {
            r.settings_note = why;
            Log("settings folder %s KEPT although its removal was asked: %s", Narrow(s).c_str(), why.c_str());
        } else {
            r.settings_removed = RemoveTree(s);
            Log("settings folder %s %s", Narrow(s).c_str(), r.settings_removed ? "removed" : "NOT fully removed");
        }
    }
    lock.Release();  // (its file goes with it, so that the emptied folder can go too)
    ClearOldSelf(target);
    if (SelfMoved() && IsFile(Join(target, kOldSelf))) {
        r.stays = kOldSelf;
    } else if (r.stays.empty() && Lower(FullPath(Parent(ExePath()))) == Lower(target) && IsFile(ExePath())) {
        r.stays = LeafName(ExePath());  // (started from here under another name, or one moved aside by an earlier run)
    }
    if (!r.stays.empty()) SetFileAttributesW(Join(target, r.stays).c_str(), FILE_ATTRIBUTE_NORMAL);  // (to be seen, for it is the player's to delete)
    if (r.stays.empty()) RemoveDirectoryW(target.c_str());
    else Log("uninstall: %s stays in the folder: a program that runs cannot delete itself", Narrow(r.stays).c_str());
    Log("uninstall: %llu removed, %llu already missing, %llu file(s) not ours left, %llu record entr%s ignored%s", (unsigned long long)r.removed,
        (unsigned long long)r.missing, (unsigned long long)r.left, (unsigned long long)r.ignored, r.ignored == 1 ? "y" : "ies",
        r.settings_note.empty() ? "" : ("; the settings folder was kept: " + r.settings_note).c_str());
    prog.phase = 5;
    return r;
}

std::wstring UninstallEntryLocation() {
    HKEY key;
    std::wstring r;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, KEY_READ, &key) != ERROR_SUCCESS) return r;
    wchar_t loc[4096] = {};
    DWORD sz = sizeof loc - sizeof(wchar_t), type = 0;
    if (RegQueryValueExW(key, L"InstallLocation", nullptr, &type, (BYTE*)loc, &sz) == ERROR_SUCCESS && type == REG_SZ) r = loc;
    RegCloseKey(key);
    return r;
}

bool WriteUninstallEntry(const std::wstring& target, const std::string& date, uint64_t bytes) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    auto str = [&](const wchar_t* n, const std::wstring& v) {
        return RegSetValueExW(k, n, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    auto dw = [&](const wchar_t* n, DWORD v) { return RegSetValueExW(k, n, 0, REG_DWORD, (const BYTE*)&v, sizeof v) == ERROR_SUCCESS; };
    std::wstring un = Join(target, L"uninstall.exe");
    bool ok = str(L"DisplayName", L"FA Remastered") && str(L"DisplayVersion", Widen(date)) && str(L"Publisher", L"FA Remastered") &&
              str(L"InstallLocation", target) && str(L"UninstallString", L"\"" + un + L"\"") &&
              str(L"QuietUninstallString", L"\"" + un + L"\" /silent") && str(L"DisplayIcon", un + L",0") &&
              dw(L"NoModify", 1) && dw(L"NoRepair", 1) && dw(L"EstimatedSize", (DWORD)std::min<uint64_t>(bytes / 1024, 0xFFFFFFFFu));
    RegCloseKey(k);
    return ok;
}

std::wstring ShortcutTarget(const std::wstring& lnk) {
    std::wstring out;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t buf[MAX_PATH * 4] = {};
            if (SUCCEEDED(sl->GetPath(buf, MAX_PATH * 4, nullptr, SLGP_RAWPATH))) out = buf;
        }
        if (pf) pf->Release();
        sl->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return out;
}

bool MakeShortcut(const std::wstring& lnk, const std::wstring& exe, const std::wstring& workdir, const std::wstring& icon, int which) {
    IShellLinkW* sl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl));
    if (FAILED(hr)) { Log("shortcut: the shell link object could not be made (0x%08lx)", (unsigned long)hr); return false; }
    sl->SetPath(exe.c_str());
    sl->SetWorkingDirectory(workdir.c_str());
    sl->SetIconLocation(icon.c_str(), which);
    sl->SetDescription(L"FA Remastered");
    IPersistFile* pf = nullptr;
    hr = sl->QueryInterface(IID_PPV_ARGS(&pf));
    if (SUCCEEDED(hr)) hr = pf->Save(lnk.c_str(), TRUE);
    if (FAILED(hr)) Log("shortcut: %s not saved (0x%08lx)", Narrow(lnk).c_str(), (unsigned long)hr);
    if (pf) pf->Release();
    sl->Release();
    return SUCCEEDED(hr);
}

}  // namespace fas
