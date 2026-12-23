// net.h - the setup's only way to the network: Windows' own WinHTTP (TLS by Windows, the system's proxy settings).
// One GET at a time, with an optional "Range: bytes=<n>-[<m>]", redirects followed by hand so that the Range header goes
// along to the next host (GitHub answers a download with a 302 to its storage host). Every address is checked first:
// https anywhere, plain http only for this PC's own addresses (127.0.0.1, localhost, ::1); with FAR_SETUP_NO_NET=1 in
// the environment only this PC's own addresses at all, refused before any name lookup or connection, and logged.
// The setup tells a server nothing about the player: the user agent is "FA Remastered Setup", no cookies, no logon.
#pragma once
#include "common.h"

#include <atomic>
#include <functional>

namespace fas {

// Where the list of art packs is read when no /list= is given (one place to change it).
extern const wchar_t kDefaultListUrl[];

bool IsUrl(const std::wstring& s);
// Empty when the address may be asked; otherwise why not, in one sentence.
std::string NetRefusal(const std::wstring& url);
// `ref` read against `base` (an absolute address as it is; "/x", "//host/x" and "x" as a browser reads them).
std::wstring ResolveUrl(const std::wstring& base, const std::wstring& ref);

struct HttpResult {
    int status = 0;            // the last answer's status (0: none came)
    bool refused = false;      // NetRefusal said no: nothing was sent
    bool broken = false;       // no answer, or the connection broke in the body: worth trying again
    bool cancelled = false;    // the sink asked to stop
    std::string error;         // what went wrong, in one sentence
    std::wstring final_url;    // where the last redirect led
    std::string content_range; // the answer's Content-Range header, if any
    uint64_t body = 0;         // bytes of body received
};

// Called once the status of the final answer is known, before its body; false: the body is not read.
using HttpHead = std::function<bool(const HttpResult&)>;
// Receives the body a buffer at a time; false: stop (a cancel).
using HttpBody = std::function<bool(const uint8_t*, size_t)>;

class Http {
public:
    Http();
    ~Http();
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;
    // `range_to`: the last byte asked for (0: to the file's end).
    HttpResult Get(const std::wstring& url, uint64_t range_from, const HttpHead& head, const HttpBody& body, uint64_t range_to = 0);
    // The flag a Cancel sets (may be null): checked before each request, and AbortNet(flag) from another thread closes
    // the request that waits now, so that a Cancel never waits for a timeout.
    void SetCancel(const std::atomic<bool>* cancel) { cancel_ = cancel; }

private:
    friend void AbortNet(const std::atomic<bool>* flag);
    bool Aborted();
    void* session_ = nullptr;        // the system's proxy settings: for every other host
    void* session_local_ = nullptr;  // no proxy at all: for this PC's own addresses, and for everything under FAR_SETUP_NO_NET
    const std::atomic<bool>* cancel_ = nullptr;
    void* live_ = nullptr;           // the request now waiting (guarded by the registry's lock)
    bool aborted_ = false;
};

// From any thread (the window's Cancel, its close, a shut-down): every request of an Http whose cancel flag is `flag`
// is closed at once; the call waiting on it returns, and the Http asks nothing more until the flag is cleared.
void AbortNet(const std::atomic<bool>* flag);

}  // namespace fas
