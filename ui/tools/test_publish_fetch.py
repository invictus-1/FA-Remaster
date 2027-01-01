#!/usr/bin/env python3
"""test_publish_fetch.py - the test of `package.py publish` and `package.py fetch` against `pack_server.py`.

    py ui/tools/test_publish_fetch.py --out <folder>                       the synthetic test (a few MB, about a minute)
    py ui/tools/test_publish_fetch.py --out <folder> --real <pack.fapack> [--real-part-bytes N]
                                                                           ONE real-size run of that pack instead

Each run makes a new folder <out>/test-<date-time> (or <out>/real-<date-time>) and writes only there; nothing is
deleted (the folder may be removed by hand). It builds small packs with `package.py pack` from made-up folders,
publishes them in parts, serves them on 127.0.0.1 with pack_server.py (the servers are this test's own processes,
stopped by their ids also when a check fails) and fetches them. Prints "ok" / "FAIL" lines and
"TEST done: N failed (M ok)"; the exit code is the number of failures.

"Nothing half-installed" (a fetch that fails): every file below the install folder outside packs/download/ is as it
was before (same names, sizes and sha256: an older version of the pack stays whole), no packs/<name>.json is written
or changed, no <file>.fapart is left anywhere, and the failed part's .partial is gone from the download folder.
"""
import argparse, ctypes, hashlib, json, os, random, re, shutil, subprocess, sys, time, zipfile

TOOLS = os.path.abspath(os.path.dirname(__file__))
PKG = os.path.join(TOOLS, "package.py")
SRV = os.path.join(TOOLS, "pack_server.py")
MiB = 1024 * 1024
GiB = 1024 * MiB

OKS, FAILS = [], []
SERVERS = []
T = None


def check(cond, what):
    if cond:
        OKS.append(what)
        print("ok   " + what, flush=True)
    else:
        FAILS.append(what)
        print("FAIL " + what, flush=True)
    return cond


def note(text):
    print("     " + text, flush=True)


def mk(*parts):
    p = os.path.join(T, *parts)
    os.makedirs(p, exist_ok=True)
    return p


RUNS = [0]


def pkg(*args, env=None):
    """package.py with these arguments: (exit code, its output); the output also saved under logs/."""
    RUNS[0] += 1
    e = dict(os.environ)
    e.update(env or {})
    r = subprocess.run([sys.executable, "-X", "utf8", PKG, *args], capture_output=True, text=True, encoding="utf-8",
                       errors="replace", env=e)
    out = r.stdout + r.stderr
    with open(os.path.join(mk("logs"), f"run{RUNS[0]:03d}.txt"), "w", encoding="utf-8") as f:
        f.write(" ".join(args) + "\n\n" + out)
    return r.returncode, out


class Server:
    """pack_server.py on a folder, this test's own process; stop() by its id (also at the end, whatever happened)."""
    n = 0

    def __init__(self, folder, *flags):
        Server.n += 1
        self.port_file = os.path.join(mk("logs"), f"srv{Server.n}.port")
        self.log = os.path.join(mk("logs"), f"srv{Server.n}.log")
        out = open(os.path.join(mk("logs"), f"srv{Server.n}.out"), "w")
        self.p = subprocess.Popen([sys.executable, SRV, "--folder", folder, "--port", "0", "--port-file", self.port_file,
                                   "--log", self.log, *flags], stdout=out, stderr=subprocess.STDOUT)
        SERVERS.append(self)
        t0 = time.time()
        # (the server renames the file into place: on a busy PC a read can meet it mid-rename (PermissionError) or
        # empty; seen twice on 2026-11-28, so the read itself is retried)
        self.port = 0
        while not self.port:
            try:
                with open(self.port_file) as f:
                    self.port = int(f.read())
            except (OSError, ValueError):
                if self.p.poll() is not None or time.time() - t0 > 30:
                    raise RuntimeError(f"pack_server did not start ({flags})")
                time.sleep(0.05)
        self.base = f"http://127.0.0.1:{self.port}"

    def url(self, name="packs.json"):
        return f"{self.base}/{name}"

    def lines(self):
        """The log as (method, path, range, status, sent)."""
        out = []
        if os.path.isfile(self.log):
            with open(self.log, encoding="utf-8") as f:
                for line in f:
                    m = re.match(r"\S+ (\S+) (\S+) range=(\S+) status=(\d+) sent=(\d+)", line)
                    if m:
                        out.append((m.group(1), m.group(2), m.group(3), int(m.group(4)), int(m.group(5))))
        return out

    def stop(self):
        if self.p.poll() is None:
            self.p.terminate()  # (this test's own server, by its process)
            try:
                self.p.wait(10)
            except subprocess.TimeoutExpired:
                self.p.kill()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.stop()


def sha_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while True:
            b = f.read(4 * MiB)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def tree(folder, skip=("packs/",)):
    """Every file below a folder -> (size, sha256), paths with "/", leaving out those under `skip`."""
    out = {}
    for base, dirs, files in os.walk(folder):
        for n in files:
            p = os.path.join(base, n)
            rel = os.path.relpath(p, folder).replace(os.sep, "/")
            if any(rel.startswith(s) for s in skip):
                continue
            out[rel] = (os.path.getsize(p), sha_file(p))
    return out


def record(folder, name):
    p = os.path.join(folder, "packs", name + ".json")
    if not os.path.isfile(p):
        return None
    with open(p, encoding="utf-8") as f:
        r = json.load(f)
    return {k: v for k, v in r.items() if k not in ("installed", "pack_sha256")}


