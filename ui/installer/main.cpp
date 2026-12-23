// main.cpp - FARemasteredSetup.exe's entry: the command line, the silent install and uninstall, the /shot mode,
// and otherwise the window.
//
//   /silent                 no window; exit code 0 on success, another number (common.h ExitCode) with a log line
//   /dir=<folder>           the install folder (default %LOCALAPPDATA%\Programs\FA Remastered); an existing folder
//                           must be empty or hold an install of FA Remastered (setup.json with the setup's marker)
//   /faf=<folder>           FAF's folder (default C:\ProgramData\FAForever)
//   /files=faf|plain        play with FAF's files, or without FAF (the plain game's); default: what the install there
//                           was made with, else with FAF where it is there (or /faf= names it), else without
//   /game=<folder>          the game's folder for /files=plain (default: FAF's fa_path.lua or Steam's libraries name it)
//   /packs=all|none|<name>,<name>   the art packs: "all" (the default) is every pack of the list that is not optional;
//                           a pack beside the setup that the list does not name is installed only when named
//   /list=<address or file> the list of art packs (packs.json); default: a packs.json beside the setup, else the
//                           release's address (net.h kDefaultListUrl)
//   /offline                no list is read at all (packs beside the setup only, by name)
//   /textures=standard|full the art's textures (fapack 2): standard = the base packs alone; full = with their hd packs
//                           (the originals rebuilt). Without it: what is installed now is kept, standard for a new one
//   /ultraground            also the 8k ground (the list's pack of group "ultra")
//   /keepparts              downloaded parts are kept after the install
//   /noshortcuts /noregistry        make no shortcut / no entry in Windows' Apps list
//   /log=<file>             the log, appended to (default %TEMP%\FARemasteredSetup.log)
//   /uninstall [/removesettings] [/settings=<folder>]   remove an install (the folder: /dir=, or this exe's own folder
//                           when it holds an install); /removesettings removes only a folder named "FA Remastered"
//   /noprevious             the version an update replaces is not kept in <install>\previous
//   /shot=<folder> [/films=<folder>]   every page drawn offscreen into PNG files; no window
//   /launcher [/dir=<folder>]          the launcher (launcher.h) of the install in /dir=, or of this exe's own folder; what
//                           an exe named "FA Remastered Launcher.exe" does without being told
//   /update /repair /goback /remove=<name>,<name> /switch   (with /silent, on the install in /dir=, or this exe's folder)
//                           the launcher's acts: the newest version and parts of the list; every file checked and the
//                           damaged ones fetched again; back to the version kept by the last update; parts taken away;
//                           the install's choice of files changed to /files= (with /faf=, /game=)
//   /after=<pid> /said=<text>          (the launcher's start of its own new self) waits for the old one's end first
// FAR_SETUP_NO_NET=1 in the environment: only this PC's own addresses, and no network path (\\server\share or a mapped
// network drive) for /list=, /dir=, /faf=, /log=, /settings= or the setup's own folder (refused, logged, exit 1).
// Only in the test build (FARemasteredSetup-test.exe, compiled with FAS_TEST_HOOKS; the release build has none of
// it and calls these switches unknown): /testfree=<bytes> (the drive's free space as if it were this),
// /cancelafter=<bytes> (a Cancel once this many bytes are written or downloaded, through the same path as the Cancel
// button), /crashat=<n> (the process ends hard after the commit's step n), and the environment's
// FAR_SETUP_TEST_SHORTCUT_DIRS (install.h ShortcutPaths), FAR_SETUP_RETRY_WAIT (the first wait between attempts),
// FAR_SETUP_STALL (net.cpp's stall rule) and FAR_SETUP_TEST_PAUSE (common.h TestPause), FAR_SETUP_TEST_JOURNAL (install.cpp Journal).
#include "common.h"
#include "gui.h"
#include "download.h"
#include "install.h"
#include "launcher.h"
#include "sysdll.h"

