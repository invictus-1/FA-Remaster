// download.cpp - the list of art packs, the parts' downloads and the run of download.h.
//
// A part is downloaded into <target>\packs\download\<part>.partial and resumed with "Range: bytes=<have>-" when a
// partial file is there (a 200 instead of a 206 starts that part again; a 416 with the whole size on disk is checked).
// Its sha256 is taken while the bytes arrive (what is on disk first), and so is the whole pack's; a right part is
// renamed to its name, a wrong one fetched again once from zero, then it is an error naming it. A broken connection or
// a server's 5xx is tried again five times with a growing wait. Nothing is installed until every part of every chosen
// pack is there and right; then the install reads each pack across its parts (zipread.h OpenParts).
#include "download.h"

#include "json.h"
#include "sha256.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <thread>

#include <winioctl.h>

namespace fas {

namespace {

constexpr int kRetries = 5;  // attempts after the first, for a broken connection or a 5xx
constexpr uint64_t kListMax = 16u << 20;

std::string LowerA(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

// The first wait between attempts, in seconds; doubled each time. (The test build reads FAR_SETUP_RETRY_WAIT: a test's
// shorter wait.)
double RetryWait() {
#ifdef FAS_TEST_HOOKS
    wchar_t v[32] = {};
    DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_RETRY_WAIT", v, 32);
    if (n > 0 && n < 32) {
        double d = _wtof(v);
        if (d >= 0 && d < 600) return d;
    }
#endif
    return 1.0;
}

uint64_t SatAdd(uint64_t a, uint64_t b) { return a > UINT64_MAX - b ? UINT64_MAX : a + b; }

// A list's text as a page may draw it: at most `max` characters, no control or format characters (bidirectional marks,
// zero-width ones, tags); `name` when nothing is left.
std::string CleanText(const std::string& t, const std::string& name, size_t max) {
    std::wstring w = Widen(t), o;
    size_t chars = 0;
    for (size_t i = 0; i < w.size() && chars < max; ++i) {
        uint32_t c = w[i];
        size_t len = 1;
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size() && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (w[i + 1] - 0xDC00);
            len = 2;
        } else if (c >= 0xD800 && c <= 0xDFFF) {
            continue;  // (half a pair)
        }
        bool drop = c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0xAD || (c >= 0x600 && c <= 0x605) || c == 0x61C || c == 0x6DD ||
                    c == 0x70F || c == 0x180E || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
                    c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || c == 0x110BD || c == 0x110CD || (c >= 0x1BCA0 && c <= 0x1BCA3) ||
                    (c >= 0x1D173 && c <= 0x1D17A) || (c >= 0xE0000 && c <= 0xE007F);
        if (!drop) { o.append(w, i, len); ++chars; }
        i += len - 1;
    }
    while (!o.empty() && o.back() == L' ') o.pop_back();
    while (!o.empty() && o.front() == L' ') o.erase(o.begin());
    return o.empty() ? name : Narrow(o);
}
std::string CleanTitle(const std::string& t, const std::string& name) { return CleanText(t, name, 80); }

// A wait that a Cancel ends at once.
bool WaitOrCancel(double seconds, const std::atomic<bool>& cancel) {
    double end = Now() + seconds;
    while (Now() < end) {
        if (cancel) return false;
        Sleep(50);
    }
    return !cancel;
}

bool Alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

// A part's file name: ^[A-Za-z0-9][A-Za-z0-9._-]{0,79}\.fapack\.\d{3}$ (after the pack FILE's name, not the pack's).
// `file` receives the part before ".fapack.NNN", `num` the number.
bool PartFileName(const std::string& n, std::string& file, int& num) {
    const std::string tag = ".fapack.";
    if (n.size() < tag.size() + 4) return false;
    std::string digits = n.substr(n.size() - 3);
    if (!isdigit((unsigned char)digits[0]) || !isdigit((unsigned char)digits[1]) || !isdigit((unsigned char)digits[2])) return false;
    if (n.compare(n.size() - 3 - tag.size(), tag.size(), tag) != 0) return false;
    file = n.substr(0, n.size() - 3 - tag.size());
    if (file.empty() || file.size() > 80 || !Alnum(file[0])) return false;
    for (char c : file) if (!Alnum(c) && c != '.' && c != '_' && c != '-') return false;
    // (COM1.fapack.001 would open the serial port; the device rule reads the name up to its first dot)
    if (IsDeviceName(file) || HasShortAlias(file)) return false;
    num = atoi(digits.c_str());
    return true;
}

bool Sha256Text(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

std::string PartName(const std::string& pack, size_t i) {
    char b[16];
    snprintf(b, sizeof b, ".fapack.%03zu", i);
    return pack + b;
}

uint64_t FileSize(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return UINT64_MAX;
    return ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

// Hashes [0, n) of an open file (positioned reads from 0) into the given hashes; false on a read error or a Cancel.
bool HashHandle(HANDLE h, uint64_t n, Sha256* a, Sha256* b, const std::atomic<bool>& cancel) {
    std::vector<uint8_t> buf(4u << 20);
    bool ok = true;
    uint64_t at = 0;
    while (n > 0 && ok) {
        DWORD want = (DWORD)std::min<uint64_t>(n, buf.size()), got = 0;
        OVERLAPPED ov{};
        ov.Offset = (DWORD)at;
        ov.OffsetHigh = (DWORD)(at >> 32);
        ok = ReadFile(h, buf.data(), want, &got, &ov) && got == want && !cancel;
        if (ok) {
            if (a) a->Update(buf.data(), got);
            if (b) b->Update(buf.data(), got);
            n -= got;
            at += got;
        }
    }
    return ok;
}

// The sha256 of [from, to) of an open file; empty when it cannot be read.
std::string HashSpan(HANDLE f, uint64_t from, uint64_t to) {
    Sha256 h;
    std::vector<uint8_t> b(1u << 20);
    for (; from < to;) {
        OVERLAPPED ov{};
        ov.Offset = (DWORD)from;
        ov.OffsetHigh = (DWORD)(from >> 32);
        DWORD got = 0;
        if (!ReadFile(f, b.data(), (DWORD)std::min<uint64_t>(b.size(), to - from), &got, &ov) || !got) return {};
        h.Update(b.data(), got);
        from += got;
    }
    return h.Hex();
}

// The same for a file by its name.
bool HashFile(const std::wstring& path, uint64_t n, Sha256* a, Sha256* b, const std::atomic<bool>& cancel) {
    // (a resumed .partial is already open for writing by the download itself: its writer is allowed)
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = HashHandle(h, n, a, b, cancel);
    CloseHandle(h);
    return ok;
}

// A file of the download folder that is a link, a junction, a folder or a second name of another file is not the
// setup's: its name is removed (never what it names), and the part is fetched again. False: it could not be removed.
bool DropForeignName(const std::wstring& p) {
    PathFacts f = LookAtPath(p);
    if (!f.exists || (!f.reparse && !f.dir && f.links <= 1)) return true;
    Log("download: %s is a %s: its name is removed, the part is fetched again", Narrow(p).c_str(),
        f.reparse ? "link or junction" : f.dir ? "folder" : "second name of another file (a hard link)");
    if (f.dir) return RemoveDirectoryW(p.c_str()) != 0;  // (an empty folder, or a junction itself; a full one stays and fails)
    // (its attributes are left alone: they belong to what it names)
    return DeleteFileW(p.c_str()) != 0;  // (a link's own name; a hard link's one name of several)
}

std::string PercentDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else {
            o += s[i];
        }
    }
    return o;
}

// A list FILE's bare part url, as a file name beside the list: decoded first, then one plain name only (no ':' of a
// drive, a stream or another scheme, no separator, no "." or "..", no control character, no device name).
bool BareFileName(const std::string& url, std::string& name) {
    name = PercentDecode(url);
    if (name.empty() || name == "." || name == ".." || HasControl(name)) return false;
    if (name.find_first_of(":/\\") != std::string::npos) return false;
    return !IsDeviceName(name);
}

// The list's "core": the release's setup. A field that is not as it must be leaves it out (the art packs of the list
// stand all the same), with the reason in the log.
CoreEntry ReadCore(const Json& c, bool list_is_url) {
    CoreEntry e;
    auto bad = [](const std::string& why) { Log("the list's program is passed over: %s", Printable(why, 160).c_str()); return CoreEntry{}; };
    e.date = Printable(c.Str("date"), 24);
    e.commit = Printable(c.Str("commit"), 48);
    e.made = Printable(c.Str("made"), 40);
    e.url = c.Str("url");
    std::string plain;
    if (e.url.empty() || HasControl(e.url) || (!list_is_url && !IsUrl(Widen(e.url)) && !BareFileName(e.url, plain))) return bad("its url");
    e.head_sha256 = c.Str("head_sha256");
    e.tail_sha256 = c.Str("tail_sha256");
    const int64_t n = c.Int("bytes", -1), h = c.Int("head_bytes", -1), t = c.Int("tail_at", -1);
    if (n <= 0 || h <= 0 || t < h || t >= n || n > (4ll << 30) || h > (64ll << 20) || n - t > (64ll << 20)) return bad("its sizes");
    if (!Sha256Text(e.head_sha256) || !Sha256Text(e.tail_sha256)) return bad("a sha256 is not 64 hex digits");
    e.bytes = (uint64_t)n, e.head_bytes = (uint64_t)h, e.tail_at = (uint64_t)t;
    const Json* files = c.Find("files");
    if (!files || files->type != Json::Array) return bad("no files");
    for (auto& f : files->arr) {
        CoreFile q;
        std::string norm, why;
        const int64_t b = f.Int("bytes", -1), z = f.Int("zipped", -1);
        q.sha256 = f.Str("sha256");
        if (b < 0 || z < 0 || !Sha256Text(q.sha256) || !SafeRelPath(f.Str("path"), {}, norm, why)) return bad("a file of it (" + f.Str("path") + ")");
        q.path = norm, q.bytes = (uint64_t)b, q.zipped = (uint64_t)z;
        e.files.push_back(std::move(q));
    }
    if (const Json* news = c.Find("news"); news && news->type == Json::Array)
        for (auto& d : news->arr) {
            NewsEntry w;
            w.date = Printable(d.Str("date"), 24);
            if (const Json* ls = d.Find("lines"); ls && ls->type == Json::Array)
                for (auto& l : ls->arr) if (l.type == Json::String && w.lines.size() < 20) w.lines.push_back(CleanText(l.str, "", 600));
            if (!w.lines.empty() && e.news.size() < 30) e.news.push_back(std::move(w));
        }
    e.ok = true;
    return e;
}

}  // namespace

bool CoreIsNewer(const CoreEntry& core, const Payload& installed) {
    // (both "2026-12-22 15:14 -0700", package.py's clock; the zone is the one PC's that makes the releases)
    return core.ok && core.commit != installed.commit && core.made > installed.made;
}

uint64_t CoreDownload(const CoreEntry& core, const Payload& installed) {
    std::map<std::string, std::string> have;
    for (auto& f : installed.files) have[FoldKey(f.path)] = f.sha256;
    uint64_t n = core.head_bytes + (core.bytes - core.tail_at);
    for (auto& f : core.files)
        if (auto h = have.find(FoldKey(f.path)); h == have.end() || h->second != f.sha256) n = SatAdd(n, f.zipped);
    return n;
}

std::vector<NewsEntry> ReadNews(const std::wstring& path) {
    // The list there is plain: { date = "2026-12-22", lines = { "...", "...", } }, one after another, newest first.
    std::vector<NewsEntry> out;
    std::string t;
    if (!ReadSmallFile(path, t, 4u << 20)) return out;
    size_t p = t.find("Entries = {");
    if (p == std::string::npos) return out;
    for (p += 11; p < t.size();) {
        const char c = t[p];
        if (c == '-' && p + 1 < t.size() && t[p + 1] == '-') {
            p = std::min(t.find('\n', p), t.size());
        } else if (c == '}' && (p == 0 || t[p - 1] == '\n')) {
            break;  // (the list's own end stands at a line's start)
        } else if (c == '"') {
            std::string s;
            for (++p; p < t.size() && t[p] != '"'; ++p) {
                if (t[p] == '\\' && p + 1 < t.size()) ++p;
                s += t[p];
            }
            ++p;
            const bool date = s.size() == 10 && s[4] == '-' && s[7] == '-';
            if (date) out.push_back({s, {}});
            else if (!out.empty()) out.back().lines.push_back(CleanText(s, "", 600));
        } else {
            ++p;
        }
    }
    return out;
}

// ---- The list ----------------------------------------------------------------------------------------------------

std::wstring ListSource(const std::wstring& given, bool offline) {
    if (!given.empty()) return given;
    return offline ? std::wstring() : std::wstring(kDefaultListUrl);
}

PackList ReadSetupList(const std::wstring& given, bool offline, const std::wstring& setup_dir, Http& http, const std::atomic<bool>* cancel) {
    const std::wstring src = ListSource(given, offline), beside = Join(setup_dir, L"packs.json");
    PackList online;
    if (!src.empty()) online = ReadPackList(src, http, cancel);
    if (!given.empty() || online.ok || online.cancelled || !IsFile(beside)) return online;
    PackList L = ReadPackList(beside, http, cancel);
    if (!L.ok) {
        Log("list: the packs.json beside the setup cannot be used: %s", L.error.c_str());
        if (src.empty()) return L;
        return online;
    }
    L.beside = true;
    L.online = online.brief;
    if (src.empty()) Log("list: /offline: the packs.json beside the setup");
    else Log("list: the release's own could not be read (%s): the packs.json beside the setup, and only the files that lie there", online.error.c_str());
    return L;
}

PackList ReadPackList(const std::wstring& src, Http& http, const std::atomic<bool>* cancel) {
    PackList L;
    L.source = IsUrl(src) ? src : FullPath(src);
    std::string body, err;
    static const std::atomic<bool> never{false};
    const std::atomic<bool>& stop = cancel ? *cancel : never;
    if (IsUrl(src)) {
        double wait = RetryWait();
        http.SetCancel(cancel);
        for (int tries = 0;; ++tries) {
            if (stop) { L.error = "the list was not read: cancelled"; L.cancelled = true; return L; }
            body.clear();
            bool too_big = false;
            HttpResult r = http.Get(src, 0, [](const HttpResult& h) { return h.status == 200; },
                                    [&](const uint8_t* d, size_t n) {
                                        if (body.size() + n > kListMax) { too_big = true; return false; }
                                        body.append((const char*)d, n);
                                        return true;
                                    });
            if (r.refused) { L.brief = "its address was refused"; L.error = "the list " + Narrow(src) + " was not asked for: " + r.error; return L; }
            if (stop) { L.error = "the list was not read: cancelled"; L.cancelled = true; return L; }
            if (too_big) { L.brief = "what is there is no list"; L.error = "the list " + Narrow(src) + " is larger than 16 MB"; return L; }
            // (an answer, or none at all: only the second may be the player's line)
            L.brief = r.status && r.status != 200 ? "the server answered " + std::to_string(r.status) : "no connection?";
            bool retry = r.broken || r.status >= 500 || r.status == 429;
            if (!retry && r.status != 200) {
                L.error = "the list " + Narrow(src) + ": " + (r.error.empty() ? "the server answered " + std::to_string(r.status) : r.error);
                return L;
            }
            if (!retry) break;
            if (tries >= kRetries) {
                L.error = "the list " + Narrow(src) + " could not be read (" + (r.error.empty() ? "the server answered " + std::to_string(r.status) : r.error) +
                          "; " + std::to_string(tries + 1) + " attempts)";
                return L;
            }
            Log("list: %s; again in %.1f s", r.error.empty() ? ("answer " + std::to_string(r.status)).c_str() : r.error.c_str(), wait);
            if (!WaitOrCancel(wait, stop)) { L.error = "the list was not read: cancelled"; L.cancelled = true; return L; }
            wait *= 2;
        }
    } else if (!ReadSmallFile(L.source, body, kListMax)) {
        L.brief = "the file cannot be read";
        L.error = "the list " + Narrow(L.source) + " cannot be read";
        return L;
    }
    L.brief = "the list there is damaged";
    Json j;
    if (!ParseJson(body, j, err) || j.type != Json::Object) { L.error = "the list is not JSON (" + err + ")"; return L; }
    // (what the list says goes into a page and the log only as printable ASCII, cut short)
    auto bad = [&](const std::string& what) { L.error = "the list " + Narrow(src) + ": " + Printable(what, 160); L.packs.clear(); return L; };
    if (j.Str("format") != "fapack-list 1") return bad("its format is not \"fapack-list 1\"");
    L.made = j.Str("made");
    L.commit = j.Str("commit");
    const Json* packs = j.Find("packs_all");  // (this release's, where "packs" and "packs_now" name earlier ones': download.h)
    if (!packs) packs = j.Find("packs_now");
    if (!packs) packs = j.Find("packs");
    if (!packs || packs->type != Json::Array) return bad("it holds no packs");
    std::set<std::string> seen, part_names;
    for (auto& p : packs->arr) {
        ListPack lp;
        lp.name = p.Str("name");
        if (!PackName(lp.name) || HasControl(lp.name)) return bad("a pack's name is not one a record can carry (" + lp.name + ")");
        if (!seen.insert(lp.name).second) return bad("two packs are named " + lp.name);
        lp.kind = p.Str("kind");
        if (lp.kind != "maps" && lp.kind != "units" && lp.kind != "units-faf" && lp.kind != "units-mods") return bad(lp.name + ": an unknown kind");
        int64_t b = p.Int("bytes", -1), ib = p.Int("installed_bytes", -1), fc = p.Int("file_count", -1);
        if (b < 0 || ib < 0 || fc < 0) return bad(lp.name + ": bytes, installed_bytes or file_count is not a whole number");
        lp.bytes = (uint64_t)b;
        lp.installed_bytes = (uint64_t)ib;
        lp.file_count = (uint64_t)fc;
        lp.sha256 = p.Str("sha256");
        if (!Sha256Text(lp.sha256)) return bad(lp.name + ": its sha256 is not 64 hex digits");
        lp.title = CleanTitle(p.Str("title", lp.name), lp.name);
        lp.pack_made = p.Str("pack_made");
        lp.pack_commit = p.Str("pack_commit");
        if (const Json* o = p.Find("optional"); o && o->type == Json::Bool) lp.optional = o->b;
        // ("fapack 2": a list that does not carry them is a list of packs of no group)
        lp.group = p.Str("group");
        lp.base = p.Str("base");
        lp.label = Printable(p.Str("label"), 24);
        if (lp.group != "" && lp.group != "hd" && lp.group != "ultra") return bad(lp.name + ": group \"" + lp.group + "\" is not one this setup knows");
        if (lp.group == "hd" && lp.base.empty()) return bad(lp.name + ": an hd pack that names no base");
        if (const Json* r = p.Find("requires")) {
            if (r->type != Json::Array) return bad(lp.name + ": needs is not a list of names");
            for (auto& x : r->arr) {
                if (x.type != Json::String) return bad(lp.name + ": needs is not a list of names");
                lp.needs.push_back(x.str);
            }
        }
        if (p.Find("needs_program")) {
            const int64_t n = p.Int("needs_program", -1);
            if (n < 0) return bad(lp.name + ": needs_program is not a whole number");
            lp.needs_program = n;
            if (n > kProgram) L.waiting.insert(lp.name);
        }
        const Json* parts = p.Find("parts");
        if (!parts || parts->type != Json::Array || parts->arr.empty()) return bad(lp.name + ": no parts");
        uint64_t total = 0;
        std::string first_file;
        if (parts->arr.size() > 999) return bad(lp.name + ": more than 999 parts");
        for (size_t i = 0; i < parts->arr.size(); ++i) {
            const Json& q = parts->arr[i];
            ListPart lq;
            lq.name = q.Str("name");
            // The part's name becomes a file of the download folder: <file>.fapack.NNN, numbered from 001 in order, one
            // <file> for the pack, no name twice in the list (case ignored).
            std::string file;
            int num = 0;
            if (!PartFileName(lq.name, file, num) || num != (int)i + 1 || (i > 0 && file != first_file))
                return bad(lp.name + ": part " + std::to_string(i + 1) + " is not named <file>.fapack." + PartName("", i + 1).substr(8));
            if (i == 0) first_file = file;
            if (!part_names.insert(FoldKey(lq.name)).second) return bad("the part name " + lq.name + " is there twice");
            int64_t qb = q.Int("bytes", -1);
            if (qb <= 0 || qb > 2147483647ll) return bad(lq.name + ": bytes is not a size from 1 to 2147483647");
            lq.bytes = (uint64_t)qb;
            lq.sha256 = q.Str("sha256");
            if (!Sha256Text(lq.sha256)) return bad(lq.name + ": its sha256 is not 64 hex digits");
            lq.url = q.Str("url");
            if (lq.url.empty() || HasControl(lq.url)) return bad(lq.name + ": no url (or one with a control character)");
            if (!IsUrl(L.source) && !IsUrl(Widen(lq.url))) {
                std::string nm;
                if (!BareFileName(lq.url, nm)) return bad(lq.name + ": its url is not a plain file name beside the list");
            }
            total += lq.bytes;
            lp.parts.push_back(std::move(lq));
        }
        // (the pieces, all or none of their fields)
        if (p.Find("head_bytes")) {
            const int64_t h = p.Int("head_bytes", -1), t = p.Int("tail_at", -1);
            lp.head_sha256 = p.Str("head_sha256");
            lp.tail_sha256 = p.Str("tail_sha256");
            if (h <= 0 || t < h || (uint64_t)t >= lp.bytes || h > (4ll << 20) || lp.bytes - (uint64_t)t > (64ull << 20) || !Sha256Text(lp.head_sha256) || !Sha256Text(lp.tail_sha256))
                return bad(lp.name + ": its head or tail is not right");
            lp.head_bytes = (uint64_t)h, lp.tail_at = (uint64_t)t;
            if (const Json* from = p.Find("from"); from && from->type == Json::Array)
                for (auto& q : from->arr) {
                    const int64_t n = q.Int("bytes", -1), w = q.Int("writes", -1);
                    if (n >= 0 && w >= 0 && (uint64_t)n <= lp.bytes && Sha256Text(q.Str("sha256"))) lp.from[q.Str("sha256")] = {(uint64_t)n, (uint64_t)w};
                }
        }
        if (total != lp.bytes) return bad(lp.name + ": its parts hold " + std::to_string(total) + " bytes, the pack " + std::to_string(lp.bytes));
        L.packs.push_back(std::move(lp));
    }
    for (auto& lp : L.packs) {
        for (auto& r : lp.needs)
            if (!seen.count(r)) return bad(lp.name + " needs " + r + ", which the list does not hold");
        if (!lp.base.empty() && std::find(lp.needs.begin(), lp.needs.end(), lp.base) == lp.needs.end())
            return bad(lp.name + ": its base " + lp.base + " is not among its requires");
    }
    for (bool more = !L.waiting.empty(); more;) {  // (and what requires them, at any depth)
        more = false;
        for (auto& lp : L.packs)
            for (auto& r : lp.needs)
                if (L.waiting.count(r) && L.waiting.insert(lp.name).second) more = true;
    }
    for (auto& n : L.waiting) Log("list: the pack %s needs a newer program than this: not offered", n.c_str());
    L.packs.erase(std::remove_if(L.packs.begin(), L.packs.end(), [&](const ListPack& lp) { return L.waiting.count(lp.name) != 0; }), L.packs.end());
    if (const Json* c = j.Find("core"); c && c->type == Json::Object) L.core = ReadCore(*c, IsUrl(L.source));
    L.ok = true;
    L.brief.clear();
    Log("list %s: %zu pack(s) (made %s, commit %s)%s", Narrow(L.source).c_str(), L.packs.size(), L.made.c_str(), L.commit.c_str(),
        L.core.ok ? (", the program of " + L.core.date + " (" + L.core.commit + ")").c_str() : "");
    return L;
}

std::wstring PartSource(const std::wstring& list_source, const std::string& url) {
    std::wstring u = Widen(url);
    if (IsUrl(u)) return u;
    if (IsUrl(list_source)) return ResolveUrl(list_source, u);
    std::string name;
    if (!BareFileName(url, name)) return {};  // (not a plain file name beside the list)
    return Join(Parent(FullPath(list_source)), Widen(name));
}

// ---- Choices -----------------------------------------------------------------------------------------------------

namespace {
// Whether a pack may come in pieces: the list names them, no part of it lies beside the setup, and its files are all its own
// (never one of a list that asks nothing of the net).
bool InPieces(const Choice& c) {
    return c.listed && !c.local_only && !c.beside_matches && c.lp.head_bytes && c.kind != "units-mods" &&
           std::all_of(c.beside_parts.begin(), c.beside_parts.end(), [](const std::wstring& p) { return p.empty(); });
}
// (a list from beside the setup) A part installed with full textures that is due for a new version, and a file of those textures
// is not here: with the new version they have to be put back, so it stays as it is.
bool KeptForFull(const std::vector<Choice>& choices, const Choice& c) {
    return c.local_only && c.state == Choice::Update && c.textures == "full" &&
           std::any_of(choices.begin(), choices.end(), [&](const Choice& h) { return h.group == "hd" && h.base == c.name && !h.Missing().empty(); });
}
}  // namespace

void RefreshChoices(std::vector<Choice>& choices, const std::wstring& setup_dir, const std::wstring& target) {
    const std::wstring work = Join(target, L"packs\\download");
    // (an uninstall that stopped half way: its packs' records may still be there, their files are not)
    bool removing = false;
    {
        std::string text, err;
        Json j;
        if (!target.empty() && ReadSmallFile(Join(target, L"setup.json"), text, 16u << 20) && ParseJson(text, j, err))
            if (const Json* r = j.Find("removing"); r && r->type == Json::Bool) removing = r->b;
    }
    for (auto& c : choices) {
        std::string text, err;
        Json rec;
        bool have_rec = !target.empty() && !removing && ReadSmallFile(Join(target, L"packs\\" + Widen(c.name) + L".json"), text, 256u << 20) && ParseJson(text, rec, err);
        std::string rec_sha = have_rec ? rec.Str("pack_sha256") : "";
        // (as CoreIsNewer: a list that names an older one, of an earlier release, does not take the newer one here back)
        c.newer_here = have_rec && c.listed && rec_sha != c.lp.sha256 && !c.lp.pack_made.empty() && c.lp.pack_made < rec.Str("made") &&
                       rec.Int("needs_program", 0) <= kProgram;  // (one this setup's program is too old for: the list's takes its place)
        if (c.listed) c.state = rec_sha == c.lp.sha256 || c.newer_here ? Choice::Installed : have_rec ? Choice::Update : Choice::New;
        else c.state = have_rec ? Choice::Update : Choice::New;
        c.textures = have_rec ? rec.Str("textures") : "";
        if (c.group == "hd" && c.state == Choice::Installed) {
            // (an hd pack is up to date only while its base still holds its files full by it, as package.py fetch
            // says: a base installed again since made them standard)
            std::string bt;
            Json b;
            if (!ReadSmallFile(Join(target, L"packs\\" + Widen(c.base) + L".json"), bt, 256u << 20) || !ParseJson(bt, b, err) ||
                b.Str("textures") != "full" || b.Str("hd_installed") != c.name)
                c.state = Choice::Update;
        }
        c.installed_bytes = c.writes = c.listed ? c.lp.installed_bytes : c.disk.bytes;
        c.download_bytes = c.whole_bytes = 0;
        c.by_pieces = false;
        c.beside_parts.assign(c.listed ? c.lp.parts.size() : 0, std::wstring());
        c.part_here.assign(c.beside_parts.size(), false);
        if (!c.listed || c.beside_matches) continue;
        for (size_t k = 0; k < c.lp.parts.size(); ++k) {
            const ListPart& q = c.lp.parts[k];
            std::wstring b = Join(setup_dir, Widen(q.name));
            if (FileSize(b) == q.bytes) { c.beside_parts[k] = b; c.part_here[k] = true; continue; }
            std::wstring f = Join(work, Widen(q.name));
            if (FileSize(f) == q.bytes) { c.part_here[k] = true; continue; }
            uint64_t have = FileSize(f + L".partial");
            c.download_bytes += have != UINT64_MAX && have <= q.bytes ? q.bytes - have : q.bytes;
        }
        c.whole_bytes = c.download_bytes;
        if (auto f = c.lp.from.find(rec_sha); f != c.lp.from.end() && InPieces(c) && f->second.bytes < c.whole_bytes) {
            c.download_bytes = f->second.bytes;
            c.writes = f->second.writes;
            c.by_pieces = true;
        }
    }
    for (auto& c : choices) {
        // (the full textures of a part that gets its changed files: none of theirs changed, all stay as they are)
        if (c.group == "hd" && c.listed && c.state == Choice::Installed && InPieces(c) &&
            std::any_of(choices.begin(), choices.end(), [&](const Choice& b) { return b.name == c.base && b.state == Choice::Update && b.by_pieces; }))
            c.by_pieces = true, c.download_bytes = c.writes = 0;
        // (and they come in pieces only together with their part)
        else if (c.group == "hd" && c.by_pieces && std::none_of(choices.begin(), choices.end(), [&](const Choice& b) { return b.name == c.base && b.by_pieces; }))
            c.by_pieces = false, c.download_bytes = c.whole_bytes, c.writes = c.installed_bytes;
        c.old_hd = c.group == "hd" && c.listed && std::any_of(choices.begin(), choices.end(), [&](const Choice& b) { return b.name == c.base && b.newer_here; });
        if (c.old_hd && c.state == Choice::Update) c.state = Choice::Installed;
    }
    // (a list from beside the setup: what does not lie there whole is not offered, nor what goes with it. A part whose full
    // textures are missing stays as it is: with the standard ones of its new version it would lose them)
    for (auto& c : choices) c.absent = c.local_only && c.state != Choice::Installed && !c.Missing().empty();
    for (auto& c : choices)
        if (KeptForFull(choices, c)) c.absent = true;
    for (bool more = true; more;) {
        more = false;
        for (auto& c : choices)
            if (c.local_only && !c.absent && c.state != Choice::Installed)
                for (auto& o : choices)
                    if (o.absent && std::find(c.needs.begin(), c.needs.end(), o.name) != c.needs.end()) c.absent = more = true;
    }
}

std::vector<const ListPart*> Choice::Missing() const {
    std::vector<const ListPart*> out;
    if (listed && !beside_matches)
        for (size_t k = 0; k < lp.parts.size(); ++k)
            if (k >= part_here.size() || !part_here[k]) out.push_back(&lp.parts[k]);
    return out;
}

std::vector<std::string> MissingFiles(const std::vector<Choice>& choices) {
    std::vector<std::string> out;
    for (auto& c : choices)
        if (c.local_only && (c.state != Choice::Installed || std::any_of(choices.begin(), choices.end(), [&](const Choice& b) { return b.name == c.base && KeptForFull(choices, b); })))
            for (const ListPart* q : c.Missing()) out.push_back(q->name + " (" + HumanBytes(q->bytes) + ", " + c.name + (c.optional ? ", optional)" : ")"));
    return out;
}

std::vector<Choice> BuildChoices(const PackList* list, const std::vector<PackInfo>& beside, const std::wstring& setup_dir, const std::wstring& target,
                                 const std::atomic<bool>* stop) {
    std::vector<Choice> out;
    for (auto& p : beside) {
        Choice c;
        c.beside = true;
        c.disk = p;
        c.name = p.ok ? p.name : p.file;
        c.kind = p.kind;
        c.group = p.group;
        c.base = p.base;
        c.label = p.label;
        // (a pack file beside the setup that no list names: its pack.json says what it is; an hd or ultra pack is
        // optional as in a list)
        c.optional = p.group == "hd" || p.group == "ultra";
        if (p.group == "hd") c.needs = {p.base};
        c.title = Widen(CleanTitle(p.title, c.name));  // (pack.json's title, else the name)
        out.push_back(std::move(c));
    }
    if (list && list->ok) {
        static const std::atomic<bool> never{false};
        for (auto& lp : list->packs) {
            Choice* same = nullptr;
            for (auto& c : out) if (c.beside && c.disk.ok && c.disk.name == lp.name) same = &c;
            if (!same) {
                out.emplace_back();
                same = &out.back();
                same->name = lp.name;
                same->kind = lp.kind;
            }
            same->group = lp.group;
            same->base = lp.base;
            if (!lp.label.empty()) same->label = lp.label;
            if (!same->beside) {
            } else if (same->disk.file_size == lp.bytes) {
                // The pack beside the setup is the listed one only if it is the same file: its sha256 decides.
                Sha256 h;
                same->beside_matches = HashFile(same->disk.path, lp.bytes, &h, nullptr, stop ? *stop : never) && h.Hex() == lp.sha256;
                Log("pack %s beside the setup %s the listed one", lp.name.c_str(), same->beside_matches ? "is" : "is NOT");
            } else {
                Log("pack %s beside the setup is not the listed one (another size): the listed one is downloaded", lp.name.c_str());
            }
            same->listed = true;
            same->lp = lp;
            same->list_source = list->source;
            same->local_only = list->beside;
            // (the list's title; a list published without titles names each pack by its name: then the pack file's own
            // title, when the file lies beside the setup)
            std::string t = lp.title.empty() ? lp.name : lp.title;
            if (t == lp.name && same->beside && !same->disk.title.empty()) t = CleanTitle(same->disk.title, lp.name);
            same->title = Widen(t);
            if (same->label.empty() && same->beside) same->label = same->disk.label;
            same->optional = lp.optional;
            same->needs = lp.needs;
        }
    }
    RefreshChoices(out, setup_dir, target);
    return out;
}

Selection Select(const std::vector<Choice>& choices, const std::string& want_in, const PackList* list, const SelectOptions& so) {
    Selection s;
    std::string want = LowerA(want_in);
    std::vector<size_t> asked;
    // (a list from beside the setup, and a file of what was asked for is not there: not half of it without a word)
    auto gone = [&](const Choice& c) {
        s.error = c.name + " does not lie whole beside the setup, and nothing can be downloaded: nothing was installed. Put the missing files there, or name the packs to install (/packs=)";
        s.code = kExitListUnreachable;
        return s;
    };
    auto usable = [](const Choice& c) { return !c.old_hd && !c.absent && (c.listed || (c.beside && c.disk.ok)); };
    if (want == "all") {
        // "all" is every pack of the list that is not optional. A pack beside the setup that the list does not name
        // (or with no list at all) is installed only when it is named: a file lying in a Downloads folder is not
        // chosen for the player.
        for (size_t i = 0; i < choices.size(); ++i) {
            if (choices[i].absent && !choices[i].optional) return gone(choices[i]);
            if (choices[i].listed && !choices[i].optional) asked.push_back(i);
            else if (choices[i].beside && choices[i].disk.ok && !choices[i].listed)
                s.lines.push_back(choices[i].name + ": beside the setup but not in the list: not chosen (name it with /packs= to install it)");
        }
    } else if (want != "none") {
        size_t p = 0;
        while (p <= want_in.size()) {
            size_t e = want_in.find(',', p);
            if (e == std::string::npos) e = want_in.size();
            std::string n = want_in.substr(p, e - p);
            while (!n.empty() && n.front() == ' ') n.erase(n.begin());
            while (!n.empty() && n.back() == ' ') n.pop_back();
            p = e + 1;
            if (n.empty()) continue;
            size_t hit = SIZE_MAX;
            for (size_t i = 0; i < choices.size(); ++i) {
                const Choice& c = choices[i];
                std::string ln = LowerA(n);
                if (LowerA(c.name) == ln || (c.beside && (LowerA(c.disk.file) == ln || LowerA(c.disk.file) == ln + ".fapack"))) hit = i;
            }
            if (hit == SIZE_MAX) {
                if (list && !list->ok) { s.error = "the pack " + n + " is not beside the setup, and the list of art packs could not be read (" + list->error + ")"; s.code = kExitListUnreachable; }
                else if (list && std::any_of(list->waiting.begin(), list->waiting.end(), [&](const std::string& w) { return LowerA(w) == LowerA(n); })) { s.error = "the pack " + n + " needs a newer FA Remastered than this one: get the new version first"; s.code = kExitPackRefused; }
                else { s.error = "the pack " + n + " is neither beside the setup nor in the list"; s.code = kExitPackRefused; }
                return s;
            }
            if (choices[hit].old_hd) { s.error = "the pack " + n + " belongs to an older " + choices[hit].base + " than the one installed here"; s.code = kExitPackRefused; return s; }
            if (choices[hit].absent) return gone(choices[hit]);
            if (!usable(choices[hit])) { s.error = "the pack " + n + " is refused: " + choices[hit].disk.problem; s.code = kExitPackRefused; return s; }
            asked.push_back(hit);
        }
    }
    // The switches: each chosen base pack's hd pack when the textures are full (or, by default, when the base is full
    // now: an update keeps the state), and every ultra pack when the 8k ground is on.
    {
        const std::vector<size_t> named = asked;
        auto in = [](const std::vector<size_t>& v, size_t k) { return std::find(v.begin(), v.end(), k) != v.end(); };
        if (so.ultra) {
            for (size_t k = 0; k < choices.size(); ++k)
                if (choices[k].group == "ultra" && choices[k].absent) return gone(choices[k]);
                else if (choices[k].group == "ultra" && usable(choices[k]) && !in(asked, k)) {
                    asked.push_back(k);
                    s.lines.push_back(choices[k].name + ": chosen, the 8k ground (/ultraground)");
                }
        }
        std::vector<size_t> more, bases = asked;
        // (and the packs all of those need that go into this run with them, a part that is due for its new version among them: it was full,
        // it stays full. Not through an hd pack to a base that is here and stays as it is: the order's own rule, below)
        for (size_t n = 0; n < bases.size(); ++n)
            for (auto& r : std::vector<std::string>(choices[bases[n]].needs))
                for (size_t k = 0; k < choices.size(); ++k) {
                    if (choices[k].name != r || !usable(choices[k]) || in(bases, k)) continue;
                    if (choices[bases[n]].group == "hd" && r == choices[bases[n]].base && choices[k].state != Choice::New) continue;
                    bases.push_back(k);
                }
        // (a pack that is new here, with no word about the textures, on an install whose packs are all full: full too, as the player chose)
        bool all_full = false;
        for (auto& c : choices)
            if (c.group.empty() && c.state != Choice::New && !c.textures.empty()) {
                all_full = c.textures == "full";
                if (!all_full) break;
            }
        for (size_t i : bases) {
            const Choice& b = choices[i];
            if (!b.group.empty() || (b.state == Choice::Installed && !in(named, i))) continue;  // (only needed, and up to date: left as it is)
            const bool as_rest = so.textures.empty() && b.state == Choice::New && all_full;
            const bool full = so.textures == "full" || (so.textures.empty() && b.textures == "full") || as_rest;
            if (!full) continue;
            bool there = false;
            for (size_t k = 0; k < choices.size(); ++k)
                if (choices[k].group == "hd" && choices[k].base == b.name && choices[k].absent && so.textures == "full") return gone(choices[k]);
                else if (choices[k].group == "hd" && choices[k].base == b.name && usable(choices[k])) {
                    there = true;
                    if (in(asked, k) || in(more, k)) continue;
                    more.push_back(k);
                    s.lines.push_back(choices[k].name + ": chosen, the full textures of " + b.name +
                                      (so.textures == "full" ? " (/textures=full)" : as_rest ? " (every part here is full: this one too)" : " (installed full now: kept full)"));
                }
            if (!there && b.textures == "full" && b.state != Choice::Installed)
                s.lines.push_back(b.name + ": installed full now, but its full textures are neither in the list nor beside the setup: it becomes standard");
        }
        asked.insert(asked.end(), more.begin(), more.end());
    }
    // Each pack's needs before it (in the list's names), a ring refused.
    std::vector<size_t> order;
    std::function<bool(size_t, std::vector<size_t>&)> add = [&](size_t i, std::vector<size_t>& chain) -> bool {
        if (std::find(order.begin(), order.end(), i) != order.end()) return true;
        if (std::find(chain.begin(), chain.end(), i) != chain.end()) { s.error = "the packs require each other in a ring (" + choices[i].name + ")"; s.code = kExitPackRefused; return false; }
        chain.push_back(i);
        for (auto& r : choices[i].needs) {
            // (an hd pack's base that is installed here already, and is not asked for itself, stays as it is: the hd
            // pack completes the installed files; a listed base that is up to date is left out below anyway)
            if (choices[i].group == "hd" && r == choices[i].base) {
                bool installed_here = false, asked_too = false;
                for (size_t k = 0; k < choices.size(); ++k)
                    if (choices[k].name == r) {
                        installed_here = installed_here || choices[k].state != Choice::New;
                        asked_too = asked_too || std::find(asked.begin(), asked.end(), k) != asked.end();
                    }
                if (installed_here && !asked_too) continue;
            }
            size_t ri = SIZE_MAX;
            for (size_t k = 0; k < choices.size(); ++k) if (usable(choices[k]) && choices[k].name == r) ri = k;
            if (ri == SIZE_MAX) {
                // (an hd pack whose base is installed here already needs nothing more: the install checks its record)
                if (choices[i].group == "hd" && r == choices[i].base) continue;
                s.error = choices[i].name + " needs " + r + ", which is neither in the list nor beside the setup"; s.code = kExitPackRefused; return false;
            }
            if (std::find(asked.begin(), asked.end(), ri) == asked.end()) s.lines.push_back(r + ": chosen, as " + choices[i].name + " needs it");
            if (!add(ri, chain)) return false;
        }
        chain.pop_back();
        order.push_back(i);
        return true;
    };
    for (size_t i : asked) {
        std::vector<size_t> chain;
        if (!add(i, chain)) return s;
    }
    std::set<std::string> installing;
    for (size_t i : order) {
        const Choice& c = choices[i];
        // (an hd pack whose base is installed again in this run is installed again with it: the base's new files are
        // standard until their tops are put back)
        bool base_again = c.group == "hd" && installing.count(c.base);
        if (c.state == Choice::Installed && !base_again) { s.lines.push_back(c.name + (c.newer_here ? ": the one installed is newer than the list's: kept" : ": up to date (its record has the list's sha256): not fetched again")); continue; }
        s.order.push_back(i);
        installing.insert(c.name);
    }
    return s;
}

// ---- Downloading one pack ----------------------------------------------------------------------------------------

namespace {

struct Fetched {
    bool ok = false, cancelled = false;
    int code = kExitOk;
    std::string error;
    std::vector<std::wstring> paths;  // the parts in order
    std::vector<bool> in_work;        // downloaded into the work folder (removable once installed)
};

// One part into <partial>: resumed, retried; `part` and `whole` take every byte (what is on disk first). Returns an
// empty string when the partial holds the part's size, else the error; `cancelled` on a Cancel.
std::string FetchBytes(Http& http, const std::wstring& src, const std::wstring& partial, const ListPart& q, Sha256& part, Sha256& whole,
                       const Sha256& whole_start, Progress& prog, uint64_t cancel_after, bool& cancelled) {
    // A .partial that is a link or a second name of another file is never written through: its name goes first.
    if (!DropForeignName(partial)) return "cannot remove " + Narrow(partial) + ", which is not a file of the setup's (a link or a folder)";
    HANDLE f = CreateFileW(partial.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return "cannot write " + Narrow(partial) + " (error " + std::to_string(GetLastError()) + ")";
    {
        // (and the file opened is checked itself: one made in the moment between is refused too)
        BY_HANDLE_FILE_INFORMATION bi{};
        if (!GetFileInformationByHandle(f, &bi) || (bi.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) || bi.nNumberOfLinks > 1) {
            CloseHandle(f);
            return Narrow(partial) + " is a link or a second name of another file: not written";
        }
    }
    auto truncate = [&] {
        LARGE_INTEGER z{};
        SetFilePointerEx(f, z, nullptr, FILE_BEGIN);
        SetEndOfFile(f);
        part = Sha256();
        whole = whole_start;
    };
    LARGE_INTEGER sz{};
    GetFileSizeEx(f, &sz);
    uint64_t have = (uint64_t)sz.QuadPart;
    part = Sha256();
    whole = whole_start;
    if (have > q.bytes) { truncate(); have = 0; }
    if (have > 0) {
        // What an earlier run left: hashed first, then the rest is asked for.
        prog.dl_state = 2;
        if (!HashFile(partial, have, &part, &whole, prog.cancel)) { CloseHandle(f); cancelled = prog.cancel; return cancelled ? "" : "cannot read " + Narrow(partial); }
        Log("part %s: %llu of %llu bytes already here: resumed", q.name.c_str(), (unsigned long long)have, (unsigned long long)q.bytes);
    }
    LARGE_INTEGER end{};
    SetFilePointerEx(f, end, nullptr, FILE_END);
    prog.dl_state = 1;
    double wait = RetryWait();
    int tries = 0, restarts = 0;
    std::string fatal;
    bool write_failed = false;
    // `full`: the part's size is here. The body is not read further (a server that sends more, or never stops, cannot
    // hold the run), and that end is not a Cancel.
    bool full = false, extra = false;
    auto put = [&](const uint8_t* d, size_t n_in) {
        size_t n = (size_t)std::min<uint64_t>(n_in, q.bytes - have);
        DWORD w = 0;
        if (n && (!WriteFile(f, d, (DWORD)n, &w, nullptr) || w != n)) { write_failed = true; return false; }
        part.Update(d, n);
        whole.Update(d, n);
        have += n;
        uint64_t now = prog.dl_done.fetch_add(n) + n;
        prog.dl_pack_done += n;
        if (cancel_after && now >= cancel_after) prog.cancel = true;
        if (have >= q.bytes) {
            full = true;
            extra = extra || n_in > n;
            return false;
        }
        return !prog.cancel.load();
    };
    uint64_t most = have;  // (the longest the part has been)
    while (have < q.bytes) {
        if (prog.cancel) { cancelled = true; break; }
        bool restart = false, broken = false;
        if (!IsUrl(src)) {
            // A list read from disk: its parts are files beside it.
            HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (in == INVALID_HANDLE_VALUE) { fatal = "cannot read " + Narrow(src); break; }
            LARGE_INTEGER at{};
            at.QuadPart = (LONGLONG)have;
            SetFilePointerEx(in, at, nullptr, FILE_BEGIN);
            std::vector<uint8_t> buf(4u << 20);
            while (have < q.bytes) {
                DWORD got = 0;
                if (!ReadFile(in, buf.data(), (DWORD)std::min<uint64_t>(buf.size(), q.bytes - have), &got, nullptr) || got == 0) break;
                if (!put(buf.data(), got)) break;
            }
            CloseHandle(in);
            if (full) break;
            if (prog.cancel) { cancelled = true; break; }
            if (write_failed) { fatal = "cannot write " + Narrow(partial); break; }
            if (have < q.bytes) fatal = Narrow(src) + " holds fewer bytes than the list says";
            break;
        }
        HttpResult r = http.Get(src, have, [&](const HttpResult& h) {
            if (h.status == 416) {
                // Past the server's end. (Only asked with fewer bytes than the part here: a whole part is never asked
                // again, so a 416 always means the server's file is not the list's size, or the partial is wrong.)
                restart = true;
                return false;
            }
            if (h.status >= 500 || h.status == 429) { broken = true; return false; }
            if (h.status == 200) {
                if (have > 0) {
                    Log("part %s: the server sent the whole part (no Range): from zero", q.name.c_str());
                    truncate();
                    have = 0;
                }
                return true;
            }
            if (h.status == 206) {
                unsigned long long a = 0, b = 0;
                if (sscanf(h.content_range.c_str(), "bytes %llu-%llu", &a, &b) != 2 || a != have) {
                    fatal = q.name + ": the server sent the range \"" + Printable(h.content_range, 80) + "\", asked bytes=" + std::to_string(have) + "-";
                    return false;
                }
                return true;
            }
            fatal = q.name + ": the server answered " + std::to_string(h.status);
            return false;
        }, put);
        if (r.refused) { fatal = q.name + ": " + r.error; break; }
        if (full) {
            if (extra) Log("part %s: the server sent more than the part's %llu bytes: the rest was not read", q.name.c_str(), (unsigned long long)q.bytes);
            break;
        }
        if (r.cancelled || prog.cancel) { cancelled = true; break; }
        if (write_failed) { fatal = "cannot write " + Narrow(partial) + " (the drive full?)"; break; }
        if (!fatal.empty()) break;
        if (restart) {
            if (++restarts > 2) { fatal = q.name + ": the server's size is not the list's"; break; }
            Log("part %s: the server answered 416 to bytes=%llu-: from zero", q.name.c_str(), (unsigned long long)have);
            truncate();
            have = most = 0;  // (at most twice)
            continue;
        }
        if (have >= q.bytes) break;
        // The part a megabyte or more longer than it ever was: a working line, the count of attempts starts again. (A
        // server without Range begins at zero each time: longer than at the last break alone would never end.)
        if (have >= most + (1u << 20)) {
            most = have;
            tries = 0;
            wait = RetryWait();
        }
        // No answer, a 5xx, or the line broke in the body: again, from where the partial ends, after a growing wait.
        if (++tries > kRetries) {
            fatal = q.name + ": " + (r.error.empty() ? "the server answered " + std::to_string(r.status) : r.error) + "; gave up after " +
                    std::to_string(tries) + " attempts";
            break;
        }
        Log("part %s: %s at %llu of %llu bytes; again in %.1f s (attempt %d of %d), resuming", q.name.c_str(),
            !r.error.empty() ? r.error.c_str()
            : (r.status == 200 || r.status == 206) ? ("the body (answer " + std::to_string(r.status) + ") ended early").c_str()
                                                   : ("answer " + std::to_string(r.status)).c_str(),
            (unsigned long long)have,
            (unsigned long long)q.bytes, wait, tries + 1, kRetries + 1);
        if (!WaitOrCancel(wait, prog.cancel)) { cancelled = true; break; }
        wait *= 2;
        (void)broken;
    }
    CloseHandle(f);
    return fatal;
}

Fetched FetchPack(Http& http, const Choice& c, const std::wstring& work, Progress& prog, uint64_t cancel_after) {
    Fetched out;
    Sha256 whole;
    for (size_t k = 0; k < c.lp.parts.size(); ++k) {
        const ListPart& q = c.lp.parts[k];
        const std::wstring final = Join(work, Widen(q.name)), partial = final + L".partial";
        // A copy already on disk (beside the setup, or finished by an earlier run): used if its sha256 is right.
        bool found = false;
        // (a part of the download folder that is a link or a second name of another file is not the setup's)
        if (!DropForeignName(final)) { out.code = kExitPartFailed; out.error = "cannot remove " + Narrow(final) + ", which is not a file of the setup's"; return out; }
        for (const std::wstring& cand : {k < c.beside_parts.size() ? c.beside_parts[k] : std::wstring(), final}) {
            if (cand.empty() || FileSize(cand) != q.bytes) continue;
            prog.dl_state = 2;
            Sha256 h, w = whole;
            if (!HashFile(cand, q.bytes, &h, &w, prog.cancel)) { if (prog.cancel) { out.cancelled = true; out.code = kExitCancelled; return out; } continue; }
            if (h.Hex() == q.sha256) {
                whole = w;
                out.paths.push_back(cand);
                out.in_work.push_back(cand == final);
                Log("part %s: already on disk and right (%s)", q.name.c_str(), Narrow(cand).c_str());
                found = true;
                break;
            }
            Log("part %s: the copy at %s is wrong%s", q.name.c_str(), Narrow(cand).c_str(), cand == final ? ": fetched again" : ": not used");
            if (cand == final) DeleteFileW(final.c_str());
        }
        if (found) continue;
        if (c.local_only) {
            out.code = kExitPartFailed;
            const bool there = k < c.beside_parts.size() && FileSize(c.beside_parts[k]) == q.bytes;
            out.error = "the file " + q.name + (there ? " beside the setup is damaged or was changed (its sha256 is not the list's): please fetch it again" : " is not beside the setup any more");
            return out;
        }
        std::wstring src = PartSource(c.list_source, q.url);
        if (src.empty()) { out.code = kExitPartFailed; out.error = q.name + ": its address is neither http(s) nor a file beside the list"; return out; }
        const Sha256 whole_start = whole;
        int wrong = 0;
        for (;;) {
            Sha256 part;
            bool cancelled = false;
            std::string e = FetchBytes(http, src, partial, q, part, whole, whole_start, prog, cancel_after, cancelled);
            if (cancelled) { out.cancelled = true; out.code = kExitCancelled; return out; }
            if (!e.empty()) { out.code = kExitPartFailed; out.error = e; return out; }
            if (part.Hex() == q.sha256 && FileSize(partial) == q.bytes) {
                if (!MoveFileExW(partial.c_str(), final.c_str(), MOVEFILE_REPLACE_EXISTING)) { out.code = kExitPartFailed; out.error = "cannot rename " + Narrow(partial); return out; }
                out.paths.push_back(final);
                out.in_work.push_back(true);
                Log("part %s: downloaded and right", q.name.c_str());
                break;
            }
            if (++wrong >= 2) {
                DeleteFileW(partial.c_str());
                out.code = kExitPartFailed;
                out.error = "the part " + q.name + " was wrong twice (its sha256 is not the list's): not installed; its download removed";
                return out;
            }
            Log("part %s: its sha256 is not the list's: fetched again from zero (once)", q.name.c_str());
            DeleteFileW(partial.c_str());
            whole = whole_start;
        }
    }
    if (whole.Hex() != c.lp.sha256) {
        out.code = kExitPartFailed;
        out.error = c.name + ": every part is right but the whole is not the list's sha256 (the list is wrong)";
        return out;
    }
    out.ok = true;
    return out;
}

// ---- The program from the release's setup ------------------------------------------------------------------------

// What a span belongs to: its word for the log, where the source's first byte lies in the file filled (a pack's part),
// and whether the line, not the answer, was what failed.
struct SpanOf {
    std::string what = "program";
    uint64_t base = 0;
    uint64_t skips = 0;  // (a part) the bytes still asked of it after this span: not asked any more once it came whole
    bool line = false;
};

// [from, to) of `src` (an address or a file) into the same place of `f`, tried again as a pack's part is. A server that
// sends the whole file instead of the piece: all of it is taken (`whole`). Empty when it is there; else the error; ""
// with prog.cancel set on a Cancel.
std::string FetchSpan(Http& http, const std::wstring& src, HANDLE f, uint64_t from, uint64_t to, uint64_t total, Progress& prog,
                      uint64_t cancel_after, bool& whole, SpanOf* of = nullptr) {
    SpanOf program;
    SpanOf& so = of ? *of : program;
    uint64_t at = from, end = to;
    std::string fatal;
    bool write_failed = false, full = false;
    auto put = [&](const uint8_t* d, size_t got) {
        const DWORD n = (DWORD)std::min<uint64_t>(got, end - at);
        OVERLAPPED ov{};
        ov.Offset = (DWORD)(so.base + at);
        ov.OffsetHigh = (DWORD)((so.base + at) >> 32);
        DWORD w = 0;
        if (n && (!WriteFile(f, d, n, &w, &ov) || w != n)) { write_failed = so.line = true; return false; }
        at += n;
        const uint64_t now = prog.dl_done.fetch_add(n) + n;
        prog.dl_pack_done += n;
        if (cancel_after && now >= cancel_after) prog.cancel = true;
        if (at >= end) { full = true; return false; }
        return !prog.cancel.load();
    };
    double wait = RetryWait();
    for (int tries = 0, restarts = 0; at < end;) {
        if (prog.cancel) return {};
        const uint64_t before = at;
        if (!IsUrl(src)) {
            HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (in == INVALID_HANDLE_VALUE) return "cannot read " + Narrow(src);
            std::vector<uint8_t> buf(1u << 20);
            while (at < end) {
                OVERLAPPED ov{};
                ov.Offset = (DWORD)at;
                ov.OffsetHigh = (DWORD)(at >> 32);
                DWORD got = 0;
                if (!ReadFile(in, buf.data(), (DWORD)std::min<uint64_t>(buf.size(), end - at), &got, &ov) || got == 0 || !put(buf.data(), got)) break;
            }
            CloseHandle(in);
            if (full || prog.cancel) return {};
            return write_failed ? "the download cannot be written (the drive full?)" : Narrow(src) + " holds fewer bytes than the list says";
        }
        HttpResult r = http.Get(src, at, [&](const HttpResult& h) {
            if (h.status >= 500 || h.status == 429) return false;
            if (h.status == 200) {
                if (at == 0 && end == total) return true;
                Log("%s: the server sent the whole file, not a piece of it: all of it is taken", so.what.c_str());
                if (++restarts > 3) { fatal = "the server sends the file only whole, and the line breaks each time"; so.line = true; return false; }
                if (!of) prog.dl_total = prog.dl_done + total;
                else prog.dl_total += total - std::min(total, end - at + (whole ? 0 : so.skips));
                whole = true;
                at = 0, end = total;
                return true;
            }
            if (h.status == 206) {
                unsigned long long a = 0, b = 0;
                if (sscanf(h.content_range.c_str(), "bytes %llu-%llu", &a, &b) == 2 && a == at) return true;
                fatal = "the server sent the range \"" + Printable(h.content_range, 80) + "\", asked for " + std::to_string(at) + "-";
                return false;
            }
            fatal = "the server answered " + std::to_string(h.status);
            return false;
        }, put, end - 1);
        if (r.refused) return r.error;
        if (full) return {};
        if (r.cancelled && prog.cancel) return {};
        if (write_failed) return "the download cannot be written (the drive full?)";
        if (!fatal.empty()) return fatal;
        if (at >= before + (1u << 20)) tries = 0, wait = RetryWait();
        const std::string why = !r.error.empty() ? r.error : r.status == 200 || r.status == 206 ? "the answer ended early" : "the server answered " + std::to_string(r.status);
        if (++tries > kRetries) { so.line = true; return why + "; gave up after " + std::to_string(tries) + " attempts"; }
        Log("%s: %s at %llu; again in %.1f s (attempt %d of %d)", so.what.c_str(), why.c_str(), (unsigned long long)at, wait, tries + 1, kRetries + 1);
        if (!WaitOrCancel(wait, prog.cancel)) return {};
        wait *= 2;
    }
    return {};
}

// A file of <install>\packs\download as large as the one it is made from, filled where it is needed.
struct PieceFile {
    std::wstring file;
    uint64_t bytes;             // its size once whole
    Http& http;
    Progress& prog;
    uint64_t cancel_after;
    std::string error;
    HANDLE f = INVALID_HANDLE_VALUE;
    bool fresh = false;         // it was not there before this run

    PieceFile(const std::wstring& at, uint64_t size, Http& h, Progress& p, uint64_t ca) : file(at), bytes(size), http(h), prog(p), cancel_after(ca) {}
    PieceFile(const PieceFile&) = delete;
    PieceFile& operator=(const PieceFile&) = delete;
    ~PieceFile() { Close(); }
    void Close() {
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        f = INVALID_HANDLE_VALUE;
    }
    bool Fail(const std::string& e) { Close(); if (!prog.cancel) error = e; return false; }

    // The file of that size, sparse where the drive can (a piece not fetched takes no room).
    bool Open() {
        if (!DropForeignName(file)) return Fail("cannot remove " + Narrow(file) + ", which is not a file of the setup's");
        f = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (f == INVALID_HANDLE_VALUE) return Fail("cannot write " + Narrow(file) + " (error " + std::to_string(GetLastError()) + ")");
        fresh = fresh || GetLastError() != ERROR_ALREADY_EXISTS;
        BY_HANDLE_FILE_INFORMATION bi{};
        if (!GetFileInformationByHandle(f, &bi) || (bi.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) || bi.nNumberOfLinks > 1)
            return Fail(Narrow(file) + " is a link or a second name of another file: not written");
        if (((uint64_t)bi.nFileSizeHigh << 32 | bi.nFileSizeLow) != bytes) return Size();
        return true;
    }
    bool Size() {
        LARGE_INTEGER at{};
        DWORD n = 0;
        bool ok = SetFilePointerEx(f, at, nullptr, FILE_BEGIN) && SetEndOfFile(f);
        DeviceIoControl(f, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr);
        at.QuadPart = (LONGLONG)bytes;
        ok = ok && SetFilePointerEx(f, at, nullptr, FILE_BEGIN) && SetEndOfFile(f);
        return ok || Fail("cannot write " + Narrow(file) + " (error " + std::to_string(GetLastError()) + ")");
    }
    std::string Hash(uint64_t from, uint64_t to) { return HashSpan(f, from, to); }
};

// The setup of the list's core, filled as far as this install needs it.
struct CoreFetch : PieceFile {
    const CoreEntry& core;
    std::wstring src;           // where it is (file: <install>\packs\download\program-update.bin)
    Payload pay;                // the new version, read out of `file`
    std::vector<size_t> need;   // pay.files not in the install folder as they are to be
    uint64_t to_fetch = 0;

    CoreFetch(const CoreEntry& c, const std::wstring& list, const std::wstring& work, Http& h, Progress& p, uint64_t ca)
        : PieceFile(Join(work, kCoreFile), c.bytes, h, p, ca), core(c), src(PartSource(list, c.url)) {}

    // The setup's beginning and end, each checked; then what the payload holds and what of it this install lacks.
    bool Begin(const std::wstring& target) {
        if (src.empty()) return Fail("its address is neither http(s) nor a file beside the list");
        if (!Open()) return false;
        prog.dl_state = 1;
        prog.dl_total = core.head_bytes + (core.bytes - core.tail_at);
        const struct { uint64_t from, to; const std::string& sha; } ends[] = {{0, core.head_bytes, core.head_sha256}, {core.tail_at, core.bytes, core.tail_sha256}};
        for (auto& e : ends)
            for (int wrong = 0; Hash(e.from, e.to) != e.sha; ++wrong) {
                if (prog.cancel) return Fail("");
                if (wrong == 2) return Fail("what the server sent of the setup is not what the list names (sha256), twice");
                bool whole = false;
                if (std::string w = FetchSpan(http, src, f, e.from, e.to, core.bytes, prog, cancel_after, whole); !w.empty()) return Fail(w);
            }
        Close();
        const bool read = ReadPayload(file, pay);
        // (the setup's own program is copied from what lies before the payload: all of it has to be checked)
        if (pay.present && pay.offset > core.head_bytes) return Fail("the list checks too little of the release's setup");
        if (!read || !pay.present) return Fail("the release's setup holds no program: " + pay.problem);
        if (pay.commit != core.commit) return Fail("the release's setup holds another version than the list says");
        need.clear();
        pay.to_write = 0;
        ZipReader z;
        std::string err;
        if (!z.Open(file, pay.offset, pay.exe_size - 16, err)) return Fail("the release's setup " + err);
        std::map<std::string, const ZipEntry*> by;
        for (auto& e : z.Entries()) by[FoldKey(e.name)] = &e;
        for (size_t i = 0; i < pay.files.size(); ++i) {
            const ManifestFile& m = pay.files[i];
            if (prog.cancel) return Fail("");
            if (SameFile(Join(target, Widen(m.path)), m.bytes, m.sha256)) continue;
            pay.to_write += m.bytes;
            if (Good(z, *by.at(FoldKey(m.path)), m)) continue;  // (fetched by an earlier run)
            need.push_back(i);
        }
        to_fetch = 0;
        for (auto& s : Spans(z)) to_fetch += s.second - s.first;
        prog.dl_total = prog.dl_done + to_fetch;
        Log("program: the version of %s (%s): %zu file(s) to fetch, %s of the setup's %s", pay.date.c_str(), pay.commit.c_str(), need.size(),
            HumanBytes(to_fetch).c_str(), HumanBytes(core.bytes).c_str());
        return true;
    }
    static bool Good(ZipReader& z, const ZipEntry& e, const ManifestFile& m) {
        Sha256 h;
        std::string err;
        return z.Extract(e, [&](const uint8_t* d, size_t n) { h.Update(d, n); return true; }, err) && h.Hex() == m.sha256;
    }
    // Where the needed entries lie in the setup (each up to the next one's start), those close together as one piece.
    std::vector<std::pair<uint64_t, uint64_t>> Spans(const ZipReader& z) const {
        std::vector<uint64_t> starts;
        for (auto& e : z.Entries()) starts.push_back(e.local);
        std::sort(starts.begin(), starts.end());
        std::set<std::string> want;
        for (size_t i : need) want.insert(FoldKey(pay.files[i].path));
        std::vector<std::pair<uint64_t, uint64_t>> out;
        for (auto& e : z.Entries()) {
            if (!want.count(FoldKey(e.name))) continue;
            auto next = std::upper_bound(starts.begin(), starts.end(), e.local);
            out.push_back({pay.offset + e.local, next == starts.end() ? core.tail_at : pay.offset + *next});
        }
        std::sort(out.begin(), out.end());
        std::vector<std::pair<uint64_t, uint64_t>> joined;
        for (auto& s : out)
            if (!joined.empty() && s.first <= joined.back().second + (64u << 10)) joined.back().second = std::max(joined.back().second, s.second);
            else joined.push_back(s);
        return joined;
    }
    // The needed entries fetched and each checked against the manifest (a wrong one fetched again, once).
    bool Rest() {
        for (int round = 0;; ++round) {
            ZipReader z;
            std::string err;
            if (!z.Open(file, pay.offset, pay.exe_size - 16, err)) return Fail("the release's setup " + err);
            if (round) {
                std::vector<size_t> bad;
                for (size_t i : need) {
                    if (prog.cancel) return Fail("");
                    for (auto& e : z.Entries())
                        if (FoldKey(e.name) == FoldKey(pay.files[i].path) && !Good(z, e, pay.files[i])) bad.push_back(i);
                }
                need = bad;
            }
            if (need.empty()) break;
            if (round == 2) return Fail(pay.files[need[0]].path + " was wrong twice (its sha256 is not the manifest's)");
            if (round) Log("program: %zu file(s) came wrong: fetched again", need.size());
            const auto spans = Spans(z);
            z.Close();
            if (!Open()) return false;
            bool whole = false;
            for (auto& s : spans) {
                if (std::string w = FetchSpan(http, src, f, s.first, s.second, core.bytes, prog, cancel_after, whole); !w.empty()) return Fail(w);
                if (prog.cancel) return Fail("");
                if (whole) break;
            }
            Close();
        }
        // Held from here to the install's end without write sharing, its beginning checked once more: the setup's own
        // program (uninstall.exe, the launcher) is copied out of it. Every file of the payload is checked as it is read.
        f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE || Hash(0, core.head_bytes) != core.head_sha256) return Fail("the download changed after it was checked");
        return true;
    }
};

// ---- A pack in pieces ----------------------------------------------------------------------------------------------

// A listed pack of which this install holds a version already: its contents, what of them is missing here, and those
// entries alone in a file of the pack's size. The install reads that file as it reads a whole pack; each file's sha256
// is the one pack-files.json gives it, and that list is checked by the sha256 packs.json gives for the pack's end.
struct PackFetch : PieceFile {
    const Choice& c;
    PackInfo info;              // its pack.json; `have` the files found right (a pack of the full textures: its base's)
    std::vector<PackFile> files;
    std::vector<size_t> need;   // of `files`: the ones with an entry to fetch
    uint64_t to_fetch = 0, writes = 0;  // the bytes to fetch, and the bytes of the files to be written
    bool line = false;          // the line (or the drive) failed, not what came: a whole pack would fail as well

