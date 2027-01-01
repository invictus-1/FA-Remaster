// net.cpp - the WinHTTP client of net.h.
#include "net.h"

#include <winhttp.h>

#include <algorithm>
#include <mutex>
#include <set>
#include <vector>

// (older headers lack these: the values are Windows' own)
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif
#ifndef WINHTTP_OPTION_IGNORE_CERT_REVOCATION_OFFLINE
#define WINHTTP_OPTION_IGNORE_CERT_REVOCATION_OFFLINE 155
#endif
#ifndef WINHTTP_ENABLE_SSL_REVOCATION
#define WINHTTP_ENABLE_SSL_REVOCATION 0x00000001
#endif

namespace fas {

const wchar_t kDefaultListUrl[] = L"https://github.com/invictus-1/FA-Remaster/releases/latest/download/packs.json";

namespace {

struct Parts {
    std::wstring scheme, host, path;  // path with its query
    INTERNET_PORT port = 0;
    bool ok = false;
};

// Pure parsing (WinHttpCrackUrl touches no network).
Parts Crack(const std::wstring& url) {
    Parts p;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return p;
    p.scheme = Lower(std::wstring(uc.lpszScheme, uc.dwSchemeLength));
    p.host = std::wstring(uc.lpszHostName, uc.dwHostNameLength);
    p.path = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) + std::wstring(uc.lpszExtraInfo ? uc.lpszExtraInfo : L"", uc.dwExtraInfoLength);
    if (p.path.empty()) p.path = L"/";
    p.port = uc.nPort;
    p.ok = !p.host.empty() && (p.scheme == L"http" || p.scheme == L"https");
    return p;
}

// The stall rule of Http::Get: under 64 KB in 30 s is a broken line. (The test build reads FAR_SETUP_STALL=
// "<ms>:<bytes>" for both: the tests' server sends in blocks of 64 KB, so a test needs a larger amount in a shorter
// window.)
struct Stall {
    ULONGLONG ms = 30000;
    uint64_t bytes = 64 * 1024;
};
Stall StallRule() {
    Stall s;
#ifdef FAS_TEST_HOOKS
    wchar_t v[48] = {};
    DWORD n = GetEnvironmentVariableW(L"FAR_SETUP_STALL", v, 48);
    if (n > 0 && n < 48) {
        wchar_t* end = nullptr;
        ULONGLONG ms = wcstoull(v, &end, 10);
        if (end && *end == L':') {
            ULONGLONG b = wcstoull(end + 1, nullptr, 10);
            if (ms >= 100 && b > 0) { s.ms = ms; s.bytes = b; }
        }
    }
#endif
    return s;
}

bool Loopback(const std::wstring& host) {
    std::wstring h = Lower(host);
    return h == L"127.0.0.1" || h == L"localhost" || h == L"::1" || h == L"[::1]";
}

bool NoNet() { return NoNetSwitch(); }

// The Https that may be waiting on a request now, for AbortNet.
std::mutex g_live_m;
std::set<Http*> g_live;

// "a/./b/../c" -> "a/c" (RFC 3986 dot segments), on the path part only.
std::wstring DropDots(const std::wstring& path) {
    size_t q = path.find_first_of(L"?#");
    std::wstring p = path.substr(0, q), rest = q == std::wstring::npos ? L"" : path.substr(q);
    std::vector<std::wstring> out;
    size_t i = 0;
    bool trailing = !p.empty() && p.back() == L'/';
    while (i <= p.size()) {
        size_t e = p.find(L'/', i);
        if (e == std::wstring::npos) e = p.size();
        std::wstring seg = p.substr(i, e - i);
        if (seg == L"..") { if (!out.empty()) out.pop_back(); }
        else if (!seg.empty() && seg != L".") out.push_back(seg);
        i = e + 1;
    }
    std::wstring r;
    for (auto& s : out) r += L"/" + s;
    if (r.empty() || trailing) r += L"/";
    return r + rest;
}

}  // namespace

bool IsUrl(const std::wstring& s) {
    std::wstring l = Lower(s.substr(0, 8));
    return l.rfind(L"http://", 0) == 0 || l.rfind(L"https://", 0) == 0;
}

std::string NetRefusal(const std::wstring& url) {
    Parts p = Crack(url);
    if (!p.ok) return "it is not an http or https address";
    bool local = Loopback(p.host);
    if (NoNet() && !local)
        return "FAR_SETUP_NO_NET=1 allows only this PC's own addresses (127.0.0.1, localhost): " + Narrow(p.host) +
               " was refused before any name lookup or connection";
    if (p.scheme == L"http" && !local) return "plain http is accepted only for this PC's own addresses; " + Narrow(p.host) + " needs https";
    return {};
}