#include <atomic>
#include <new>
#include <stdexcept>
#include <thread>

#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>

#include <map>

using namespace fas;

namespace {

struct Args {
    bool silent = false, uninstall = false, noshortcuts = false, noregistry = false, removesettings = false;
    bool offline = false, keepparts = false;
    std::string textures;   // /textures=standard|full ("": keep what is installed; standard for a new install)
    bool ultraground = false;
    std::wstring list;
    uint64_t crashat = 0;
    bool has_packs = false;
    Files files = Files::Auto;
    std::wstring dir, game, faf, packs, log, settings, shot, films, remove, said;
    bool launcher = false, update = false, repair = false, goback = false, change = false, noprevious = false;
    DWORD after = 0;
    bool Act() const { return update || repair || goback || change || !remove.empty(); }
    uint64_t testfree = 0, cancelafter = 0;
    uint64_t cancelin = 0;  // (test build: a Cancel this many ms after the start, from another thread, as the window's)
    std::wstring bad;
};

Args Parse() {
    Args a;
    int n = 0;
    wchar_t** v = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; ++i) {
        std::wstring s = v[i];
        std::wstring key = s, val;
        size_t eq = s.find(L'=');
        if (eq != std::wstring::npos) { key = s.substr(0, eq); val = s.substr(eq + 1); }
        key = Lower(key);
        if (!key.empty() && key[0] == L'-') key[0] = L'/';
        if (key == L"/silent") a.silent = true;
        else if (key == L"/uninstall") a.uninstall = true;
        else if (key == L"/noshortcuts") a.noshortcuts = true;
        else if (key == L"/noregistry") a.noregistry = true;
        else if (key == L"/removesettings") a.removesettings = true;
        else if (key == L"/offline") a.offline = true;
        else if (key == L"/ultraground") a.ultraground = true;
        else if (key == L"/textures" && (Lower(val) == L"standard" || Lower(val) == L"full")) a.textures = Narrow(Lower(val));
        else if (key == L"/keepparts") a.keepparts = true;
        else if (key == L"/list") a.list = val;
#ifdef FAS_TEST_HOOKS
        else if (key == L"/crashat") a.crashat = _wcstoui64(val.c_str(), nullptr, 10);
        else if (key == L"/testfree") a.testfree = _wcstoui64(val.c_str(), nullptr, 10);
        else if (key == L"/cancelafter") a.cancelafter = _wcstoui64(val.c_str(), nullptr, 10);
        else if (key == L"/cancelin") a.cancelin = _wcstoui64(val.c_str(), nullptr, 10);
#endif
        else if (key == L"/dir") a.dir = val;
        else if (key == L"/faf") a.faf = val;
        else if (key == L"/game") a.game = val;
        else if (key == L"/files" && (Lower(val) == L"faf" || Lower(val) == L"plain")) a.files = Lower(val) == L"faf" ? Files::Faf : Files::Plain;
        else if (key == L"/packs") { a.packs = val; a.has_packs = true; }
        else if (key == L"/log") a.log = val;
        else if (key == L"/settings") a.settings = val;
        else if (key == L"/shot") a.shot = val;
        else if (key == L"/films") a.films = val;
        else if (key == L"/launcher") a.launcher = true;
        else if (key == L"/update") a.update = true;
        else if (key == L"/repair") a.repair = true;
        else if (key == L"/goback") a.goback = true;
        else if (key == L"/switch") a.change = true;
        else if (key == L"/remove" && !val.empty()) a.remove = val;
        else if (key == L"/noprevious") a.noprevious = true;
        else if (key == L"/after") a.after = wcstoul(val.c_str(), nullptr, 10);
        else if (key == L"/said") a.said = val;
        else a.bad = s;  // (the release build knows no test switch: /crashat=, /testfree=, /cancelafter= are unknown there)
    }
    LocalFree(v);
    return a;
}

