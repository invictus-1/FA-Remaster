// launcher.cpp - see launcher.h.
#include "launcher.h"

#include "sha256.h"

#include <algorithm>
#include <set>

namespace fas {

namespace {

// Each part's record of an install (packs\<name>.json), by its name. None while an uninstall of the folder is half done.
std::map<std::string, Json> Records(const std::wstring& target) {
    std::map<std::string, Json> out;
    std::string text, err;
    Json setup;
    if (!HasMarker(target) || !ReadSmallFile(Join(target, L"setup.json"), text) || !ParseJson(text, setup, err)) return out;
    if (const Json* r = setup.Find("removing"); r && r->type == Json::Bool && r->b) return out;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW(Join(target, L"packs\\*.json").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f == INVALID_HANDLE_VALUE) return out;
    do {
        Json j;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!ReadSmallFile(Join(target, L"packs\\" + std::wstring(fd.cFileName)), text, 256u << 20) || !ParseJson(text, j, err) || j.type != Json::Object) continue;
        if (j.Str("format") != "fapack 1" && j.Str("format") != "fapack 2") continue;
        const std::string name = j.Str("name");
        if (PackName(name)) out[name] = std::move(j);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    return out;
}

// 1: as it is to be; 0: not; -1: a Cancel. The bytes read are counted.
int AsRecorded(const std::wstring& p, uint64_t size, const std::string& sha, Progress& prog) {
    PathFacts pf = LookAtPath(p);
    if (!pf.exists || pf.dir || pf.reparse || pf.size != size) return 0;
    HANDLE in = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) return 0;
    static thread_local std::vector<uint8_t> b(4u << 20);
    Sha256 h;
    bool ok = true;
    for (DWORD got = 0; ok && !prog.cancel;) {
        ok = ReadFile(in, b.data(), (DWORD)b.size(), &got, nullptr) != 0;
        if (!ok || got == 0) break;
        h.Update(b.data(), got);
        prog.done += got;
    }
    CloseHandle(in);
    return prog.cancel ? -1 : ok && h.Hex() == sha ? 1 : 0;
}

}  // namespace

