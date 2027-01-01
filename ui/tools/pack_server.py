#!/usr/bin/env python3
"""pack_server.py - a small test server for a folder that `package.py publish` filled (the art packs' parts and
packs.json), with what GitHub's release downloads do and what goes wrong on real lines. For tests only.

Python's standard library only (http.server). It binds 127.0.0.1 ONLY and refuses any other address.

    py ui/tools/pack_server.py --folder <published folder> [--port N | --port 0] [--port-file <file>] [--log <file>]
                               [--redirect] [--no-range] [--drop-after BYTES[:times]] [--corrupt NAME[:once|always]]
                               [--slow KBPS] [--status NAME=404|500|503[:times]]

    GET /<file>     the file of the folder (plain names only: no folders, no ".."); HEAD too
    Range           "bytes=a-b", "bytes=a-", "bytes=-n" (one range): 206 with Content-Range; a range past the end:
                    416 with "Content-Range: bytes */<size>"; a range it cannot read: the whole file, 200
    --redirect      every file answered with a 302 to /_storage/<a new token>?sig=... on the same server, as GitHub
                    answers with its storage host's signed address: a relative address resolved against THAT is wrong
    --no-range      Range ignored: 200 and the whole file
    --drop-after B[:n]  the connection closed after B bytes of a body, the first n times (default 1) for each file
                    whose body is longer than B; then the file is served properly
    --corrupt NAME[:once|always]  one byte of NAME (the one in its middle) flipped in what is sent; once (the first
                    body that holds that byte; the default) or always
    --slow KBPS     each body sent at that many KB a second at most
    --crawl B:KBPS[:S]  a body longer than B goes at KBPS after its first B bytes, with S for S seconds only (a new
                    request begins quick again)
    --status NAME=CODE[:n]  NAME answered with CODE (404, 500 or 503), the first n times (default: always)
    --log FILE      one line per request: time, method, path, Range header, status, bytes of body sent

--port 0 picks a free port; the port is printed ("pack_server: serving ... on http://127.0.0.1:<port>/") and, with
--port-file, written to that file (written whole, then renamed). Stop it by its process id.
"""
import argparse, http.server, os, re, secrets, socket, sys, threading, time, urllib.parse

ADDRESS = "127.0.0.1"
NAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*")
BLOCK = 64 * 1024