// What the command line asks for, over what the install in `target` was made with.
FilesAsk AskFor(const Args& a, const std::wstring& target) {
    FilesAsk ask = InstalledFiles(target);
    if (!a.faf.empty()) ask.faf = FullPath(a.faf);
    if (ask.faf.empty()) ask.faf = DefaultFafFolder();
    if (!a.game.empty()) ask.game = FullPath(a.game);
    if (a.files != Files::Auto) ask.files = a.files;
    else if (!a.game.empty()) ask.files = Files::Plain;
    else if (!a.faf.empty()) ask.files = Files::Faf;
    return ask;
}

int SilentInstall(const Args& a) {
    Payload pay;
    ReadPayload(ExePath(), pay);
    Log("setup %s: payload %s, build %s (%s), %llu files, %s", Narrow(ExePath()).c_str(), pay.present ? "present" : "absent",
        pay.date.c_str(), pay.commit.c_str(), (unsigned long long)pay.count, HumanBytes(pay.bytes).c_str());
    if (!pay.problem.empty()) { Log("the setup's payload is damaged: %s", pay.problem.c_str()); return kExitFailed; }
    if (!pay.present) Log("this setup holds no program files (a development build): only packs and the setup's own files are installed");

    InstallOptions o;
    o.faf = FullPath(a.faf.empty() ? DefaultFafFolder() : a.faf);
    o.target = FullPath(a.dir.empty() ? DefaultInstallFolder() : a.dir);
    FafCheck c = CheckFiles(AskFor(a, o.target));
    o.faf = c.asked.faf;
    o.files = c.plain ? Files::Plain : Files::Faf;
    o.game = c.plain ? c.game : L"";
    Log("check: %s", c.plain ? "without FAF: the plain game's files" : "with FAF's files");
    Log("check: FAF folder %s: bin\\init_faf.lua %s", Narrow(c.faf).c_str(), c.faf_ok ? "found" : "MISSING");
    Log("check: fa_path.lua %s%s", c.fapath_ok ? "names " : "MISSING or empty", Narrow(c.game).c_str());
    Log("check: the game's gamedata %s", c.game_ok ? "found" : "MISSING");
    Log("check: FAF's gamedata has %d .nx2 file(s)", c.nx2_count);
    if (!c.AllOk()) { Log(c.plain ? "the game is missing: %s" : "FAF missing or incomplete: %s", c.problem.c_str()); return kExitChecksFailed; }
    if (std::string why = CheckTarget(o.target, c); !why.empty()) { Log("install folder %s refused: %s", Narrow(o.target).c_str(), why.c_str()); return kExitTargetRefused; }

    // The packs: the ones beside the setup, and the list's. The list is /list= (an address or a file), else a
    // packs.json lying beside the setup, else (unless /offline) the release's own address.
    const std::wstring here = Parent(ExePath());
    std::vector<PackInfo> found = FindPacks(here);
    for (auto& p : found)
        Log("pack %s: %s", p.file.c_str(), p.ok ? (p.name + (p.title.empty() ? "" : ", \"" + Printable(p.title, 80) + "\"") +
                                                   (p.label.empty() ? "" : " [" + p.label + "]") + " (" + p.kind + "), " + std::to_string(p.count) +
                                                   " files, " + HumanBytes(p.bytes)).c_str()
                                              : ("REFUSED: " + p.problem).c_str());
    std::wstring src = a.list;
    if (src.empty() && IsFile(Join(here, L"packs.json"))) src = Join(here, L"packs.json");
    if (src.empty() && !a.offline) src = kDefaultListUrl;
    Progress prog;
    std::atomic<bool> list_stop{false};
    // (the test build's /cancelin=: the window's Cancel from another thread, the list's read and the run's both)
    std::thread canceller;
#ifdef FAS_TEST_HOOKS
    if (a.cancelin)
        canceller = std::thread([&prog, &list_stop, ms = a.cancelin] {
            Sleep((DWORD)std::min<uint64_t>(ms, 600000));
            Log("TEST (/cancelin=%llu): Cancel", (unsigned long long)ms);
            list_stop = true;
            AbortNet(&list_stop);
            prog.cancel = true;
            AbortNet(&prog.cancel);
        });
#endif
    struct Joiner { std::thread& t; ~Joiner() { if (t.joinable()) t.join(); } } joiner{canceller};
    PackList list;
    const PackList* lp = nullptr;
    if (!src.empty()) {
        Http http;
        list = ReadPackList(src, http, &list_stop);
        lp = &list;
        if (list.cancelled) { Log("the install was cancelled while the list of art packs was read"); return kExitCancelled; }
        if (!list.ok) Log("the list of art packs could not be read: %s", list.error.c_str());
    } else {
        Log("/offline: no list of art packs is read");
    }
    std::vector<Choice> choices = BuildChoices(lp, found, here, o.target);
    for (auto& c : choices)
        if (c.listed)
            Log("listed pack %s, \"%s\"%s (%s): %s, %s installed%s%s", c.name.c_str(), Narrow(c.title).c_str(),
                c.label.empty() ? "" : (" [" + c.label + "]").c_str(), c.kind.c_str(), HumanBytes(c.lp.bytes).c_str(), HumanBytes(c.lp.installed_bytes).c_str(),
                c.beside_matches ? "; the file beside the setup is this one"
                : c.FromBeside() ? "; its parts lie beside the setup"
                : c.download_bytes ? ("; " + HumanBytes(c.download_bytes) + " to download").c_str() : "",
                c.state == Choice::Installed ? "; installed" : c.state == Choice::Update ? "; an update" : "");
    SelectOptions so;
    so.textures = a.textures;
    so.ultra = a.ultraground;
    Selection sel = Select(choices, a.has_packs ? Narrow(a.packs) : "all", lp, so);
    for (auto& l : sel.lines) Log("%s", l.c_str());
    if (!sel.error.empty()) { Log("packs: %s", sel.error.c_str()); return sel.code; }
    o.keep_previous = !a.noprevious;
    o.start_menu = !a.noshortcuts;
    o.desktop = false;
    o.registry = !a.noregistry;
    o.test_free = a.testfree;
    o.test_cancel_after = a.cancelafter;
    o.test_crash_at = a.crashat;
    InstallResult r = RunWithDownloads(pay, o, choices, sel.order, a.keepparts, prog);
    Log("exit %d", r.code);
    return r.code;
}