std::vector<Choice> InstalledParts(const std::wstring& target) {
    std::vector<Choice> out;
    for (auto& [name, r] : Records(target)) {
        Choice c;
        c.name = name;
        c.kind = r.Str("kind");
        c.group = r.Str("group");
        c.base = r.Str("base");
        c.label = Printable(r.Str("label"), 24);
        c.title = Widen(Printable(r.Str("title", name)));
        c.textures = r.Str("textures");
        c.state = Choice::Installed;
        c.optional = !c.group.empty();
        if (const Json* q = r.Find("requires"); q && q->type == Json::Array)
            for (auto& x : q->arr) if (x.type == Json::String) c.needs.push_back(x.str);
        if (const Json* f = r.Find(c.group == "hd" ? "rebuilt" : "files"); f && f->type == Json::Array)
            for (auto& e : f->arr) c.installed_bytes += (uint64_t)std::max<int64_t>(0, e.Int("bytes", 0));
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<Choice> LauncherChoices(const PackList* list, const std::wstring& target) {
    std::vector<Choice> out = BuildChoices(list, {}, Parent(ExePath()), target);
    for (auto& c : InstalledParts(target))
        if (std::none_of(out.begin(), out.end(), [&](const Choice& o) { return o.name == c.name; })) out.push_back(std::move(c));
    return out;
}

Damage CheckInstall(const std::wstring& target, Progress& prog) {
    Damage d;
    struct One { std::string path, sha; uint64_t bytes; std::string part; };
    std::vector<One> all;
    Payload have;
    if (InstalledVersion(target, have)) {
        for (auto& f : have.files) all.push_back({f.path, f.sha256, f.bytes, ""});
    } else {
        d.program.push_back("manifest.json");
    }
    for (auto& [name, r] : Records(target)) {
        const Json* fl = r.Find("files");
        if (!fl || fl->type != Json::Array) continue;
        for (auto& f : fl->arr) {
            std::string norm, why;
            if (f.type == Json::Object && SafeRelPath(f.Str("path"), {}, norm, why))
                all.push_back({norm, f.Str("sha256"), (uint64_t)std::max<int64_t>(0, f.Int("bytes", 0)), name});
        }
    }
    prog.phase = 1;
    prog.done = 0;
    uint64_t total = 0;
    for (auto& f : all) total += f.bytes;
    prog.total = total;
    for (auto& f : all) {
        prog.SetItem(f.path);
        const uint64_t before = prog.done;
        const int r = AsRecorded(Join(target, Widen(f.path)), f.bytes, f.sha, prog);
        if (r < 0) { d.cancelled = true; break; }
        prog.done = before + f.bytes;
        ++d.files;
        d.bytes += f.bytes;
        if (r) continue;
        Log("check: %s is not as it was installed", f.path.c_str());
        if (f.part.empty()) d.program.push_back(f.path);
        else d.packs[f.part].push_back(f.path);
    }
    Log("check: %llu files, %s looked at, %zu not as installed%s", (unsigned long long)d.files, HumanBytes(d.bytes).c_str(), d.Count(),
        d.cancelled ? " (cancelled)" : "");
    prog.phase = 5;
    return d;
}

Offer LookForUpdate(const PackList& list, const std::vector<Choice>& choices, const Payload& installed) {
    Offer o;
    if (!list.ok) return o;
    o.program = CoreIsNewer(list.core, installed);
    if (o.program) o.download = CoreDownload(list.core, installed);
    std::string want;
    for (auto& c : choices)
        if (c.listed && c.state == Choice::Update) {
            o.parts.push_back(c.name);
            want += (want.empty() ? "" : ",") + c.name;
        } else if (c.listed && c.state == Choice::New && c.group.empty() && installed.program == kProgram && c.lp.needs_program == kProgram) {
            o.fresh.push_back(c.name);
        }
    // (with what they need that is not here yet, as PlanAct takes it: said before the click, not met in the download)
    if (!want.empty())
        for (size_t i : Select(choices, want, &list).order) o.download += choices[i].download_bytes;
    std::string fresh;
    for (auto& n : o.fresh) fresh += (fresh.empty() ? "" : ",") + n;
    if (!fresh.empty())
        for (size_t i : Select(choices, fresh, &list).order) o.fresh_download += choices[i].download_bytes;
    return o;
}

Plan PlanAct(const Act& act, const PackList* list, const std::vector<Choice>& choices, const Payload& have) {
    Plan p;
    auto fail = [&](int code, const std::string& m) { p.code = code; p.error = m; return p; };
    // (this launcher may stand beside an older program: one gone back to. Said before anything is downloaded.)
    auto too_new = [&]() -> std::string {
        if (!p.program)
            for (size_t i : p.order)
                if (choices[i].listed && choices[i].lp.needs_program > have.program)
                    return "The part " + choices[i].name + " needs a newer version of FA Remastered than the one installed here: update first.";
        return "";
    };
    if (act.kind == Act::GoBack || act.kind == Act::Remove) return p;
    if (!list || !list->ok)
        return fail(kExitListUnreachable, "The list of the newest version and its parts could not be read" +
                                              (list && !list->error.empty() ? " (" + list->error + ")" : std::string()) + ".");
    if (act.kind == Act::Repair) {
        if (!act.damage.program.empty()) {
            if (!list->core.ok || (list->core.commit != have.commit && !CoreIsNewer(list->core, have)))
                return fail(kExitFailed, "The version installed here is not offered for download any more: run the newest setup from the project's page over it.");
            p.program = true;
        }
        // (a part's damaged files: the whole part again, and its full textures after it where the files were full)
        for (auto& [name, files] : act.damage.packs) {
            auto at = [&](auto want) {
                for (size_t i = 0; i < choices.size(); ++i) if (choices[i].listed && want(choices[i])) return i;
                return (size_t)SIZE_MAX;
            };
            const size_t b = at([&](const Choice& c) { return c.name == name; });
            if (b == SIZE_MAX && list->waiting.count(name)) {
                p.left_out += (p.left_out.empty() ? "" : " ") + std::string("The part ") + name + " was left as it is: the one offered for download needs the new version. Update first.";
                continue;
            }
            if (b == SIZE_MAX) return fail(kExitPackRefused, "The part " + name + " is damaged, and the list does not name it any more: take it away under Parts.");
            const size_t h = choices[b].textures == "full" ? at([&](const Choice& c) { return c.group == "hd" && c.base == name; }) : SIZE_MAX;
            // (never the older one in its place without a word: the rest is put right, and this one named)
            if (choices[b].newer_here) {
                p.left_out += (p.left_out.empty() ? "" : " ") + std::string("The part ") + name +
                              " was left as it is: the one offered for download is older. Take it away under Parts and add it again, or wait for the next version.";
                continue;
            }
            if (!p.program && choices[b].lp.needs_program > have.program) {  // (beside a program gone back to)
                p.left_out += (p.left_out.empty() ? "" : " ") + std::string("The part ") + name + " was left as it is: the one offered for download needs the new version. Update first.";
                continue;
            }
            p.order.push_back(b);
            if (h != SIZE_MAX) p.order.push_back(h);
        }
        if (!p.program && p.order.empty() && !p.left_out.empty()) return fail(kExitFailed, p.left_out);
        return p;
    }
    std::string want;
    const Offer of = LookForUpdate(*list, choices, have);
    for (auto& n : of.fresh) Log("launcher: the part %s came with this version and is not here", n.c_str());
    p.program = act.kind == Act::Update && of.program;
    for (auto& n : act.kind == Act::Update ? of.parts : act.names) want += (want.empty() ? "" : ",") + n;
    if (!want.empty()) {
        Selection sel = Select(choices, want, list);
        for (auto& l : sel.lines) Log("%s", l.c_str());
        if (!sel.error.empty()) return fail(sel.code, sel.error + ".");
        p.order = sel.order;
    }
    if (std::string w = too_new(); !w.empty()) return fail(kExitPackRefused, w);
    return p;
}

InstallResult RunAct(const Act& act, const std::wstring& target, const PackList* list, const std::vector<Choice>& choices,
                     const InstallOptions& tests, Progress& prog) {
    InstallResult bad;
    auto fail = [&](int code, const std::string& m) {
        bad.code = code;
        bad.error = m;
        Log("launcher: %s", m.c_str());
        prog.phase = 5;
        return bad;
    };
    if (!HasMarker(target)) return fail(kExitTargetRefused, "No install of FA Remastered was found in " + Narrow(target) + ".");
    InstallOptions o = tests;
    o.target = target;
    // (as it was installed: with FAF or without, and its entry in Windows' Apps list told of the new version)
    FilesAsk ask = InstalledFiles(target);
    if (ask.faf.empty()) ask.faf = DefaultFafFolder();
    const FafCheck faf = CheckFiles(ask);
    o.faf = ask.faf;
    o.files = faf.plain ? Files::Plain : Files::Faf;
    o.game = faf.plain ? faf.game : L"";
    const std::wstring entry = UninstallEntryLocation();
    o.registry = !entry.empty() && Lower(FullPath(entry)) == Lower(FullPath(target));
    o.start_menu = o.desktop = false;
    o.keep_previous = true;
    Payload none, have;
    ReadPayload(ExePath(), none);
    none.present = false;
    InstalledVersion(target, have);

    if (act.kind == Act::GoBack) {
        // (a file both versions share is not kept twice: damaged in the install, it is missing for the other one too)
        const std::string tip = " Help > Check the files may find what is wrong.";
        Payload kept;
        std::string why;
        if (!KeptVersion(target, kept, why)) return fail(kExitFailed, why.empty() ? "No earlier version is kept here." : "Going back is not possible: " + why + ".");
        InstallResult r = RunWithDownloads(kept, o, {}, {}, false, prog);
        if (r.code == kExitFailed && !r.error.empty()) r.error += tip;
        return r;
    }
    if (act.kind == Act::Remove) {
        o.remove = act.names;
        return RunWithDownloads(none, o, {}, {}, false, prog);
    }
    const Plan p = PlanAct(act, list, choices, have);
    if (!p.error.empty()) return fail(p.code, p.error);
    if (!p.program && p.order.empty()) {
        Log("launcher: nothing to do: everything is as the list has it");
        prog.phase = 5;
        return bad;
    }
    InstallResult r = RunWithDownloads(none, o, choices, p.order, false, prog, p.program ? list : nullptr);
    if (!p.left_out.empty()) r.left_out += (r.left_out.empty() ? "" : " ") + p.left_out;
    if (!r.left_out.empty()) Log("launcher: %s", r.left_out.c_str());
    return r;
}

bool LooksForUpdates(const std::wstring& settings) {
    std::string t;
    return !ReadSmallFile(Join(settings, L"launcher.cfg"), t, 1u << 16) || t.find("look = off") == std::string::npos;
}

bool SetLooksForUpdates(const std::wstring& settings, bool on) {
    CreateDirectoryW(settings.c_str(), nullptr);
    return WriteSmallFile(Join(settings, L"launcher.cfg"),
                          std::string("# FA Remastered's launcher: whether it looks for a new version when it starts\n") + (on ? "look = on\n" : "look = off\n"));
}

}  // namespace fas
