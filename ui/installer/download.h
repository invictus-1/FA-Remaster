// download.h - the art packs that are not beside the setup: the list (packs.json, "fapack-list 1", written by
// ui/tools/package.py publish), each pack's parts downloaded and checked, and the run that downloads first and then
// installs everything as one transaction (install.h RunInstall).
//
// The list: { "format": "fapack-list 1", "product", "made", "commit", "packs": [ { "name", "kind", "title", "bytes",
// "sha256", "installed_bytes", "file_count", "pack_made", "pack_commit", "requires": [names], "optional",
// "parts": [ { "name": "<pack>.fapack.001", "bytes", "sha256", "url" } ] } ] }. A part's url is absolute, or a bare name
// read against the address the list itself came from (or the list file's folder). The parts joined in order are the
// pack file, byte for byte.
//
// Since 2026-12-22 the list may also name the program ("core", package.py publish --setup): the release's setup, whose
// payload is the program's files. The launcher updates from it without fetching all of it: the setup's beginning (its own
// program and the payload's manifest) and its end (the payload's directory), each with its sha256 in the list, then only
// the entries whose files are not in the install folder already, each checked against the manifest. An older setup
// passes over the field.
//
// Since 2026-12-31 a pack of the list may be fetched in pieces too, by an install that holds an earlier version of it:
// "head_bytes" / "head_sha256" (pack.json, the pack's first entry) and "tail_at" / "tail_sha256" (pack-files.json, its
// last, and the directory), then only the entries whose files are not in the install folder as they are to be. "from"
// says about how much that is, per earlier version: [ { "sha256", "bytes", "writes" } ]. A list may carry its packs
// under "packs_now" and, under "packs", those of an earlier release: a launcher that does not know the pieces yet then
// finds its packs up to date, fetches the program alone, and the launcher that comes with it offers the rest. Since
// 2027-01-01 (1.2) the whole set of a release stands under "packs_all" ("packs_now" stays 1.1's), and a pack may say the program it
// needs at least: "needs_program", a whole number (absent: any). One that needs a newer program than this is not offered,
// nor what requires it: the program is updated first, and the launcher that comes with it offers them.
#pragma once
#include "install.h"
#include "net.h"

#include <set>

