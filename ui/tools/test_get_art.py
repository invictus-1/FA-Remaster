#!/usr/bin/env python3
"""test_get_art.py - the test of the player's side of the art packs: fapack.py `get` and `check`, and on Linux
packaging/linux/get-art.sh in front of it.

    python3 ui/tools/test_get_art.py --out <folder>

Each run makes a new folder <out>/art-<date-time> and writes only there; nothing is deleted. The packs are made here by
hand (zipfile, format "fapack 1"), so that bad ones can be made too: a path out of the folder, an absolute one, a link, a
file that is not its sum, a part changed after the list was written. After every refusal the folder is compared with what
it was. The one server is a thread of this test on 127.0.0.1. Prints "ok" / "FAIL" lines and "TEST done: N failed (M ok)";
the exit code is the number of failures.
"""
import argparse, hashlib, http.server, io, json, os, shutil, signal, stat, subprocess, sys, threading, time, zipfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(TOOLS))
LINUX = sys.platform.startswith("linux")
OKS, FAILS = [], []
T = None


def check(cond, what, text=""):
    (OKS if cond else FAILS).append(what)
    print(("ok   " if cond else "FAIL ") + what + ("" if cond or not text else "\n     " + text[-700:].replace("\n", "\n     ")), flush=True)
    return cond


def sha(b):
    return hashlib.sha256(b).hexdigest()


def tree(top):
    """Every file, folder and link below a folder."""
    found = {}
    for base, dirs, files in os.walk(top):
        for n in dirs + files:
            p = os.path.join(base, n)
            r = os.path.relpath(p, top).replace(os.sep, "/")
            if os.path.islink(p):
                found[r] = "link " + os.readlink(p)
            elif os.path.isdir(p):
                found[r] = "folder"
            else:
                with open(p, "rb") as f:
                    found[r] = sha(f.read())
    return found


def art(t):
    """A tree without the client's own download folder."""
    return {k: v for k, v in t.items() if k != "packs" and k != "packs/download" and not k.startswith("packs/download/")}