def same_install(got, ref, name, what):
    """A fetched install equals unpack's of the same pack: every file (size, sha256) and the record (but its time)."""
    a, b = tree(got), tree(ref)
    diff = sorted(set(a) ^ set(b)) + sorted(k for k in set(a) & set(b) if a[k] != b[k])
    ok = check(not diff and len(a) > 0, f"{what}: {len(a)} files equal unpack's file by file (size + sha256)")
    if diff:
        note(f"differ: {diff[:5]}")
    check(record(got, name) == record(ref, name) and record(got, name) is not None,
          f"{what}: packs/{name}.json equals unpack's (but its time; plus pack_sha256)")
    return ok


def write_rand(path, n, seed):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(random.Random(seed).randbytes(n))


def make_maps(top, map_name, sizes, seed):
    d = os.path.join(top, map_name)
    write_rand(os.path.join(d, f"{map_name}.scmap"), sizes[0], seed)
    write_rand(os.path.join(d, f"{map_name}_decor.bin"), sizes[1], seed + 1)
    write_rand(os.path.join(d, "env", "sky.dds"), 70_000, seed + 2)
    with open(os.path.join(d, f"{map_name}_scenario.lua"), "w", newline="\n") as f:
        f.write(f"ScenarioInfo = {{ map = '/maps/{map_name}/{map_name}.scmap' }}\n")
    with open(os.path.join(d, "empty.txt"), "w") as f:
        pass
    # (every pack of map files carries its licence record, package.py maps_licences, 2026-12-16)
    files = {}
    for r, _, names in os.walk(d):
        for n in names:
            files[os.path.relpath(os.path.join(r, n), d).replace("\\", "/")] = {"licence": "own", "source": "test", "original_derived": False}
    with open(os.path.join(d, "LICENCES.json"), "w") as f:
        json.dump({"files": files}, f)


def make_pack(kind, src, out, extra=()):
    code, text = pkg("pack", "--kind", kind, "--from", src, "--out", out, *extra)
    if code != 0:
        raise RuntimeError(f"package.py pack failed: {text[-800:]}")
    return out


def craft_pack(path, name, files, listed=None):
    """A pack made by hand (for the refusals): pack.json first, the files, pack-files.json last; `listed` replaces
    the sha256 of the files named in it."""
    info = {"format": "fapack 1", "name": name, "kind": "maps", "root": "maps", "made": "test", "commit": "test",
            "file_count": len(files), "bytes": sum(len(b) for b in files.values()), "compression": "stored",
            "maps_licence_checked": True}
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("pack.json", json.dumps(info))
        lst = []
        for n, b in files.items():
            z.writestr(n, b)
            lst.append({"path": n, "bytes": len(b), "sha256": (listed or {}).get(n, hashlib.sha256(b).hexdigest())})
        z.writestr("pack-files.json", json.dumps({"name": name, "files": lst}))
    return path


def snapshot(folder):
    """Every file below a folder but the download folder -> (size, sha256): the "nothing half-installed" check."""
    return tree(folder, skip=("packs/download/",))


def fapart_left(folder):
    return [os.path.join(b, n) for b, _, fs in os.walk(folder) for n in fs if n.endswith(".fapart")]


def files_in(folder):
    return sorted(os.listdir(folder)) if os.path.isdir(folder) else []


def part_lines(srv, part):
    return [l for l in srv.lines() if l[1].endswith("/" + part) or ("name=" + part) in l[1]]


# ---- the synthetic test -----------------------------------------------------------------------------------------

