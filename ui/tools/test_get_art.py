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
import argparse, hashlib, http.server, importlib.util, io, json, os, shutil, signal, stat, subprocess, sys, threading, time, zipfile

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


def pack(name, files, extra=(), wrong=None, kind="units", more=None):
    """A pack's bytes: files {path: bytes}; extra: entries (ZipInfo or path, bytes) that no list names; wrong: a path whose
    listed sha256 is another file's."""
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("pack.json", json.dumps({"format": "fapack 1", "name": name, "kind": kind, "root": kind, **(more or {})}))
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
        try:
            with zipfile.ZipFile(io.BytesIO(b)) as z:
                size = sum(f["bytes"] for f in json.loads(z.read("pack-files.json"))["files"])
        except (KeyError, zipfile.BadZipFile):
            size = 1
        entries.append({"name": name, "kind": "units", "bytes": len(b), "installed_bytes": size, "file_count": 1, "sha256": sha(b), "parts": parts, **more})
    write_list(folder, entries)
    return entries


def write_list(folder, entries):
    with open(os.path.join(folder, "packs.json"), "w", encoding="utf-8") as f:
        json.dump({"format": "fapack-list 1", "made": "2026-12-22T18:00:00Z", "packs": entries,
                   # (the release's program, for the launcher on Windows: package.py publish --setup; nothing here asks for it)
                   "core": {"setup": "FARemasteredSetup.exe", "commit": "abcdef000002", "date": "2027-01-09", "bytes": 1 << 40, "files": []}}, f)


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
    cut = 0  # (the line breaks after so many bytes of an answer; 0: never; a list: in turn)
    ranges = True  # (False: a server that sends the whole part whatever is asked for)

    def do_GET(self):
        p = os.path.join(self.folder, os.path.basename(self.path))
        if p.endswith("away.json"):
            self.send_response(302)
            self.send_header("Location", "http://example.invalid/packs.json")
            self.end_headers()
            return
        if not os.path.isfile(p):
            self.send_error(404)
            return
        with open(p, "rb") as f:
            b = f.read()
        at = int((self.headers.get("Range") or "bytes=0-")[6:].split("-")[0]) if Slow.ranges else 0
        Slow.asked.append((os.path.basename(p), at))
        self.send_response(206 if at else 200)
        if at:
            self.send_header("Content-Range", f"bytes {at}-{len(b) - 1}/{len(b)}")
        self.send_header("Content-Length", str(len(b) - at))
        self.end_headers()
        try:
            cut = Slow.cut[len(Slow.asked) % len(Slow.cut)] if isinstance(Slow.cut, list) else Slow.cut
            end = min(len(b), at + cut) if cut and not p.endswith("packs.json") else len(b)
            for i in range(at, end, 1 << 18):
                self.wfile.write(b[i:min(i + (1 << 18), end)])
                self.wfile.flush()
                time.sleep(0 if p.endswith(("packs.json", ".001")) else Slow.wait)
            if end < len(b):
                self.close_connection = True
        except OSError:
            pass

    def log_message(self, *a):
        pass