namespace fas {

struct ListPart {
    std::string name, sha256, url;
    uint64_t bytes = 0;
};

struct ListPack {
    // group: "" (a pack of its own, or a base pack), "hd" (the full textures of `base`), "ultra" (the 8k ground).
    std::string group, base;
    std::string label;  // the window's word for the pack's kind, when the kind's own would mislead ("Shared")
    std::string name, kind, title, sha256, pack_made, pack_commit;
    uint64_t bytes = 0, installed_bytes = 0, file_count = 0;
    std::vector<std::string> needs;
    bool optional = false;
    int64_t needs_program = 0;
    std::vector<ListPart> parts;
    // The pieces an update is made from (head_bytes 0: the list names none, the pack comes whole), and what of them an
    // earlier version, by its sha256, lacks: the bytes to fetch and the bytes written.
    uint64_t head_bytes = 0, tail_at = 0;
    std::string head_sha256, tail_sha256;
    struct From { uint64_t bytes = 0, writes = 0; };
    std::map<std::string, From> from;
};

struct CoreFile {
    std::string path, sha256;
    uint64_t bytes = 0, zipped = 0;  // its size, and what of the setup it takes to fetch it
};
// What changed for a player, as the main menu's "What's new" says it: a day and its lines.
struct NewsEntry {
    std::string date;
    std::vector<std::string> lines;
};
struct CoreEntry {
    bool ok = false;
    std::string date, commit, made, url;
    uint64_t bytes = 0;                      // the whole setup
    uint64_t head_bytes = 0, tail_at = 0;    // [0, head_bytes) and [tail_at, bytes)
    std::string head_sha256, tail_sha256;
    std::vector<CoreFile> files;
    std::vector<NewsEntry> news;             // newest first
};
// Whether the list's program is newer than the installed one, and what an update of it fetches (about).
bool CoreIsNewer(const CoreEntry& core, const Payload& installed);
uint64_t CoreDownload(const CoreEntry& core, const Payload& installed);
// The entries of a whatsnew.lua (the installed program's own), newest first; empty when it is not there.
std::vector<NewsEntry> ReadNews(const std::wstring& whatsnew_lua);

struct PackList {
    bool ok = false;
    bool cancelled = false;  // the read was stopped (the window closed)
    std::string error;       // why it could not be read, in one sentence
    std::string brief;       // the same in a few words, for the window ("no connection?")
    std::wstring source;     // what was asked for (an address or a file)
    bool beside = false;     // the packs.json beside the setup, taken without being named: nothing is asked of the net (ReadSetupList)
    std::string online;      // (beside) why the release's own list was not read, in a few words; empty with /offline
    std::string made, commit;
    std::vector<ListPack> packs;
    std::set<std::string> waiting;  // packs of the list that need a newer program than this, and what requires them: left out of `packs`
    CoreEntry core;          // (core.ok false: the list names no program, or not one that can be read)
};

// Where the list is read: `given` (/list=), else the release's own address; empty with /offline.
std::wstring ListSource(const std::wstring& given, bool offline);

// Reads and checks the list (an http(s) address, through net.h, or a file). Checks as package.py fetch does. `cancel`
// (may be null) stops it, also in the middle of a request (net.h AbortNet) or of a wait between attempts.
PackList ReadPackList(const std::wstring& src, Http& http, const std::atomic<bool>* cancel = nullptr);
// The setup's list (GitHub issue 38: an install from files fetched by hand, without a connection): ListSource's; where
// that is the release's own and cannot be read, or with /offline, a packs.json that lies beside the setup. Of such a list
// only what lies beside the setup is offered (Choice::absent), and no part of it is asked of the net. The release's own
// list wins whenever it can be read: the one beside the setup may be an earlier release's.
// (`source` empty and ok false: /offline, and none is there)
PackList ReadSetupList(const std::wstring& given, bool offline, const std::wstring& setup_dir, Http& http, const std::atomic<bool>* cancel = nullptr);
struct Choice;
// What of the list does not lie beside the setup, a line a file: its name, size and pack (ReadSetupList).
std::vector<std::string> MissingFiles(const std::vector<Choice>& choices);
// Where a part is: an address, or a file beside the list file.
std::wstring PartSource(const std::wstring& list_source, const std::string& url);

// One pack as the Options page and the silent mode see it: from the list, beside the setup, or both.
struct Choice {
    std::string name, kind;
    std::string group, base;        // as the list's (or the pack file's) pack.json says
    std::string textures;           // (a base pack with an hd pack) what is installed now: "standard", "full", "" none
    std::string label;              // the list's (or pack.json's) word for its kind; "" = the kind's own word
    // Whether every byte of the pack comes from beside the setup (the pack file itself, or all its parts): nothing to
    // download, and the window says "beside the setup".
    bool FromBeside() const {
        if (beside_matches || (!listed && beside)) return true;
        if (!listed || beside_parts.empty()) return false;
        for (auto& p : beside_parts) if (p.empty()) return false;
        return true;
    }
    std::wstring title;
    bool listed = false;
    ListPack lp;
    std::wstring list_source;       // where the list came from (a part's bare name is read against it)
    bool beside = false;            // a good pack file beside the setup
    PackInfo disk;
    bool beside_matches = false;    // that file is the listed pack (same size and sha256): used instead of the net
    std::vector<std::wstring> beside_parts;  // per listed part: a file of that name and size beside the setup, else empty
    std::vector<bool> part_here;    // per listed part: whether it lies there, or in the download folder
    enum State { New, Installed, Update } state = New;
    bool newer_here = false;        // (Installed) the one installed is newer than the list's
    bool local_only = false;        // (ReadSetupList) its parts come from beside the setup or not at all
    std::vector<const ListPart*> Missing() const;  // those of its parts that are neither beside the setup nor fetched by an earlier run
    bool absent = false;            // (local_only) not to be installed now: a part is missing, of it or of a pack it goes with
    bool old_hd = false;            // (hd) full textures of a part older than the one here: they do not fit it, never offered
    uint64_t download_bytes = 0;    // still to fetch (0: on disk already); of an update in pieces, about that
    uint64_t whole_bytes = 0;       // still to fetch of the whole pack
    bool by_pieces = false;         // an update of which the list says what changed: download_bytes and writes are that
    uint64_t installed_bytes = 0;
    uint64_t writes = 0;            // what the install of it writes (installed_bytes, or an update's changed files)
    bool optional = false;
    std::vector<std::string> needs;
    // The same two for a run that leaves it with the full textures, or with the standard ones: an update is as small as the
    // list says only while they stay as they are.
    bool AsListed(bool full) const { return by_pieces && (textures.empty() || (textures == "full") == full); }
    uint64_t Fetches(bool full) const { return AsListed(full) ? download_bytes : whole_bytes; }
    uint64_t Writes(bool full) const { return AsListed(full) ? writes : installed_bytes; }
};

// The choices of a run: the list's packs and the packs beside the setup, matched by name. `target` is the install
// folder (its packs/*.json say what is installed; its packs/download holds parts of an earlier run).
std::vector<Choice> BuildChoices(const PackList* list, const std::vector<PackInfo>& beside, const std::wstring& setup_dir, const std::wstring& target,
                                 const std::atomic<bool>* stop = nullptr);
// Recomputes each choice's download size and installed state for another install folder.
void RefreshChoices(std::vector<Choice>& choices, const std::wstring& setup_dir, const std::wstring& target);

// What to install: `want` (all / none / names) resolved, with every pack's needs before it, already-installed ones
// left out. Empty `error` when it can be done; `code` the exit code otherwise.
struct Selection {
    std::vector<size_t> order;      // indexes into the choices, needs first
    std::vector<std::string> lines; // what the log says (up to date, needed by, ...)
    std::string error;
    int code = kExitOk;
};
// The two switches of "fapack 2": textures "standard" / "full" / "" (keep: full for a base pack installed full now,
// standard otherwise), and the 8k ground. "all" and the named packs bring their hd packs with them when the textures
// are full, and the ultra packs when ultra is on; an hd or ultra pack may also be named itself.
struct SelectOptions {
    std::string textures;
    bool ultra = false;
};
Selection Select(const std::vector<Choice>& choices, const std::string& want, const PackList* list, const SelectOptions& so = {});

// A run: downloads the chosen packs that are not on disk into <target>\packs\download (resumed, checked), then
// installs the program and every chosen pack as one transaction. Parts this run downloaded are removed once
// installed (unless keep_parts); after a failure or a Cancel they are kept for the next run. With `list` the program is
// updated to the list's in the same transaction (then `pay` is not used).
InstallResult RunWithDownloads(const Payload& pay, InstallOptions opt, const std::vector<Choice>& choices, const std::vector<size_t>& order,
                               bool keep_parts, Progress& prog, const PackList* core = nullptr);
// The program's piece of a download, in <install>\packs\download: a file of the setup's size, filled where it is needed.
inline constexpr wchar_t kCoreFile[] = L"program-update.bin";

}  // namespace fas