def synthetic():
    src = mk("src")
    make_maps(os.path.join(src, "maps_v1"), "testmap", (2_600_000, 1_900_000), 11)
    make_maps(os.path.join(src, "maps_v1"), "testmap2", (300_000, 120_000), 21)
    # (v2: the same files, the decor changed and shorter, so the pack has one part fewer)
    make_maps(os.path.join(src, "maps_v2"), "testmap", (2_600_000, 700_000), 11)
    shutil.copytree(os.path.join(src, "maps_v1", "testmap2"), os.path.join(src, "maps_v2", "testmap2"))
    with open(os.path.join(src, "maps_v2", "testmap", "testmap_decor.bin"), "r+b") as f:
        f.write(b"version two")
    make_maps(os.path.join(src, "maps_opt"), "optmap", (200_000, 50_000), 31)
    u = os.path.join(src, "units", "TST0001", "export", "moho64")
    write_rand(os.path.join(u, "TST0001_lod0.scm"), 1_300_000, 41)
    write_rand(os.path.join(u, "TST0001_albedo.dds"), 700_000, 42)
    with open(os.path.join(src, "MODS.json"), "w") as f:
        json.dump({"mods": {}}, f)
    packs = mk("packs")
    p_maps = make_pack("maps", os.path.join(src, "maps_v1"), os.path.join(packs, "maps-t.fapack"))
    p_maps2 = make_pack("maps", os.path.join(src, "maps_v2"), os.path.join(mk("packs", "v2"), "maps-t.fapack"))
    p_opt = make_pack("maps", os.path.join(src, "maps_opt"), os.path.join(packs, "opt-t.fapack"))
    p_units = make_pack("units", os.path.join(src, "units"), os.path.join(packs, "units-t.fapack"),
                        ("--mods-json", os.path.join(src, "MODS.json")))
    # (unpack's installs: what every fetch is compared with)
    refs = {}
    for key, pack in (("maps", p_maps), ("maps2", p_maps2), ("units", p_units), ("opt", p_opt)):
        refs[key] = mk("ref", key)
        code, text = pkg("unpack", "--pack", pack, "--into", refs[key])
        assert code == 0, text
    part = MiB
    sz = {k: os.path.getsize(v) for k, v in (("maps", p_maps), ("maps2", p_maps2), ("units", p_units), ("opt", p_opt))}
    note(f"packs: maps-t {sz['maps']} bytes, maps-t v2 {sz['maps2']}, units-t {sz['units']}, opt-t {sz['opt']}; parts of {part}")

    # -- publish
    pub = mk("pub")
    code, text = pkg("publish", "--packs", p_maps, p_units, p_opt, "--out", pub, "--part-bytes", str(part),
                     "--title", "maps-t=Test Map", "--requires", "units-t=maps-t", "--optional", "opt-t")
    check(code == 0, "publish: three packs into one folder")
    check("upload is a separate, manual step" in text and "Nothing was uploaded" in text, "publish: says nothing was uploaded")
    with open(os.path.join(pub, "packs.json"), "rb") as f:
        raw = f.read()
    check(b"\r" not in raw and raw.endswith(b"\n"), "publish: packs.json has LF line ends")
    lst = json.loads(raw.decode("utf-8"))
    check(lst["format"] == "fapack-list 1" and lst["product"] == "FA Remastered" and re.fullmatch(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ", lst["made"]),
          "publish: format, product, made (UTC)")
    names = [p["name"] for p in lst["packs"]]
    check(names == sorted(names) == ["maps-t", "opt-t", "units-t"], f"publish: the packs sorted by name {names}")
    by = {p["name"]: p for p in lst["packs"]}
    m = by["maps-t"]
    nparts = -(-sz["maps"] // part)
    check(len(m["parts"]) == nparts >= 4 and [q["name"] for q in m["parts"]] == [f"maps-t.fapack.{i:03d}" for i in range(1, nparts + 1)],
          f"publish: maps-t in {nparts} parts named .001 to .{nparts:03d}")
    check(all(q["bytes"] == part for q in m["parts"][:-1]) and sum(q["bytes"] for q in m["parts"]) == sz["maps"] == m["bytes"],
          "publish: every part but the last of --part-bytes, together the pack's size")
    check(m["sha256"] == sha_file(p_maps), "publish: the list's sha256 is the pack file's")
    h = hashlib.sha256()
    for q in m["parts"]:
        with open(os.path.join(pub, q["name"]), "rb") as f:
            b = f.read()
        h.update(b)
        if not check(hashlib.sha256(b).hexdigest() == q["sha256"] and len(b) == q["bytes"], f"publish: {q['name']} size and sha256 as listed"):
            break
    check(h.hexdigest() == m["sha256"], "publish: the parts one after another are the pack")
    with zipfile.ZipFile(p_maps) as z:
        info = json.loads(z.read("pack.json"))
        pf = json.loads(z.read("pack-files.json"))
    check(m["kind"] == "maps" and m["title"] == "Test Map" and m["installed_bytes"] == sum(f["bytes"] for f in pf["files"])
          and m["file_count"] == len(pf["files"]) and m["pack_made"] == info["made"] and m["pack_commit"] == info["commit"],
          "publish: kind, title, installed_bytes, file_count, pack_made, pack_commit from the pack")
    check(by["units-t"]["requires"] == ["maps-t"] and by["opt-t"]["optional"] is True and by["maps-t"]["optional"] is False
          and by["opt-t"]["title"] == "opt-t", "publish: requires, optional, the default title")
    check(all(q["url"] == q["name"] for p in lst["packs"] for q in p["parts"]), "publish: without --base-url each url is the bare part name")
    check(sorted(os.listdir(pub)) == sorted(["packs.json"] + [q["name"] for p in lst["packs"] for q in p["parts"]]),
          "publish: the folder holds the parts and packs.json, nothing else")

    # -- publish again, unchanged
    mt = {n: os.stat(os.path.join(pub, n)).st_mtime_ns for n in os.listdir(pub)}
    time.sleep(0.05)
    code, text = pkg("publish", "--packs", p_maps, p_units, p_opt, "--out", pub, "--part-bytes", str(part),
                     "--title", "maps-t=Test Map", "--requires", "units-t=maps-t", "--optional", "opt-t")
    check(code == 0 and text.count(": unchanged") == 3, "publish again: all three packs \"unchanged\"")
    check(all(os.stat(os.path.join(pub, n)).st_mtime_ns == t for n, t in mt.items() if n != "packs.json"),
          "publish again: no part written again (times unchanged)")

    # -- clean fetch
    with Server(pub) as s:
        inst = mk("inst", "clean")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        check(code == 0, "fetch: clean, exit 0")
        same_install(inst, refs["maps"], "maps-t", "fetch clean")
        check(files_in(os.path.join(inst, "packs", "download")) == [], "fetch clean: its downloaded parts removed after the install")
        check("summary: maps-t: installed" in text, "fetch clean: a one-line summary for the pack")
        gets = [l for l in s.lines() if "fapack" in l[1]]
        check(len(gets) == nparts and all(l[2] == "-" and l[3] == 200 for l in gets), f"fetch clean: {nparts} part requests, no Range")
        # -- up to date
        before = len(s.lines())
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        after = s.lines()[before:]
        check(code == 0 and "maps-t: up to date" in text, "fetch again: \"up to date\"")
        check([l[1] for l in after] == ["/packs.json"], "fetch again: only the list was asked for, no part")
        # -- default choice and --all
        inst_def = mk("inst", "default")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_def)
        check(code == 0 and record(inst_def, "maps-t") and record(inst_def, "units-t") and not record(inst_def, "opt-t"),
              "fetch without --packs: every pack not optional (maps-t, units-t; not opt-t)")
        inst_all = mk("inst", "all")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_all, "--all")
        check(code == 0 and record(inst_all, "opt-t") is not None, "fetch --all: the optional pack too")
        # -- requires
        inst_req = mk("inst", "requires")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_req, "--packs", "units-t")
        check(code == 0 and record(inst_req, "maps-t") is not None, "fetch --packs units-t: maps-t (its requires) installed too")
        check(text.find("summary: maps-t: installed") < text.find("summary: units-t: installed") and text.find("summary: maps-t") >= 0,
              "fetch --packs units-t: maps-t first")
        ref_both = mk("ref", "both")
        pkg("unpack", "--pack", p_maps, "--into", ref_both)
        pkg("unpack", "--pack", p_units, "--into", ref_both)
        same_install(inst_req, ref_both, "units-t", "fetch with requires")
        # -- --keep-parts, then a second install from the kept parts (nothing downloaded)
        inst_keep = mk("inst", "keep")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_keep, "--packs", "maps-t", "--keep-parts")
        work_keep = os.path.join(inst_keep, "packs", "download")
        check(code == 0 and files_in(work_keep) == [q["name"] for q in m["parts"]], "fetch --keep-parts: the parts stay")
        before = len(s.lines())
        inst_keep2 = mk("inst", "keep2")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_keep2, "--packs", "maps-t", "--work", work_keep)
        check(code == 0 and text.count("already downloaded and right") == nparts and [l[1] for l in s.lines()[before:]] == ["/packs.json"],
              "fetch with the kept parts: all \"already downloaded and right\", none asked for")
        same_install(inst_keep2, refs["maps"], "maps-t", "fetch from kept parts")
        check(files_in(work_keep) == [], "fetch from kept parts: then removed (no --keep-parts)")
        # -- 416: a partial that already holds the whole part
        inst416 = mk("inst", "r416")
        w416 = mk("inst", "r416", "packs", "download")
        shutil.copyfile(os.path.join(pub, "maps-t.fapack.001"), os.path.join(w416, "maps-t.fapack.001.partial"))
        before = len(s.lines())
        code, text = pkg("fetch", "--list", s.url(), "--into", inst416, "--packs", "maps-t")
        l416 = [l for l in s.lines()[before:] if l[1].endswith(".001")]
        check(code == 0 and l416 and l416[0][2] == f"bytes={part}-" and l416[0][3] == 416 and len(l416) == 1,
              f"fetch with a whole .partial: asked bytes={part}-, got 416, checked it, used it")
        same_install(inst416, refs["maps"], "maps-t", "fetch after a 416")
        # -- 404 on the list and on a part
        code, text = pkg("fetch", "--list", s.url("nope.json"), "--into", mk("inst", "nolist"))
        check(code == 2 and "404" in text, "fetch of a list that is not there: exit 2, names the 404")
        # -- local list, relative part names: the parts read beside it
        inst_local = mk("inst", "local")
        code, text = pkg("fetch", "--list", os.path.join(pub, "packs.json"), "--into", inst_local, "--packs", "units-t")
        check(code == 0 and record(inst_local, "units-t") is not None, "fetch of a list on disk: its parts read beside it")
        # -- free space
        inst_space = mk("inst", "space")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_space, "--packs", "maps-t", env={"PACKAGE_TEST_FREE_BYTES": "1000"})
        check(code == 4 and "free" in text and files_in(os.path.join(inst_space, "packs", "download")) == [] and not record(inst_space, "maps-t"),
              "fetch with too little space: exit 4, nothing downloaded or installed")
        note(" | ".join(l for l in text.splitlines() if "FAILED" in l))

    # -- redirect
    with Server(pub, "--redirect") as s:
        inst = mk("inst", "redirect")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        check(code == 0, "fetch through 302 redirects: exit 0")
        same_install(inst, refs["maps"], "maps-t", "fetch through redirects")
        ls = s.lines()
        check(sum(1 for l in ls if l[3] == 302) == nparts + 1 and sum(1 for l in ls if l[1].startswith("/_storage/") and l[3] == 200) == nparts + 1
              and not any(l[3] == 404 for l in ls),
              "fetch through redirects: each file 302 then the storage address; the parts resolved against the list's own address (no 404)")

    # -- a dropped connection resumes with a Range
    with Server(pub, "--drop-after", "300000") as s:
        inst = mk("inst", "drop")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        check(code == 0, "fetch with every part's first body cut at 300000 bytes: exit 0")
        same_install(inst, refs["maps"], "maps-t", "fetch after drops")
        okd = True
        for q in m["parts"]:
            pl = part_lines(s, q["name"])
            if q["bytes"] > 300000:
                okd &= (len(pl) == 2 and pl[0][2] == "-" and pl[0][4] == 300000 and pl[1][2] == "bytes=300000-"
                        and pl[1][3] == 206 and pl[1][4] == q["bytes"] - 300000)
            else:
                okd &= len(pl) == 1
        check(okd, "fetch after drops: each part asked again with Range: bytes=300000-, 206, the rest only (sent in all = the part's size)")
        if not okd:
            note(str(s.lines()[:8]))

    # -- drop and redirect together: the Range survives the 302
    with Server(pub, "--drop-after", "300000", "--redirect") as s:
        inst = mk("inst", "drop_redirect")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        same_install(inst, refs["maps"], "maps-t", "fetch after drops through redirects")
        ls = s.lines()
        resumed = [l for l in ls if l[1].startswith("/_storage/") and l[2] == "bytes=300000-" and l[3] == 206]
        first = [l for l in ls if not l[1].startswith("/_storage/") and l[2] == "bytes=300000-" and l[3] == 302]
        check(code == 0 and len(resumed) == len(first) == sum(1 for q in m["parts"] if q["bytes"] > 300000),
              "fetch after drops through redirects: the Range sent to the first address AND to the storage address")

    # -- a server without Range support
    with Server(pub, "--no-range", "--drop-after", "300000") as s:
        inst = mk("inst", "norange")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t")
        check(code == 0 and "no Range support" in text, "fetch from a server without Range (and drops): exit 0, says it starts again")
        same_install(inst, refs["maps"], "maps-t", "fetch without Range")
        pl = part_lines(s, "maps-t.fapack.001")
        check(len(pl) == 2 and pl[1][2] == "bytes=300000-" and pl[1][3] == 200 and pl[1][4] == part,
              "fetch without Range: asked bytes=300000-, got 200 and the whole part, took it from zero")

    # -- a slow line
    with Server(pub, "--slow", "2000") as s:
        inst = mk("inst", "slow")
        t0 = time.time()
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "units-t")
        dt = time.time() - t0
        need = (sz["units"] + sz["maps"]) / (2000 * 1024)
        check(code == 0 and dt >= need * 0.9, f"fetch at --slow 2000 KB/s: exit 0 in {dt:.1f} s (the parts need {need:.1f} s at that pace)")

    # -- 404, 500 and 503 on a part
    with Server(pub, "--status", "maps-t.fapack.003=404") as s:
        code, text = pkg("fetch", "--list", s.url(), "--into", mk("inst", "p404"), "--packs", "maps-t")
        check(code == 3 and "maps-t.fapack.003" in text and "404" in text, "fetch with a part that answers 404: exit 3, names the part")
    with Server(pub, "--status", "maps-t.fapack.002=503:2") as s:
        inst = mk("inst", "p503")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t", env={"PACKAGE_FETCH_RETRY_WAIT": "0.2"})
        check(code == 0 and len(part_lines(s, "maps-t.fapack.002")) == 3, "fetch with a part that answers 503 twice: tried again, exit 0")
        same_install(inst, refs["maps"], "maps-t", "fetch after two 503")
    with Server(pub, "--status", "maps-t.fapack.002=500") as s:
        inst = mk("inst", "p500")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "maps-t", env={"PACKAGE_FETCH_RETRY_WAIT": "0.05"})
        check(code == 3 and len(part_lines(s, "maps-t.fapack.002")) == 6 and "maps-t.fapack.002" in text,
              "fetch with a part that always answers 500: 6 attempts, exit 3, names the part")

    # -- a changed pack published into the same folder; opt-t no longer named
    mt = {n: os.stat(os.path.join(pub, n)).st_mtime_ns for n in os.listdir(pub)}
    code, text = pkg("publish", "--packs", p_maps2, p_units, "--out", pub, "--part-bytes", str(part), "--requires", "units-t=maps-t")
    with open(os.path.join(pub, "packs.json"), encoding="utf-8") as f:
        lst2 = json.load(f)
    m2 = {p["name"]: p for p in lst2["packs"]}["maps-t"]
    check(code == 0 and "maps-t: changed" in text and "units-t: unchanged" in text, "publish a changed maps-t: \"changed\", units-t \"unchanged\"")
    check(all(os.stat(os.path.join(pub, q["name"])).st_mtime_ns == mt[q["name"]] for q in by["units-t"]["parts"]),
          "publish a changed maps-t: units-t's parts not written again")
    check(all(os.stat(os.path.join(pub, q["name"])).st_mtime_ns != mt[q["name"]] for q in m2["parts"]) and m2["sha256"] == sha_file(p_maps2),
          "publish a changed maps-t: its parts written again, the list has its new sha256")
    gone = [q["name"] for q in by["opt-t"]["parts"]] + [q["name"] for q in m["parts"][len(m2["parts"]):]]
    check(len(m2["parts"]) < nparts and all(os.path.isfile(os.path.join(pub, g)) and f"not in the list any more (left in place, nothing deleted): {g}" in text for g in gone),
          f"publish: {', '.join(gone)} named \"not in the list any more\" and left in place")

    # -- a corrupted part: fetched again once, then a clean failure; nothing half-installed
    inst_c = os.path.join(T, "inst", "clean")  # (maps-t v1 installed above)
    with Server(pub, "--corrupt", "maps-t.fapack.002:always") as s:
        snap = snapshot(inst_c)
        rec = open(os.path.join(inst_c, "packs", "maps-t.json"), "rb").read()
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_c, "--packs", "maps-t")
        pl = part_lines(s, "maps-t.fapack.002")
        check(code == 3 and "maps-t.fapack.002" in text and "wrong twice" in text, "fetch with a part always corrupted: exit 3, names the part")
        check(len(pl) == 2 and all(l[2] == "-" and l[3] == 200 for l in pl), "fetch with a part always corrupted: fetched again once, from zero")
        work = os.path.join(inst_c, "packs", "download")
        check(snapshot(inst_c) == snap and open(os.path.join(inst_c, "packs", "maps-t.json"), "rb").read() == rec
              and not fapart_left(inst_c) and "maps-t.fapack.002.partial" not in files_in(work),
              "fetch with a part always corrupted: nothing half-installed (v1's files and record as they were, no .fapart, its .partial gone)")
        note(f"left in the download folder (good parts, for a resume): {files_in(work)}")
    with Server(pub, "--corrupt", "maps-t.fapack.002:once") as s:
        code, text = pkg("fetch", "--list", s.url(), "--into", inst_c, "--packs", "maps-t")
        check(code == 0 and "downloading it again from zero (once)" in text and "maps-t.fapack.001: already downloaded and right" in text,
              "fetch with a part corrupted once: fetched again, exit 0 (and .001 from the failed run reused)")
        same_install(inst_c, refs["maps2"], "maps-t", "fetch of the changed pack over v1")
        r = json.load(open(os.path.join(inst_c, "packs", "maps-t.json"), encoding="utf-8"))
        check(r["pack_sha256"] == m2["sha256"], "fetch of the changed pack: the record has the new sha256")

    # -- packs that fail their checks
    files = {"maps/x/first.bin": random.Random(5).randbytes(200_000), "maps/x/second.bin": random.Random(6).randbytes(200_000)}
    bad = craft_pack(os.path.join(packs, "bad-t.fapack"), "bad-t", files, {"maps/x/second.bin": "0" * 64})
    esc = craft_pack(os.path.join(packs, "esc-t.fapack"), "esc-t", {"maps/x/ok.bin": b"ok" * 1000, "maps/../escaped.txt": b"out"})
    pub_bad = mk("pub_bad")
    code, text = pkg("publish", "--packs", bad, esc, "--out", pub_bad, "--part-bytes", "100000")
    check(code == 0, "publish of two crafted packs (a wrong sha256 inside, a path that leaves the folder)")
    with Server(pub_bad) as s:
        inst = mk("inst", "bad")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "bad-t")
        check(code == 5 and "second.bin" in text and "nothing installed" in text, "fetch of a pack whose file is not pack-files.json's: exit 5")
        check(snapshot(inst) == {} and not os.path.isdir(os.path.join(inst, "maps")) and not record(inst, "bad-t"),
              "fetch of that pack: nothing written (first.bin, which is right, not either: every file checked before any is written)")
        inst = mk("inst", "esc")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "esc-t")
        found = [os.path.join(b, n) for b, _, fs in os.walk(T) for n in fs if n == "escaped.txt"]
        check(code == 5 and "would leave" in text and snapshot(inst) == {} and not found, "fetch of a pack with maps/../escaped.txt: exit 5, nothing written anywhere")

    # -- --base-url, and a list read from disk whose parts are absolute addresses
    pub_abs = mk("pub_abs")
    with Server(pub_abs) as s:
        code, text = pkg("publish", "--packs", p_units, "--out", pub_abs, "--part-bytes", str(part), "--base-url", s.base + "/")
        with open(os.path.join(pub_abs, "packs.json"), encoding="utf-8") as f:
            la = json.load(f)
        check(code == 0 and all(q["url"] == f"{s.base}/{q['name']}" for q in la["packs"][0]["parts"]), "publish --base-url: absolute urls (base/part)")
        inst = mk("inst", "abs")
        code, text = pkg("fetch", "--list", os.path.join(pub_abs, "packs.json"), "--into", inst)
        check(code == 0 and len([l for l in s.lines() if "fapack" in l[1]]) == len(la["packs"][0]["parts"]), "fetch of a list on disk with absolute urls: the parts from the server")
        same_install(inst, refs["units"], "units-t", "fetch with absolute urls")

    # -- files: the same list as a plain text of addresses; an address no player can fetch is refused
    text_file = os.path.join(T, "files.txt")
    L = json.load(open(os.path.join(pub_abs, "packs.json"), encoding="utf-8"))
    L["core"] = {"url": "FARemasteredSetup.exe", "bytes": 5, "sha256": "0" * 64}
    for q in L["packs"][0]["parts"]:
        q["url"] = "https://example.org/r1/" + q["name"]
    at = os.path.join(mk("files"), "packs.json")
    json.dump(L, open(at, "w", encoding="utf-8"))
    code, text = pkg("files", at, "--url", "https://example.org/r2/packs.json", "--out", text_file)
    got = open(text_file, encoding="utf-8").read().splitlines() if code == 0 else []
    check([l for l in got if l and l[0] != "#"] == ["https://example.org/r2/FARemasteredSetup.exe", "https://example.org/r2/packs.json"] + [q["url"] for q in L["packs"][0]["parts"]]
          and all(any(l == f"# {q['name']}  {q['bytes']} bytes  {q['sha256']}" for l in got) for q in L["packs"][0]["parts"]), "files: every file of the list, an address a line, with its size and sha256")
    code, text = pkg("files", os.path.join(pub_abs, "packs.json"), "--url", "http://127.0.0.1/packs.json", "--out", text_file + "2")
    check(code != 0 and not os.path.exists(text_file + "2"), "files: a list of no release is refused")

    # -- the refusals of publish
    code, text = pkg("publish", "--packs", p_units, "--out", os.path.join(T, "pub_2g"), "--part-bytes", str(2 * GiB))
    check(code != 0 and "2 GiB" in text and not os.path.exists(os.path.join(T, "pub_2g")), "publish --part-bytes 2147483648: refused, nothing written")
    code, text = pkg("publish", "--packs", p_units, "--out", os.path.join(T, "pub_2g1"), "--part-bytes", str(2 * GiB - 1))
    check(code == 0 and os.listdir(os.path.join(T, "pub_2g1")) == ["packs.json", "units-t.fapack.001"], "publish --part-bytes 2147483647: taken (one part)")
    n1000 = -(-sz["units"] // 1024) + 1
    code, text = pkg("publish", "--packs", p_units, "--out", os.path.join(T, "pub_1000"), "--part-bytes", "1024")
    check(code != 0 and f"would hold {n1000} files" in text and not os.path.exists(os.path.join(T, "pub_1000")),
          f"publish with 1 KiB parts: refused, names {n1000} files (more than 1000), nothing written")
    small = max(1024, -(-sz["opt"] // 999))
    code, text = pkg("publish", "--packs", p_opt, "--out", os.path.join(T, "pub_999"), "--part-bytes", str(small))
    check(code == 0 and len(os.listdir(os.path.join(T, "pub_999"))) <= 1000, f"publish into {len(os.listdir(os.path.join(T, 'pub_999'))) if os.path.isdir(os.path.join(T, 'pub_999')) else 0} files (at most 1000): taken")

    # -- pack.json's name with a space (as the real map pack's "Maps SETONS_R"): the parts are named after the FILE
    p_sp = make_pack("maps", os.path.join(src, "maps_opt"), os.path.join(mk("packs", "spaced"), "spaced-t.fapack"), ("--name", "Spaced Name"))
    pub_sp = mk("pub_spaced")
    code, text = pkg("publish", "--packs", p_sp, "--out", pub_sp, "--part-bytes", str(100_000), "--title", "Spaced Name=A Title")
    with open(os.path.join(pub_sp, "packs.json"), encoding="utf-8") as f:
        ls = json.load(f)["packs"][0]
    check(code == 0 and ls["name"] == "Spaced Name" and ls["title"] == "A Title" and ls["parts"][0]["name"] == "spaced-t.fapack.001",
          "publish of a pack named \"Spaced Name\" in spaced-t.fapack: list name \"Spaced Name\", parts spaced-t.fapack.001 ...")
    with Server(pub_sp) as s:
        inst = mk("inst", "spaced")
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", "Spaced Name")
        ref_sp = mk("ref", "spaced")
        pkg("unpack", "--pack", p_sp, "--into", ref_sp)
        check(code == 0, "fetch --packs \"Spaced Name\": exit 0")
        same_install(inst, ref_sp, "Spaced Name", "fetch of the pack with a space in its name")
    bad_file = os.path.join(mk("packs", "badfile"), "with space.fapack")
    shutil.copyfile(p_opt, bad_file)
    code, text = pkg("publish", "--packs", bad_file, "--out", os.path.join(T, "pub_badfile"))
    check(code != 0 and "no spaces" in text and not os.path.exists(os.path.join(T, "pub_badfile")),
          "publish of a pack FILE with a space in its name: refused, nothing written")

    zip64_case()


# ---- ZIP64 across parts, past 4 GiB, with sparse files ----------------------------------------------------------

def set_sparse(f):
    """Marks an open file sparse (Windows FSCTL_SET_SPARSE): a range never written takes no disk."""
    try:
        import msvcrt
        from ctypes import wintypes
        h = msvcrt.get_osfhandle(f.fileno())
        ret = wintypes.DWORD()
        k = ctypes.windll.kernel32
        k.DeviceIoControl.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                                      wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
        return bool(k.DeviceIoControl(h, 0x900C4, None, 0, None, 0, ctypes.byref(ret), None))
    except (ImportError, AttributeError, OSError):
        return False


def on_disk(path):
    try:
        from ctypes import wintypes
        hi = wintypes.DWORD()
        k = ctypes.windll.kernel32
        k.GetCompressedFileSizeW.restype = wintypes.DWORD
        lo = k.GetCompressedFileSizeW(path, ctypes.byref(hi))
        return (hi.value << 32) + lo
    except (AttributeError, OSError):
        return os.path.getsize(path)


def zip64_case():
    """A pack of 4 GiB and more whose files lie past 4 GiB, one of them across the part boundary at 4 GiB, read across
    its parts by the installer's own function (package.install_from_parts). The pack and its parts are sparse files:
    the 4 GiB in front are a hole (not an entry of the zip), so the case costs a few MB of disk, not 8 GB."""
    d = mk("zip64")
    big = os.path.join(d, "zip64-t.fapack")
    with open(big, "wb") as f:
        if not set_sparse(f):
            note("ZIP64 case left out: this drive cannot make sparse files")
            return
    gap = 4 * GiB - 50_000
    after = random.Random(7).randbytes(200_000)  # (from 4 GiB - 50,000 + its header: across the boundary at 4 GiB)
    later = random.Random(8).randbytes(30_000)
    info = {"format": "fapack 1", "name": "zip64-t", "kind": "maps", "root": "maps", "made": "test", "commit": "test",
            "file_count": 2, "bytes": len(after) + len(later), "compression": "stored"}
    with open(big, "r+b") as f:
        with zipfile.ZipFile(f, "w", allowZip64=True) as z:
            z.writestr("pack.json", json.dumps(info))
            z.start_dir = gap  # (the next entry's header at 4 GiB - 50,000: the bytes before it a hole)
            z.writestr("maps/z/after4g.bin", after)
            z.writestr("maps/z/later.bin", later)
            z.writestr("pack-files.json", json.dumps({"name": "zip64-t", "files": [
                {"path": "maps/z/after4g.bin", "bytes": len(after), "sha256": hashlib.sha256(after).hexdigest()},
                {"path": "maps/z/later.bin", "bytes": len(later), "sha256": hashlib.sha256(later).hexdigest()}]}))
    size = os.path.getsize(big)
    with zipfile.ZipFile(big) as z:
        offs = {m.filename: m.header_offset for m in z.infolist()}
    with open(big, "rb") as f:
        f.seek(size - 200)
        tail = f.read()
    check(size > 4 * GiB and offs["maps/z/later.bin"] > 0xFFFFFFFF and offs["maps/z/after4g.bin"] < 4 * GiB < offs["maps/z/after4g.bin"] + len(after)
          and b"PK\x06\x06" in tail, f"ZIP64 pack: {size} bytes, entries past 4 GiB, one across 4 GiB, a ZIP64 end record")
    # (its parts of 1 GiB, sparse: a block of zeros is skipped, not written)
    parts, zero = [], bytes(4 * MiB)
    with open(big, "rb") as r:
        for i in range(1, -(-size // GiB) + 1):
            p = os.path.join(d, f"zip64-t.fapack.{i:03d}")
            n = 0
            with open(p, "wb") as w:
                set_sparse(w)
                while n < GiB:
                    b = r.read(min(4 * MiB, GiB - n))
                    if not b:
                        break
                    last = n + len(b) >= GiB or r.tell() >= size
                    if b == zero[:len(b)] and not last:
                        w.seek(len(b), 1)
                    elif b == zero[:len(b)]:  # (the part's end: one zero written, so that its length is right without
                        w.seek(len(b) - 1, 1)  # truncate, which on Windows extends a file by writing zeros)
                        w.write(b"\0")
                    else:
                        w.write(b)
                    n += len(b)
            parts.append(p)
    note(f"ZIP64 pack on disk {on_disk(big)} bytes of {size}; parts {[os.path.getsize(p) for p in parts]} bytes, on disk "
         f"{[on_disk(p) for p in parts]}")
    sys.path.insert(0, TOOLS)
    import package
    inst = mk("inst", "zip64")
    try:
        n, nbytes = package.install_from_parts(parts, inst, "zip64-t", "maps", "0" * 64)
        ok = (n == 2 and open(os.path.join(inst, "maps", "z", "after4g.bin"), "rb").read() == after
              and open(os.path.join(inst, "maps", "z", "later.bin"), "rb").read() == later)
    except package.FetchError as e:
        ok = False
        note(str(e))
    check(ok, f"ZIP64 across {len(parts)} parts: installed by install_from_parts, the files past 4 GiB (one across a part boundary) right")


# ---- one real-size run ------------------------------------------------------------------------------------------

def real(pack, part_bytes):
    t_all = time.time()
    pub, inst, ref = mk("pub"), mk("inst"), mk("ref")
    size = os.path.getsize(pack)
    note(f"pack {pack}: {size} bytes ({size / 1e9:.2f} GB), parts of {part_bytes}")
    t0 = time.time()
    code, text = pkg("publish", "--packs", pack, "--out", pub, "--part-bytes", str(part_bytes))
    dt_pub = time.time() - t0
    print(text, flush=True)
    check(code == 0, f"real: publish, {dt_pub:.1f} s, {size / 1e6 / dt_pub:.0f} MB/s (one pass: hash + cut)")
    with open(os.path.join(pub, "packs.json"), encoding="utf-8") as f:
        lst = json.load(f)
    entry = lst["packs"][0]
    with Server(pub, "--redirect", "--drop-after", "100000000:1") as s:
        t0 = time.time()
        code, text = pkg("fetch", "--list", s.url(), "--into", inst, "--packs", entry["name"])
        dt_fetch = time.time() - t0
        print(text, flush=True)
        check(code == 0, f"real: fetch through redirects with every part's first body cut at 100 MB: {dt_fetch:.1f} s in all, "
                         f"{size / 1e6 / dt_fetch:.0f} MB/s end to end")
        ls = s.lines()
        for l in ls:
            note(f"server: {l}")
        resumed = [l for l in ls if l[1].startswith("/_storage/") and l[2] == "bytes=100000000-" and l[3] == 206]
        check(len(resumed) == len(entry["parts"]), f"real: each of the {len(entry['parts'])} parts resumed at 100,000,000 bytes on the storage address (206)")
        sent = sum(l[4] for l in ls if l[1].startswith("/_storage/") and ".fapack." in l[1] and l[3] in (200, 206))
        check(sent == size, f"real: the part bytes sent ({sent}) are the pack's size (nothing sent twice)")
    t0 = time.time()
    code, text = pkg("unpack", "--pack", pack, "--into", ref)
    dt_unpack = time.time() - t0
    print(text, flush=True)
    check(code == 0, f"real: unpack of the same pack (the reference), {dt_unpack:.1f} s")
    t0 = time.time()
    same_install(inst, ref, entry["name"], "real: fetched install vs unpack")
    note(f"compare (sha256 of every file of both): {time.time() - t0:.1f} s")
    check(files_in(os.path.join(inst, "packs", "download")) == [], "real: the downloaded parts removed after the install")
    note(f"the whole run {time.time() - t_all:.1f} s; folder {T}")


def main():
    global T
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="a folder; each run makes a new subfolder in it")
    ap.add_argument("--real", help="ONE real-size run of this pack instead of the synthetic test")
    ap.add_argument("--real-part-bytes", type=int, default=256 * MiB)
    a = ap.parse_args()
    T = os.path.join(os.path.abspath(a.out), ("real-" if a.real else "test-") + time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(T)
    print(f"TEST folder {T} ({time.strftime('%Y-%m-%d %H:%M:%S')}, the PC's clock)", flush=True)
    t0 = time.time()
    try:
        if a.real:
            real(os.path.abspath(a.real), a.real_part_bytes)
        else:
            synthetic()
    except Exception as e:
        import traceback
        traceback.print_exc()
        check(False, f"the test itself broke: {type(e).__name__}: {e}")
    finally:
        for s in SERVERS:
            s.stop()
    alive = [s.p.pid for s in SERVERS if s.p.poll() is None]
    check(not alive, f"every server this test started is stopped ({len(SERVERS)} started)")
    print(f"TEST done: {len(FAILS)} failed ({len(OKS)} ok) in {time.time() - t0:.1f} s", flush=True)
    sys.exit(len(FAILS))


if __name__ == "__main__":
    main()