std::wstring ResolveUrl(const std::wstring& base, const std::wstring& ref) {
    if (IsUrl(ref)) return ref;
    Parts b = Crack(base);
    if (!b.ok) return ref;
    if (ref.rfind(L"//", 0) == 0) return b.scheme + L":" + ref;
    bool default_port = (b.scheme == L"http" && b.port == 80) || (b.scheme == L"https" && b.port == 443);
    std::wstring origin = b.scheme + L"://" + b.host + (default_port ? L"" : L":" + std::to_wstring(b.port));
    if (!ref.empty() && ref[0] == L'/') return origin + DropDots(ref);
    std::wstring dir = b.path.substr(0, b.path.find_first_of(L"?#"));
    dir = dir.substr(0, dir.find_last_of(L'/') + 1);
    return origin + DropDots(dir + ref);
}

Http::Http() {
    // The system's proxy settings (Windows 8.1 and later); the older default where that is not known.
    HINTERNET s = WinHttpOpen(L"FA Remastered Setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"FA Remastered Setup", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    // This PC's own addresses never go through a proxy or a proxy's discovery (no WPAD lookup); under FAR_SETUP_NO_NET
    // nothing does.
    HINTERNET l = WinHttpOpen(L"FA Remastered Setup", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    for (HINTERNET h : {s, l}) {
        if (!h) continue;
        WinHttpSetTimeouts(h, 30000, 30000, 30000, 60000);  // (a minute without a byte counts as a broken line)
        // TLS 1.2 and 1.3 only (1.2 alone where this Windows does not know 1.3).
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
        if (!WinHttpSetOption(h, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) {
            tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            WinHttpSetOption(h, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
        }
    }
    session_ = s;
    session_local_ = l;
    std::lock_guard<std::mutex> g(g_live_m);
    g_live.insert(this);
}

Http::~Http() {
    {
        std::lock_guard<std::mutex> g(g_live_m);
        g_live.erase(this);
    }
    if (session_) WinHttpCloseHandle((HINTERNET)session_);
    if (session_local_) WinHttpCloseHandle((HINTERNET)session_local_);
}

bool Http::Aborted() {
    std::lock_guard<std::mutex> g(g_live_m);
    return aborted_ || (cancel_ && cancel_->load());
}

void AbortNet(const std::atomic<bool>* flag) {
    if (!flag) return;
    std::lock_guard<std::mutex> g(g_live_m);
    for (Http* h : g_live) {
        if (h->cancel_ != flag) continue;
        h->aborted_ = true;
        // (closing the request from this thread makes the call waiting on it return at once)
        if (h->live_) {
            WinHttpCloseHandle((HINTERNET)h->live_);
            h->live_ = nullptr;
        }
    }
}

HttpResult Http::Get(const std::wstring& start, uint64_t range_from, const HttpHead& head, const HttpBody& body, uint64_t range_to) {
    HttpResult r;
    std::wstring url = start;
    if (!session_ && !session_local_) { r.broken = true; r.error = "WinHTTP could not start"; return r; }
    static bool revocation_said = false;
    for (int hop = 0; hop <= 10; ++hop) {
        r.final_url = url;
        if (Aborted()) { r.cancelled = true; r.error = "cancelled"; return r; }
        if (std::string why = NetRefusal(url); !why.empty()) {
            r.refused = true;
            r.error = why;
            Log("net: REFUSED %s: %s", Narrow(url).c_str(), why.c_str());
            return r;
        }
        Parts p = Crack(url);
        HINTERNET sess = (HINTERNET)((Loopback(p.host) || NoNet() || !session_) ? session_local_ : session_);
        if (!sess) { r.broken = true; r.error = "WinHTTP could not start"; return r; }
        HINTERNET c = WinHttpConnect(sess, p.host.c_str(), p.port, 0);
        HINTERNET q = c ? WinHttpOpenRequest(c, L"GET", p.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             p.scheme == L"https" ? WINHTTP_FLAG_SECURE : 0) : nullptr;
        if (q) {
            // (registered, so that a Cancel from another thread can close it; closed only once, by whoever comes first)
            std::lock_guard<std::mutex> g(g_live_m);
            if (aborted_) { WinHttpCloseHandle(q); q = nullptr; }
            else live_ = q;
        }
        auto close = [&] {
            {
                std::lock_guard<std::mutex> g(g_live_m);
                if (q && live_ == q) WinHttpCloseHandle(q);
                live_ = nullptr;
            }
            if (c) WinHttpCloseHandle(c);
            q = c = nullptr;
        };
        auto cancelled = [&] {
            if (!Aborted()) return false;
            r.cancelled = true;
            r.broken = false;
            r.error = "cancelled";
            close();
            return true;
        };
        if (!q) {
            if (cancelled()) return r;
            r.broken = true; r.error = "WinHTTP error " + std::to_string(GetLastError()); close(); return r;
        }
        // Redirects by hand (each new address checked, the Range sent again); no cookies, no automatic logon.
        DWORD v = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(q, WINHTTP_OPTION_REDIRECT_POLICY, &v, sizeof v);
        v = WINHTTP_DISABLE_COOKIES;
        WinHttpSetOption(q, WINHTTP_OPTION_DISABLE_FEATURE, &v, sizeof v);
        v = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        WinHttpSetOption(q, WINHTTP_OPTION_AUTOLOGON_POLICY, &v, sizeof v);
        if (p.scheme == L"https") {
            // The certificate's revocation is checked, but a revocation server that cannot be reached does not stop the
            // download (Windows' own "offline" tolerance); where this Windows cannot tolerate that, the check stays off
            // rather than failing every download.
            BOOL tolerate = TRUE;
            if (WinHttpSetOption(q, WINHTTP_OPTION_IGNORE_CERT_REVOCATION_OFFLINE, &tolerate, sizeof tolerate)) {
                v = WINHTTP_ENABLE_SSL_REVOCATION;
                WinHttpSetOption(q, WINHTTP_OPTION_ENABLE_FEATURE, &v, sizeof v);
            } else if (!revocation_said) {
                revocation_said = true;
                Log("net: this Windows cannot ignore an unreachable revocation server: the revocation check stays off");
            }
        }
        std::wstring hdr = L"Accept-Encoding: identity\r\n";
        const std::wstring asked = range_from || range_to ? std::to_wstring(range_from) + L"-" + (range_to ? std::to_wstring(range_to) : L"") : L"";
        if (!asked.empty()) hdr += L"Range: bytes=" + asked + L"\r\n";
        if (!WinHttpSendRequest(q, hdr.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(q, nullptr)) {
            DWORD e = GetLastError();
            if (cancelled()) return r;
            r.broken = true;
            r.error = "no answer from " + Narrow(p.host) + " (WinHTTP error " + std::to_string(e) + ")";
            Log("net: GET %s range=%llu: %s", Narrow(url).c_str(), (unsigned long long)range_from, r.error.c_str());
            close();
            return r;
        }
        if (cancelled()) return r;
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        r.status = (int)status;
        // A header's whole value, its size asked first (a value longer than 64 KB is not read: "").
        auto header = [&](DWORD which, bool& too_long) {
            too_long = false;
            DWORD n = 0;
            WinHttpQueryHeaders(q, which, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &n, WINHTTP_NO_HEADER_INDEX);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || n == 0) return std::wstring();
            if (n > (64u << 10)) { too_long = true; return std::wstring(); }
            std::wstring buf(n / sizeof(wchar_t) + 1, L'\0');
            DWORD m = (DWORD)(buf.size() * sizeof(wchar_t));
            if (!WinHttpQueryHeaders(q, which, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &m, WINHTTP_NO_HEADER_INDEX)) return std::wstring();
            buf.resize(m / sizeof(wchar_t));
            return buf;
        };
        // (a whole file or its rest: "-" or where it goes on from; a piece of one: "<from>-<to>")
        Log("net: GET %s range=%s -> %d", Narrow(url).c_str(), range_to ? Narrow(asked).c_str() : range_from ? std::to_string(range_from).c_str() : "-", r.status);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            bool too_long = false;
            std::wstring loc = header(WINHTTP_QUERY_LOCATION, too_long);
            close();
            if (too_long) { r.error = "a redirect whose Location is longer than 64 KB"; return r; }
            if (loc.empty()) { r.error = "a redirect without a Location"; return r; }
            // (a Location with a scheme of its own, "ftp:", "file:", is never read as a path of this host)
            size_t colon = loc.find(L':');
            bool other_scheme = !IsUrl(loc) && colon != std::wstring::npos && colon > 0 && loc.find_first_of(L"/?#") > colon &&
                                std::all_of(loc.begin(), loc.begin() + colon, [](wchar_t ch) { return iswalnum(ch) || ch == L'+' || ch == L'-' || ch == L'.'; });
            std::wstring next = other_scheme ? loc : ResolveUrl(url, loc);
            // A redirect never goes from https down to plain http, nor from another host to this PC's own addresses.
            Parts np = Crack(next);
            std::string why;
            if (other_scheme || !np.ok) why = "it leads to an address that is not http or https";
            else if (p.scheme == L"https" && np.scheme == L"http") why = "it leads from https to plain http";
            else if (!Loopback(p.host) && Loopback(np.host)) why = "it leads from another host to this PC's own address";
            if (!why.empty()) {
                r.refused = true;
                r.error = "a redirect refused: " + why;
                Log("net: REFUSED the redirect from %s to %s: %s", Narrow(url).c_str(), Printable(Narrow(next), 200).c_str(), why.c_str());
                return r;
            }
            url = next;
            continue;
        }
        {
            bool too_long = false;
            r.content_range = Narrow(header(WINHTTP_QUERY_CONTENT_RANGE, too_long));
        }
        bool long_value = false;
        const bool goes_on = status == 206 || Narrow(header(WINHTTP_QUERY_ACCEPT_RANGES, long_value)).find("bytes") != std::string::npos;
        if (head && !head(r)) { close(); return r; }
        // The body as it arrives: WinHttpQueryDataAvailable waits for some bytes, then only those are read (at most one
        // 1 MB buffer), so progress, a Cancel and a resume point are as fine as the line delivers them.
        std::vector<uint8_t> buf(1u << 20);
        // A line that still brings a byte now and then never reaches the receive timeout: under 64 KB in 30 s counts as
        // broken too, and the caller goes on with a Range (a loopback body crawled at ~2 KB a second in a test of
        // 2026-11-28, both ends idle).
        // And a line that was quick and has fallen to a trickle just above that (a loopback body of 2027-01-01: 400 MB in
        // the first seconds, then 5 KB a second for ten minutes, while a new connection ran at full speed beside it):
        // under 1 MB in 30 s and under a twentieth of this same connection's best 30 s, twice running (one short dip, or a
        // PC back from sleep, is no such line), and only from a server that goes on with a Range (from any other the
        // whole file would begin anew). A line that is slow from its start has no such best, so it is left alone.
        const Stall stall = StallRule();
        ULONGLONG window_t = GetTickCount64();
        uint64_t window_b = 0, best = 0;
        int low = 0;
        for (;;) {
            DWORD avail = 0, got = 0;
            ULONGLONG now = GetTickCount64();
            if (now - window_t >= stall.ms) {
                const uint64_t came = r.body - window_b;
                low = goes_on && came < stall.bytes * 16 && came < best / 20 ? low + 1 : 0;
                const bool fell = low >= 2;
                best = std::max(best, came);
                if (came < stall.bytes || fell) {
                    r.broken = true;
                    r.error = (came < stall.bytes ? "a stalled line: under " + std::to_string(stall.bytes / 1024) + " KB in "
                                                  : "a line fallen to a trickle: " + std::to_string(came / 1024) + " KB in ") +
                              std::to_string(stall.ms / 1000) + " s, after " + std::to_string(r.body) + " bytes";
                    Log("net: GET %s: %s", Narrow(url).c_str(), r.error.c_str());
                    break;
                }
                window_t = now;
                window_b = r.body;
            }
            if (Aborted()) { r.broken = true; break; }
            if (!WinHttpQueryDataAvailable(q, &avail)) {
                r.broken = true;
                r.error = "the connection broke after " + std::to_string(r.body) + " bytes (WinHTTP error " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (avail == 0) break;
            // (only what has arrived: asking a synchronous read for more makes it wait for all of it, which hung a
            // resumed body in a test of 2026-11-28)
            if (!WinHttpReadData(q, buf.data(), (DWORD)std::min<size_t>(avail, buf.size()), &got)) {
                r.broken = true;
                r.error = "the connection broke after " + std::to_string(r.body) + " bytes (WinHTTP error " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (got == 0) break;
            r.body += got;
            if (body && !body(buf.data(), got)) { r.cancelled = true; break; }
        }
        if (r.broken && cancelled()) return r;  // (a Cancel closed the request: not a broken line)
        close();
        return r;
    }
    r.error = "more than 10 redirects";
    Log("net: GET %s: %s (the last to %s)", Narrow(start).c_str(), r.error.c_str(), Printable(Narrow(url), 200).c_str());
    return r;
}

}  // namespace fas