class State:
    def __init__(self, a):
        self.folder = os.path.abspath(a.folder)
        self.redirect = a.redirect
        self.no_range = a.no_range
        self.slow = a.slow
        self.crawl = tuple(float(x) for x in a.crawl.split(":")) if a.crawl else None
        self.drop_bytes, self.drop_times = None, 0
        if a.drop_after:
            b, _, n = a.drop_after.partition(":")
            self.drop_bytes, self.drop_times = int(b), int(n or 1)
        self.corrupt = {}
        for c in a.corrupt or []:
            n, _, how = c.partition(":")
            if how not in ("", "once", "always"):
                sys.exit(f"pack_server: --corrupt {c}: once or always")
            self.corrupt[n] = how or "once"
        self.status = {}
        for s in a.status or []:
            n, _, rest = s.partition("=")
            code, _, times = rest.partition(":")
            if code not in ("404", "500", "503"):
                sys.exit(f"pack_server: --status {s}: 404, 500 or 503")
            self.status[n] = [int(code), int(times) if times else None]
        self.lock = threading.Lock()
        self.drops = {}       # (file -> bodies cut so far)
        self.corrupted = set()
        self.tokens = {}      # (the storage tokens of --redirect -> file)
        self.log = open(a.log, "a", encoding="utf-8", newline="\n") if a.log else None

    def write_log(self, method, path, rng, status, sent):
        if not self.log:
            return
        with self.lock:
            self.log.write(f"{time.strftime('%H:%M:%S')} {method} {path} range={rng or '-'} status={status} sent={sent}\n")
            self.log.flush()


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "pack_server/1"
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # (the --log file instead of stderr)
        pass

    def do_HEAD(self):
        self.answer(head=True)

    def do_GET(self):
        self.answer(head=False)

    def plain(self, code, text, head, extra=None):
        body = (text + "\n").encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if not head:
            self.wfile.write(body)
        self.close_connection = True
        st.write_log(self.command, self.path, self.headers.get("Range"), code, 0 if head else len(body))

    def answer(self, head):
        path = urllib.parse.unquote(urllib.parse.urlsplit(self.path).path)
        if path.startswith("/_storage/"):
            with st.lock:
                name = st.tokens.get(path[len("/_storage/"):])
            if not name:
                return self.plain(404, "no such storage address", head)
            return self.serve(name, head)
        name = path[1:]
        if not NAME_RE.fullmatch(name) or not os.path.isfile(os.path.join(st.folder, name)):
            return self.plain(404, "not found", head)
        rule = st.status.get(name)
        if rule:
            with st.lock:
                code, left = rule
                use = left is None or left > 0
                if use and left is not None:
                    rule[1] = left - 1
            if use:
                return self.plain(code, f"status {code} by --status", head)
        if st.redirect:
            token = secrets.token_hex(16)
            with st.lock:
                st.tokens[token] = name
            loc = f"/_storage/{token}?sig={secrets.token_hex(8)}&name={urllib.parse.quote(name)}"
            return self.plain(302, "redirect", head, {"Location": loc})
        return self.serve(name, head)

    def serve(self, name, head):
        p = os.path.join(st.folder, name)
        size = os.path.getsize(p)
        rng = self.headers.get("Range")
        start, end, code = 0, size - 1, 200
        if rng and not st.no_range:
            m = re.fullmatch(r"\s*bytes=(\d*)-(\d*)\s*", rng)
            if m and (m.group(1) or m.group(2)):
                if m.group(1):
                    a = int(m.group(1))
                    b = int(m.group(2)) if m.group(2) else size - 1
                else:
                    a, b = max(0, size - int(m.group(2))), size - 1
                if a >= size or b < a:
                    return self.plain(416, "range not satisfiable", head, {"Content-Range": f"bytes */{size}"})
                start, end, code = a, min(b, size - 1), 206
        length = end - start + 1 if size else 0
        self.send_response(code)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(length))
        self.send_header("Accept-Ranges", "none" if st.no_range else "bytes")
        self.send_header("Connection", "close")
        if code == 206:
            self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
        self.end_headers()
        self.close_connection = True
        if head:
            st.write_log(self.command, self.path, rng, code, 0)
            return
        cut = None
        with st.lock:
            if st.drop_bytes is not None and length > st.drop_bytes and st.drops.get(name, 0) < st.drop_times:
                st.drops[name] = st.drops.get(name, 0) + 1
                cut = st.drop_bytes
            flip = None
            how = st.corrupt.get(name)
            mid = size // 2
            if how and start <= mid <= end and (how == "always" or name not in st.corrupted):
                st.corrupted.add(name)
                flip = mid
        sent, since = 0, None
        t0 = time.time()
        try:
            with open(p, "rb") as f:
                f.seek(start)
                pos = start
                while pos <= end:
                    n = min(BLOCK, end - pos + 1)
                    if cut is not None:
                        n = min(n, cut - sent)
                        if n <= 0:
                            break
                    b = bytearray(f.read(n))
                    if not b:
                        break
                    if flip is not None and pos <= flip < pos + len(b):
                        b[flip - pos] ^= 0xFF
                    self.wfile.write(b)
                    sent += len(b)
                    pos += len(b)
                    if st.slow:
                        lag = sent / (st.slow * 1024) - (time.time() - t0)
                        if lag > 0:
                            time.sleep(lag)
                    if st.crawl and sent > st.crawl[0]:
                        since = since or time.time()
                        if len(st.crawl) < 3 or time.time() - since < st.crawl[2]:
                            time.sleep(len(b) / (st.crawl[1] * 1024))
            self.wfile.flush()
            if cut is not None:  # (the line breaks in the middle of the body)
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
        except (ConnectionError, OSError):
            pass
        st.write_log(self.command, self.path, rng, code, sent)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = False


def main():
    global st
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--folder", required=True, help="the folder package.py publish filled")
    ap.add_argument("--bind", default=ADDRESS, help="127.0.0.1 only (any other address is refused)")
    ap.add_argument("--port", type=int, default=0, help="the port (0: a free one, printed)")
    ap.add_argument("--port-file", help="write the port to this file")
    ap.add_argument("--log", help="one line per request")
    ap.add_argument("--redirect", action="store_true")
    ap.add_argument("--no-range", action="store_true")
    ap.add_argument("--drop-after", help="BYTES[:times]")
    ap.add_argument("--corrupt", action="append", help="NAME[:once|always]")
    ap.add_argument("--slow", type=float, help="KB a second")
    ap.add_argument("--crawl", help="BYTES:KBPS[:SECONDS]")
    ap.add_argument("--status", action="append", help="NAME=404|500|503[:times]")
    a = ap.parse_args()
    if a.bind != ADDRESS:
        sys.exit(f"pack_server: REFUSED: --bind {a.bind}: this test server binds {ADDRESS} only")
    if not os.path.isdir(a.folder):
        sys.exit(f"pack_server: REFUSED: --folder {a.folder}: no such folder")
    st = State(a)
    srv = Server((ADDRESS, a.port), Handler)
    port = srv.server_address[1]
    if a.port_file:
        with open(a.port_file + ".new", "w", encoding="utf-8") as f:
            f.write(str(port))
        os.replace(a.port_file + ".new", a.port_file)
    print(f"pack_server: serving {st.folder} on http://{ADDRESS}:{port}/ (pid {os.getpid()})", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


st = None

if __name__ == "__main__":
    main()