def pack(name, files, extra=(), wrong=None, kind="units"):
    """A pack's bytes: files {path: bytes}; extra: entries (ZipInfo or path, bytes) that no list names; wrong: a path whose
    listed sha256 is another file's."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("pack.json", json.dumps({"format": "fapack 1", "name": name, "kind": kind, "root": kind}))
        for p, b in files.items():
            info = p if isinstance(p, zipfile.ZipInfo) else zipfile.ZipInfo(p)
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, b)
        for p, b in extra:
            z.writestr(p, b)
        listed = [{"path": p.filename if isinstance(p, zipfile.ZipInfo) else p, "bytes": len(b),
                   "sha256": sha(b"other" if p == wrong else b)} for p, b in files.items()]
        z.writestr("pack-files.json", json.dumps({"files": listed}))
    return out.getvalue()


def publish(folder, packs, part=20000):
    """packs {name: (bytes, fields)} as parts and a list in a folder, as package.py publish writes them."""
    os.makedirs(folder)
    entries = []
    for name, (b, more) in packs.items():
        parts = []
        for i in range(0, len(b), part):
            n = f"{name}.fapack.{i // part + 1:03d}"
            with open(os.path.join(folder, n), "wb") as f:
                f.write(b[i:i + part])
            parts.append({"name": n, "bytes": len(b[i:i + part]), "sha256": sha(b[i:i + part]), "url": n})
        with zipfile.ZipFile(io.BytesIO(b)) as z:
            size = sum(m.file_size for m in z.infolist())
        entries.append({"name": name, "kind": "units", "bytes": len(b), "installed_bytes": size, "file_count": 1, "sha256": sha(b), "parts": parts, **more})
    write_list(folder, entries)
    return entries


def write_list(folder, entries):
    with open(os.path.join(folder, "packs.json"), "w", encoding="utf-8") as f:
        json.dump({"format": "fapack-list 1", "made": "2026-12-22T18:00:00Z", "packs": entries}, f)


COUNT = [0]


def program():
    """A new program folder, as the Linux package lays it out."""
    COUNT[0] += 1
    # (a space and a quote in its name: a player's folder may have both)
    top = os.path.join(T, f"game {COUNT[0]:02d} it's here")
    os.makedirs(os.path.join(top, "tools"))
    shutil.copyfile(os.path.join(TOOLS, "fapack.py"), os.path.join(top, "tools", "fapack.py"))
    with open(os.path.join(ROOT, "packaging", "linux", "get-art.sh"), encoding="utf-8") as f:
        text = f.read()
    with open(os.path.join(top, "get-art.sh"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    files = []
    for n in ("get-art.sh", "tools/fapack.py"):
        with open(os.path.join(top, n), "rb") as f:
            b = f.read()
        files.append({"path": n, "bytes": len(b), "sha256": sha(b)})
    with open(os.path.join(top, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump({"product": "FA Remastered", "files": files}, f)
    return top


def command(top, *args):
    if LINUX:
        return ["sh", os.path.join(top, "get-art.sh"), *args]
    if args and args[0] == "--check":
        return [sys.executable, "-I", os.path.join(top, "tools", "fapack.py"), "check", "--into", top]
    return [sys.executable, "-I", os.path.join(top, "tools", "fapack.py"), "get", "--into", top, *args]


def run(top, *args, answer=None, env=None):
    r = subprocess.run(command(top, *args), input=(answer or "").encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env={**os.environ, "PACKAGE_FETCH_RETRY_WAIT": "0.05", **(env or {})}, cwd=T, timeout=120)
    return r.returncode, r.stdout.decode("utf-8", "replace")


class Slow(http.server.BaseHTTPRequestHandler):
    """Files of a folder, with Range, slowly when asked to; what was asked for is kept."""
    folder, wait, asked = "", 0.0, []

    def do_GET(self):
        p = os.path.join(self.folder, os.path.basename(self.path))
        if not os.path.isfile(p):
            self.send_error(404)
            return
        with open(p, "rb") as f:
            b = f.read()
        at = int((self.headers.get("Range") or "bytes=0-")[6:].split("-")[0])
        Slow.asked.append((os.path.basename(p), at))
        self.send_response(206 if at else 200)
        if at:
            self.send_header("Content-Range", f"bytes {at}-{len(b) - 1}/{len(b)}")
        self.send_header("Content-Length", str(len(b) - at))
        self.end_headers()
        try:
            for i in range(at, len(b), 1 << 18):
                self.wfile.write(b[i:min(i + (1 << 18), len(b))])
                self.wfile.flush()
                time.sleep(0 if p.endswith(("packs.json", ".001")) else Slow.wait)
        except OSError:
            pass

    def log_message(self, *a):
        pass


def test_good():
    noise = b"".join(hashlib.sha256(str(i).encode()).digest() for i in range(3000))
    a = {"units/UEL0001/a.dds": noise, "units/UEL0001/deep/er/b.txt": b"b" * 5000, "units/_shared/c.txt": b"c"}
    b = {"units/URL0001/a.dds": noise[:40000]}
    c = {"units/XSL0001/a.dds": noise[:900]}
    src = os.path.join(T, "good")
    publish(src, {"shared": (pack("shared", a), {"title": "Shared \x1b[31mparts\n"}),
                  "uef": (pack("uef", b), {"title": "UEF", "requires": ["shared"]}),
                  "extra": (pack("extra", c), {"title": "Extra", "optional": True})})
    before = tree(src)
    want = {**a, **b}

    def holds(top, files):
        return all(tree(top).get(p) == sha(x) for p, x in files.items())
    top = program()
    empty = tree(top)
    code, text = run(top)
    check(code == 1 and "--from" in text and tree(top) == empty, "no place named: it asks for one, nothing done", text)
    code, text = run(top, "--from", src, "--list")
    check(code == 0 and "shared" in text and "not chosen" in text and "Room needed" in text and src in text and tree(top) == empty,
          "--list: every pack with its size, where they are, what room; nothing written", text)
    check("\x1b" not in text, "a title's control characters do not reach the terminal", repr(text))
    for word, answer in (("n", "n\n"), ("only Enter", "\n"), ("no answer at all", "")):
        code, text = run(top, "--from", src, answer=answer)
        check(code == 1 and "Get them now?" in text and "Nothing done" in text and tree(top) == empty, f"the answer is {word}: nothing done", text)
    code, text = run(top, "--from", src, answer="y\n")
    t = tree(top)
    check(code == 0 and holds(top, want) and "units/XSL0001/a.dds" not in t and sorted(k for k in t if k.startswith("packs/")) ==
          ["packs/shared.json", "packs/uef.json"], "the answer is y: the chosen packs, whole, the optional one not; no download folder left", text)
    check(tree(src) == before, "the packs on this PC are left as they were")
    code, text = run(top, "--from", src)
    check(code == 0 and "there already" in text and "Get them now?" not in text, "again: everything there already, no question", text)
    code, text = run(top, "--from", os.path.join(src, "packs.json"), "--all", "--yes")
    check(code == 0 and holds(top, {**want, **c}), "--all --yes from the list's own path: the optional one too", text)
    code, text = run(top, "--check")
    check(code == 0 and "missing 0, changed 0, not listed 0" in text, "--check: everything right", text)
    with open(os.path.join(top, "units", "URL0001", "a.dds"), "r+b") as f:
        f.write(b"X")
    code, text = run(top, "--check")
    check(code == 1 and "changed 1" in text and "URL0001/a.dds" in text, "--check names a changed file", text)
    top = program()
    code, text = run(top, "--from", src, "--only", "uef", "--yes")
    check(code == 0 and holds(top, want), "--only uef: with what it needs", text)
    code, text = run(top, "--from", src, "--only", "nothing", "--yes")
    check(code == 2 and "does not hold nothing" in text, "--only a pack that is not there: said", text)
    top = program()
    empty = tree(top)
    code, text = run(top, "--from", src, "--yes", env={"PACKAGE_TEST_FREE_BYTES": "1000"})
    check(code == 4 and "Not enough room" in text and tree(top) == empty, "not enough room: said before anything is taken", text)
    code, text = run(top, "--from", "http://example.invalid/packs.json", "--yes")
    check(code == 1 and "https" in text and tree(top) == empty, "a list from a plain http address: refused, nobody asked", text)
    code, text = run(os.path.join(T, top), "--from", os.path.join(T, "nowhere"))
    check(code == 2 and tree(top) == empty and "Traceback" not in text, "a folder that is not there: said", text)
    return src, want


def test_net(src, want):
    Slow.folder, Slow.wait, Slow.asked = src, 0.0, []
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Slow)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    at = f"http://127.0.0.1:{server.server_port}/packs.json"
    top = program()
    code, text = run(top, "--from", at, answer="y\n")
    check(code == 0 and all(tree(top).get(p) == sha(x) for p, x in want.items()) and "from 127.0.0.1" in text and "packs/download" not in tree(top),
          "from an address: where from is said, the packs whole, the parts gone afterwards", text)
    if LINUX:  # (a signal to a child's group is Linux's way; parts of 11 MB, as the client writes down 4 MB at a time)
        big = os.urandom(24_000_000)
        Slow.folder, want = os.path.join(T, "big"), {"units/BIG/a.dds": big}
        publish(Slow.folder, {"big": (pack("big", want), {})}, part=11_000_000)
        for name, sig in (("Ctrl+C", signal.SIGINT), ("a closed terminal", signal.SIGHUP)):
            top = program()
            empty = art(tree(top))
            Slow.wait, Slow.asked = 0.05, []
            p = subprocess.Popen(command(top, "--from", at, "--yes"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
            until, begun = time.time() + 20, os.path.join(top, "packs", "download", "big.fapack.002.partial")
            while time.time() < until and not (os.path.isfile(begun) and os.path.getsize(begun)):
                time.sleep(0.02)
            os.killpg(p.pid, sig)
            text = p.communicate(timeout=20)[0].decode("utf-8", "replace")
            left = tree(top)
            check(p.returncode == 130 and "Stopped" in text and "Traceback" not in text and art(left) == empty and
                  os.path.getsize(begun) > 0, f"{name} in a download: said, nothing of it among the units, the part begun is kept", text)
            Slow.wait, Slow.asked = 0.0, []
            code, text = run(top, "--from", at, "--yes")
            check(code == 0 and all(tree(top).get(k) == sha(x) for k, x in want.items()) and any(n.endswith(".002") and i > 0 for n, i in Slow.asked) and
                  not any(n == "big.fapack.001" for n, _ in Slow.asked), "started again: it goes on inside that part, the first is not asked for again", text)
    server.shutdown()
    server.server_close()


def test_bad():
    link = zipfile.ZipInfo("units/way")
    link.create_system, link.external_attr = 3, (stat.S_IFLNK | 0o777) << 16
    right = {"units/A/a.txt": b"right"}
    bads = [("a path out of the folder", pack("p", {**right, "units/../../evil.txt": b"x"})),
            ("a path of another folder", pack("p", {**right, "get-art.sh": b"x"})),
            ("an absolute path", pack("p", {**right, "/tmp/evil.txt": b"x"})),
            ("a drive's path", pack("p", {**right, "units/C:/evil.txt": b"x"})),
            ("backslashes", pack("p", {**right, "units/..\\..\\evil.txt": b"x"})),
            ("a link to a folder outside, and a file through it", pack("p", {**right, link: b"../..", "units/way/evil.txt": b"x"})),
            ("a link alone", pack("p", {**right, link: b"/etc/passwd"})),
            ("one name twice, in capitals", pack("p", {**right, "units/A/A.TXT": b"x"})),
            ("an entry its list does not name", pack("p", right, extra=[("units/A/more.txt", b"x")])),
            ("a file that is not its sum", pack("p", {**right, "units/B/b.txt": b"x"}, wrong="units/B/b.txt")),
            ("no zip at all", b"PK" + b"x" * 500),
            ("another pack's name inside", pack("q", right))]
    for i, (what, b) in enumerate(bads):
        src = os.path.join(T, f"bad{i:02d}")
        try:
            publish(src, {"p": (b, {})})
        except zipfile.BadZipFile:
            write_list(src, [{"name": "p", "kind": "units", "bytes": len(b), "installed_bytes": 1, "file_count": 1, "sha256": sha(b),
                              "parts": [{"name": "p.fapack.001", "bytes": len(b), "sha256": sha(b), "url": "p.fapack.001"}]}])
        top = program()
        with open(os.path.join(top, "install.cfg"), "w", encoding="utf-8") as f:
            f.write("mine\n")
        whole = tree(T)
        code, text = run(top, "--from", src, "--yes")
        check(code == 5 and "nothing installed" in text and "Traceback" not in text and tree(T) == whole and not os.path.exists("/tmp/evil.txt"),
              f"a bad pack, {what}: refused, nothing written anywhere", f"exit {code}\n{text}")
    # (the list against the parts)
    for what, change, want_code in (
            ("a part changed after the list was made", "part", 3), ("a part cut short", "short", 3), ("the whole pack's sum wrong", "whole", 5),
            ("a part's name that leaves the folder", "name", 2), ("a pack's name that is a path", "packname", 2), ("no list at all", "nolist", 2)):
        src = os.path.join(T, "list_" + change)
        e = publish(src, {"p": (pack("p", {"units/A/a.dds": os.urandom(50000)}), {})})
        part = os.path.join(src, "p.fapack.002")
        with open(part, "rb") as f:
            b = f.read()
        if change == "part":
            with open(part, "wb") as f:
                f.write(b[:100] + bytes([b[100] ^ 1]) + b[101:])
        elif change == "short":
            with open(part, "wb") as f:
                f.write(b[:-1])
        elif change == "whole":
            e[0]["sha256"] = sha(b"")
        elif change == "name":
            e[0]["parts"][1]["name"] = "../p.fapack.002"
        elif change == "packname":
            e[0]["name"] = "../../p"
        write_list(src, e)
        if change == "nolist":
            with open(os.path.join(src, "packs.json"), "w", encoding="utf-8") as f:
                f.write("<html>not found</html>")
        top = program()
        empty = tree(top)
        code, text = run(top, "--from", src, "--yes")
        check(code == want_code and tree(top) == empty and "Traceback" not in text, f"{what}: refused (exit {want_code}), nothing installed",
              f"exit {code}\n{text}")
    # (a pack that is right, and a link the player's folder already has)
    if LINUX:
        src = os.path.join(T, "linked")
        publish(src, {"p": (pack("p", right), {})})
        top, away = program(), os.path.join(T, "away")
        os.makedirs(away)
        os.symlink(away, os.path.join(top, "units"))
        code, text = run(top, "--from", src, "--yes")
        check(code == 5 and tree(away) == {} and "Traceback" not in text, "units/ is a link to another place: refused, nothing written there", text)
        top = program()
        os.chmod(top, 0o555)
        code, text = run(top, "--from", src, "--yes")
        os.chmod(top, 0o755)
        check(code == 1 and "Permission denied" in text and "Traceback" not in text, "a folder that may not be written: a sentence", text)


def test_python():
    """No python3, an old one, one without zlib: each a sentence (get-art.sh alone)."""
    src = os.path.join(T, "good")
    for what, script, word in (("no python3", None, "was not found"),
                               ("an old python3", 'case "$*" in *version_info*) exit 1 ;; -V) echo Python 3.6.9 ;; esac', "Python 3.8 or newer is needed"),
                               ("a python3 without zlib", 'case "$*" in *zipfile*) echo no zlib >&2; exit 1 ;; esac', "lacks a part of its standard library")):
        top = program()
        bin_ = os.path.join(T, "bin" + str(COUNT[0]))
        os.makedirs(bin_)
        for n in ("dirname", "id", "sed", "sh"):
            os.symlink(shutil.which(n), os.path.join(bin_, n))
        if script:
            with open(os.path.join(bin_, "python3"), "w", encoding="utf-8", newline="\n") as f:
                f.write("#!/bin/sh\n" + script + "\n")
            os.chmod(os.path.join(bin_, "python3"), 0o755)
        empty = tree(top)
        code, text = run(top, "--from", src, "--yes", env={"PATH": bin_})
        check(code == 1 and word in text and tree(top) == empty, f"{what}: a clear sentence, nothing done", text)
    code, text = run(top, "--help")
    check(code == 0 and "./get-art.sh --from" in text and "set -eu" not in text, "--help", text)


def main():
    global T
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    T = os.path.join(os.path.abspath(a.out), "art-" + time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(T)
    t0 = time.time()
    src, want = test_good()
    test_net(src, want)
    test_bad()
    if LINUX:
        test_python()
    print(f"TEST done: {len(FAILS)} failed ({len(OKS)} ok) in {time.time() - t0:.1f} s", flush=True)
    sys.exit(min(len(FAILS), 100))


if __name__ == "__main__":
    main()