// The launcher's acts without its window.
int SilentAct(const Args& a) {
    const std::wstring target = FullPath(a.dir.empty() ? Parent(ExePath()) : a.dir);
    InstallOptions tests;
    tests.test_free = a.testfree;
    tests.test_cancel_after = a.cancelafter;
    tests.test_crash_at = a.crashat;
    TidyFolder(target);
    if (a.change) {
        const std::string why = WriteFilesChoice(target, CheckFiles(AskFor(a, target)));
        if (!why.empty()) Log("switch: %s", why.c_str());
        Log("exit %d", why.empty() ? kExitOk : kExitChecksFailed);
        return why.empty() ? kExitOk : kExitChecksFailed;
    }
    Progress prog;
    PackList list;
    if (!a.offline && (a.update || a.repair)) {
        Http http;
        list = ReadPackList(a.list.empty() ? std::wstring(kDefaultListUrl) : a.list, http);
        if (!list.ok) Log("the list could not be read: %s", list.error.c_str());
    }
    const std::vector<Choice> choices = LauncherChoices(list.ok ? &list : nullptr, target);
    Act act;
    act.kind = a.update ? Act::Update : a.repair ? Act::Repair : a.goback ? Act::GoBack : Act::Remove;
    if (act.kind == Act::Remove)
        for (size_t p = 0; p <= a.remove.size();) {
            size_t e = std::min(a.remove.find(L',', p), a.remove.size());
            if (e > p) act.names.push_back(Narrow(a.remove.substr(p, e - p)));
            p = e + 1;
        }
    if (act.kind == Act::Repair) {
        act.damage = CheckInstall(target, prog);
        if (!act.damage.Count()) { Log("exit 0"); return kExitOk; }
    }
    InstallResult r = RunAct(act, target, &list, choices, tests, prog);
    Log("exit %d", r.code);
    return r.code;
}

