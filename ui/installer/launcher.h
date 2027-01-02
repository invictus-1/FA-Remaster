// launcher.h - what the installed launcher does with an install, apart from drawing: looks at it, checks its files,
// updates it, puts it right, goes back to the version before, takes a part away. Every change is a run of download.h /
// install.h: one transaction, all or nothing. The window's pages are launcher_pages.h; the same acts without a window:
// main.cpp's /update, /repair, /goback, /remove=.
//
// The launcher is the setup itself without its payload, installed as "FA Remastered Launcher.exe" (install.h
// kLauncherName): by that name (or with /launcher) it opens as the launcher of the folder it lies in.
#pragma once
#include "download.h"

#include <map>

namespace fas {

// The parts an install holds by its own records (packs\*.json), for a launcher without the list, and for one whose
// list does not name them any more. Their state is Installed; they are neither listed nor beside the setup.
std::vector<Choice> InstalledParts(const std::wstring& target);
// The list's choices and the installed parts it does not name.
std::vector<Choice> LauncherChoices(const PackList* list, const std::wstring& target);

// What an install's records say must be there, looked at: each file's size and sha256.
struct Damage {
    bool cancelled = false;
    uint64_t files = 0, bytes = 0;                           // looked at
    std::vector<std::string> program;                        // the program's files that are not as installed (or gone)
    std::map<std::string, std::vector<std::string>> packs;   // part name -> its files that are not
    size_t Count() const { size_t n = program.size(); for (auto& p : packs) n += p.second.size(); return n; }
};
Damage CheckInstall(const std::wstring& target, Progress& prog);

// One act of the launcher, ready to run.
struct Act {
    enum Kind { Update, Repair, GoBack, Add, Remove } kind = Update;
    std::vector<std::string> names;   // Add, Remove: the parts
    Damage damage;                    // Repair: what CheckInstall found
};
// What an update brings: the parts whose list entry is another than the installed one, and the program if it is newer.
struct Offer {
    bool program = false;
    std::vector<std::string> parts;
    uint64_t download = 0;            // about
    // The parts that came with the version installed here (they need its program number, so no earlier version had them) and that
    // are not here: an update brings only what was installed before, so these are named, and added by a click on the page Parts.
    std::vector<std::string> fresh;
    uint64_t fresh_download = 0;      // about, with what they need that is not here
    bool Any() const { return program || !parts.empty(); }
};
Offer LookForUpdate(const PackList& list, const std::vector<Choice>& choices, const Payload& installed);

// What an act takes from the list: the program or not, and which choices in what order. An `error` when it cannot be.
struct Plan {
    bool program = false;
    std::vector<size_t> order;
    std::string error;
    std::string left_out;  // (Repair) the parts it does not touch, and why
    int code = kExitOk;
};
Plan PlanAct(const Act& act, const PackList* list, const std::vector<Choice>& choices, const Payload& installed);

// Runs an act on the install in `target` (its own files choice, its Apps entry kept in step). `list` may be null for
// GoBack and Remove.
InstallResult RunAct(const Act& act, const std::wstring& target, const PackList* list, const std::vector<Choice>& choices,
                     const InstallOptions& tests, Progress& prog);

// The launcher's own setting, in <settings>\launcher.cfg: whether it looks for a new version when it starts.
bool LooksForUpdates(const std::wstring& settings);
bool SetLooksForUpdates(const std::wstring& settings, bool on);

}  // namespace fas