    PackFetch(const Choice& ch, const std::wstring& work, Http& h, Progress& p, uint64_t ca)
        : PieceFile(Join(work, Widen(ch.lp.parts.front().name) + L".pieces"), ch.lp.bytes, h, p, ca), c(ch) {}

    // [a, b) of the pack, each part of it from the part it lies in. A part that came whole is not asked again.
    std::string Fetch(const std::vector<std::pair<uint64_t, uint64_t>>& spans) {
        uint64_t start = 0;
        for (auto& q : c.lp.parts) {
            const uint64_t end = start + q.bytes;
            std::vector<std::pair<uint64_t, uint64_t>> in;
            uint64_t left = 0;
            for (auto& s : spans)
                if (s.first < end && s.second > start) {
                    in.push_back({std::max(s.first, start) - start, std::min(s.second, end) - start});
                    left += in.back().second - in.back().first;
                }
            const std::wstring src = in.empty() ? std::wstring() : PartSource(c.list_source, q.url);
            if (!in.empty() && src.empty()) return q.name + ": its address is neither http(s) nor a file beside the list";
            SpanOf so;
            so.what = "part " + q.name;
            so.base = start;
            bool whole = false;
            for (auto& s : in) {
                left -= s.second - s.first;
                so.skips = left;
                std::string w = FetchSpan(http, src, f, s.first, s.second, q.bytes, prog, cancel_after, whole, &so);
                line = line || so.line;
                if (!w.empty()) return q.name + ": " + w;
                if (prog.cancel) return {};
                if (whole) break;
            }
            start = end;
        }
        return {};
    }
    // The pack's first and last entry, checked; then its contents. `base`: (a pack of the full textures) its base's
    // pieces, looked at before it. `full`: this pack's full textures come with it in this run.
    bool Begin(const std::wstring& target, const PackFetch* base, bool full) {
        if (!Open()) return false;
        BY_HANDLE_FILE_INFORMATION bi{};
        if (!GetFileInformationByHandle(f, &bi) || !(bi.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE)) return Fail("the drive keeps no file with gaps");
        prog.dl_state = 1;
        const struct { uint64_t from, to; const std::string& sha; } ends[] = {{0, c.lp.head_bytes, c.lp.head_sha256}, {c.lp.tail_at, bytes, c.lp.tail_sha256}};
        for (auto& e : ends)
            for (int wrong = 0; Hash(e.from, e.to) != e.sha; ++wrong) {
                if (prog.cancel) return Fail("");
                if (wrong == 2) return Fail("its first or last piece is not what the list names (sha256), twice");
                prog.dl_total += e.to - e.from;
                if (std::string w = Fetch({{e.from, e.to}}); !w.empty()) return Fail(w);
            }
        Close();
        ZipReader z;
        std::string err;
        if (!z.Open(file, 0, 0, err)) return Fail("it " + err);
        const ZipEntry *pj = z.Find("pack.json"), *pf = z.Find("pack-files.json");
        if (!pj || !pf || pj->local != 0 || pf->local < c.lp.tail_at) return Fail("the list checks too little of it");
        for (auto& e : z.Entries()) if (&e != pj && e.local < c.lp.head_bytes) return Fail("the list checks too little of it");
        info = PackInfo{};
        if (!ReadPackFiles(z, info, files)) return Fail(info.problem);
        if (info.name != c.lp.name || info.kind != c.lp.kind || info.group != c.lp.group || (base && info.base != base->info.name)) return Fail("it names itself another pack than the list does");
        // What of it is here as it is to be: looked at itself, not in the record. (Of a file that is not, the entry it is
        // written from; a copy is written from another file's.)
        if (!base && !Look(target, full)) return Fail(error);
        const std::map<std::string, FileStamp>& have = base ? base->info.have : info.have;
        std::map<std::string, size_t> at;
        for (size_t i = 0; i < files.size(); ++i) if (files[i].entry != SIZE_MAX) at[files[i].rel] = i;
        std::set<size_t> want;
        writes = 0;
        for (size_t i = 0; i < files.size(); ++i) {
            const PackFile& m = files[i];
            if (have.count(FoldKey(base ? m.top_of : m.rel))) continue;
            writes += base ? m.full_bytes : m.bytes;
            want.insert(m.entry != SIZE_MAX ? i : at.at(m.copy_of));
        }
        prog.look_total = 0;
        prog.dl_state = 2;
        std::vector<uint8_t> buf;
        need.clear();
        for (size_t i : want) {
            if (prog.cancel) return Fail("");
            if (!EntryIsRight(z, files[i], buf)) need.push_back(i);  // (right: fetched by an earlier run)
        }
        to_fetch = 0;
        for (auto& s : Spans(z)) to_fetch += s.second - s.first;
        Log("pack %s: in pieces: %zu of %zu files are to be written, %zu entries to fetch, %s of %s", c.name.c_str(),
            (size_t)std::count_if(files.begin(), files.end(), [&](const PackFile& m) { return !have.count(FoldKey(base ? m.top_of : m.rel)); }),
            files.size(), need.size(), HumanBytes(to_fetch).c_str(), HumanBytes(bytes).c_str());
        return true;
    }
    // Every file of the pack looked at in the install folder, several at a time; false on a Cancel.
    bool Look(const std::wstring& target, bool full) {
        struct Want { std::wstring path; uint64_t bytes; const std::string* sha; FileStamp stamp; bool right = false; };
        std::vector<Want> ws;
        uint64_t total = 0;
        for (auto& m : files) {
            const bool whole = full && m.reduced;
            ws.push_back({Join(target, Widen(m.rel)), whole ? m.full_bytes : m.bytes, whole ? &m.full_sha256 : &m.sha256, {}});
            total += ws.back().bytes;
        }
        prog.look_done = 0;
        prog.look_total = total;
        prog.dl_state = 2;
        std::atomic<size_t> next{0};
        std::atomic<bool> broke{false};
        auto work = [&]() noexcept { try {
            for (size_t i; (i = next++) < ws.size() && !prog.cancel;) {
                Want& w = ws[i];
                FileStamp after;
                // (its time before and after the reading: a file written meanwhile is not one found right)
                w.right = StampOf(w.path, w.stamp) && w.stamp.bytes == w.bytes && SameFile(w.path, w.bytes, *w.sha) && StampOf(w.path, after) && after == w.stamp;
                prog.look_done += w.bytes;
            }
        } catch (...) { broke = true; } };
        std::vector<std::thread> ts;
        try {
            for (unsigned k = std::min(4u, std::max(1u, std::thread::hardware_concurrency() / 2)); k > 1; --k) ts.emplace_back(work);
        } catch (...) {}  // (no more threads to be had: those there are do it)
        work();
        for (auto& t : ts) t.join();
        prog.look_total = 0;
        if (broke) { error = "the files here could not be looked at"; return false; }
        for (size_t i = 0; i < ws.size(); ++i) if (ws[i].right) info.have[FoldKey(files[i].rel)] = ws[i].stamp;
        return !prog.cancel;
    }
    // Where the needed entries lie (each up to the next one's start), those close together as one piece.
    std::vector<std::pair<uint64_t, uint64_t>> Spans(const ZipReader& z) const {
        std::vector<uint64_t> starts;
        for (auto& e : z.Entries()) starts.push_back(e.local);
        std::sort(starts.begin(), starts.end());
        std::vector<std::pair<uint64_t, uint64_t>> out, joined;
        for (size_t i : need) {
            const uint64_t from = z.Entries()[files[i].entry].local;
            auto next = std::upper_bound(starts.begin(), starts.end(), from);
            out.push_back({from, next == starts.end() ? bytes : *next});
        }
        std::sort(out.begin(), out.end());
        for (auto& s : out)
            if (!joined.empty() && s.first <= joined.back().second + (256u << 10)) joined.back().second = std::max(joined.back().second, s.second);
            else joined.push_back(s);
        return joined;
    }
    // The needed entries fetched, each checked against the pack's list (wrong ones once again).
    bool Rest() {
        for (int round = 0;; ++round) {
            ZipReader z;
            std::string err;
            if (!z.Open(file, 0, 0, err)) return Fail("it " + err);
            if (round) {
                prog.dl_state = 2;
                std::vector<size_t> bad;
                std::vector<uint8_t> buf;
                for (size_t i : need) {
                    if (prog.cancel) return Fail("");
                    if (!EntryIsRight(z, files[i], buf)) bad.push_back(i);
                }
                need = bad;
            }
            if (need.empty()) return true;
            if (round == 2) return Fail(files[need[0]].rel + " was wrong twice (its sha256 is not the one pack-files.json lists)");
            const auto spans = Spans(z);
            z.Close();
            if (round) {
                Log("pack %s: %zu file(s) came wrong: fetched again", c.name.c_str(), need.size());
                for (auto& s : spans) prog.dl_total += s.second - s.first;
            }
            if (!Open()) return false;
            prog.dl_state = 1;
            if (std::string w = Fetch(spans); !w.empty()) return Fail(w);
            if (prog.cancel) return Fail("");
            Close();
        }
    }
};

}  // namespace

// ---- The run -----------------------------------------------------------------------------------------------------

InstallResult RunWithDownloads(const Payload& given, InstallOptions opt, const std::vector<Choice>& choices, const std::vector<size_t>& order,
                               bool keep_parts, Progress& prog, const PackList* core_of) {
    InstallResult res;
    const double t0 = Now();
    auto fail = [&](int code, const std::string& msg) {
        res.code = code;
        res.error = msg;
        res.seconds = Now() - t0;
        res.cancelled = code == kExitCancelled;
        Log("install FAILED (exit %d): %s", code, msg.c_str());
        prog.phase = 5;
        return res;
    };
    const std::wstring target = FullPath(opt.target);
    const std::wstring work = Join(target, L"packs\\download");
    // Nothing is downloaded for an install that would be refused anyway.
    FafCheck faf = CheckFiles(opt.Ask());
    if (!faf.AllOk()) return fail(kExitChecksFailed, faf.problem);
    if (std::string why = CheckTarget(target, faf); !why.empty()) return fail(kExitTargetRefused, why);
    // The folder's lock, from here to the end of the run (the install inside it takes none of its own); what an
    // interrupted earlier run left is put right before anything else (the space check included).
    FolderLock lock;
    if (!lock.Take(target)) return fail(lock.Code(), lock.Why());
    opt.lock = &lock;
    {
        std::string note;
        int code = PrepareFolder(target, faf, note);
        if (code != kExitOk) return fail(code, note);
        res.recovery = note;
    }

    // (packs\download, made when something is to be downloaded; empty: it is there, and this run holds the folder)
    auto work_folder = [&]() -> std::string {
        std::function<bool(const std::wstring&)> ensure = [&](const std::wstring& d) -> bool {
            if (IsDir(d)) return true;
            std::wstring p = Parent(d);
            if (p.empty() || p == d || !ensure(p)) return false;
            return CreateDirectoryW(d.c_str(), nullptr) || IsDir(d);
        };
        // packs and packs\download must be real folders of the install folder: a link or junction on the way would put
        // the downloads (and their removal) somewhere else. Checked before anything is made, and after.
        if (!ReallyInside(work, target))
            return "The folder " + Narrow(work) + " leads outside " + Narrow(target) + " (a link or junction on its way): nothing is downloaded there.";
        // (the marker tells a later run that this folder is the setup's own downloads, not something of the player's)
        if (!ensure(work) || !ReallyInside(work, target) || !WriteSmallFile(Join(work, L"FA Remastered setup work folder.marker"), "FA Remastered setup: the folder of its downloads\n"))
            return "The folder " + Narrow(work) + " cannot be made (error " + std::to_string(GetLastError()) + ").";
        return lock.TakeFile(target) ? std::string() : lock.Why();
    };
    // The setup's download folder, when nothing but its marker is in it.
    auto drop_empty_work = [&] {
        bool only_marker = true;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(Join(work, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                std::wstring n = fd.cFileName;
                if (n != L"." && n != L".." && n != L"FA Remastered setup work folder.marker") only_marker = false;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (only_marker) {
            DeleteFileW(Join(work, L"FA Remastered setup work folder.marker").c_str());
            RemoveDirectoryW(work.c_str());
        }
    };
    const std::string kept_parts = " What was fetched so far is kept in " + Narrow(work) + " and the next run goes on from there; nothing was installed or changed.";
    Http http;
    http.SetCancel(&prog.cancel);
    prog.dl_done = 0;
    // The program first: what of it this install lacks is known once the setup's beginning and end are here.
    std::unique_ptr<CoreFetch> cf;
    if (core_of) {
        if (!core_of->core.ok) return fail(kExitListUnreachable, "The list names no version of the program.");
        if (std::string w = work_folder(); !w.empty()) return fail(w == lock.Why() ? lock.Code() : kExitFailed, w);
        cf = std::make_unique<CoreFetch>(core_of->core, core_of->source, work, http, prog, opt.test_cancel_after);
        prog.dl_index = -2;
        prog.SetItem("FA Remastered");
        if (!cf->Begin(target)) {
            res.downloaded = prog.dl_done;
            res.parts_kept_in = work;
            if (prog.cancel) return fail(kExitCancelled, "The update was cancelled during a download." + kept_parts);
            return fail(kExitPartFailed, "The program's download failed: " + cf->error + "." + kept_parts);
        }
    }
    const Payload& pay = cf ? cf->pay : given;

    // The packs in order; a download for each listed one that is not on disk.
    std::vector<Choice> cs;
    for (size_t i : order) cs.push_back(choices[i]);
    RefreshChoices(cs, Parent(ExePath()), target);
    uint64_t fetch = cf ? cf->to_fetch : 0, installed = !pay.present ? 0 : cf || pay.to_write ? pay.to_write : pay.bytes;
    if (cf && opt.keep_previous) installed = SatAdd(installed, pay.to_write);  // (about: the files they replace)
    bool any_download = std::any_of(cs.begin(), cs.end(), [](const Choice& c) { return c.listed && !c.beside_matches; }), work_there = cf != nullptr;
    // The packs that are here in another version, or damaged: looked through for what is missing, which alone is fetched
    // (PackFetch). Where that cannot be, the pack comes whole as any other.
    std::vector<std::unique_ptr<PackFetch>> pieces(cs.size());
    auto kept_here = [&](const Choice& c) { return IsFile(Join(target, L"packs\\" + Widen(c.name) + L".json")); };
    auto line_failed = [&](size_t k, const std::string& why) {
        for (size_t m = k; m < cs.size(); ++m) if (cs[m].listed && !cs[m].beside_matches) res.missing.push_back(cs[m].name);
        res.downloaded = prog.dl_done;
        res.parts_kept_in = work;
        if (prog.cancel) return fail(kExitCancelled, "The install was cancelled during a download." + kept_parts);
        return fail(kExitPartFailed, "A download failed: " + why + "." + kept_parts);
    };
    for (size_t k = 0; k < cs.size(); ++k) {
        const Choice& c = cs[k];
        // (a pack that lies here whole already, from an earlier run, or nearly so is taken whole; not one whose full textures come along: theirs
        // are in pieces only when it is)
        const bool leads = std::any_of(cs.begin(), cs.end(), [&](const Choice& h) { return h.group == "hd" && h.listed && !h.beside_matches && h.whole_bytes && h.lp.base == c.name; });
        if (!InPieces(c) || (!leads && !c.whole_bytes)) continue;
        const PackFetch* base = nullptr;
        bool full = false;
        if (c.group == "hd") {
            for (size_t m = 0; m < k; ++m) if (cs[m].name == c.lp.base && pieces[m]) base = pieces[m].get();
            if (!base) continue;
        } else {
            if (!kept_here(c)) continue;
            for (auto& h : cs) full = full || (h.group == "hd" && (h.listed ? h.lp.base : h.base) == c.name);
        }
        if (!work_there)
            if (std::string w = work_folder(); !w.empty()) return fail(w == lock.Why() ? lock.Code() : kExitFailed, w);
        work_there = true;
        prog.dl_index = (int)k;
        prog.dl_pack_done = 0;
        prog.dl_pack_total = c.lp.head_bytes + (c.lp.bytes - c.lp.tail_at);
        prog.SetItem(c.lp.parts.front().name);
        auto p = std::make_unique<PackFetch>(c, work, http, prog, opt.test_cancel_after);
        const double tb = Now();
        const bool good = p->Begin(target, base, full);
        if (!good && (prog.cancel || p->line)) return line_failed(k, p->error);
        // (none of it here, or nearly all of it missing: whole. What of a base is kept is known, whichever way its hd pack comes)
        if (!good || (!leads && c.whole_bytes < p->to_fetch) || (base ? p->to_fetch > c.lp.bytes / 10 * 9 : p->info.have.empty())) {
            Log("pack %s: fetched whole: %s", c.name.c_str(), good ? "little of it is here, or most of its parts are" : p->error.c_str());
            DeleteFileW(p->file.c_str());
            continue;
        }
        Log("pack %s: looked through in %.1f s", c.name.c_str(), Now() - tb);
        pieces[k] = std::move(p);
    }
    // (the sizes come from the list: summed so that no sum wraps past 2^64 into a small number)
    for (size_t k = 0; k < cs.size(); ++k) {
        const Choice& c = cs[k];
        installed = SatAdd(installed, pieces[k] ? pieces[k]->writes : c.installed_bytes);
        if (c.listed && !c.beside_matches) fetch = SatAdd(fetch, pieces[k] ? pieces[k]->to_fetch : c.whole_bytes);
    }
    uint64_t free = opt.test_free ? opt.test_free : FreeBytes(target);
    if (free < SatAdd(SatAdd(fetch, installed), 16u << 20)) {
        // (what was fetched only to know this does not stay)
        for (auto& p : pieces) if (p && p->fresh) p->Close(), DeleteFileW(p->file.c_str());
        if (work_there && !cf) drop_empty_work();
        return fail(kExitNoSpace, "The drive has " + HumanBytes(free) + " free, and the install needs " + HumanBytes(fetch + installed) + " (" +
                                      HumanBytes(fetch) + " of parts still to download, " + HumanBytes(installed) + " installed).");
    }
    Log("run: %zu pack(s), %s to download, %s installed, %s free", cs.size(), HumanBytes(fetch).c_str(), HumanBytes(installed).c_str(), HumanBytes(free).c_str());

    std::vector<PackInfo> packs;
    // What each pack's files must be when the install reads them: checked again through the very handles the install
    // then reads (opened without write or delete sharing, so that nothing can change them in between).
    struct Hold {
        std::vector<std::wstring> paths;
        std::vector<uint64_t> sizes;
        std::vector<std::string> part_sha;  // per file (empty: not listed)
        std::string whole_sha;              // across the files (empty: not listed)
        std::vector<bool> ours;             // a part of the download folder (refused when it is a second name of a file)
        struct Span { uint64_t from, to; std::string sha; };
        std::vector<Span> spans;            // (a pack in pieces) its contents' list and directory, by which its files are checked
    };
    std::vector<Hold> holds;
    std::vector<std::wstring> ours;  // parts in the work folder: removed once installed
    prog.dl_total = prog.dl_done + fetch;
    if (any_download && !work_there)
        if (std::string w = work_folder(); !w.empty()) return fail(w == lock.Why() ? lock.Code() : kExitFailed, w);
    const double td = Now();
    if (cf) {
        prog.dl_pack_done = 0;
        prog.dl_pack_total = cf->to_fetch;
        if (!cf->Rest()) {
            res.downloaded = prog.dl_done;
            res.download_seconds = Now() - td;
            res.parts_kept_in = work;
            if (prog.cancel) return fail(kExitCancelled, "The update was cancelled during a download." + kept_parts);
            return fail(kExitPartFailed, "The program's download failed: " + cf->error + "." + kept_parts);
        }
        any_download = true;
    }
    for (size_t k = 0; k < cs.size(); ++k) {
        const Choice& c = cs[k];
        if (!c.listed || c.beside_matches) {
            PackInfo p = c.disk;
            if (c.beside_matches) {
                p.pack_sha256 = c.lp.sha256;
                p.list_name = c.lp.name;
                p.list_kind = c.lp.kind;
                Log("pack %s: the file beside the setup is the listed one: no download", c.name.c_str());
            }
            packs.push_back(p);
            res.beside.push_back(c.name);
            Hold hd;
            hd.paths = {p.path};
            hd.sizes = {c.beside_matches ? c.lp.bytes : p.file_size};
            hd.part_sha = {""};
            hd.whole_sha = c.beside_matches ? c.lp.sha256 : "";
            hd.ours = {false};
            holds.push_back(std::move(hd));
            continue;
        }
        prog.dl_index = (int)k;
        prog.dl_pack_done = 0;
        prog.dl_pack_total = pieces[k] ? pieces[k]->to_fetch : c.whole_bytes;
        prog.SetItem(c.lp.parts.front().name);
        PackInfo p;
        p.file = c.name + " (downloaded)";
        p.name = c.name;
        p.kind = c.kind;
        p.list_name = c.lp.name;
        p.list_kind = c.lp.kind;
        p.pack_sha256 = c.lp.sha256;
        p.ok = true;
        if (pieces[k]) {
            PackFetch& pf = *pieces[k];
            const double tp = Now();
            const bool good = pf.Rest();
            pf.Close();
            if (good) {
                Log("pack %s: its pieces ready in %.1f s", c.name.c_str(), Now() - tp);
                res.fetched.push_back(c.name);
                p.path = pf.file;
                p.have = pf.info.have;
                packs.push_back(p);
                Hold hd;
                hd.paths = {pf.file};
                hd.sizes = {pf.bytes};
                hd.part_sha = {""};
                hd.ours = {true};
                hd.spans = {{0, c.lp.head_bytes, c.lp.head_sha256}, {c.lp.tail_at, pf.bytes, c.lp.tail_sha256}};
                holds.push_back(std::move(hd));
                ours.push_back(pf.file);
                // (and what an earlier run left of the whole pack)
                for (auto& q : c.lp.parts)
                    for (const wchar_t* end : {L"", L".partial"})
                        if (const std::wstring left = Join(work, Widen(q.name)) + end; LookAtPath(left).exists) ours.push_back(left);
                continue;
            }
            if (prog.cancel || pf.line) return line_failed(k, pf.error);
            // (what came is not what the list says: the whole pack instead, for all of its files and not only the missing)
            Log("pack %s: fetched whole: %s", c.name.c_str(), pf.error.c_str());
            DeleteFileW(pf.file.c_str());
            p.have = pf.info.have;
            prog.dl_total = prog.dl_total + c.whole_bytes;
            prog.dl_pack_done = 0;
            prog.dl_pack_total = c.whole_bytes;
            uint64_t still = c.whole_bytes;
            for (size_t m = k + 1; m < cs.size(); ++m) if (cs[m].listed && !cs[m].beside_matches) still = SatAdd(still, pieces[m] ? pieces[m]->to_fetch : cs[m].whole_bytes);
            if (FreeBytes(target) < SatAdd(SatAdd(still, installed), 16u << 20))
                return fail(kExitNoSpace, "The drive has " + HumanBytes(FreeBytes(target)) + " free, too little for the whole of " + c.name + ": nothing was installed or changed.");
        }
        if (const std::wstring left = Join(work, Widen(c.lp.parts.front().name)) + L".pieces"; LookAtPath(left).exists) ours.push_back(left);  // (an earlier run's)
        Log("pack %s: %zu part(s), %s, %s to download", c.name.c_str(), c.lp.parts.size(), HumanBytes(c.lp.bytes).c_str(), HumanBytes(c.whole_bytes).c_str());
        const double tp = Now();
        Fetched f = FetchPack(http, c, work, prog, opt.test_cancel_after);
        if (!f.ok) {
            if (c.local_only && !f.cancelled) return fail(f.code, "The art could not be read: " + f.error + ". Nothing was installed or changed.");
            for (size_t m = k; m < cs.size(); ++m) if (cs[m].listed && !cs[m].beside_matches) res.missing.push_back(cs[m].name);
            res.downloaded = prog.dl_done;
            res.download_seconds = Now() - td;
            res.parts_kept_in = work;
            std::string kept = " The parts fetched so far are kept in " + Narrow(work) + " and the next run goes on from there; nothing was installed or changed.";
            if (f.cancelled) return fail(kExitCancelled, "The install was cancelled during a download." + kept);
            return fail(f.code, "A download failed: " + f.error + "." + kept);
        }
        double dt = Now() - tp;
        Log("pack %s: parts ready in %.1f s", c.name.c_str(), dt);
        // (every part read from beside the setup: the pack came from there, nothing was downloaded for it)
        if (std::none_of(f.in_work.begin(), f.in_work.end(), [](bool w) { return w; })) res.beside.push_back(c.name);
        else res.fetched.push_back(c.name);
        p.parts = f.paths;
        p.path = f.paths.front();
        packs.push_back(p);
        Hold hd;
        hd.paths = f.paths;
        for (auto& q : c.lp.parts) { hd.sizes.push_back(q.bytes); hd.part_sha.push_back(q.sha256); }
        hd.whole_sha = c.lp.sha256;
        hd.ours = f.in_work;
        holds.push_back(std::move(hd));
        for (size_t m = 0; m < f.paths.size(); ++m) if (f.in_work[m]) ours.push_back(f.paths[m]);
    }
    prog.dl_index = -1;
    uint64_t downloaded = prog.dl_done;
    double dl_seconds = Now() - td;
    if (any_download)
        Log("downloads: %s in %.1f s = %.1f MB/s", HumanBytes(downloaded).c_str(), dl_seconds, dl_seconds > 0 ? downloaded / 1e6 / dl_seconds : 0.0);

    // Every pack's files held open (read sharing only) and checked once more through those handles; the install reads
    // the same handles. A file swapped or changed after its first check is caught here, and none can be after it.
    TestPause("checked");
    std::vector<HANDLE> held_all;
    auto release = [&] {
        for (HANDLE h : held_all) CloseHandle(h);
        held_all.clear();
    };
    const double th = Now();
    uint64_t held_bytes = 0;
    for (size_t pi = 0; pi < packs.size(); ++pi) {
        const Hold& hd = holds[pi];
        Sha256 whole;
        bool listed = !hd.whole_sha.empty();
        for (size_t j = 0; j < hd.paths.size(); ++j) {
            const std::wstring& path = hd.paths[j];
            // (a downloaded pack's part: 12, as a failed download; a pack file beside the setup: 5, as a refused pack)
            const int code = hd.part_sha[j].empty() ? kExitPackRefused : kExitPartFailed;
            HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                DWORD e = GetLastError();
                release();
                return fail(code, "The pack " + packs[pi].name + ": " + Narrow(path) + " cannot be held for the install (in use? error " + std::to_string(e) + ").");
            }
            held_all.push_back(h);
            BY_HANDLE_FILE_INFORMATION bi{};
            LARGE_INTEGER sz{};
            bool facts = GetFileInformationByHandle(h, &bi) && GetFileSizeEx(h, &sz);
            std::string why;
            if (!facts) why = "cannot be read";
            else if ((uint64_t)sz.QuadPart != hd.sizes[j]) why = "holds " + std::to_string(sz.QuadPart) + " bytes, not " + std::to_string(hd.sizes[j]);
            else if (hd.ours[j] && bi.nNumberOfLinks > 1) why = "is a second name of another file (a hard link)";
            Sha256 part;
            // (a pack beside the setup that no list names has no sha256 to meet: its files' own sha256 are checked as
            // the install reads them through this handle)
            if (why.empty() && (listed || !hd.part_sha[j].empty())) {
                prog.dl_state = 2;
                if (!HashHandle(h, hd.sizes[j], hd.part_sha[j].empty() ? nullptr : &part, listed ? &whole : nullptr, prog.cancel)) {
                    release();
                    if (prog.cancel) return fail(kExitCancelled, "The install was cancelled; the downloaded parts are kept in " + Narrow(work) + ".");
                    return fail(code, "The pack " + packs[pi].name + ": " + Narrow(path) + " cannot be read.");
                }
                held_bytes += hd.sizes[j];
                if (!hd.part_sha[j].empty() && part.Hex() != hd.part_sha[j]) why = "is not the part the list names (its sha256 changed after it was checked)";
            }
            if (why.empty())
                for (auto& s : hd.spans) if (HashSpan(h, s.from, s.to) != s.sha) why = "is not what the list names (its sha256 changed after it was checked)";
            if (!why.empty()) {
                release();
                if (hd.ours[j]) DeleteFileW(path.c_str());  // (a wrong part of the setup's own: fetched again next time)
                return fail(code, "The pack " + packs[pi].name + ": " + Narrow(path) + " " + why + "; nothing was installed.");
            }
            packs[pi].held.push_back(h);
            packs[pi].held_sizes.push_back(hd.sizes[j]);
        }
        if (listed && whole.Hex() != hd.whole_sha) {
            release();
            return fail(hd.part_sha[0].empty() ? kExitPackRefused : kExitPartFailed,
                        "The pack " + packs[pi].name + " is not the one the list names (its sha256 changed after it was checked); nothing was installed.");
        }
    }
    prog.dl_state = 3;
    if (!packs.empty()) Log("packs held for the install: %s checked again in %.1f s", HumanBytes(held_bytes).c_str(), Now() - th);
    TestPause("locked");

    std::vector<std::string> fetched = res.fetched;
    opt.packs = packs;
    InstallResult ir = RunInstall(pay, opt, prog);
    release();  // (the install's own readers are gone: the parts may go now)
    ir.fetched = fetched;
    ir.beside = res.beside;
    if (!ir.beside.empty()) Log("from beside the setup: %zu pack(s); downloaded: %zu pack(s)", ir.beside.size(), fetched.size());
    ir.downloaded = downloaded;
    ir.download_seconds = dl_seconds;
    if (cf) cf->Close();
    if (ir.code == kExitOk) {
        if (!keep_parts) {
            if (cf) DeleteFileW(cf->file.c_str());
            for (auto& p : ours) DeleteFileW(p.c_str());
            // (the folder goes only when nothing but its marker is left in it)
            drop_empty_work();
            if (!ours.empty()) Log("the %zu downloaded part(s) were removed (installed)", ours.size());
        } else if (!ours.empty()) {
            Log("the %zu downloaded part(s) are kept in %s (/keepparts)", ours.size(), Narrow(work).c_str());
            ir.parts_kept_in = work;
        }
    } else if (any_download) {
        for (auto& c : cs) if (c.listed && !c.beside_matches) ir.missing.push_back(c.name);
        ir.parts_kept_in = work;
        ir.error += " The downloaded parts are kept in " + Narrow(work) + " for the next run.";
        Log("the downloaded parts are kept in %s for the next run", Narrow(work).c_str());
    }
    ir.seconds = Now() - t0;
    return ir;
}

}  // namespace fas