// Whether this program is one of the two an install holds of the setup itself, by its name.
bool InstallsOwnExe() {
    const std::wstring n = Lower(LeafName(ExePath()));
    return n == L"uninstall.exe" || n == Lower(kLauncherName);
}

int SilentUninstall(const Args& a) {
    UninstallOptions o;
    o.target = FullPath(a.dir.empty() ? Parent(ExePath()) : a.dir);
    o.settings = a.settings.empty() ? DefaultSettingsFolder() : FullPath(a.settings);
    o.remove_settings = a.removesettings;
    o.allow_registry = !a.noregistry;
    o.allow_shortcuts = !a.noshortcuts;
    Progress prog;
    UninstallResult r = RunUninstall(o, prog);
    // The installed uninstall.exe goes with its install, after this process ends: only when an install was really
    // removed and this exe is that install's own uninstall.exe (never a setup lying elsewhere).
    if (r.code == kExitOk && r.self_delete && InstallsOwnExe() && IsInside(ExePath(), o.target))
        ScheduleSelfDelete(ExePath(), o.target);
    Log("exit %d", r.code);
    return r.code;
}

}  // namespace

static int Main() {
    // First of all: no DLL from the folder the setup lies in (sysdll.h).
    const std::string missing = LoadSystemDlls();
    const double t_main = MsSinceProcessStart();
    Args a = Parse();
    // The installed uninstall.exe is the setup without its payload: by its name it starts as the uninstaller.
    bool as_uninstaller = Lower(LeafName(ExePath())) == L"uninstall.exe";
    if (as_uninstaller) a.uninstall = true;
    // (and the launcher by its own; told to uninstall or to install, it is the setup it is a copy of)
    if (Lower(LeafName(ExePath())) == Lower(kLauncherName) && !a.uninstall && !a.silent && a.shot.empty()) a.launcher = true;
    std::wstring log = a.log;
    if (log.empty()) log = a.shot.empty() ? Join(TempFolder(), a.launcher ? L"FARemasteredLauncher.log" : L"FARemasteredSetup.log") : Join(FullPath(a.shot), L"shot.log");
    // Under FAR_SETUP_NO_NET no path may reach another machine either (SMB is the network too): each path the command
    // line gives, and the setup's own folder (its packs are read there), refused before anything opens it.
    std::vector<std::pair<const char*, std::wstring>> paths = {{"/log=", a.log}, {"/list=", IsUrl(a.list) ? L"" : a.list}, {"/dir=", a.dir},
                                                               {"/faf=", a.faf}, {"/game=", a.game}, {"/settings=", a.settings}, {"/shot=", a.shot}, {"/films=", a.films},
                                                               {"the setup's own folder", Parent(ExePath())}};
    std::string net_refused;
    if (NoNetSwitch())
        for (auto& [what, p] : paths)
            if (!p.empty() && IsNetworkPath(p)) {
                net_refused += std::string(net_refused.empty() ? "" : "; ") + "REFUSED " + what + " " + Narrow(p) +
                               ": FAR_SETUP_NO_NET=1 allows no network path (\\\\server\\share or a network drive); it was not opened";
                // (a refused log is not moved anywhere else: no log is written at all, the exit code says it)
                if (std::string(what) == "/log=") log.clear();
            }
    if (!a.shot.empty() && net_refused.empty()) CreateDirectoryW(FullPath(a.shot).c_str(), nullptr);
    if (!log.empty()) LogOpen(log);
    Log("FARemasteredSetup %s; command line: %s", Narrow(ExePath()).c_str(), Narrow(GetCommandLineW()).c_str());
    Log("timing: main entered %.1f ms after the process started", t_main);
    if (!missing.empty()) {
        Log("a part of Windows the setup needs is missing: %s", missing.c_str());
        // (said on the screen too, unless no window may be shown)
        if (!a.silent && a.shot.empty()) {
            std::wstring m = L"FA Remastered Setup cannot start: a part of Windows it needs is missing (" + Widen(missing) + L").";
            MessageBoxW(nullptr, m.c_str(), L"FA Remastered Setup", MB_OK | MB_ICONERROR);
        }
        return kExitFailed;
    }
    if (!net_refused.empty()) { Log("%s", net_refused.c_str()); return kExitBadArgs; }
#ifdef FAS_TEST_HOOKS
    // (a test's override of the shortcut folders is said at once, so that a test can see an exe honours it before it
    // lets that exe make any shortcut)
    if (GetEnvironmentVariableW(L"FAR_SETUP_TEST_SHORTCUT_DIRS", nullptr, 0) > 0) ShortcutPaths();
#endif
    if (!a.bad.empty()) { Log("unknown option: %s", Narrow(a.bad).c_str()); return kExitBadArgs; }
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int code;
    if (!a.shot.empty()) {
        code = RunShots(FullPath(a.shot), a.films.empty() ? std::wstring() : FullPath(a.films));
    } else if (a.silent) {
        code = a.uninstall ? SilentUninstall(a) : a.Act() ? SilentAct(a) : SilentInstall(a);
    } else {
        GuiArgs g;
        if (a.after)  // (the launcher that was replaced: gone first, so that its old file can go too)
            if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, a.after)) { WaitForSingleObject(h, 15000); CloseHandle(h); }
        g.launcher = a.launcher && !a.uninstall;
        g.said = a.said;
        g.dir = a.dir.empty() ? (a.uninstall || g.launcher ? Parent(ExePath()) : std::wstring()) : FullPath(a.dir);
        g.ask = AskFor(a, g.dir.empty() ? DefaultInstallFolder() : g.dir);
        g.ask_given = a.files != Files::Auto || !a.faf.empty() || !a.game.empty();
        g.settings = a.settings.empty() ? DefaultSettingsFolder() : FullPath(a.settings);
        g.uninstall = a.uninstall;
        g.registry = !a.noregistry;
        g.shortcuts = !a.noshortcuts;
        g.list = a.list;
        g.offline = a.offline;
        code = RunGui(g);
        // After the window really removed an install, and this exe is that install's own uninstall.exe: the exe and its
        // folder go once this process ends. Never after "Keep it", a failed removal, or for a setup lying elsewhere.
        if (a.uninstall && GuiRemovedOwnInstall() && InstallsOwnExe() && IsInside(ExePath(), g.dir))
            ScheduleSelfDelete(ExePath(), g.dir);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    // (how much memory the run took at most, and how much processor time: a download must stay light)
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof pmc;
    FILETIME c0, e0, k0, u0;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc) && GetProcessTimes(GetCurrentProcess(), &c0, &e0, &k0, &u0)) {
        auto v = [](FILETIME f) { return ((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) / 1e7; };
        Log("resources: peak working set %.1f MB, processor time %.2f s (user %.2f, kernel %.2f) in %.2f s", pmc.PeakWorkingSetSize / 1048576.0,
            v(u0) + v(k0), v(u0), v(k0), MsSinceProcessStart() / 1000.0);
    }
    Log("done, exit %d", code);
    return code;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // The setup never just vanishes: anything thrown (a file too large to hold in memory, a broken record) ends here
    // with a line in the log and an exit code of its own.
    try {
        return Main();
    } catch (const std::bad_alloc&) {
        Log("FAILED: out of memory (a file read is larger than this PC can hold)");
    } catch (const std::exception& e) {
        Log("FAILED: %s", e.what());
    } catch (...) {
        Log("FAILED: an unexpected error");
    }
    return kExitFailed;
}