def test_program():
    """A pack that needs a newer program: left out with a word, never beside an older one; taken with the newer."""
    src = os.path.join(T, "ahead")
    new = {"units/UEL0009/a.txt": b"new"}
    need = {"format": "fapack 3", "needs_program": 12}
    publish(src, {"uef": (pack("uef", {"units/UEL0001/a.txt": b"old"}), {}), "new": (pack("new", new, more=need), {"needs_program": 12}),
                  "over": (pack("over", {"units/UEL0008/a.txt": b"over"}), {"requires": ["new"]})})
    hidden = os.path.join(T, "ahead_hidden")  # (a list that does not say it: the pack itself does)
    publish(hidden, {"new": (pack("new", new, more=need), {})})

    def numbered(n):
        top = program()
        p = os.path.join(top, "manifest.json")
        with open(p, encoding="utf-8") as f:
            m = json.load(f)
        with open(p, "w", encoding="utf-8") as f:
            json.dump({**m, **({} if n is None else {"program": n})}, f)
        return top
    for n in (None, 11):
        top = numbered(n)
        code, text = run(top, "--from", src, "--yes")
        t = tree(top)
        check(code == 0 and "units/UEL0001/a.txt" in t and "units/UEL0009/a.txt" not in t and "units/UEL0008/a.txt" not in t and "new: needs a newer FA Remastered" in text
              and "over: needs a newer FA Remastered" in text, f"program {n}: what needs 12 is left out and named, the rest taken", text)
        before = tree(top)
        code, text = run(top, "--from", src, "--only", "over", "--yes")
        check(code != 0 and "over: needs a newer FA Remastered" in text and tree(top) == before, f"program {n}: asked for by name: refused, nothing done", text)
        code, text = run(top, "--from", hidden, "--yes")
        check(code != 0 and "needs a newer FA Remastered than the one here" in text and art(tree(top)) == art(before), f"program {n}: a list that hides it: the pack itself is refused", text)
    top = numbered(12)
    code, text = run(top, "--from", src, "--yes")
    with open(os.path.join(top, "packs", "new.json"), encoding="utf-8") as f:
        rec = json.load(f)
    check(code == 0 and "units/UEL0009/a.txt" in tree(top) and "units/UEL0008/a.txt" in tree(top) and rec["format"] == "fapack 2" and rec["needs_program"] == 12,
          "program 12: all taken; the record is of form 2 and keeps the number", text)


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
    # (a line that breaks more often than an attempt is repeated, a few megabytes each time: it goes on to the end)
    long = os.urandom(20_000_000)
    folder, Slow.folder = Slow.folder, os.path.join(T, "long")
    publish(Slow.folder, {"long": (pack("long", {"units/LONG/a.dds": long}), {})}, part=30_000_000)
    Slow.cut, Slow.asked, top = 2_500_000, [], program()
    code, text = run(top, "--from", at, "--yes")
    asked = [i for n, i in Slow.asked if n.endswith(".001")]
    check(code == 0 and tree(top).get("units/LONG/a.dds") == sha(long) and len(asked) >= 8 and asked == sorted(asked), f"a line that breaks {len(asked) - 1} times, "
          "2.5 MB each: the part is whole", text)
    # (the same with a part from an earlier run that is longer than this list's: emptied, and it goes on to the end as well)
    Slow.asked, top = [], program()
    os.makedirs(os.path.join(top, "packs", "download"))
    with open(os.path.join(top, "packs", "download", "long.fapack.001.partial"), "wb") as f:
        f.truncate(os.path.getsize(os.path.join(Slow.folder, "long.fapack.001")) + 1)
    code, text = run(top, "--from", at, "--yes")
    check(code == 0 and tree(top).get("units/LONG/a.dds") == sha(long), "the same over a leftover that is longer than the part", text)
    # (one that brings next to nothing each time: given up after the sixth attempt, as before)
    Slow.cut, Slow.asked, top = 100_000, [], program()
    code, text = run(top, "--from", at, "--yes")
    check(code == 3 and "gave up after 6 attempts" in text and len([1 for n, _ in Slow.asked if n.endswith(".001")]) == 6 and "units/LONG/a.dds" not in tree(top),
          "a line that brings next to nothing: given up after six attempts", text)
    # (no Range, and the line breaks sooner and later in turn: it begins at zero each time and never gets further)
    Slow.cut, Slow.ranges, Slow.asked, top = [2_000_000, 5_000_000], False, [], program()
    code, text = run(top, "--from", at, "--yes")
    asked = len([1 for n, _ in Slow.asked if n.endswith(".001")])
    check(code == 3 and "gave up after 6 attempts" in text and asked <= 14, f"a server without Range on a line that breaks: given up ({asked} attempts)", text)
    Slow.cut, Slow.folder, Slow.ranges = 0, folder, True
    if LINUX:  # (a signal to a child's group is Linux's way; parts of 11 MB, so that a signal falls inside one)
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
    # (the list leads away from https or this PC; a letter beyond ASCII in the address)
    top = program()
    empty = tree(top)
    code, text = run(top, "--from", at.replace("packs.json", "away.json"), "--yes")
    check(code == 2 and "not https" in text and tree(top) == empty, "a list that leads on to a plain http address: refused", text)
    code, text = run(top, "--from", at.replace("packs.json", "\u00fcber/packs.json"), "--list")
    check(code == 0 and "Room needed" in text, "an address with a letter beyond ASCII", text)
    server.shutdown()
    server.server_close()


