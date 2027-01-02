// install.h - what the setup does, apart from drawing: finds FAF and the game, reads the payload and the art packs,
// installs as one transaction (all or nothing) on a worker thread, and uninstalls exactly what it installed.
#pragma once
#include "common.h"
#include "filters.h"
#include "json.h"
#include "zipread.h"

#include <atomic>
#include <map>
#include <mutex>
#include <set>

namespace fas {

// ---- FAF and the game ------------------------------------------------------------------------------------------

// The player's choice of game files (Chris, 2026-12-22): with FAF, or without it (the plain game's files alone).
// install.cfg keeps it as `files = faf` or `files = plain`; the program's start reads it (ui/app/find_game.h).
enum class Files { Auto, Faf, Plain };  // Auto: with FAF where it is there, else without
struct FilesAsk {
    Files files = Files::Auto;
    std::wstring faf;        // FAF's folder
    std::wstring game;       // the game's folder for a game without FAF (empty: looked for)
    bool operator==(const FilesAsk&) const = default;
};

struct FafCheck {
    FilesAsk asked;          // what this check was asked (CheckFiles)
    bool plain = false;      // a game without FAF: game_ok alone counts
    std::wstring faf;        // FAF's folder (default C:\ProgramData\FAForever)
    std::wstring game;       // the game's folder, read from fa_path.lua
    bool faf_ok = false;     // bin\init_faf.lua is there
    bool fapath_ok = false;  // fa_path.lua is there and names a folder
    bool game_ok = false;    // that folder exists and has gamedata
    bool nx2_ok = false;     // FAF's gamedata has .nx2 files
    int nx2_count = 0;
    std::string problem;     // the first failing check, in one plain sentence
    bool AllOk() const { return plain ? game_ok : faf_ok && fapath_ok && game_ok && nx2_ok; }
};

std::wstring DefaultFafFolder();
FafCheck CheckFaf(const std::wstring& faf_folder);
// The files the player chose, looked at. Without FAF the game is the folder asked for, else the one FAF's fa_path.lua
// names, else the first of Steam's libraries that has it.
FafCheck CheckFiles(const FilesAsk& ask);
// The choice an install in `target` was made with (its install.cfg); Auto and empty where there is none.
FilesAsk InstalledFiles(const std::wstring& target);
// The value of `fa_path = "..."` in fa_path.lua's text, read by pattern (the file is never run).
bool ParseFaPath(const std::string& lua, std::wstring& out);

// ---- The payload (the program's files, appended to the setup exe) ------------------------------------------------

struct ManifestFile {
    std::string path;    // forward slashes, relative to the install folder
    uint64_t bytes = 0;
    std::string sha256;  // lower-case hex
};

struct Payload {
    bool present = false;
    std::wstring exe;
    uint64_t offset = 0;     // where the zip starts in the exe (0 when there is none)
    uint64_t exe_size = 0;
    std::string date, commit;
    uint64_t bytes = 0, count = 0;
    std::vector<ManifestFile> files;
    std::string problem;     // set when a payload is there but damaged
    // The kept version (<install>\previous): the files lie in this folder, not in a zip; those that are not there are in
    // the install as they were (KeptVersion).
    std::wstring folder;
    std::string made;        // the manifest's "made", as package.py writes it
    int64_t program = 0;     // the program's number ("program"; before 1.2 none was told: 0)
    // What an install of it writes at most, where that is known (an update: the changed files); 0: `bytes`.
    uint64_t to_write = 0;
};

bool ReadPayload(const std::wstring& exe, Payload& p);

// The launcher's file in the install folder: a copy of the setup without its payload, as uninstall.exe is.
inline constexpr wchar_t kLauncherName[] = L"FA Remastered Launcher.exe";
inline constexpr char kPrevious[] = "previous/";
// Where a file goes that was the player's own at a place the install writes: nothing ever clears this folder.
inline constexpr char kYours[] = "your files/";
bool IsPrevious(const std::string& key);  // whether a FoldKey lies in kPrevious

// What the folder's manifest.json says is installed (its files too); false when there is none of ours.
bool InstalledVersion(const std::wstring& target, Payload& out);
// The version kept in <target>\previous by the last update, ready for RunInstall. False: none is kept; `why` is set when
// one is there and cannot be used.
bool KeptVersion(const std::wstring& target, Payload& out, std::string& why);
// The installed parts that must not lie beside a program of this number, and what requires them: (name, title). Going back
// to it takes them away. `replaced`: parts a run puts in anew, whose records here no longer count.
std::vector<std::pair<std::string, std::string>> PartsAhead(const std::wstring& target, int64_t program, const std::set<std::string>& replaced = {});
// Whether the file at `p` is there with this size and sha256 (a link never is).
bool SameFile(const std::wstring& p, uint64_t size, const std::string& sha256);

// ---- Art packs ---------------------------------------------------------------------------------------------------

// An art pack as ui/tools/package.py `pack` writes it ("fapack 1"): pack.json first, the files under the kind's
// own folder (pack.json's "root"), pack-files.json (every file's size and sha256) last.
// A file looked at and found right: its size and its time of writing then.
struct FileStamp {
    uint64_t bytes = 0, written = 0;
    bool operator==(const FileStamp&) const = default;
};
bool StampOf(const std::wstring& p, FileStamp& s);  // false: no plain file is there

// The number of this release's program (1.2: 12, 1.3: 13; before 1.2 none was told). The Linux package's manifest.json says the
// same under "program".
constexpr int kProgram = 13;

struct PackInfo {
    std::wstring path;
    std::string file;                       // the file's own name
    std::string name, kind, made, commit;   // name: pack.json's, may hold spaces and capitals ("Maps SETONS_R")
    uint64_t count = 0, bytes = 0;          // files and bytes once extracted (units-mods/MODS.json not counted)
    uint64_t file_size = 0;
    bool ok = false;
    std::string problem;                    // why it is refused, in one sentence
    // A pack downloaded in parts: the part files in order (read across, never joined), and what the list said of it.
    std::vector<std::wstring> parts;
    std::string list_name, list_kind;       // pack.json must name the same
    std::string pack_sha256;                // the whole pack's sha256 as the list gave it: written into its record
    // "fapack 2": the form (1 or 2); the group ("", "hd" for a pack of the top levels, "ultra" for the 8k ground); an
    // hd pack's base; a base pack's hd pack.
    int format = 1;
    int64_t needs_program = 0;  // the least program it may lie beside (kProgram; 0: any)
    std::string group, base, hd_pack;
    // pack.json's words for the player (since 2026-12-04): its title, and a label the window shows for its kind.
    std::string title, label;
    // The pack's files (its parts, or the one file) held open by the caller without write or delete sharing, after
    // their sha256 was checked through these handles (download.h RunWithDownloads): the install reads them, not the
    // names. Not owned here.
    std::vector<HANDLE> held;
    std::vector<uint64_t> held_sizes;
    // The pack's files that lie at their places already as this run is to leave them, byte for byte (FoldKey of the
    // path; looked at under the folder's lock, download.cpp): kept, neither read from the pack nor written again. With
    // the pack's hd pack in the same run: a texture that is the original there already.
    std::map<std::string, FileStamp> have;
};

PackInfo ScanPack(const std::wstring& path);

// One file of a pack, as pack-files.json lists it (in its order): its entry in the zip (none for a copy), its path,
// size and sha256 as it lands on disk, and the fields of "fapack 2" (docs/ui-answers.md).
struct PackFile {
    size_t entry = SIZE_MAX;     // SIZE_MAX: a copy (no entry of its own)
    std::string rel, sha256;
    uint64_t bytes = 0;
    FilterKind filter = FilterKind::None;
    uint32_t header = 0;         // the filter's DDS header length (128 or 148)
    std::string copy_of;         // a copy: the file of this pack it is written from
    bool reduced = false;        // a base pack's reduced file
    Json reduced_json;           // its "reduced" block, as the record carries it
    std::string full_sha256;     // (reduced, and an hd entry) the original's sha256
    uint64_t full_bytes = 0;
    // An hd pack's entry: the file it completes, its header length, the reduced file it is put together with.
    std::string top_of, reduced_sha256;
    uint32_t header_bytes = 0;
    uint64_t reduced_bytes = 0;
};
// A pack's two json entries read and checked as an install checks them (no other entry's bytes are read; not for a
// units-mods pack). False with info.problem set.
bool ReadPackFiles(ZipReader& z, PackInfo& info, std::vector<PackFile>& files);
// Whether the entry of `f` (one with an entry of its own) is whole: read to its end, its filter undone, its sha256 the
// listed one. `buf` is kept between calls.
bool EntryIsRight(ZipReader& z, const PackFile& f, std::vector<uint8_t>& buf);
std::vector<PackInfo> FindPacks(const std::wstring& folder);
// A pack's kind in plain words: "Maps", "Units", "FAF units", "Mod units".
std::wstring KindWords(const std::string& kind);
// The rule every path written into the install folder follows: relative, no drive, no "..", no names Windows
// treats specially. `top` (may be empty) lists the first folders allowed. Writes the path with '/' to `norm`.
bool SafeRelPath(const std::string& name, const std::vector<std::string>& top, std::string& norm, std::string& why);

// ---- The install folder ------------------------------------------------------------------------------------------

std::wstring DefaultInstallFolder();
std::wstring DefaultSettingsFolder();
// Empty when the folder may be used; otherwise the reason, in one sentence.
std::string CheckTarget(const std::wstring& target, const FafCheck& faf);
// What is in the folder now (for the Options page's line).
struct TargetState {
    bool exists = false, empty = true, ours = false;
    // The setup's own work folder is there with a journal: an earlier run was stopped while putting files in place (a
    // first install too, before its setup.json was there). The folder is the setup's to put right, under its lock,
    // before anything else is decided about it.
    bool needs_recovery = false;
    std::string old_date;
};
TargetState LookAtTarget(const std::wstring& target);
// An install, or a folder where an interrupted run may have an install's setup.json in its work folder (TidyFolder tells).
bool MayHoldInstall(const std::wstring& target);
// Putting things right, this program had to move its own running file out of the way: the one now under its name is another.
bool SelfMoved();
// Before a run that downloads first (the caller holds the folder's lock): puts right what an interrupted earlier run
// left (its journal rolled back, or its leftovers cleared). kExitOk, or kExitFailed with `note`.
int PrepareFolder(const std::wstring& target, const FafCheck& faf, std::string& note);
// The launcher's first act: puts right what an interrupted run left, and clears what a finished one could not (the
// launcher's own old file, held while it still ran). Nothing while another setup works there, and where only leftovers are
// held; Failed: old files still have to go back.
enum class Tidied { Nothing, RolledBack, Failed };
Tidied TidyFolder(const std::wstring& target);
// install.cfg's text for a choice of files (RunInstall writes it; the launcher's switch does too).
std::string ConfigText(const std::wstring& faf, bool plain, const std::wstring& game);
// The files the player chose, written into an install's install.cfg. Empty: done; else why not.
std::string WriteFilesChoice(const std::wstring& target, const FafCheck& faf);
// Whether the folder holds an install of FA Remastered: its setup.json with the setup's marker.
bool HasMarker(const std::wstring& target, std::string* date = nullptr);
// Free bytes on the drive of the folder (or of its nearest existing parent).
uint64_t FreeBytes(const std::wstring& target);

// ---- Installing --------------------------------------------------------------------------------------------------

// One run per install folder: a named mutex for this PC's sessions and a lock file in the folder (opened without
// sharing, gone with the process) for any other. A download run holds it from its start to its end.
inline constexpr wchar_t kLockName[] = L".fa-setup-work.lock";
bool PackName(const std::string& name);  // whether packs/<name>.json is a name for a pack's record

class FolderLock {
public:
    FolderLock() = default;
    FolderLock(const FolderLock&) = delete;
    FolderLock& operator=(const FolderLock&) = delete;
    ~FolderLock();
    bool Take(const std::wstring& target);       // false: another setup holds this folder, or it cannot be written (Why)
    bool TakeFile(const std::wstring& target);   // the lock file, once the folder exists
    void Release();
    const std::string& Why() const { return why_; }                      // of the last refusal, for the player
    int Code() const { return busy_ ? kExitBusy : kExitFailed; }

private:
    bool Refuse(bool busy, const std::string& why) { busy_ = busy; why_ = why; return false; }
    std::string why_;
    bool busy_ = false;
    HANDLE mutex_ = nullptr, file_ = INVALID_HANDLE_VALUE;
    bool owned_ = false;
};

struct InstallOptions {
    std::wstring target, faf;
    Files files = Files::Faf;         // with FAF, or without it: then `game` is the game's folder
    std::wstring game;
    FilesAsk Ask() const { return {files, faf, game}; }
    std::vector<PackInfo> packs;      // the packs chosen
    std::vector<std::string> remove;  // installed packs to take away (their files, their records; full textures with theirs)
    // The version that is replaced stays in <target>\previous: its files that change or go, and its manifest. Another
    // version kept there before goes.
    bool keep_previous = false;
    bool start_menu = false, desktop = false, registry = false;
    uint64_t test_free = 0;           // a test's stand-in for the drive's free bytes (0: the real figure)
    uint64_t test_cancel_after = 0;   // a test's cancel once this many bytes are written (0: never)
    uint64_t test_crash_at = 0;       // a test's hard end of the process after this many renames of the commit (0: never)
    FolderLock* lock = nullptr;       // held by the caller (a download run); RunInstall then takes none of its own
};

// The worker publishes where it is; the interface reads it every frame.
struct Progress {
    std::atomic<uint64_t> done{0}, total{0};
    std::atomic<int> phase{0};  // 0 preparing, 1 writing, 2 putting in place, 3 finishing, 4 rolling back, 5 finished
    std::atomic<bool> cancel{false};
    // What is being written: -1 the program, 0.. the chosen packs in order, 1000 the setup's own files (-2 nothing yet).
    // Everything before it in that order is done.
    std::atomic<int> source{-2};
    std::atomic<bool> rebuilding{false};  // the file now is an hd pack's: the original rebuilt ("rebuilding textures")
    // The program's files: how many there are, and how many are at their place already, byte for byte (kept: not
    // written again, not renamed). The commit: files put in place so far, of how many.
    std::atomic<uint64_t> payload_files{0}, payload_kept{0};
    std::atomic<uint64_t> placed{0}, to_place{0};
    // Downloads, before the install: which chosen pack (index as `source`), and how far (bytes asked of the net in this
    // run, of what was still to fetch). dl_state: 0 none, 1 downloading, 2 checking a part already on disk, 3 all
    // downloads done.
    std::atomic<int> dl_index{-1}, dl_state{0};
    std::atomic<uint64_t> dl_done{0}, dl_total{0}, dl_pack_done{0}, dl_pack_total{0};
    // (dl_state 2) the files of a part that is here in an earlier version are looked at, for what of the new one is
    // missing: how far, in bytes (look_total 0: it is not that).
    std::atomic<uint64_t> look_done{0}, look_total{0};
    void SetItem(const std::string& s) { std::lock_guard<std::mutex> l(m_); item_ = s; }
    std::string Item() { std::lock_guard<std::mutex> l(m_); return item_; }
private:
    std::mutex m_;
    std::string item_;
};

struct InstallResult {
    int code = kExitOk;
    bool cancelled = false;
    bool restored = true;              // a run that failed left the folder as it was (false: a file could not be put back)
    std::string error;                 // one plain sentence when it failed
    uint64_t files = 0, bytes = 0;
    uint64_t payload_files = 0, payload_bytes = 0;
    double payload_seconds = 0;
    // group: "", "hd", "ultra"; textures: "standard" / "full" for a base pack with an hd pack (and "full" for the hd
    // pack), "" otherwise; rebuilt / already: an hd pack's files rebuilt, and those that were the originals already.
    struct PackDone {
        std::string name, kind;
        uint64_t files = 0, bytes = 0;
        double seconds = 0;
        std::string group, textures;
        uint64_t rebuilt = 0, already = 0;
    };
    std::vector<PackDone> packs;
    uint64_t foreign_replaced = 0;     // files that were in the folder but not written by this setup: each kept in kYours
    uint64_t stale_removed = 0;        // files of an older install the new one no longer has
    std::vector<std::string> removed;  // the packs taken away
    std::string kept_version;          // the date of the version kept in <target>\previous by this run ("": none)
    std::string left_out;              // parts a repair left alone, or going back took away, and why
    std::string not_kept;              // why the version that was replaced is not kept ("": it is, or there was none)
    bool launcher_changed = false;     // the launcher's own file was replaced: a running one is the old one
    std::vector<std::wstring> shortcuts;
    bool registry = false;
    double seconds = 0;
    // Downloads (download.h RunWithDownloads): the packs fetched in this run, the ones still missing after a failure
    // or a Cancel, the bytes asked of the net and how long that took, and where the kept parts are.
    std::vector<std::string> fetched, missing;
    std::vector<std::string> beside;   // the packs whose bytes all came from beside the setup (no download)
    uint64_t payload_kept = 0;         // the program's files already at their place, byte for byte: left as they are
    uint64_t downloaded = 0;
    double download_seconds = 0;
    std::wstring parts_kept_in;
    std::string recovery;              // what an earlier, interrupted run left and how it was put right (empty: nothing)
};

InstallResult RunInstall(const Payload& payload, const InstallOptions& opt, Progress& prog);

// ---- Uninstalling ------------------------------------------------------------------------------------------------

struct UninstallOptions {
    std::wstring target, settings;
    bool remove_settings = false;
    bool allow_registry = true, allow_shortcuts = true;
};

struct UninstallResult {
    int code = kExitOk;
    std::string error;
    uint64_t removed = 0, missing = 0, left = 0;  // left: files in the folder that were not ours
    uint64_t ignored = 0;                          // record entries ignored: unsafe, outside the folder, or not our shortcuts
    bool settings_removed = false;
    std::string settings_note;                     // why the settings folder was kept although its removal was asked
    std::wstring stays;                            // this program's own file in the folder (its name): a program that runs cannot delete itself
};

UninstallResult RunUninstall(const UninstallOptions& opt, Progress& prog);

// The shortcuts the setup makes: the Start menu's and the Desktop's "FA Remastered" (the launcher), and the Start menu's
// "FA Remastered (without the launcher)" (the game alone). In the test build only, a test may point both elsewhere with FAR_SETUP_TEST_SHORTCUT_DIRS=
// <start menu>|<desktop>; that is logged loudly. Uninstall deletes a shortcut only when it is exactly one of these.
std::vector<std::wstring> ShortcutPaths();
// Empty when the settings folder may be removed whole; otherwise why not. Only a folder named exactly
// "FA Remastered" that is not the install folder, not a parent of it, not a drive root and not one of Windows' known
// folders (or a parent of one); that carries no install marker (setup.json); and that holds something the program
// itself writes there (Game.prefs, the faf-init folder, or logs\moho64ui_*.log).
std::string SettingsRemovable(const std::wstring& settings, const std::wstring& target);
// Whether a path inside the install folder really lies inside it once links and junctions on its way are followed
// (the deepest existing folder of the path is resolved by Windows and compared).
bool ReallyInside(const std::wstring& path, const std::wstring& target);

// The registry entry and shortcuts (per user). Only the install paths call these, and only when asked.
bool WriteUninstallEntry(const std::wstring& target, const std::string& date, uint64_t bytes);
// `icon`, `which`: the program whose icon the shortcut shows, and which of them (0: the launcher's, 1: the game's; both
// lie in the launcher's program, build_setup.py).
bool MakeShortcut(const std::wstring& lnk, const std::wstring& exe, const std::wstring& workdir, const std::wstring& icon, int which);
// What a shortcut starts (empty when it cannot be read).
std::wstring ShortcutTarget(const std::wstring& lnk);
// The folder the Apps list entry names now (empty: none).
std::wstring UninstallEntryLocation();

}  // namespace fas