def test_beside():
    """packs.json on this PC and its parts not, or not all (GitHub issue 39): what is missing comes from the list's own place on
    the net, or from its part's own address; what is there is taken there. No list at all: this version's own."""
    files = {n: {f"units/{n.upper()}/a.dds": os.urandom(50_000)} for n in ("new", "old")}
    net = os.path.join(T, "release")
    publish(net, {n: (pack(n, f), {}) for n, f in files.items()})
    want = {p: sha(b) for f in files.values() for p, b in f.items()}
    Slow.folder, Slow.wait, Slow.cut, Slow.asked = net, 0.0, 0, []
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Slow)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    place = f"http://127.0.0.1:{server.server_port}/"
    with open(os.path.join(net, "packs.json"), encoding="utf-8") as f:
        doc = json.load(f)
    for q in doc["packs"][1]["parts"]:  # (a pack that stayed as it was: at an earlier release's address)
        q["url"] = place + "v1.0/" + q["name"]
    parts = [q["name"] for p in doc["packs"] for q in p["parts"]]
    check(len(parts) >= 6, "the test's packs have several parts each")

    def here(name, have, **more):
        folder = os.path.join(T, name)
        os.makedirs(folder)
        for n in have:
            shutil.copyfile(os.path.join(net, n), os.path.join(folder, n))
        with open(os.path.join(folder, "packs.json"), "w", encoding="utf-8") as f:
            json.dump({**doc, **more}, f)
        return folder

    def get(top, *args):
        Slow.asked = []
        code, text = run(top, *args, "--yes")
        return code, text, sorted({n for n, _ in Slow.asked}), {k: v for k, v in tree(top).items() if k.startswith("units/") and v != "folder"} == want
    at = {"at": place + "packs.json"}
    code, text, asked, whole = get(program(), "--from", here("list alone", [], **at))
    check(code == 0 and whole and asked == sorted(parts), "the list alone in its folder: every part from the net", text)
    folder = here("list and all", parts, **at)
    before = tree(folder)
    code, text, asked, whole = get(program(), "--from", folder)
    check(code == 0 and whole and not asked and "nothing is downloaded" in text and tree(folder) == before,
          "every part beside the list: nothing from the net, also of packs with an address of their own; the folder as it was", text)
    folder = here("list and some", [parts[0], parts[-1]], **at)
    with open(os.path.join(folder, parts[1]), "wb") as f:  # (a browser's download that broke off)
        f.write(b"half")
    before = tree(folder)
    code, text, asked, whole = get(program(), "--from", folder)
    check(code == 0 and whole and asked == sorted(parts[1:-1]) and tree(folder) == before, "some parts beside the list, one of them half: the others and that one from the net", text)
    top = program()
    code, text, asked, whole = get(top, "--from", folder)
    left = [k for k in tree(top) if k.startswith("packs/") and not k.endswith(".json")]
    check(code == 0 and not left, "no downloaded part is left behind", str(left))
    top = program()
    shutil.copyfile(os.path.join(here("beside the program", [], **at), "packs.json"), os.path.join(top, "packs.json"))
    code, text, asked, whole = get(top)
    check(code == 0 and whole and asked == sorted(parts), "the list beside get-art.sh, no --from (the issue's own case): every part from the net", text)
    top = program()
    with open(os.path.join(top, "manifest.json"), encoding="utf-8") as f:
        own = {**json.load(f), "list": place + "packs.json"}
    with open(os.path.join(top, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(own, f)
    Slow.asked = []
    code, text = run(top, answer="n\n")
    check(code == 1 and place + "packs.json" in text and "Get them now?" in text and [n for n, _ in Slow.asked] == ["packs.json"], "no list, no --from: this version's own is asked for, its address said, and then the question", text)
    code, text, asked, whole = get(top)
    check(code == 0 and whole and asked == sorted(parts + ["packs.json"]), "the same with yes: every part from the net", text)
    for name, more, word in (("a list of before", {}, "the address of packs.json"), ("one of before, a new program", own, place + "packs.json")):
        top = program()
        if more:
            with open(os.path.join(top, "manifest.json"), "w", encoding="utf-8") as f:
                json.dump(more, f)
        empty = tree(top)
        code, text = run(top, "--from", here(name, []), answer="y\n")
        check(code == 3 and "--from" in text and word in text and "Get them now?" not in text and tree(top) == empty, f"{name}, which names no place: said before the question, with what works", text)
    # (an earlier release's part of the same name and size, as the first ones of a large pack are; or a damaged one)
    wrong = [parts[0], parts[-1]]
    for name, more in (("other parts", at), ("other parts, no place", {})):
        folder = here(name, parts, **more)
        for n in wrong:
            with open(os.path.join(folder, n), "r+b") as f:
                f.write(b"XXXX")
        before = tree(folder)
        top = program()
        code, text, asked, whole = get(top, "--from", folder)
        left = [k for k in tree(top) if k.startswith("packs/") and not k.endswith(".json")]
        if more:
            check(code == 0 and whole and asked == sorted(wrong) and not left and tree(folder) == before and "another release's" in text,
                  "parts of the right size that are not the list's: the right ones downloaded, those left as they are, no download left behind", text)
            Slow.folder = os.path.join(T, "nothing here")
            top = program()
            code, text, asked, whole = get(top, "--from", folder)
            check(code == 3 and wrong[0] in text and not any(k.startswith("units/NEW") for k in tree(top)) and tree(folder) == before, "the same and the net does not have them either: not installed, the part named", text)
            Slow.folder = net
        else:
            check(code == 3 and not asked and not any(k.startswith("units/NEW") for k in tree(top)) and tree(folder) == before, "the same with a list that names no place: not installed", text)
    folder = here("old list, half a part", parts[:2])
    with open(os.path.join(folder, parts[1]), "r+b") as f:
        f.truncate(9)
    top = program()
    empty = tree(top)
    code, text = run(top, "--from", folder, answer="y\n")
    check(code == 3 and parts[1] in text and "Get them now?" not in text and tree(top) == empty, "a list that names no place and half a part: said before the question", text)
    code, text = run(top, "--from", folder, "--list")
    check(code == 0 and "unpacked" in text and "Put them there" in text and "nothing is downloaded" not in text and tree(top) == empty, "the same with --list: the whole table, and what is missing", text)
    for bad in ("http://example.invalid/packs.json", "ftp://example.invalid/x", "https://", 5, "http://["):
        code, text, asked, whole = get(program(), "--from", here(f"bad place {COUNT[0]}", [], at=bad))
        check(code == 2 and not asked and "Traceback" not in text, f"a list whose own address is {bad!r}: refused", text)
    server.shutdown()


def listed_wrong(name, text):
    """A pack with one of its own lists replaced."""
    out = io.BytesIO()
    with zipfile.ZipFile(io.BytesIO(pack("p", {"units/A/a.txt": b"right"}))) as z, zipfile.ZipFile(out, "w") as w:
        for m in z.infolist():
            w.writestr(m.filename, text if m.filename == name else z.read(m))
    return out.getvalue()


def test_kept():
    """What is there already: damaged files, full textures through an update, files of the player's own, other case, links."""
    src = os.path.join(T, "kept")
    a = {"units/A/a.txt": b"right" * 100, "units/B/b.txt": b"b"}
    publish(src, {"p": (pack("p", a), {})})
    top = program()
    run(top, "--from", src, "--yes")
    at = os.path.join(top, "units", "A", "a.txt")
    os.makedirs(os.path.join(top, "maps", "mine"))
    with open(os.path.join(top, "maps", "mine", "keep"), "w") as f:
        f.write("mine")
    code, text = run(top, "--check")
    check(code == 0 and "maps/mine/keep (no fault" in text and "Everything is right" in text, "--check: a map of the player's own is no fault", text)
    with open(at, "r+b") as f:
        f.write(b"WRONG")
    code, text = run(top, "--check")
    check(code == 1 and "--again --only p" in text, "--check: a damaged file, and what puts it right", text)
    code, text = run(top, "--from", src, "--again", "--only", "p", "--yes")
    check(code == 0 and tree(top)["units/A/a.txt"] == sha(a["units/A/a.txt"]) and run(top, "--check")[0] == 0, "--again puts it right", text)
    os.replace(at, os.path.join(T, "gone.txt"))
    code, text = run(top, "--from", src, "--yes")
    check(code == 0 and os.path.isfile(at) and os.path.isfile(os.path.join(top, "maps", "mine", "keep")), "a missing file is seen without --again", text)
    if LINUX:
        for have, what in (("Units", "a folder"), ("units/A/A.TXT", "a file")):
            top = program()
            os.makedirs(os.path.dirname(os.path.join(top, have)) if what == "a file" else os.path.join(top, have))
            if what == "a file":
                with open(os.path.join(top, have), "w") as f:
                    f.write("mine")
            before = tree(top)
            code, text = run(top, "--from", src, "--yes")
            check(code == 5 and "other upper and lower case" in text and tree(top) == before, f"{what} in other case is there: refused, nothing written", text)
        for link in ("packs", "packs/p.json", "packs/download", "units/A", "units/A/a.txt"):
            top, away = program(), os.path.join(T, f"away_{COUNT[0]}")
            os.makedirs(away)
            with open(os.path.join(away, "mine.txt"), "w") as f:
                f.write("mine")
            os.makedirs(os.path.dirname(os.path.join(top, link)), exist_ok=True)
            os.symlink(away if "." not in link else os.path.join(away, "mine.txt"), os.path.join(top, link))
            before, outside = tree(top), tree(away)
            code, text = run(top, "--from", src, "--yes")
            check(code == 5 and "is a link to another place" in text and tree(away) == outside and tree(top) == before, f"{link} is a link: refused", text)
        # (the names of unfinished files: what lies there goes, never what a link points to)
        top, away = program(), os.path.join(T, "away_tmp")
        os.makedirs(away)
        for n, at in (("one", "units/A/a.txt.fapart"), ("two", "packs/p.json.new")):
            with open(os.path.join(away, n), "w") as f:
                f.write("mine")
            os.makedirs(os.path.dirname(os.path.join(top, at)), exist_ok=True)
            os.symlink(os.path.join(away, n), os.path.join(top, at))
        outside = tree(away)
        code, text = run(top, "--from", src, "--yes")
        t = tree(top)
        check(code == 0 and tree(away) == outside and t["units/A/a.txt"] == sha(a["units/A/a.txt"]) and not any(k.endswith((".fapart", ".new")) for k in t),
              "links under the names of unfinished files: gone, what they point to untouched", text)
        link = os.path.join(T, "link to it.sh")
        os.symlink(os.path.join(top, "get-art.sh"), link)
        r = subprocess.run(["sh", link, "--from", src], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        check(r.returncode == 0 and b"there already" in r.stdout, "started through a link", r.stdout.decode())
        r = subprocess.run(["sh", "-c", 'exec sh "$0" --from "$1" --again <&-', os.path.join(top, "get-art.sh"), src], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        check(r.returncode == 1 and b"Nothing done" in r.stdout, "nobody there to answer: nothing done", r.stdout.decode())


def test_dropped():
    """An update takes away what the pack's new version no longer has, and nothing else."""
    def put(path, b):
        with open(os.path.join(top, *path.split("/")), "wb") as f:
            f.write(b)

    def maps(name, files):
        src = os.path.join(T, name)
        publish(src, {"m": (pack("m", files, kind="maps"), {"kind": "maps"}), "o": (pack("o", other, kind="maps"), {"kind": "maps"})})
        return src

    other = {"maps/M3/shared.json": b"both"}
    a = {"maps/M1/ground.json": b"one", "maps/M1/overlay/materials.json": b"old", "maps/M1/overlay/deep/x.json": b"x", "maps/M1/mine.json": b"was ours",
         "maps/M2/only.json": b"two", "maps/M3/shared.json": b"both"}
    b = {"maps/M1/ground.json": b"new", "maps/M1/look.json": b"look"}
    one, two = maps("drop1", a), maps("drop2", b)
    top = program()
    run(top, "--from", one, "--yes")
    put("maps/M1/overlay/own.txt", b"the player's")
    put("maps/M1/mine.json", b"changed by the player")
    code, text = run(top, "--from", two, "--yes")
    want = {**b, **other, "maps/M1/overlay/own.txt": b"the player's", "maps/M1/mine.json": b"changed by the player"}
    got = {k: v for k, v in tree(top).items() if k.startswith("maps/")}
    check(code == 0 and {k: v for k, v in got.items() if k in want} == {k: sha(v) for k, v in want.items()} and not [k for k in got if k.endswith((".json", ".txt")) and k not in want],
          "an update removes what the pack no longer has; the player's file, a changed one and another pack's stay", text + str(sorted(got)))
    check("3 files this version no longer has removed" in text and "mine.json is no longer part of it and was changed here: left" in text, "and says so", text)
    check(not os.path.exists(os.path.join(top, "maps", "M2")) and not os.path.exists(os.path.join(top, "maps", "M1", "overlay", "deep"))
          and os.path.isdir(os.path.join(top, "maps", "M1", "overlay")), "the folders it emptied are gone, the others stay", text)
    code, text = run(top, "--check")
    check(code == 0 and "missing 0, changed 0, not listed 2, records disagreeing 0" in text, "--check: right, the two files of the player's named", text)
    code, text = run(top, "--from", one, "--yes")
    check(code == 0 and "maps/M1/look.json" not in tree(top) and tree(top)["maps/M1/ground.json"] == sha(b"one"), "back to the older list: the newer files go too", text)
    with open(os.path.join(top, "packs", "o.json"), "w") as f:
        f.write("{")
    code, text = run(top, "--from", two, "--only", "m", "--yes")
    check(code == 0 and "maps/M2/only.json" in tree(top) and "are left here" in text, "another pack's record unreadable: nothing is removed, and it is said", text)


def test_full():
    """Base and full textures (format 2, made by package.py's own rules here by hand): an update keeps them full."""
    head = b"DDS " + b"h" * 124

    def made(version):
        big, small = version * 4096, version.upper() * 1000
        full, low = head + big + small, b"DDS " + b"r" * 124 + small
        n = "units/A/a.dds"

        def z(info, files, blobs):
            out = io.BytesIO()
            with zipfile.ZipFile(out, "w") as w:
                w.writestr("pack.json", json.dumps({"format": "fapack 2", "kind": "units", "root": "units", **info}))
                for p, b in blobs.items():
                    w.writestr(p, b)
                w.writestr("pack-files.json", json.dumps({"files": files}))
            return out.getvalue()
        base = z({"name": "p"}, [{"path": n, "bytes": len(low), "sha256": sha(low), "reduced": {
            "full_bytes": len(full), "full_sha256": sha(full), "hd_pack": "p-hd"}}], {n: low})
        # (the record names the hd pack from pack.json)
        base = z({"name": "p", "hd_pack": "p-hd"}, json.loads(zipfile.ZipFile(io.BytesIO(base)).read("pack-files.json"))["files"], {n: low})
        blob = head + big
        hd = z({"name": "p-hd", "group": "hd", "base": "p"}, [{"path": n + ".fatop", "top_of": n, "bytes": len(blob), "sha256": sha(blob), "header_bytes": 128,
               "reduced_bytes": len(low), "reduced_sha256": sha(low), "full_bytes": len(full), "full_sha256": sha(full)}], {n + ".fatop": blob})
        src = os.path.join(T, "full_" + version.decode())
        entries = publish(src, {"p": (base, {}), "p-hd": (hd, {"group": "hd", "base": "p", "requires": ["p"], "optional": True})})
        entries[1]["installed_bytes"] = len(full)
        write_list(src, entries)
        return src, sha(full), sha(low)
    one, two = made(b"v"), made(b"w")
    top = program()
    got = lambda: tree(top)["units/A/a.dds"]
    code, text = run(top, "--from", one[0], "--yes")
    check(code == 0 and got() == one[2], "without --full: the standard texture", text)
    code, text = run(top, "--from", one[0], "--full", "--yes")
    check(code == 0 and got() == one[1] and run(top, "--check")[0] == 0, "--full on top: the full one", text)
    code, text = run(top, "--from", two[0], "--yes")
    check(code == 0 and got() == two[1] and "p-hd" in text and run(top, "--check")[0] == 0, "an update without --full keeps the full textures, and says it takes them", text)
    code, text = run(top, "--from", two[0], "--again", "--only", "p", "--yes")
    check(code == 0 and got() == two[1], "the base taken again: its full textures too", text)
    entries = json.load(open(os.path.join(one[0], "packs.json"), encoding="utf-8"))["packs"]
    write_list(one[0], entries[:1])
    code, text = run(top, "--from", one[0], "--yes")
    check(code == 0 and got() == one[2] and "goes back to the standard" in text, "a list without the full ones: said, and standard", text)


def client():
    spec = importlib.util.spec_from_file_location("fapack_under_test", os.path.join(TOOLS, "fapack.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    m.PREFIX = ""
    return m


def test_moments():
    """What happens only at one moment: a stop while the files get their names, a part changed while it is read, a full drive."""
    src = os.path.join(T, "moments")
    a = {f"units/A/{i}.txt": bytes([65 + i]) * 3000 for i in range(6)}
    p = publish(src, {"p": (pack("p", a), {})})[0]
    real, listed = os.replace, os.path.join(src, "packs.json")

    def attempt(m, top):
        os.makedirs(os.path.join(top, "packs", "download"), exist_ok=True)
        try:
            m.fetch_pack(p, listed, top, os.path.join(top, "packs", "download"), False, True)
            return "done"
        except m.FetchError as e:
            return e
        except KeyboardInterrupt:
            return "stopped"
        finally:
            os.replace = real
    m, top, n = client(), program(), [0]

    def stop(x, y):
        n[0] += 1
        if n[0] == 3:
            signal.raise_signal(signal.SIGINT)
        real(x, y)
    os.replace = stop
    r, t = attempt(m, top), tree(top)
    check(r == "stopped" and all(t.get(k) == sha(b) for k, b in a.items()) and "packs/p.json" in t and not any(k.endswith((".fapart", ".new")) for k in t),
          "Ctrl+C while the files get their names: they all get them, and the record, then it stops", str(r))
    top, n[0] = program(), 0

    def fails(x, y):
        n[0] += 1
        if n[0] == 3:
            raise PermissionError(13, "Permission denied")
        real(x, y)
    os.replace = fails
    r, t = attempt(m, top), tree(top)
    check("only a part of its files" in str(r) and "packs/p.json" not in t and not any(k.endswith(".fapart") for k in t),
          "a rename that fails: said, no record, no unfinished file left", str(r))
    r, t = attempt(m, top), tree(top)
    check(r == "done" and all(t.get(k) == sha(b) for k, b in a.items()), "started again: whole", str(r))
    top, before = program(), m.install_from_parts
    empty = art(tree(top))
    part = p["parts"][0]["name"]
    with open(os.path.join(src, part), "rb") as f:
        right = f.read()

    def swapped(*k, **kw):
        with open(os.path.join(src, part + ".other"), "wb") as f:
            f.write(pack("p", {k2: b.lower() for k2, b in a.items()}))
        real(os.path.join(src, part + ".other"), os.path.join(src, part))
        return before(*k, **kw)
    m.install_from_parts = swapped
    r = attempt(m, top)
    m.install_from_parts = before
    with open(os.path.join(src, part), "wb") as f:
        f.write(right)
    check("was changed while it was read" in str(r) and art(tree(top)) == empty, "a part changed after its check: refused, nothing installed", str(r))
    top, plain_new = program(), m.new_file
    empty = art(tree(top))

    def full(path):
        raise OSError(28, "No space left on device")
    m.new_file = full
    r = attempt(m, top)
    m.new_file = plain_new
    check(getattr(r, "code", 0) == 4 and "no room left" in str(r) and art(tree(top)) == empty, "a full drive while it unpacks: exit 4, said, nothing installed", str(r))
    if LINUX:
        import fcntl
        top = program()
        fd = os.open(top, os.O_RDONLY)
        fcntl.flock(fd, fcntl.LOCK_EX)
        code, text = run(top, "--from", src, "--yes")
        os.close(fd)
        check(code == 1 and "running already" in text, "a second run for the same folder: said, nothing done", text)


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
            ("a folder and a file of one name", pack("p", {**right, "units/A/a.txt/b.txt": b"x"})),
            ("a name kept for unfinished files", pack("p", {**right, "units/A/b.txt.fapart": b"x", "units/A/b.txt": b"y"})),
            ("its pack.json is a list", listed_wrong("pack.json", "[1]")),
            ("its kind is a list", listed_wrong("pack.json", '{"format": "fapack 1", "name": "p", "kind": ["units"], "root": "units"}')),
            ("two folders of one name in other case", pack("p", {**right, "units/a/b.txt": b"x"})),
            ("no zip at all", b"PK" + b"x" * 500),
            ("another pack's name inside", pack("q", right))]
    for i, (what, b) in enumerate(bads):
        src = os.path.join(T, f"bad{i:02d}")
        publish(src, {"p": (b, {})})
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
            ("the unpacked size wrong", "size", 5), ("a size beyond all bounds", "huge", 2), ("a kind that is a list", "kind", 2),
            ("a part's address that is none", "url", 2), ("a part's address with a zero", "zero", 2), ("lists in lists without end", "deep", 2),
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
        elif change in ("size", "huge"):
            e[0]["installed_bytes"] = 0 if change == "size" else 10 ** 400
        elif change == "kind":
            e[0]["kind"] = ["units"]
        elif change in ("url", "zero"):
            e[0]["parts"][1]["url"] = "http://[" if change == "url" else "a%00b"
        elif change == "packname":
            e[0]["name"] = "../../p"
        write_list(src, e)
        if change == "deep":
            with open(os.path.join(src, "packs.json"), "w", encoding="utf-8") as f:
                f.write("[" * 200000)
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
    test_program()
    src, want = test_good()
    test_net(src, want)
    test_beside()
    test_kept()
    test_dropped()
    test_full()
    test_moments()
    test_bad()
    if LINUX:
        test_python()
    print(f"TEST done: {len(FAILS)} failed ({len(OKS)} ok) in {time.time() - t0:.1f} s", flush=True)
    sys.exit(min(len(FAILS), 100))


if __name__ == "__main__":
    main()
