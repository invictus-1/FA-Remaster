#!/usr/bin/env python3
"""test_packs2.py - the test of "fapack 2": deflate with the block filters, identical files once, the standard / hd
split, the set's names, publish + fetch of a split pair (docs/ui-answers.md, the entry "fapack 2").

    py -B ui/tools/test_packs2.py --out <folder>

Each run makes a new folder <out>/test2-<date-time> and writes only there; nothing is deleted. The textures are
made up here (valid DDS headers: BC7, BC5, BC4, BC1, BC3 in the DX10 and the legacy four-letter forms, a cube map,
a 256 texture, an uncompressed one, a truncated level chain; their data patterned bytes, so that deflate has
something to find). Prints "ok" / "FAIL" lines and "TEST done: N failed (M ok)"; the exit code is the number of
failures. The servers are this test's own processes, stopped by their ids.
"""
import argparse, hashlib, io, json, os, random, re, shutil, struct, subprocess, sys, time, zipfile, zlib

TOOLS = os.path.abspath(os.path.dirname(__file__))
PKG = os.path.join(TOOLS, "package.py")
SRV = os.path.join(TOOLS, "pack_server.py")
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS)
import package  # noqa: E402

OKS, FAILS = [], []
T = None
MADE = "2026-11-28 12:00 -0700"


def check(cond, what):
    (OKS if cond else FAILS).append(what)
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    return cond


def note(text):
    print("     " + text, flush=True)


def mk(*parts):
    p = os.path.join(T, *parts)
    os.makedirs(p, exist_ok=True)
    return p


RUNS = [0]


def pkg(*args, env=None):
    RUNS[0] += 1
    e = dict(os.environ)
    e.update(env or {})
    r = subprocess.run([sys.executable, "-B", "-X", "utf8", PKG, *args], capture_output=True, text=True, encoding="utf-8",
                       errors="replace", env=e)
    out = r.stdout + r.stderr
    with open(os.path.join(mk("logs"), f"run{RUNS[0]:03d}.txt"), "w", encoding="utf-8") as f:
        f.write(" ".join(args) + "\n\n" + out)
    return r.returncode, out


def sha(b):
    return hashlib.sha256(b).hexdigest()


def sha_file(p):
    with open(p, "rb") as f:
        return sha(f.read())


def tree(folder, skip=()):
    out = {}
    for base, dirs, files in os.walk(folder):
        for n in files:
            p = os.path.join(base, n)
            rel = os.path.relpath(p, folder).replace(os.sep, "/")
            if any(rel.startswith(s) for s in skip):
                continue
            out[rel] = (os.path.getsize(p), sha_file(p))
    return out


def dirs_of(folder):
    return sorted(os.path.relpath(b, folder) for b, _, _ in os.walk(folder))


# ---- made-up textures -------------------------------------------------------------------------------------------

BLOCK = {"BC1": 8, "BC4": 8, "BC3": 16, "BC5": 16, "BC7": 16}
DXGI = {"BC1": 71, "BC3": 77, "BC4": 80, "BC5": 83, "BC7": 98}
FOURCC = {"BC1": b"DXT1", "BC3": b"DXT5", "BC4": b"ATI1", "BC5": b"ATI2"}


def level_sizes(fmt, w, h, mips):
    out = []
    for _ in range(mips):
        if fmt == "RGBA8":
            out.append(w * h * 4)
        else:
            out.append(max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * BLOCK[fmt])
        w, h = max(1, w // 2), max(1, h // 2)
    return out


def blocks(fmt, nbytes, rng):
    """Patterned block data: each byte position of a block from a small alphabet of its own (a filter's case), and
    for BC7 a byte 0 that sets the mode (every mode, and some zeros: "no mode")."""
    bs = BLOCK.get(fmt, 4)
    out = bytearray(nbytes)
    n = nbytes // bs
    for j in range(bs):
        alpha = [rng.randrange(256) for _ in range(4)]
        table = bytes(alpha[v & 3] for v in range(256))
        if fmt == "BC7" and j == 0:
            modes = (1, 1, 5, 6, 6, 3, 0, 2, 4, 7, 8)
            table = bytes(0 if modes[v % 11] == 8 else ((1 << modes[v % 11]) | ((v << (modes[v % 11] + 1)) & 0xFF))
                          for v in range(256))
        out[j:n * bs:bs] = rng.randbytes(n).translate(table)
    out[n * bs:] = rng.randbytes(nbytes - n * bs)
    return bytes(out)


def dds(fmt, w, h, mips=None, dx10=True, cube=False, seed=1, chop=0):
    """A DDS file: header (128, or 148 with DX10) and its levels; `chop` bytes cut off the end (a truncated chain
    when its levels then do not fill the file)."""
    rng = random.Random(seed)
    if mips is None:
        mips = max(w, h).bit_length()
    levels = level_sizes(fmt, w, h, mips)
    faces = 6 if cube else 1
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000
    caps = 0x1000 | 0x400000 | 0x8
    caps2 = (0x200 | 0xFC00) if cube else 0
    if fmt == "RGBA8":
        pf = struct.pack("<II4sIIIII", 32, 0x41, b"\0\0\0\0", 32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000)
        dx10 = False
    elif dx10:
        pf = struct.pack("<II4sIIIII", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    else:
        pf = struct.pack("<II4sIIIII", 32, 0x4, FOURCC[fmt], 0, 0, 0, 0, 0)
    head = b"DDS " + struct.pack("<7I", 124, flags, h, w, levels[0], 0, mips) + b"\0" * 44 + pf + struct.pack("<5I", caps, caps2, 0, 0, 0)
    assert len(head) == 128
    if dx10:
        head += struct.pack("<5I", DXGI[fmt], 3, 0x4 if cube else 0, 1, 0)
    body = b"".join(blocks(fmt, n, rng) for n in levels) * faces
    data = head + body
    return data[:len(data) - chop] if chop else data


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def unit(root, uid, textures=True, size=2048, extra=None, seed=0):
    """A unit folder as visuals/work holds one: export/moho64 with its lod0 mesh and textures."""
    m = os.path.join(root, uid, "export", "moho64")
    rng = random.Random(seed)
    put(os.path.join(m, f"{uid}_lod0.scm"), rng.randbytes(3000) * 20)
    with open(os.path.join(root, uid, "unit.json"), "w") as f:
        json.dump({"unit": uid, "name": f"{uid} test unit"}, f)
    if textures:
        put(os.path.join(m, "textures", f"{uid}_lab_albedo.dds"), dds("BC7", size, size, seed=seed + 1))
        put(os.path.join(m, "textures", f"{uid}_lab_normal.dds"), dds("BC5", size, size, seed=seed + 2))
        put(os.path.join(m, "textures", f"{uid}_wreck_lab_albedo.dds"), dds("BC1", size, size // 2, dx10=False, seed=seed + 3))
        put(os.path.join(m, "textures", f"{uid}_wreck_lab_spec.dds"), dds("BC3", size // 2, size // 2, dx10=False, seed=seed + 4))
    for rel, data in (extra or {}).items():
        put(os.path.join(m, rel), data)
    return m


def make_world(top):
    """visuals/work, visuals/work_mods (MODS.json, faf_base), visuals/maps in miniature."""
    work = os.path.join(top, "visuals", "work")
    mods = os.path.join(top, "visuals", "work_mods")
    unit(work, "UEL0001", seed=10, extra={
        "textures/UEL0001_lab_ao.dds": dds("BC7", 2048, 2048, seed=11),
        "textures/UEL0001_lab_masks.dds": dds("BC7", 2048, 2048, dx10=True, seed=12),
        "textures/UEL0001_lab_spec.dds": dds("BC7", 256, 256, seed=13),               # (256: whole)
        "textures/UEL0001_lab_damage_normal.dds": dds("BC5", 2048, 2048, dx10=False, seed=14),
        "textures/UEL0001_ramp.dds": dds("BC7", 2048, 2048, seed=15),                 # (not a role: whole)
        "textures/UEL0001_env_cube_albedo.dds": dds("BC7", 512, 512, cube=True, seed=16),  # (a cube map)
        "textures/UEL0001_lab_normal_odd.dds": dds("BC5", 13, 7, seed=17),            # (odd size, 1x1 tail levels)
        "textures/UEL0001_lab_rgba_albedo.dds": dds("RGBA8", 64, 64, seed=18),        # (uncompressed)
        "UEL0001_lod1.scm": b"same bytes in two units " * 500,
    })
    unit(work, "URL0001", seed=20, extra={"URL0001_lod1.scm": b"same bytes in two units " * 500,
                                          "textures/URL0001_lab_spec.dds": dds("BC7", 2048, 2048, seed=21, chop=1000)})  # (truncated)
    unit(work, "XSL0001", seed=30, size=1024)
    unit(work, "UAL0001", textures=False, seed=40)
    unit(work, "QQX0001", textures=False, seed=50)                       # (an id of no faction: "other")
    unit(work, "MIS0401", seed=60)                                       # (the private faction's: never)
    with open(os.path.join(work, "MIS0401", "unit.json"), "w") as f:
        json.dump({"unit": "MIS0401", "name": "Mitsurugi test"}, f)
    unit(work, "BEL0402", textures=False, seed=70)                       # (a mod unit: MODS.json lists it)
    unit(work, "UEL0105", textures=False, seed=80)
    put(os.path.join(work, "UEL0105", "HOLD"), b"")                       # (held: never)
    put(os.path.join(work, "UEL0001", "export", "moho64", "UEL0001_lod0.scm.bak_1"), b"a backup")  # (never)
    ter = os.path.join(work, "_terrain", "export", "moho64", "env", "remaster")
    put(os.path.join(ter, "setonsr_grass", "setonsr_grass_albedo_4k.dds"), dds("BC7", 2048, 2048, seed=90))
    put(os.path.join(ter, "setonsr_grass", "setonsr_grass_normal_4k.dds"), dds("BC5", 2048, 2048, seed=91))
    put(os.path.join(ter, "setonsr_grass", "setonsr_grass_arh_4k.dds"), dds("BC7", 2048, 2048, seed=92))
    put(os.path.join(ter, "setonsr_grass", "setonsr_grass_albedo_8k.dds"), dds("BC7", 2048, 2048, seed=93))
    put(os.path.join(ter, "setonsr_grass_autumn", "setonsr_grass_autumn_albedo_8k.dds"), dds("BC7", 2048, 2048, seed=93))  # (= the other 8k)
    put(os.path.join(ter, "masks", "setonsr_mud_mask.dds"), dds("BC4", 2048, 2048, seed=94))
    put(os.path.join(ter, "masks", "setonsr_snow_thin_cover.dds"), dds("BC4", 2048, 2048, seed=95))
    put(os.path.join(work, "_terrain", "export", "moho64", "remap.json"), b'{"materials": {}}')
    terrain_record(os.path.join(work, "_terrain"))
    put(os.path.join(work, "_effects", "export", "moho64", "env", "common", "decals", "scorch_albedo.dds"), dds("BC7", 2048, 2048, seed=96))
    put(os.path.join(work, "_effects", "export", "moho64", "textures", "particles", "spark.dds"), dds("BC3", 256, 256, dx10=False, seed=97))
    put(os.path.join(work, "_effects", "CREDITS.md"), kCredits)
    put(os.path.join(work, "_effects", "FROM_GAME.txt"), b"")
    # (the interface's own pictures, 2026-12-04: a faction's loading screen, one level, as the visuals track writes it)
    put(os.path.join(work, "_ui", "export", "moho64", "loading", "cybran_load.dds"), dds("BC7", 2048, 1152, mips=1, seed=98))
    # (the maps' drawn-only files, 2026-12-16 [packmaps]: laid out as under /maps, no export/moho64; its lab notes never ship)
    put(os.path.join(work, "_maps", "TESTMAP", "env", "props", "rock_prop.bp"), b"PropBlueprint { }")
    put(os.path.join(work, "_maps", "TESTMAP", "env", "props", "rock_lod0.scm"), random.Random(7).randbytes(4000))
    put(os.path.join(work, "_maps", "TESTMAP", "SHA256.txt"), b"lab note")
    put(os.path.join(work, "_maps", "TESTMAP", "README.txt"), b"lab note")
    put(os.path.join(work, "_maps", "TESTMAP", "LICENCES.json"), json.dumps({"files": {
        "env/props/rock_prop.bp": {"licence": "own", "source": "test", "original_derived": False},
        "env/props/rock_lod0.scm": {"licence": "CC0-1.0", "source": "test", "original_derived": False}}}).encode())
    os.makedirs(mods, exist_ok=True)
    with open(os.path.join(mods, "MODS.json"), "w") as f:
        json.dump({"mods": {"some_mod": {"units": ["BEL0402"], "owner": "test: NEVER ships", "mod_uid": "x"}},
                   "faf_base": {"units": ["ZEB9501"]}}, f)
    unit(os.path.join(mods, "faf_base"), "ZEB9501", seed=100)
    # (planted beside it: a mod's unit, a unit of no list, loose files; nothing of these may stand in any pack)
    unit(os.path.join(mods, "some_mod"), "UEL0777", seed=101)
    unit(mods, "UEL0778", seed=102)
    unit(os.path.join(mods, "faf_base"), "UEL0779", seed=103)
    put(os.path.join(mods, "UEL0780_loose.dds"), dds("BC7", 64, 64, seed=104))
    put(os.path.join(mods, "faf_base", "UEL0781_loose.dds"), dds("BC7", 64, 64, seed=105))
    mp = os.path.join(top, "visuals", "maps", "SETONS_R")
    put(os.path.join(mp, "SETONS_R.scmap"), random.Random(5).randbytes(50_000) + b"\0" * 50_000)
    put(os.path.join(mp, "env", "decal_albedo.dds"), dds("BC7", 2048, 2048, seed=110))
    with open(os.path.join(mp, "SETONS_R_scenario.lua"), "w", newline="\n") as f:
        f.write("ScenarioInfo = { map = '/maps/SETONS_R/SETONS_R.scmap' }\n")
    put(os.path.join(mp, "LICENCES.json"), json.dumps({"files": {
        "SETONS_R.scmap": {"licence": "own", "source": "test", "original_derived": "stock_heights", "basis": "test"},
        "env/decal_albedo.dds": {"licence": "CC0-1.0", "source": "test", "original_derived": False},
        "SETONS_R_scenario.lua": {"licence": "own", "source": "test", "original_derived": False}}}).encode())
    return work, mods, os.path.join(top, "visuals", "maps")


def source_of(arc, work, faf, maps):
    parts = arc.split("/")
    top = {"units": work, "units-faf": faf, "maps": maps}[parts[0]]
    return os.path.join(top, *parts[1:])


def terrain_record(folder):
    """A LICENCES.json in a recorded shared folder naming every file below it (package.py RECORDED_FOLDERS)."""
    files = {}
    for d, _, names in os.walk(folder):
        for n in names:
            if n.lower() != "licences.json" and not n.startswith("LICENSE_"):  # (another's licence text needs no record)
                files[os.path.relpath(os.path.join(d, n), folder).replace("\\", "/")] = {
                    "licence": "CC0-1.0", "source": "test", "original_derived": False}
    put(os.path.join(folder, "LICENCES.json"), json.dumps({"files": files}).encode())


def listing(pack):
    with zipfile.ZipFile(pack) as z:
        return json.loads(z.read("pack.json")), json.loads(z.read("pack-files.json"))


# ---- raw zip surgery (for the damaged packs) --------------------------------------------------------------------

def raw_entries(pack):
    """Every entry of a pack as (name, method, crc, size, its zip data as stored, date_time)."""
    out = []
    with zipfile.ZipFile(pack) as z, open(pack, "rb") as f:
        for m in z.infolist():
            f.seek(m.header_offset)
            h = f.read(30)
            n, e = struct.unpack_from("<HH", h, 26)
            f.seek(m.header_offset + 30 + n + e)
            out.append([m.filename, m.compress_type, m.CRC, m.file_size, f.read(m.compress_size), m.date_time])
    return out


def rezip(src, dst, change):
    """A copy of a pack with change(entries, listing) applied (entries as raw_entries; listing pack-files.json's
    object); pack-files.json written again from the listing."""
    ents = raw_entries(src)
    lst = json.loads(zipfile.ZipFile(src).read("pack-files.json"))
    change(ents, lst)
    z = package.ZipOut(dst)
    for name, method, crc, size, data, dt in ents:
        if name == "pack-files.json":
            text = json.dumps(lst, indent=0).encode()
            z.add(name, 0, package.zlib.crc32(text), len(text), text, dt)
        else:
            z.add(name, method, crc, size, data, dt)
    z.close()
    return dst


def decode(z, name, f):
    raw = z.read(name)
    return package.unfilter_entry(raw, f["filter"], f["filter_header"]) if "filter" in f else raw


# ---- the parts of the test --------------------------------------------------------------------------------------

def test_filters():
    rng = random.Random(3)
    np_state = package.numpy_or_none()
    note(f"numpy for the packing side: {'yes ' + np_state.__version__ if np_state is not None else 'no'}")
    bad = []
    count = 0
    for name in package.FILTERS:
        bs = 8 if name == "t8" else 16
        for nblocks in (0, 1, 2, 3, 7, 64, 1000):
            for tail in (0, 1, 5, bs - 1):
                body = blocks("BC7" if name == "bc7m" else ("BC1" if bs == 8 else "BC5"), nblocks * bs, rng) + rng.randbytes(tail)
                f = package.filter_body(name, body)
                back = bytes(package.unfilter_body(name, f))
                count += 1
                if back != body or len(f) != len(body):
                    bad.append((name, nblocks, tail))
    check(not bad, f"every filter round-trips on {count} bodies (0 to 1000 blocks, tails of 0, 1, 5 and block-1 bytes){': ' + str(bad[:5]) if bad else ''}")
    # (numpy's bc7m and the standard library's give the same bytes)
    body = blocks("BC7", 16 * 5000, rng) + b"xyz"
    a = package.filter_body("bc7m", body)
    package._NUMPY[:] = [None]
    b = package.filter_body("bc7m", body)
    package._NUMPY[:] = []
    check(a == b, "bc7m: numpy and the standard library give the same bytes")
    # (by hand: the layout written in docs/ui-answers.md, on 3 blocks of modes 6, 1, 6 and a 2-byte tail)
    blk = [bytes([0x40]) + bytes(range(1, 16)), bytes([0x02]) + bytes(range(101, 116)), bytes([0xC0]) + bytes(range(201, 216))]
    body = b"".join(blk) + b"\xAA\xBB"
    want = bytes([0x40, 0x02, 0xC0]) + bytes(range(101, 116)) + b"".join(bytes([1 + j, 201 + j]) for j in range(15)) + b"\xAA\xBB"
    check(package.filter_body("bc7m", body) == want, "bc7m by hand: byte 0 of every block, then mode 1's rest, then mode 6's transposed, then the tail")
    want16 = b"".join(bytes(b[j] for b in blk) for j in range(16)) + b"\xAA\xBB"
    check(package.filter_body("t16", body) == want16, "t16 by hand: byte j of every block for j = 0..15, then the tail")
    # (whole DDS files of every format, legacy and DX10, odd sizes)
    bad = []
    for fmt, w, h, dx in (("BC7", 64, 64, True), ("BC5", 13, 7, True), ("BC5", 64, 32, False), ("BC4", 33, 17, True),
                          ("BC4", 16, 16, False), ("BC1", 5, 3, False), ("BC1", 128, 64, True), ("BC3", 9, 31, False),
                          ("BC3", 64, 64, True), ("BC7", 1, 1, True), ("BC7", 7, 129, True)):
        d = dds(fmt, w, h, dx10=dx, seed=w * h)
        info = package.dds_info(d[:148], len(d))
        if not info or not info["fills"]:
            bad.append((fmt, w, h, dx, "header"))
            continue
        for f in package.FORMAT_FILTERS[info["format"]]:
            e = d[:info["header"]] + package.filter_body(f, d[info["header"]:])
            if package.unfilter_entry(e, f, info["header"]) != d or e[:info["header"]] != d[:info["header"]]:
                bad.append((fmt, w, h, dx, f))
    check(not bad, f"every filter round-trips on whole DDS files: BC7, BC5, BC4, BC1, BC3, DX10 and legacy, sizes 1x1 to 128, "
                   f"widths not multiples of 4{': ' + str(bad) if bad else ''}")


def test_world():
    top = mk("world")
    work, mods, maps = make_world(top)
    faf = os.path.join(mods, "faf_base")
    out = mk("packs")
    # -- the selection rules
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "all.fapack"), "--made", MADE,
                     "--split-top", os.path.join(out, "all-hd.fapack"), "--workers", "1")
    check(code == 0, "pack --split-top of the whole units folder: exit 0")
    note("\n     ".join(l for l in text.splitlines() if "  ON " in l or "  whole " in l or "packed" in l))
    info, lst = listing(os.path.join(out, "all.fapack"))
    hinfo, hlst = listing(os.path.join(out, "all-hd.fapack"))
    paths = [f["path"] for f in lst["files"]]
    folders = {p.split("/")[1] for p in paths}
    check(folders == {"UEL0001", "URL0001", "XSL0001", "UAL0001", "QQX0001", "_terrain", "_effects", "_ui", "_maps"},
          f"the selection: the private unit, the mod unit, the held unit left out ({sorted(folders)})")
    check(not any(".bak" in p for p in paths), "no *.bak_* file packed")
    planted = []
    for n, args in enumerate([["units", work]] + [["units", work, "--faction", f] for f in ("uef", "cybran", "aeon", "seraphim")] +
                             [["units", work, "--only", "_effects,_terrain,_ui,_maps"], ["units-faf", faf], ["maps", maps]]):
        one = os.path.join(out, f"planted{n}.fapack")
        code, _ = pkg("pack", "--kind", args[0], "--from", args[1], *args[2:], "--out", one, "--made", MADE)
        planted.append((code, sum(re.search(r"077[789]|078[01]", f["path"]) is not None for f in listing(one)[1]["files"]) if code == 0 else -1))
        if n == 6 and code == 0:
            check({f["path"].split("/")[1] for f in listing(one)[1]["files"]} == {"ZEB9501"}, "FAF's units: the one MODS.json names, alone")
    check(all(p == (0, 0) for p in planted), f"what was planted in work_mods stands in none of the eight packs: {planted}")
    code, _ = pkg("pack", "--kind", "units-mods", "--from", mods, "--out", os.path.join(out, "mods.fapack"), "--made", MADE)
    check(code != 0, "a mod marked NEVER: no pack of it")
    in_maps = sorted(p for p in paths if p.startswith("units/_maps/"))
    check(in_maps == ["units/_maps/TESTMAP/LICENCES.json", "units/_maps/TESTMAP/env/props/rock_lod0.scm",
                      "units/_maps/TESTMAP/env/props/rock_prop.bp"],
          f"_maps whole at units/_maps/<map>/... (no export/moho64), its lab notes left out: {in_maps}")
    check("_maps" in info["shared"] and "_maps" not in info["units"], f"_maps a shared folder, not a unit: {info['shared']}")
    check(info["format"] == "fapack 2" and info["hd_pack"] == "all-hd" and info["textures"] == "standard"
          and hinfo["group"] == "hd" and hinfo["base"] == "all" and hinfo["requires"] == ["all"],
          "pack.json: format 2; the base names its hd pack and says standard; the hd pack's group, base and requires")
    on = {f["path"].rsplit("/", 1)[-1] for f in lst["files"] if "reduced" in f}
    want_on = {"UEL0001_lab_albedo.dds", "UEL0001_lab_normal.dds", "UEL0001_wreck_lab_albedo.dds", "UEL0001_lab_ao.dds",
               "UEL0001_lab_masks.dds", "UEL0001_lab_damage_normal.dds", "URL0001_lab_albedo.dds", "URL0001_lab_normal.dds",
               "URL0001_wreck_lab_albedo.dds", "setonsr_grass_albedo_4k.dds", "setonsr_grass_normal_4k.dds",
               "setonsr_grass_arh_4k.dds", "setonsr_snow_thin_cover.dds"}
    check(on == want_on, f"the positive list: unit roles of 2048 and up, the ground's 4k material maps, the thin snow cover"
                         f"{'; differs: ' + str(sorted(on ^ want_on)) if on != want_on else ''}")
    for why in ("smaller than 2048", "a cube map", "not block-compressed", "its levels do not fill the file", "not a unit texture role",
                "the ground's 8k tier", "ground: not a material map", "effects (particles"):
        check(why in text, f"left whole and said why: {why}")
    # -- the faction rule, --except, --files, --except-files
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "uef.fapack"), "--faction", "uef", "--made", MADE)
    i2, l2 = listing(os.path.join(out, "uef.fapack"))
    check(code == 0 and i2["units"] == ["UEL0001"] and i2["shared"] == [] and {f["path"].split("/")[1] for f in l2["files"]} == {"UEL0001"},
          "--faction uef: UEL0001 only (no shared folder, not the held UEL0105)")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "other.fapack"), "--faction", "other", "--made", MADE)
    i3, _ = listing(os.path.join(out, "other.fapack"))
    check(code == 0 and i3["units"] == ["QQX0001"], f"--faction other: QQX0001 only (not the refused BEL0402 nor MIS0401): {i3['units']}")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "x.fapack"), "--faction", "seraphim",
                     "--except", "XSL0001", "--made", MADE)
    check(code != 0 and "no files to pack" in text, "--faction seraphim --except XSL0001: nothing left, refused")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "x.fapack"), "--only", "MIS0401")
    check(code != 0 and "private" in text, "--only naming the private unit: refused")
    bad = os.path.join(top, "visuals", "work_private_map")
    put(os.path.join(bad, "_maps", "TESTMAP", "env", "props", "mitsurugi_gate_prop.bp"), b"PropBlueprint { }")
    code, text = pkg("pack", "--kind", "units", "--from", bad, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "private" in text, "a private faction's file deep in _maps: the pack refused")
    # (the licence gate, the engine's release condition 2026-12-16: every file of _maps in its map's LICENCES.json)
    lic = os.path.join(top, "visuals", "work_lic")
    put(os.path.join(lic, "_maps", "M", "env", "a.bp"), b"PropBlueprint { }")
    put(os.path.join(lic, "_maps", "M", "env", "b.scm"), b"mesh")
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "no LICENCES.JSON" in text, "_maps without LICENCES.json: refused")
    put(os.path.join(lic, "_maps", "M", "LICENCES.json"), json.dumps({"files": {
        "env/a.bp": {"licence": "CC0-1.0", "source": "x", "original_derived": False},
        "env/b.scm": {"licence": "CC0-1.0", "source": "x"}}}).encode())
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "env/b.scm: original_derived is not false" in text and "a.bp" not in text,
          "a file whose record does not say original_derived false: refused, the others not named")
    put(os.path.join(lic, "_maps", "M", "env", "c.dds"), b"tex")
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "env/c.dds: not in its LICENCES.JSON" in text, "a file missing from LICENCES.json: refused")
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "lab.fapack"), "--made", MADE,
                     "--maps-unverified")
    li, _ = listing(os.path.join(out, "lab.fapack")) if code == 0 else ({}, None)
    check(code == 0 and li.get("lab_only") is True, "--maps-unverified: packed, pack.json says lab_only")
    code, text = pkg("publish", "--packs", os.path.join(out, "lab.fapack"), "--out", mk("pub_lab"), "--part-bytes", str(1 << 20))
    check(code != 0 and "lab_only" in text, "publish refuses a lab_only pack")
    # (the read of 6c030aa8: the gate keyed on where a file comes from; publish requires its positive mark)
    put(os.path.join(lic, "_maps", "M", "env", "c.dds"), b"tex2")
    put(os.path.join(lic, "_maps", "M", "LICENCES.json"), b"\xef\xbb\xbf" + json.dumps({"files": {
        "env/a.bp": {"licence": "CC0-1.0", "source": "x", "original_derived": False},
        "env/b.scm": {"licence": "own", "source": "x", "original_derived": False},
        "env/c.dds": {"licence": ["CC0-1.0"], "source": "x", "original_derived": False}}}).encode())
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "env/c.dds: licence ['CC0-1.0']" in text and "Traceback" not in text,
          "a record with a BOM read; a licence that is not a word: refused by name, no traceback")
    put(os.path.join(lic, "_maps", "M", "LICENCES.json"), json.dumps({"files": {
        "env/a.bp": {"licence": "CC0-1.0", "source": "x", "original_derived": False},
        "env/b.scm": {"licence": "own", "source": "x", "original_derived": False},
        "env/c.dds": {"licence": "own", "source": "x", "original_derived": "stock_heights"}}}).encode())
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "stock_heights without a basis" in text, "a file from stock heights without a basis: refused")
    put(os.path.join(lic, "_maps", "M", "LICENCES.json"), json.dumps({"files": {
        "env/a.bp": {"licence": "CC0-1.0", "source": "x", "original_derived": False},
        "env/b.scm": {"licence": "own", "source": "x", "original_derived": False},
        "env/c.dds": {"licence": "own", "source": "x", "original_derived": "stock_heights", "basis": "Chris 2026-12-16"}}}).encode())
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "ok.fapack"), "--made", MADE)
    oi, _ = listing(os.path.join(out, "ok.fapack")) if code == 0 else ({}, None)
    check(code == 0 and oi.get("maps_licence_checked") is True and oi.get("maps_stock_heights") == 1,
          "every file licensed (one from stock heights, with its basis): packed, maps_licence_checked, maps_stock_heights 1")
    put(os.path.join(lic, "_maps", "loose.dds"), b"tex")
    code, text = pkg("pack", "--kind", "units", "--from", lic, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "directly in _maps" in text, "a file directly in _maps, in no map's folder: refused")
    mods2 = os.path.join(top, "visuals", "work_mods_lic")
    with open(os.path.join(mk("unused_mods2"), "x"), "w"):
        pass
    put(os.path.join(mods2, "MODS.json"), json.dumps({"mods": {"modA": {"units": [], "mod_uid": "y"}}}).encode())
    put(os.path.join(mods2, "modA", "_maps", "M", "b.dds"), b"tex")
    code, text = pkg("pack", "--kind", "units-mods", "--from", mods2, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and ("no LICENCES.JSON" in text or "no files to pack" in text),
          f"a mod's own _maps without a record: not packed ({text.strip().splitlines()[-1][:120] if text.strip() else ''})")
    def unmark(ents, lst):
        for i, (name, method, crc, size, data, dt) in enumerate(ents):
            if name == "pack.json":
                assert method == 0, "pack.json stored"
                j = json.loads(data); j.pop("maps_licence_checked", None); d = json.dumps(j).encode()
                ents[i] = (name, 0, package.zlib.crc32(d), len(d), d, dt)
    old = os.path.join(out, "old.fapack")
    rezip(os.path.join(out, "ok.fapack"), old, unmark)
    code, text = pkg("publish", "--packs", old, "--out", mk("pub_old"), "--part-bytes", str(1 << 20))
    check(code != 0 and "maps_licence_checked" in text, "publish refuses a pack with _maps files and no maps_licence_checked")
    code, text = pkg("publish", "--packs", os.path.join(out, "ok.fapack"), "--out", mk("pub_ok"), "--part-bytes", str(1 << 20))
    check(code == 0, "publish takes the checked pack")
    # (_terrain under the record, the engine 12-16: one LICENCES.json at the folder, every file in it)
    tw = os.path.join(top, "visuals", "work_ter")
    put(os.path.join(tw, "_terrain", "export", "moho64", "env", "remaster", "g", "g_albedo.dds"), b"tex")
    code, text = pkg("pack", "--kind", "units", "--from", tw, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "_terrain: no LICENCES.JSON" in text, "_terrain without its record: refused")
    terrain_record(os.path.join(tw, "_terrain"))
    put(os.path.join(tw, "_terrain", "export", "moho64", "env", "remaster", "g", "g_new.dds"), b"tex")
    code, text = pkg("pack", "--kind", "units", "--from", tw, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "export/moho64/env/remaster/g/g_new.dds: not in its LICENCES.JSON" in text, "_terrain: a file missing from the record, refused")
    terrain_record(os.path.join(tw, "_terrain"))
    code, text = pkg("pack", "--kind", "units", "--from", tw, "--out", os.path.join(out, "ter.fapack"), "--made", MADE)
    ti, _ = listing(os.path.join(out, "ter.fapack")) if code == 0 else ({}, None)
    check(code == 0 and ti.get("maps_licence_checked") is True, "_terrain fully recorded: packed and marked")
    # (side files for a stock map the player has: a map folder without its .scmap, render-only)
    sm = os.path.join(top, "visuals", "maps_side")
    put(os.path.join(sm, "x1ca_001", "x1ca_001_fx.json"), b"{}")
    put(os.path.join(sm, "x1ca_001", "overlay", "look.json"), b"{}")
    put(os.path.join(sm, "x1ca_001", "SHA256.txt"), b"lab note")
    put(os.path.join(sm, "x1ca_001", "LICENCES.json"), json.dumps({"files": {
        "x1ca_001_fx.json": {"licence": "own", "source": "x", "original_derived": False},
        "overlay/look.json": {"licence": "own", "source": "x", "original_derived": False}}}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", sm, "--out", os.path.join(out, "side.fapack"), "--made", MADE)
    si2, sl2 = listing(os.path.join(out, "side.fapack")) if code == 0 else ({}, {"files": []})
    check(code == 0 and si2.get("side_maps") == ["x1ca_001"] and si2.get("maps_licence_checked") is True
          and not any("SHA256" in f["path"] for f in sl2["files"]), f"side files of a stock map: packed, marked, the lab note left out ({code})")
    put(os.path.join(sm, "x1ca_001", "x1ca_001_script.lua"), b"-- a mission script")
    code, text = pkg("pack", "--kind", "maps", "--from", sm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "render-only" in text, "side files holding a .lua: refused")
    os.remove(os.path.join(sm, "x1ca_001", "x1ca_001_script.lua"))
    put(os.path.join(sm, "NOT_A_MAP", "a.json"), b"{}")
    code, text = pkg("pack", "--kind", "maps", "--from", sm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "no stock map is called NOT_A_MAP" in text, "a folder without its .scmap and no stock map's name: refused")
    shutil.rmtree(os.path.join(sm, "NOT_A_MAP"))
    put(os.path.join(sm, "x1ca_001", "old.luac"), b"x")
    code, text = pkg("pack", "--kind", "maps", "--from", sm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "render-only" in text and "old.luac" in text, "side files: a type not on the render list (.luac) refused")
    os.remove(os.path.join(sm, "x1ca_001", "old.luac"))
    put(os.path.join(sm, "SCMP_009", "SCMP_009.scmap"), b"map")
    code, text = pkg("pack", "--kind", "maps", "--from", sm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "a stock map's name with a .scmap" in text, "a stock map's folder with a .scmap: refused (never a map of ours)")
    # (the second read: a junction into _maps from a folder without _maps on its path; the maps kind under the record)
    os.remove(os.path.join(lic, "_maps", "loose.dds"))
    q = os.path.join(lic, "_maps", "Q")
    put(os.path.join(q, "t.dds"), b"tex")
    jm = os.path.join(top, "visuals", "maps_j")
    put(os.path.join(jm, "R", "R.scmap"), b"map")
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": {
        "R.scmap": {"licence": "own", "source": "x", "original_derived": "stock_heights", "basis": "test"}}}).encode())
    subprocess.run(["cmd", "/c", "mklink", "/J", os.path.join(jm, "R", "props"), q], capture_output=True)
    if os.path.isdir(os.path.join(jm, "R", "props")):
        code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
        check(code != 0 and "_maps/Q: no LICENCES.JSON" in text, "a junction into _maps from a map folder: the file checked by where it lies, refused")
        os.rmdir(os.path.join(jm, "R", "props"))
    else:
        check(False, "a junction could be made for the test")
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "mr.fapack"), "--made", MADE)
    mi, _ = listing(os.path.join(out, "mr.fapack")) if code == 0 else ({}, None)
    check(code == 0 and mi.get("maps_licence_checked") is True and mi.get("maps_stock_heights") == 1,
          "the maps kind: a map whose files are all in its record packs, marked checked")
    put(os.path.join(jm, "R", "R_scenario.lua"), b"ScenarioInfo = { map = '/maps/R/R.scmap' }")
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "maps_j/R/R_scenario.lua: not in its LICENCES.JSON" in text, "the maps kind: a file missing from the record, refused")
    put(os.path.join(jm, "R", "env", "rock.bp"), b"PropBlueprint { }")
    put(os.path.join(jm, "R", "env", "rock_albedo.dds"), b"tex")
    rec = {"R.scmap": {"licence": "own", "source": "x", "original_derived": "stock_heights", "basis": "test"},
           "R_scenario.lua": {"licence": "own", "source": "x", "original_derived": "stock_data", "basis": "test"},
           "env/rock.bp": {"licence": "own", "source": "x", "original_derived": "stock_data", "basis": "test"},
           "env/rock_albedo.dds": {"licence": "own", "source": "x", "original_derived": "stock_data", "basis": "test"}}
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "env/rock_albedo.dds: stock_data is only for .bp, .lua files" in text and "rock.bp" not in text
          and "R_scenario.lua" not in text, "stock_data: taken for a script and a blueprint, refused for a texture")
    rec["env/rock_albedo.dds"] = {"licence": "own", "source": "x", "original_derived": False}
    rec["R_scenario.lua"] = {"licence": "own", "source": "x", "original_derived": "stock_data"}
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "stock_data without a basis" in text, "stock_data without a basis: refused")
    rec["R_scenario.lua"]["basis"] = "test"
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "ms.fapack"), "--made", MADE)
    si, _ = listing(os.path.join(out, "ms.fapack")) if code == 0 else ({}, None)
    check(code == 0 and si.get("maps_stock_data") == 2 and si.get("maps_stock_heights") == 1, "stock_data with its basis: packed and counted")
    put(os.path.join(jm, "R", "env", "rock_lod0.scm"), b"mesh")
    rec["env/rock_lod0.scm"] = {"licence": "own", "source": "x", "original_derived": "stock_skeleton", "basis": "test"}
    rec["env/rock.bp"] = {"licence": "own", "source": "x", "original_derived": "stock_skeleton", "basis": "test"}
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
    check(code != 0 and "env/rock.bp: stock_skeleton is only for .scm files" in text and "rock_lod0" not in text,
          "stock_skeleton: taken for a .scm, refused for a blueprint")
    rec["env/rock.bp"] = {"licence": "own", "source": "x", "original_derived": "stock_data", "basis": "test"}
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "sk.fapack"), "--made", MADE)
    ki, _ = listing(os.path.join(out, "sk.fapack")) if code == 0 else ({}, None)
    check(code == 0 and ki.get("maps_stock_skeleton") == 1 and ki.get("maps_stock_data") == 2, "stock_skeleton with its basis: packed and counted")
    # (STOCK_BUILDS.json: blueprints built on the player's PC from their own game files, never packed)
    put(os.path.join(jm, "R", "env", "fafrock_prop.bp"), b"PropBlueprint { Economy = { ReclaimMassMax = 9 } }")
    rec["STOCK_BUILDS.json"] = {"licence": "own", "source": "x", "original_derived": False}
    put(os.path.join(jm, "R", "LICENCES.json"), json.dumps({"files": rec}).encode())
    builds = {"env/fafrock_prop.bp": {"base": "/env/Evergreen/Props/Rocks/Rock01_prop.bp",
                                      "set": {"Display.UniformScale": 0.5, "Interface.HelpText": "Rock"}, "unset": []}}
    put(os.path.join(jm, "R", "STOCK_BUILDS.json"), json.dumps({"files": builds}).encode())
    code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "sb.fapack"), "--made", MADE)
    bi, bl = listing(os.path.join(out, "sb.fapack")) if code == 0 else ({}, None)
    names = [f["path"] for f in (bl or {}).get("files", [])] if isinstance(bl, dict) else []
    check(code == 0 and bi.get("stock_builds") == 1 and not any("fafrock" in n for n in names)
          and any(n.endswith("STOCK_BUILDS.json") for n in names),
          f"STOCK_BUILDS.json: its blueprint left out (not even in the record), the file itself packed, stock_builds 1 ({code})")
    code, text = pkg("publish", "--packs", os.path.join(out, "sb.fapack"), "--out", mk("pub_sb"), "--part-bytes", str(1 << 20))
    code2, text2 = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--except-files",
                       "*STOCK_BUILDS.json", "--made", MADE)
    check(code2 != 0 and "nothing would build its blueprints" in text2, "STOCK_BUILDS.json left out by --except-files: refused")
    code2, text2 = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "part.fapack"), "--files", "*.scmap", "--made", MADE)
    pi, _ = listing(os.path.join(out, "part.fapack")) if code2 == 0 else ({}, None)
    check(code2 == 0, f"a part of the map without its blueprints to build needs no STOCK_BUILDS.json ({code2})" + ("" if code2 == 0 else ": " + text2[-300:]))
    with zipfile.ZipFile(os.path.join(out, "part.fapack")) as z, zipfile.ZipFile(os.path.join(out, "lost.fapack"), "w") as y:
        for i in z.infolist():  # (a pack of an earlier package.py: blueprints left out, nothing to build them from)
            y.writestr(i, json.dumps(dict(json.loads(z.read(i)), stock_builds=1)) if i.filename == "pack.json" else z.read(i))
    code2, text2 = pkg("publish", "--packs", os.path.join(out, "lost.fapack"), "--out", mk("pub_lost"), "--part-bytes", str(1 << 20))
    check(code2 != 0 and "holds no STOCK_BUILDS.json" in text2, "publish refuses a pack whose blueprints nothing would build")
    check(code == 0, f"publish takes a pack whose blueprints the program builds at its start ({code})" + ("" if code == 0 else ": " + text[-300:]))
    for bad, why in (({"env/nosuch_prop.bp": builds["env/fafrock_prop.bp"]}, "no such file"),
                     ({"env/fafrock_prop.bp": {"set": {}, "unset": []}}, "no \"base\""),
                     ({"env/fafrock_prop.bp": {"base": "/x.bp", "set": {"a b": 1}, "unset": []}}, "dotted field names"),
                     ({"env/fafrock_prop.bp": {"base": "/x.bp", "set": {"A": None}, "unset": []}}, "a null"),
                     ({"env/fafrock_prop.bp": {"base": "/x.bp", "set": {"A": float("nan")}, "unset": []}}, "NaN is no number"),
                     ({"../R/env/fafrock_prop.bp": builds["env/fafrock_prop.bp"]}, "below the map's folder"),
                     ({os.path.join(jm, "R", "env", "fafrock_prop.bp").replace("\\", "/"): builds["env/fafrock_prop.bp"]},
                      "below the map's folder")):
        put(os.path.join(jm, "R", "STOCK_BUILDS.json"), json.dumps({"files": bad}).encode())
        code, text = pkg("pack", "--kind", "maps", "--from", jm, "--out", os.path.join(out, "x.fapack"), "--made", MADE)
        check(code != 0 and why in text, f"STOCK_BUILDS.json refused: {why}")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "x.fapack"), "--only", "BEL0402")
    check(code != 0 and "never ships" in text, "--only naming a mod unit: refused")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "u8k.fapack"), "--only", "_terrain",
                     "--files", "*8k*.dds", "--made", MADE)
    _, l4 = listing(os.path.join(out, "u8k.fapack"))
    check(code == 0 and sorted(f["path"].rsplit("/", 1)[-1] for f in l4["files"]) == ["setonsr_grass_albedo_8k.dds", "setonsr_grass_autumn_albedo_8k.dds"],
          "--only _terrain --files *8k*.dds: the two 8k files")
    check(sum(1 for f in l4["files"] if "copy_of" in f) == 1, "the two identical 8k files: stored once, the second a copy_of")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "no8k.fapack"), "--only", "_terrain,_effects",
                     "--except-files", "*8k*.dds", "--made", MADE)
    _, l5 = listing(os.path.join(out, "no8k.fapack"))
    check(code == 0 and not any("_8k" in f["path"] for f in l5["files"]) and any("_effects" in f["path"] for f in l5["files"]),
          "--except-files *8k*.dds: the shared folders without the 8k files")
    # -- bought Fab grounds: refused by their name, and where one of our texts names one
    ter = os.path.join(work, "_terrain", "export", "moho64")
    mp = os.path.join(os.path.dirname(work), "maps")
    bad = [("units", work, "_terrain", os.path.join(ter, "env", "remaster", "setonsr_fab_grass", "setonsr_fab_grass_albedo_4k.dds"), b"x"),
           ("units", work, "_terrain", os.path.join(ter, "env", "remaster", "cover_setonsq", "cards.dds"), b"x"),
           ("units", work, "_terrain", os.path.join(ter, "more.json"), b'{"materials": {"setonsr_fab_soil": {}}}'),
           ("maps", mp, "SETONS_R", os.path.join(mp, "SETONS_R", "materials.json"), b'{"layers": {"1": {"material": "setonsr_fab_sand_dry"}}}'),
           ("maps", mp, "SETONS_Q", os.path.join(mp, "SETONS_Q", "SETONS_Q.scmap"), b"x")]
    for kind, src, only, path, data in bad:
        put(path, data)
        code, text = pkg("pack", "--kind", kind, "--from", src, "--out", os.path.join(out, "x.fapack"), "--only", only, "--made", MADE)
        check(code != 0 and "bought Fab file" in text, f"a bought ground, {os.path.basename(path)}: refused")
        os.remove(path)
        if not os.listdir(os.path.dirname(path)):
            os.rmdir(os.path.dirname(path))
    # -- the entries: filters, stored, copies
    filt = {}
    for f in lst["files"]:
        filt[f.get("filter", "-")] = filt.get(f.get("filter", "-"), 0) + 1
    check(all(k in filt for k in ("t16", "t8", "bc7m")), f"the filters in use in the pack: {filt}")
    copies = [f for f in lst["files"] if "copy_of" in f]
    check(len(copies) >= 2 and all(c["copy_of"] in paths for c in copies),
          f"identical files once: {len(copies)} copy_of entries ({[c['path'].rsplit('/', 1)[-1] for c in copies]})")
    with zipfile.ZipFile(os.path.join(out, "all.fapack")) as z:
        names = [m.filename for m in z.infolist()]
        methods = {m.filename: m.compress_type for m in z.infolist()}
        check(names[0] == "pack.json" and names[-1] == "pack-files.json" and methods["pack.json"] == 0,
              "pack.json first and stored, pack-files.json last")
        check(not any(c["path"] in names for c in copies), "a copy has no zip entry of its own")
        check(z.testzip() is None, "zipfile's own test: every entry's CRC right")
        # (the reduced files: valid DDS of half the size whose levels are the original's levels 1..n)
        bad = []
        n_red = 0
        for f in lst["files"]:
            if "reduced" not in f or "copy_of" in f:
                continue
            n_red += 1
            red = decode(z, f["path"], f)
            orig = open(source_of(f["path"], work, faf, None), "rb").read()
            oi = package.dds_info(orig[:148], len(orig))
            ri = package.dds_info(red[:148], len(red))
            top = oi["header"] + oi["levels"][0]
            if not (ri and ri["fills"] and ri["width"] == oi["width"] // 2 and ri["height"] == oi["height"] // 2
                    and ri["mips"] == oi["mips"] - 1 and ri["levels"] == oi["levels"][1:] and red[ri["header"]:] == orig[top:]
                    and ri["format"] == oi["format"] and red[128:ri["header"]] == orig[128:oi["header"]]
                    and f["reduced"]["full_sha256"] == sha(orig) and f["sha256"] == sha(red)):
                bad.append(f["path"])
        check(n_red >= 10 and not bad, f"{n_red} reduced files: valid DDS of half the size, one level fewer, their levels the "
                                       f"original's levels 1..n, the DX10 extension unchanged{': ' + str(bad) if bad else ''}")
    # -- install: base alone (standard), verify; hd on top (full), verify; both in one run
    inst = mk("inst", "split")
    code, text = pkg("unpack", "--pack", os.path.join(out, "all.fapack"), "--into", inst)
    check(code == 0, "unpack of the base pack")
    rec = json.load(open(os.path.join(inst, "packs", "all.json"), encoding="utf-8"))
    check(rec["textures"] == "standard" and all(e["state"] == "standard" for e in rec["files"] if "reduced" in e),
          "after the base: packs/all.json says textures standard, every reduced file state standard")
    bad = [f["path"] for f in lst["files"] if "reduced" not in f
           and sha_file(os.path.join(inst, *f["path"].split("/"))) != sha_file(source_of(f["path"], work, faf, None))]
    check(not bad, f"after the base: every whole file equals its source ({len(lst['files']) - len(on)} files, the copies too)")
    code, text = pkg("verify", "--folder", inst)
    check(code == 0 and "textures standard" in text, "verify after the base: exit 0, textures standard")
    for n in ("setup.json", "uninstall.exe", "stray.txt"):  # (the first two the installer writes)
        with open(os.path.join(inst, n), "wb") as f:
            f.write(b"x")
    code, text = pkg("verify", "--folder", inst)
    check(code == 1 and "not listed 1," in text and "stray.txt" in text, "verify knows the installer's own files, and names a stray one")
    for n in ("setup.json", "uninstall.exe", "stray.txt"):  # (out again: the folder is compared below)
        os.replace(os.path.join(inst, n), os.path.join(T, n))
    snap = tree(inst)
    # (an hd pack without its base: refused, nothing written)
    lone = mk("inst", "lone")
    code, text = pkg("unpack", "--pack", os.path.join(out, "all-hd.fapack"), "--into", lone)
    check(code != 0 and "install all first" in text and tree(lone) == {} and dirs_of(lone) == ["."],
          "an hd pack without its base installed: refused, nothing written")
    code, text = pkg("unpack", "--pack", os.path.join(out, "all-hd.fapack"), "--into", inst)
    check(code == 0, "unpack of the hd pack on top of the base")
    bad = [p for p in paths if sha_file(os.path.join(inst, *p.split("/"))) != sha_file(source_of(p, work, faf, None))]
    check(not bad, f"after base + hd: EVERY file is the original, byte for byte ({len(paths)} files){': ' + str(bad[:3]) if bad else ''}")
    rec = json.load(open(os.path.join(inst, "packs", "all.json"), encoding="utf-8"))
    hrec = json.load(open(os.path.join(inst, "packs", "all-hd.json"), encoding="utf-8"))
    check(rec["textures"] == "full" and rec["hd_installed"] == "all-hd" and all(
        e["state"] == "full" and e["bytes"] == e["reduced"]["full_bytes"] and e["sha256"] == e["reduced"]["full_sha256"]
        for e in rec["files"] if "reduced" in e), "after the hd: the base's record names the full size and sha256, state full")
    check(len(hrec["rebuilt"]) == len(on) and hrec["files"] == [], "the hd pack's record lists what it rebuilt")
    code, text = pkg("verify", "--folder", inst)
    check(code == 0 and "textures full" in text, "verify after base + hd: exit 0, textures full")
    code, text = pkg("unpack", "--pack", os.path.join(out, "all-hd.fapack"), "--into", inst)
    check(code == 0 and json.load(open(os.path.join(inst, "packs", "all-hd.json")))["already_full"] == len(on),
          "the hd pack installed again: every file already full, left as it is")
    both = mk("inst", "both")
    code, text = pkg("unpack", "--pack", os.path.join(out, "all.fapack"), os.path.join(out, "all-hd.fapack"), "--into", both)
    check(code == 0 and tree(both, skip=("packs/",)) == tree(inst, skip=("packs/",)), "base and hd in one run: the originals")
    # (the base installed again over a full install: standard again; verify says the hd record no longer holds)
    again = mk("inst", "again")
    pkg("unpack", "--pack", os.path.join(out, "all.fapack"), os.path.join(out, "all-hd.fapack"), "--into", again)
    pkg("unpack", "--pack", os.path.join(out, "all.fapack"), "--into", again)
    code, text = pkg("verify", "--folder", again)
    check(code != 0 and "install the hd pack again" in text, "the base installed again after the hd: verify names the stale hd record")
    # -- format 1 still unpacks
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "v1.fapack"), "--format", "1", "--faction", "cybran")
    v1 = mk("inst", "v1")
    code2, text2 = pkg("unpack", "--pack", os.path.join(out, "v1.fapack"), "--into", v1)
    i1, l1 = listing(os.path.join(out, "v1.fapack"))
    check(code == 0 and code2 == 0 and i1["format"] == "fapack 1" and all(
        sha_file(os.path.join(v1, *f["path"].split("/"))) == sha_file(source_of(f["path"], work, faf, None)) for f in l1["files"]),
        "a format-1 pack (--format 1) still unpacks, every file its source")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "v1x.fapack"), "--format", "1",
                     "--split-top", os.path.join(out, "v1x-hd.fapack"))
    check(code != 0 and "need --format 2" in text, "--split-top with --format 1: refused")
    return work, mods, maps, out, snap


def test_damage(work, out):
    base, hdp = os.path.join(out, "all.fapack"), os.path.join(out, "all-hd.fapack")
    _, lst = listing(base)
    _, hlst = listing(hdp)
    dmg = mk("damaged")

    def first(pred, files):
        return next(f for f in files if pred(f))

    def refused(pack, what, need=None, on_base=False):
        into = mk("inst", "dmg-" + re.sub(r"\W+", "_", what)[:40])
        if on_base:
            pkg("unpack", "--pack", base, "--into", into)
        before, dirs = tree(into), dirs_of(into)
        code, text = pkg("unpack", "--pack", pack, "--into", into)
        fa = [os.path.join(b, n) for b, _, fs in os.walk(into) for n in fs if n.endswith(".fapart")]
        ok = code != 0 and tree(into) == before and dirs_of(into) == dirs and not fa and (need is None or need in text)
        check(ok, f"{what}: refused, nothing written")
        if not ok:
            note(text[-600:])

    deflated = first(lambda f: "copy_of" not in f and "filter" in f, lst["files"])

    def flip(ents, l):
        for e in ents:
            if e[0] == deflated["path"]:
                b = bytearray(e[4])
                b[len(b) // 2] ^= 0xFF
                e[4] = bytes(b)
    refused(rezip(base, os.path.join(dmg, "flip.fapack"), flip), "flipped bytes in a deflate stream")

    def wrong_sha(ents, l):
        f = first(lambda f: f["path"] == lst["files"][-1]["path"], l["files"])
        f["sha256"] = "0" * 64
    refused(rezip(base, os.path.join(dmg, "sha.fapack"), wrong_sha), "a wrong sha256 in pack-files.json (the pack's last file)", "sha256")

    def copy_missing(ents, l):
        f = first(lambda f: "copy_of" in f, l["files"])
        f["copy_of"] = "units/NOPE0001/export/moho64/none.scm"
    refused(rezip(base, os.path.join(dmg, "copy1.fapack"), copy_missing), "a copy_of naming a missing path", "copy_of")

    def copy_outside(ents, l):
        f = first(lambda f: "copy_of" in f, l["files"])
        f["copy_of"] = "units/../../outside.scm"
    refused(rezip(base, os.path.join(dmg, "copy2.fapack"), copy_outside), "a copy_of naming a path outside the pack", "copy_of")

    for h in (100000, 12, 129, -1):
        def absurd(ents, l, h=h):
            f = first(lambda f: f["path"] == deflated["path"], l["files"])
            f["filter_header"] = h
        refused(rezip(base, os.path.join(dmg, f"hdr{h}.fapack"), absurd), f"a filter with the header length {h}", "filter_header")

    def unknown_filter(ents, l):
        first(lambda f: f["path"] == deflated["path"], l["files"])["filter"] = "lzma"
    refused(rezip(base, os.path.join(dmg, "filt.fapack"), unknown_filter), "an unknown filter", "filter")

    # (hd: a blob too short; a blob whose sha256 is wrong; on an installed base)
    targets = {f["copy_of"] for f in hlst["files"] if "copy_of" in f}
    hf = first(lambda f: "copy_of" not in f and f["path"] not in targets, hlst["files"])  # (a blob no copy names)

    def short(ents, l):
        with zipfile.ZipFile(hdp) as z:
            blob = decode(z, hf["path"], hf)[:-16]
        for e in ents:
            if e[0] == hf["path"]:
                e[1], e[2], e[3], e[4] = 0, package.zlib.crc32(blob), len(blob), blob
        f = first(lambda f: f["path"] == hf["path"], l["files"])
        f.pop("filter", None)
        f.pop("filter_header", None)
        f["bytes"], f["sha256"] = len(blob), sha(blob)
    refused(rezip(hdp, os.path.join(dmg, "short.fapack"), short), "an hd blob too short", "original's size", on_base=True)

    def hd_sha(ents, l):
        first(lambda f: f["path"] == hlst["files"][-1]["path"], l["files"])["sha256"] = "1" * 64
    refused(rezip(hdp, os.path.join(dmg, "hdsha.fapack"), hd_sha), "an hd blob with a wrong sha256 (the last one)", "sha256", on_base=True)

    def hd_other(ents, l):
        first(lambda f: True, l["files"])["full_sha256"] = "2" * 64
    refused(rezip(hdp, os.path.join(dmg, "hdother.fapack"), hd_other), "an hd entry whose original is not the base's", "completes", on_base=True)


def test_determinism(work, out):
    a1, a8, an = (os.path.join(out, f"det{n}.fapack") for n in ("1", "8", "np"))
    pkg("pack", "--kind", "units", "--from", work, "--out", a1, "--split-top", a1.replace(".fapack", "-hd.fapack"),
        "--name", "det", "--hd-name", "det-hd", "--workers", "1", "--made", MADE)
    pkg("pack", "--kind", "units", "--from", work, "--out", a8, "--split-top", a8.replace(".fapack", "-hd.fapack"),
        "--name", "det", "--hd-name", "det-hd", "--workers", "8", "--made", MADE)
    pkg("pack", "--kind", "units", "--from", work, "--out", an, "--split-top", an.replace(".fapack", "-hd.fapack"),
        "--name", "det", "--hd-name", "det-hd", "--workers", "3", "--made", MADE, env={"PACKAGE_NO_NUMPY": "1"})
    s = [sha_file(p) for p in (a1, a8, an)]
    h = [sha_file(p.replace(".fapack", "-hd.fapack")) for p in (a1, a8, an)]
    check(len(set(s)) == 1 and len(set(h)) == 1, f"the same input: the same pack bytes with 1 and 8 workers, and 3 without numpy "
                                                 f"(base {s[0][:16]}, hd {h[0][:16]})")


def test_level(work):
    """deflate 6 against 9 on the made-up textures (the real measure is in the set's run; this only shows both work)."""
    with open(os.path.join(work, "UEL0001", "export", "moho64", "textures", "UEL0001_lab_albedo.dds"), "rb") as f:
        d = f.read()
    r = {}
    for lv in (6, 9):
        t = time.perf_counter()
        m, flt, crc, z = package.encode(d, ("t16", "bc7m"), 148, lv)
        r[lv] = (len(z), time.perf_counter() - t, flt)
    note(f"a made-up BC7 2048: level 6 {r[6][0]} bytes {r[6][1]:.2f} s ({r[6][2]}), level 9 {r[9][0]} bytes {r[9][1]:.2f} s ({r[9][2]})")


def test_game_ground(top, out):
    """No surround with the game's own ground in a pack (2026-12-23). The comparison itself is game_in_maps.py's, tested with
    planted faults by the terrain track on the real maps; here a stand-in says what it finds, and what it was given is looked at."""
    import types
    maps, inst = os.path.join(top, "ground", "maps"), os.path.join(top, "ground", "instead")
    m = os.path.join(maps, "x1ca_003")
    rec = lambda lic, basis: {"licence": lic, "source": "x", "original_derived": False, "basis": basis}
    put(os.path.join(m, "x1ca_003_surround.json"), b'{"masks": {"file": "x1ca_003_surround_masks.png"}}')
    put(os.path.join(m, "x1ca_003_surround_masks.png"), b"the game's paint")
    put(os.path.join(m, "LICENCES.json"), json.dumps({"files": {"x1ca_003_surround.json": rec("own", "live"),
        "x1ca_003_surround_masks.png": rec("private", "live")}}).encode())
    base = ("pack", "--kind", "maps", "--from", maps, "--only", "x1ca_003", "--made", MADE)
    code, text = pkg(*base, "--out", os.path.join(out, "g.fapack"))
    check(code != 0 and "surround_masks.png: licence 'private'" in text, "a mask marked private: refused by its record")
    put(os.path.join(inst, "x1ca_003", "x1ca_003_surround_masks.png"), b"our own")
    code, text = pkg(*base, "--maps-instead", inst, "--out", os.path.join(out, "g.fapack"))
    check(code != 0 and "x1ca_003 has no LICENCES.JSON" in text, "--maps-instead without a record: refused")
    put(os.path.join(inst, "x1ca_003", "LICENCES.json"), json.dumps({"files": {"x1ca_003_surround_masks.png": rec("own", "instead")}}).encode())
    code, text = pkg(*base, "--maps-instead", inst, "--game", os.path.join(top, "no game"), "--out", os.path.join(out, "g.fapack"))
    check(code != 0 and "could not be checked" in text and not os.path.exists(os.path.join(out, "g.fapack")), "no original to hold a surround against: refused")
    seen = {}

    def stand_in(found, missing, loose=()):
        def look(folder, game, looked, own):
            seen.update({n: open(os.path.join(folder, n), "rb").read() for n in os.listdir(folder)})
            looked.add("x1ca_003_surround_masks.png")
            return found, missing

        def one(picture, name, game):
            seen["loose"] = seen.get("loose", []) + [(os.path.basename(picture), name)]
            return list(loose), []
        return types.SimpleNamespace(check=look, check_loose=one, GAME="x")

    def select(**kw):
        try:
            return package.select_files(package.pack_args(kind="maps", **{"from": maps}, only="x1ca_003", **kw)), ""
        except SystemExit as e:
            return None, str(e)
    real = sys.modules.get("game_in_maps")
    try:
        sys.modules["game_in_maps"] = stand_in([], [])
        r, _ = select(maps_instead=inst)
        packed = {arc: src if isinstance(src, bytes) else open(src, "rb").read() for src, arc in r[2]}
        listed = json.loads(packed["maps/x1ca_003/LICENCES.json"])["files"]
        check(packed["maps/x1ca_003/x1ca_003_surround_masks.png"] == b"our own" == seen["x1ca_003_surround_masks.png"]
              and {k: v["basis"] for k, v in listed.items()} == {"x1ca_003_surround.json": "live", "x1ca_003_surround_masks.png": "instead"}
              and json.loads(seen["LICENCES.json"])["files"] == listed and r[3]["game_ground_checked"] == 2 and "loose" not in seen
              and all(isinstance(src, bytes) for src, arc in r[2]),
              "--maps-instead: its file and its record line in the pack, the rest the map's own; that is what was looked at")
        sys.modules["game_in_maps"] = stand_in(["planted"], [])
        check(select(maps_instead=inst)[0] is None, "the game's ground found under a record that says our own: refused")
        # (a mask no surround.json names, and one whose surround.json stays out of the pack)
        put(os.path.join(m, "old", "paint.png"), b"an older mask")
        put(os.path.join(m, "LICENCES.json"), json.dumps({"files": {"x1ca_003_surround.json": rec("own", "live"),
            "x1ca_003_surround_masks.png": rec("own", "live"), "old/paint.png": rec("own", "live")}}).encode())
        sys.modules["game_in_maps"] = stand_in([], [], ["planted"])
        check(select()[0] is None and seen.pop("loose") == [("paint.png", "x1ca_003")], "a picture no surround.json names: looked at by itself, found, refused")
        check(select(files="*masks.png")[0] is None and seen.pop("loose") == [("x1ca_003_surround_masks.png", "x1ca_003")],
              "a mask packed without its surround.json: looked at by itself, found, refused")
        r, _ = select(maps_unverified=True)
        check(r is not None and r[3].get("lab_only") is True and "game_ground_checked" not in r[3], "--maps-unverified: not looked at, for the lab only")
    finally:
        sys.modules.pop("game_in_maps", None)
        if real:
            sys.modules["game_in_maps"] = real
    p = os.path.join(out, "nolook.fapack")
    code, text = pkg(*base, "--maps-unverified", "--out", p)
    q = os.path.join(out, "nolook2.fapack")

    def passed(ents, lst):  # (as a pack from before the look: its licences checked, no word on the ground)
        i = next(i for i, e in enumerate(ents) if e[0] == "pack.json")
        info = json.loads(zipfile.ZipFile(p).read("pack.json"))
        info.pop("lab_only")
        b = json.dumps({**info, "maps_licence_checked": True}).encode()
        ents[i] = ("pack.json", 0, package.zlib.crc32(b), len(b), b, ents[i][5])
    rezip(p, q, passed)
    code, text = pkg("publish", "--packs", q, "--out", mk("pub_nolook"), "--part-bytes", str(1 << 20))
    check(code != 0 and "game_ground_checked" in text, "publish refuses a pack whose pictures of maps were not looked at")
    t = ["maps/M/a_surround.json", "maps/M/x/b.PNG", "maps/M/env/c.png", "units/_maps/M/d.png", "units/_maps/M/env/e.png", "units/UEL0001/f.png",
         "maps/M/g.dds", "units/_terrain/h_surround_i.png", "units-mods/X/_maps/M/j.png", "maps/M/env/k_surround_masks.png"]
    check(package.ground_pictures(t) == [t[0], t[1], t[3], t[6], t[7], t[8], t[9]] and package.map_of(t[8]) == package.map_of(t[3]) == "M"
          and package.map_of(t[5]) is None, "which files are looked at: a map's pictures, not its materials")


def new_maps(top):
    """What the terrain tool hands over: maps/ (a map and the scenery it shares) and _terrain/ (a ground material, its grass)."""
    m, t = os.path.join(top, "maps"), os.path.join(top, "_terrain")
    env = os.path.join(t, "export", "moho64", "env", "remaster")
    for i, role in enumerate(("albedo", "normal", "arh")):
        put(os.path.join(env, "tx_rock", f"tx_rock_{role}_4k.dds"), dds("BC7", 4096, 4096, seed=300 + i))
    put(os.path.join(env, "cover_tx", "cover_tx.json"), b'{"albedo": "/env/remaster/cover_tx/cover_tx_albedo.dds"}')
    put(os.path.join(env, "cover_tx", "cover_tx_albedo.dds"), dds("BC7", 256, 256, seed=304))
    terrain_record(t)
    put(os.path.join(t, "remap_materials.json"), b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}}')
    put(os.path.join(m, "TX_SETONS20", "TX_SETONS20.scmap"), b"\0" * 2000 + b"/maps/TX_SETONS20/env/layers/rock_albedo.dds" + b"\0" * 2000)
    put(os.path.join(m, "TX_SETONS20", "TX_SETONS20_scenario.lua"), b"ScenarioInfo = { map = '/maps/TX_SETONS20/TX_SETONS20.scmap' }\n")
    put(os.path.join(m, "TX_SETONS20", "ground.json"), json.dumps({
        "/maps/tx_setons20/env/layers/rock_albedo.dds": {"material": "tx_rock", "scale": 26},
        "mud": "tx_rock", "snow": {"fresh": "tx_rock", "thin_cover": "/env/remaster/cover_tx/cover_tx_albedo.dds"},
        "cover": "/env/remaster/cover_tx/cover_tx.json"}).encode())
    put(os.path.join(m, "TX_SETONS20", "env", "layers", "rock_albedo.dds"), dds("BC7", 256, 256, seed=305))
    put(os.path.join(m, "TX_SETONS20", "env", "trees.json"), b'{"tree": "/maps/tx_scenery/env/trees/oak_prop.bp"}')
    put(os.path.join(m, "TX_SCENERY", "env", "trees", "oak_prop.bp"), b"PropBlueprint { }")
    put(os.path.join(m, "TX_SCENERY", "env", "trees", "oak_lod0.scm"), b"mesh")
    put(os.path.join(m, "TX_SCENERY", "LICENSE_Some_Tool.txt"), b"MIT License")
    for n in ("TX_SETONS20", "TX_SCENERY"):
        terrain_record(os.path.join(m, n))
    return m, os.path.join(env, "tx_rock")


def test_new_maps(work, mods, maps):
    """packset --new-maps: what it refuses, before anything is packed. (What it packs: test_packset_and_fetch.)"""
    top = mk("new_maps_bad")
    m, rock = new_maps(top)
    none = mk("set_new_bad")

    def refused(words, what):
        code, text = pkg("packset", "--units", work, "--maps", maps, "--new-maps", top, "--out", none, "--workers", "4", "--made", MADE)
        check(code != 0 and words in text and not os.listdir(none), f"packset --new-maps: {what}: refused before anything is packed ({code})")

    def swapped(path, data):
        with open(path, "rb") as f:
            old = f.read()
        put(path, data)
        return old

    arh = os.path.join(rock, "tx_rock_arh_4k.dds")
    os.rename(arh, arh + ".away"), terrain_record(os.path.join(top, "_terrain"))
    refused("/env/remaster/tx_rock/tx_rock_arh_4k.dds (named by maps/tx_setons20/ground.json)", "a ground picture that no pack holds")
    os.rename(arh + ".away", arh), terrain_record(os.path.join(top, "_terrain"))
    more = os.path.join(top, "_terrain", "remap_materials.json")
    old = swapped(more, b"{}")
    refused("the ground material tx_rock (named by", "a material no list names")
    put(more, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}, "tx_dark": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}}')
    ground = os.path.join(m, "TX_SETONS20", "ground.json")
    with open(ground, "rb") as f:
        good = f.read()
    layer = "/maps/tx_setons20/env/layers/rock_albedo.dds"

    def names(change, words, what):
        doc = json.loads(good)
        change(doc)
        put(ground, json.dumps(doc).encode())
        refused(words, what)
        put(ground, good)

    names(lambda d: d.update({layer: {"material": "tx_dark"}}), "/env/remaster/tx_rock/tx_dark_albedo_4k.dds", "a material whose pictures carry another name")
    names(lambda d: d.update({layer: {"material": "TX_Rock"}}), "the ground material TX_Rock", "a material in capitals (the game compares them exactly)")
    names(lambda d: d.update({layer.replace("20", "40"): {"material": "tx_rock"}}), "/maps/tx_setons40/env/layers/rock_albedo.dds", "a layer that is another map's")
    names(lambda d: d.update({"/maps/TX_SETONS20/env/layers/rock_albedo.dds": {"material": "tx_rock"}}), "not one of the map's own, in small letters",
          "a layer written with capitals (the game looks them up in small letters)")
    names(lambda d: d.update({"mud": "no_mud"}), "the ground material no_mud", "a mud that is not there")
    names(lambda d: d["snow"].update({"packed": "no_snow"}), "the ground material no_snow", "a snow that is not there")
    names(lambda d: d["snow"].update({"thin_cover": "/env/remaster/x/no_cover.dds"}), "/env/remaster/x/no_cover.dds", "a snow cover that is not there")
    names(lambda d: d.update({"cover": "/env/remaster/x/no_grass.json"}), "/env/remaster/x/no_grass.json", "a grass that is not there")
    names(lambda d: d.update({"seasons": {"autumn": {"materials": {"tx_rock": "no_autumn"}}}}), "the ground material no_autumn", "an autumn ground that is not there")
    names(lambda d: d.update({"weather": {"rain": {"materials": {"tx_rock": "no_wet"}}}}), "the ground material no_wet", "a wet ground that is not there")
    names(lambda d: d.update({"/env/layers/rock_albedo.dds": {"material": "tx_rock"}}), "the layer /env/layers/rock_albedo.dds", "a layer that is only the end of the map's own name")
    names(lambda d: d.update({layer: "tx_rock"}), "a material for the layer", "a layer whose value is a bare name")
    names(lambda d: d.update({"mud_mask": layer}), "(as mud_mask)", "a mask named by a place under /maps (the game looks for it under the ground's folder)")
    names(lambda d: d.update({"cover": "env/remaster/cover_tx/cover_tx.json"}), "(as cover)", "a grass whose name begins without a stroke")
    put(ground, b"\xef\xbb\xbf" + good)
    refused("begins with a byte order mark", "a ground.json with a byte order mark")
    put(ground, good)
    kept = swapped(more, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["8k"]}}')
    refused("tx_rock's 4k set", "a material whose tiers lack the 4k one")
    put(more, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}, "tx_mud": {"dir": "/env/remaster/tx_mud", "tiers": ["4k"]}}')
    names(lambda d: d.pop("mud", None), "/env/remaster/tx_mud/tx_mud_albedo_4k.dds", "a map that names no mud, where the game takes <first word>_mud")
    put(more, kept)
    look = os.path.join(m, "TX_SETONS20", "overlay", "materials.json")
    put(look, b'{"layers": {"2": {"mix": "no_mix"}}}'), terrain_record(os.path.join(m, "TX_SETONS20"))
    refused("the ground material no_mix", "a material of the map's overlay that is not there")
    os.rename(look, os.path.join(top, "overlay.json")), terrain_record(os.path.join(m, "TX_SETONS20"))
    grass = os.path.join(top, "_terrain", "export", "moho64", "env", "remaster", "cover_tx", "cover_tx.json")
    was = swapped(grass, b'{"albedo": "/env/remaster/cover_tx/no_leaf.dds"}')
    terrain_record(os.path.join(top, "_terrain"))
    refused("/env/remaster/cover_tx/no_leaf.dds (named by /env/remaster/cover_tx/cover_tx.json)", "a grass whose picture is not there")
    put(grass, was), terrain_record(os.path.join(top, "_terrain"))
    put(more, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}, "x": {"dir": "/env/remaster/setonsr_fab_moss"}}')
    refused("made from a bought Fab file", "an entry naming a bought file")
    put(more, old)
    dec = os.path.join(m, "TX_SETONS20", "TX_SETONS20_decor.bin")
    put(dec, b"\x2b\0/maps/tx_scenery/env/trees/none_prop.bpA\0/maps/x"), terrain_record(os.path.join(m, "TX_SETONS20"))
    refused("/maps/tx_scenery/env/trees/none_prop.bp", "a prop in a .bin whose name is followed by a byte that looks like a letter")
    os.rename(dec, os.path.join(top, "decor.bin")), terrain_record(os.path.join(m, "TX_SETONS20"))
    shared = os.path.join(work, "_terrain", "export", "moho64", "remap.json")
    old = swapped(shared, b'{"materials": {"tx_rock": {"dir": "/env/remaster/other"}}}')
    refused("the ground material tx_rock is in remap.json already", "a material's name taken by another")
    put(shared, old)
    twice = os.path.join(work, "_terrain", "export", "moho64", "env", "remaster", "tx_rock", "tx_rock_arh_4k.dds")
    put(twice, b"x"), terrain_record(os.path.join(work, "_terrain"))
    refused("are in the shared ground too", "a file that the shared pack holds as well")
    os.rename(twice, os.path.join(top, "twice.dds")), os.rmdir(os.path.dirname(twice)), terrain_record(os.path.join(work, "_terrain"))
    put(os.path.join(m, "TX_SCENERY", "TX_SCENERY.scmap"), b"x"), terrain_record(os.path.join(m, "TX_SCENERY"))
    refused("the shared scenery holds TX_SCENERY.scmap", "a map in the scenery's folder")
    os.rename(os.path.join(m, "TX_SCENERY", "TX_SCENERY.scmap"), os.path.join(top, "a.scmap")), terrain_record(os.path.join(m, "TX_SCENERY"))
    for other in ("notes.txt", os.path.join("env", "LICENSE_Some_Tool.txt")):
        note = os.path.join(m, "TX_SCENERY", other)
        put(note, b"x"), terrain_record(os.path.join(m, "TX_SCENERY"))
        refused("the shared scenery holds", f"a text in the scenery's folder that is no licence at its top: {other}")
        os.rename(note, os.path.join(top, "scenery_" + os.path.basename(other))), terrain_record(os.path.join(m, "TX_SCENERY"))
    text = os.path.join(m, "TX_SCENERY", "LICENSE_Some_Tool.txt")
    os.rename(text, os.path.join(top, "licence_text.txt"))
    refused("no LICENSE_<name>.txt at its top", "the scenery without the licence text the README speaks of")
    os.rename(os.path.join(top, "licence_text.txt"), text)
    put(os.path.join(m, "TX_SETONS20", "LICENSE_Some_Tool.txt"), b"x")
    refused("LICENSE_Some_Tool.txt", "a licence text in a map's own folder, in no record")
    os.rename(os.path.join(m, "TX_SETONS20", "LICENSE_Some_Tool.txt"), os.path.join(top, "map_licence.txt"))
    oak = os.path.join(m, "TX_SCENERY", "env", "trees", "oak_prop.bp")
    os.rename(oak, os.path.join(top, "oak.bp")), terrain_record(os.path.join(m, "TX_SCENERY"))
    refused("/maps/tx_scenery/env/trees/oak_prop.bp", "a tree of the scenery that is not there")
    os.rename(os.path.join(top, "oak.bp"), oak), terrain_record(os.path.join(m, "TX_SCENERY"))
    os.makedirs(os.path.join(m, "TX_OTHER"))
    refused("maps/ holds TX_OTHER", "a map that is not on the list of our own")


def core_maps(top, rock=None):
    """What is handed over for the game's own maps: maps/ (side files for two of them, and their scenery) and _terrain/ (a ground of their
    own; with `rock`, the New Seton's tx_rock folder, that one too, byte for byte)."""
    m, t = os.path.join(top, "maps"), os.path.join(top, "_terrain")
    env = os.path.join(t, "export", "moho64", "env", "remaster")
    for i, role in enumerate(("albedo", "normal", "arh")):
        put(os.path.join(env, "tx_even", f"tx_even_{role}_4k.dds"), dds("BC7", 4096, 4096, seed=400 + i))
        if rock:
            with open(os.path.join(rock, f"tx_rock_{role}_4k.dds"), "rb") as f:
                put(os.path.join(env, "tx_rock", f"tx_rock_{role}_4k.dds"), f.read())
    terrain_record(t)
    table = {"tx_even": {"dir": "/env/remaster/tx_even", "tiers": ["4k"]}}
    if rock:
        table["tx_rock"] = {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}
    put(os.path.join(t, "remap_materials.json"), json.dumps(table).encode())
    for n in ("SCMP_009", "X1MP_001"):
        put(os.path.join(m, n, "ground.json"), json.dumps({"/env/none/layers/a_albedo.dds": {"material": "tx_even", "scale": 8},
                                                            "/env/none/layers/b_albedo.dds": {"material": "tx_rock" if rock else "tx_even", "scale": 20}}).encode())
        put(os.path.join(m, n, "aliases.json"), b'{"/env/none/props/pine_prop.bp": "/maps/TX_CORE/env/trees/oak_prop.bp"}')
    put(os.path.join(m, "TX_CORE", "env", "trees", "oak_prop.bp"), b"PropBlueprint { }")
    put(os.path.join(m, "TX_CORE", "LICENSE_Some_Tool.txt"), b"MIT License")
    for n in ("SCMP_009", "X1MP_001", "TX_CORE"):
        terrain_record(os.path.join(m, n))
    return m, env


def test_program_number(work, mods, maps):
    """The program's number, and the third list: what a pack says it needs, and who takes it."""
    import importlib.util
    sys.path.insert(0, os.path.dirname(PKG))
    import fapack
    spec = importlib.util.spec_from_file_location("package_for_test", PKG)
    package = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(package)
    with open(os.path.join(os.path.dirname(PKG), "..", "installer", "install.h"), encoding="utf-8") as f:
        m = re.search(r"constexpr int kProgram = (\d+);", f.read())
    check(bool(m) and int(m.group(1)) == package.PROGRAM, "the setup and the packages tell the same program number")
    d = mk("program_number")
    os.makedirs(os.path.join(d, "old")), os.makedirs(os.path.join(d, "new"))
    a_, b_ = os.path.join(d, "old", "one.fapack"), os.path.join(d, "new", "one.fapack")
    for p, made in ((a_, MADE), (b_, "2027-01-02 12:00 -0700")):
        pkg("pack", "--kind", "units", "--from", work, "--out", p, "--only", "UAL0001", "--made", made)
    pkg("publish", "--packs", a_, "--out", os.path.join(d, "r0"))
    c1, _ = pkg("publish", "--packs", a_, "--out", os.path.join(d, "r1"), "--before", os.path.join(d, "r0", "packs.json"), "--before-url", "https://example.org/r0")
    c2, t2 = pkg("publish", "--packs", b_, "--out", os.path.join(d, "r2"), "--before", os.path.join(d, "r1", "packs.json"), "--before-url", "https://example.org/r1", "--before-packs", os.path.join(d, "old"))
    c3, t3 = pkg("publish", "--packs", b_, "--out", os.path.join(d, "r3"), "--before", os.path.join(d, "r2", "packs.json"), "--before-url", "https://example.org/r2")
    L = json.load(open(os.path.join(d, "r2", "packs.json"), encoding="utf-8")) if c2 == 0 else {}
    url = lambda k: L[k][0]["parts"][0]["url"]
    check(c1 == 0 and c2 == 0 and url("packs") == "https://example.org/r0/one.fapack.001" and url("packs_now") == "https://example.org/r1/one.fapack.001"
          and url("packs_all") == "one.fapack.001" and L["packs_all"][0]["sha256"] != L["packs_now"][0]["sha256"] and len(L["packs_all"][0].get("from", [])) == 1 and "WARNING" not in t2,
          f"publish --before with a list of two: both stay at their addresses, this release's packs go under packs_all ({c1} {c2})")
    check(c3 != 0 and "not a list of 1.0 or 1.1" in t3, f"publish --before with a list of three: refused ({c3})")
    doc, _ = fapack.fetch_list(os.path.join(d, "r2", "packs.json"))
    check(doc["packs"] == L["packs_all"] and "packs_now" not in doc, "fetch_list: packs_all before packs_now before packs")
    P = lambda n, need=None, **k: {"name": n, "requires": [], "group": "", **({"needs_program": need} if need is not None else {}), **k}
    for have, left in ((12, "a b b-hd c d"), (11, "a d"), (0, "a")):
        doc = {"packs": [P("a"), P("b", 12), P("b-hd", requires=["b"], group="hd"), P("c", requires=["b-hd"]), P("d", 11)]}
        gone = fapack.leave_newer(doc, have)
        check(" ".join(p["name"] for p in doc["packs"]) == left and len(gone) == 5 - len(left.split()), f"a program {have} takes {left}")


def core_game(top):
    """The player's game with the two maps, whose ground has the layers a and b."""
    for n in ("SCMP_009", "X1MP_001"):
        put(os.path.join(top, "maps", n, n + ".scmap"), b"Map\x1a\0/env/none/layers/a_albedo.dds\0/env/none/layers/b_albedo.dds\0")


def test_core_maps(work, mods, maps):
    """packset --core-maps: the maps, their ground and the list that names it belong together; what is refused before anything is packed.
    (`game`: made-up maps with the layers the side files name.)"""
    new, top, none, game = mk("core_new"), mk("core_bad"), mk("set_core_bad"), mk("core_game")
    _, rock = new_maps(new)
    m, env = core_maps(top, rock)
    core_game(game)
    for stock in ("SCMP_009", "X1MP_002"):
        put(os.path.join(maps, stock, "overlay", "materials.json"), b"{}"), terrain_record(os.path.join(maps, stock))
    ground = os.path.join(top, "_terrain")

    def run(out, *more, tops=(top,)):
        return pkg("packset", "--units", work, "--maps", maps, "--new-maps", new, *[x for t in tops for x in ("--core-maps", t)], "--out", out, "--workers", "4", "--made", MADE, "--game", game, *more)

    def refused(words, what, tops=(top,), *more):
        code, text = run(none, *more, tops=tops)
        check(code != 0 and words in text and not os.listdir(none), f"packset --core-maps: {what}: refused before anything is packed ({code})")

    away = os.path.join(mk("core_away"), "_terrain")
    os.rename(ground, away)
    refused("0 of the folders hold the maps' ground", "the maps without their ground")
    os.rename(away, ground)
    table = os.path.join(ground, "remap_materials.json")
    with open(table, "rb") as f:
        good = f.read()
    put(table, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}}')
    refused("the ground material tx_even (named by maps/", "the maps with a list that does not name their ground")
    put(table, good)
    arh = os.path.join(env, "tx_even", "tx_even_arh_4k.dds")
    os.rename(arh, arh + ".away"), terrain_record(ground)
    refused("/env/remaster/tx_even/tx_even_arh_4k.dds (named by maps/", "a picture of their ground that is not there")
    os.rename(arh + ".away", arh), terrain_record(ground)
    other = os.path.join(env, "tx_rock", "tx_rock_arh_4k.dds")
    with open(other, "rb") as f:
        kept = f.read()
    put(other, kept[:-1] + bytes([kept[-1] ^ 1])), terrain_record(ground)
    refused("in the New Seton's ground with other bytes", "a picture the New Seton's ground holds too, with other bytes")
    put(other, kept), terrain_record(ground)
    oak = os.path.join(m, "TX_CORE", "env", "trees", "oak_prop.bp")
    os.rename(oak, os.path.join(top, "oak.bp")), terrain_record(os.path.join(m, "TX_CORE"))
    refused("/maps/tx_core/env/trees/oak_prop.bp", "a tree of their scenery that is not there")
    os.rename(os.path.join(top, "oak.bp"), oak), terrain_record(os.path.join(m, "TX_CORE"))
    alias = os.path.join(m, "SCMP_009", "aliases.json")
    with open(alias, "rb") as f:
        was = f.read()
    put(alias, b'{"a": "/maps/TX_SCENERY/env/trees/oak_prop.bp"}'), terrain_record(os.path.join(m, "SCMP_009"))
    refused("maps-setons_new, a pack maps-game does not need", "a tree that lies in a pack the player may not have")
    put(alias, was), terrain_record(os.path.join(m, "SCMP_009"))
    put(alias, b'{"a": "/maps/SCMP_009/no_mask.dds"}'), terrain_record(os.path.join(m, "SCMP_009"))
    refused("/maps/scmp_009/no_mask.dds", "a picture beside a map of the game's that no pack holds")
    put(alias, b'{"a": "/maps/SCMP_009/SCMP_009_save.lua"}'), terrain_record(os.path.join(m, "SCMP_009"))
    put(table, b'{"tx_rock": {"dir": "/env/remaster/tx_rock", "tiers": ["4k"]}}')
    refused("the ground material tx_even", "(the player's own save, named by a map, is no reason: the next one is)")
    put(table, good)
    put(alias, was), terrain_record(os.path.join(m, "SCMP_009"))
    side = os.path.join(m, "SCMP_009", "ground.json")
    with open(side, "rb") as f:
        doc = f.read()
    put(side, doc.replace(b"a_albedo", b"c_albedo")), terrain_record(os.path.join(m, "SCMP_009"))
    refused("the layer /env/none/layers/c_albedo.dds", "a layer that the player's own map has not")
    put(side, doc), terrain_record(os.path.join(m, "SCMP_009"))
    refused("is not there, so nobody can say", "no game to hold the layers against", (top,), "--game", mk("core_no_game"))
    big = os.path.join(env, "tx_even", "tx_even_albedo_8k.dds")
    put(big, dds("BC7", 4096, 4096, seed=480)), terrain_record(ground)
    refused("an 8k ground picture", "a picture of the 8k tier")
    os.rename(big, os.path.join(top, "big.dds")), terrain_record(ground)
    os.makedirs(os.path.join(m, "X1CA_001"))
    refused("maps/X1CA_001 is neither one of the game's own maps", "a map of the campaign, which has a pack of its own")
    os.rename(os.path.join(m, "X1CA_001"), os.path.join(top, "no_map1"))
    os.makedirs(os.path.join(m, "TX_SCENERY"))
    refused("maps/TX_SCENERY is neither one of the game's own maps", "the New Seton's scenery")
    os.rename(os.path.join(m, "TX_SCENERY"), os.path.join(top, "no_map2"))
    hollow = mk("core_hollow")
    os.makedirs(os.path.join(hollow, "maps")), os.makedirs(os.path.join(hollow, "_terrain"))
    refused("no map in the folders given", "a folder without a map", (hollow,))
    code, text = pkg("packset", "--units", work, "--maps", maps, "--core-maps", top, "--out", none, "--made", MADE, "--game", game)
    check(code != 0 and "--core-maps needs --maps and --new-maps" in text, f"packset --core-maps without --new-maps: refused ({code})")
    listed = os.path.join(work, "_terrain", "export", "moho64", "remap.json")
    with open(listed, "rb") as f:
        table0 = f.read()
    put(listed, json.dumps({**json.loads(table0), "maps": {"/maps/scmp_009/scmp_009.scmap": {}}}).encode()), terrain_record(os.path.join(work, "_terrain"))
    refused("the map is in remap.json", "a map that the shared list names too")
    put(listed, table0), terrain_record(os.path.join(work, "_terrain"))
    os.makedirs(os.path.join(m, "TX_SETONS20"))
    refused("maps/TX_SETONS20 is neither one of the game's own maps", "a map of ours among the game's own")
    os.rename(os.path.join(m, "TX_SETONS20"), os.path.join(top, "no_map"))
    two = mk("core_two")
    put(os.path.join(two, "maps", "TX_CORE", "LICENSE_Some_Tool.txt"), b"MIT License")
    refused("two folders hold maps/TX_CORE", "a folder that two of them hold", (top, two))
    # -- what is packed: these maps in the place of today's side files, the others kept; a second scenery from a folder of its own
    more = mk("core_more")
    put(os.path.join(more, "maps", "VX_CORE", "env", "rocks", "a_prop.bp"), b"PropBlueprint { }")
    terrain_record(os.path.join(more, "maps", "VX_CORE"))  # (public domain by its records: no licence text)
    out = mk("set_core")
    c, text = run(none, "--needs-program", "maps-nowhere=12")
    check(c != 0 and "a pack of this set and a whole number" in text, f"packset --needs-program with a pack that is not there: refused ({c})")
    look = os.path.join(maps, "X1CA_001")
    put(os.path.join(look, "ground.json"), b'{"/env/none/layers/a_albedo.dds": {"material": "tx_rock", "scale": 8}}'), terrain_record(look)
    refused("/env/remaster/tx_rock/tx_rock_albedo_4k.dds", "a map of the campaign on a ground its pack does not need")
    os.rename(look, os.path.join(top, "no_map3"))
    code, text = run(out, "--needs-program", "maps-game=12", tops=(top, more))
    if not check(code == 0, f"packset --core-maps on made-up folders: exit 0 ({code})"):
        note(text[-600:])
        return
    gi, gl = listing(os.path.join(out, "maps-game.fapack"))
    ci, cl = listing(os.path.join(out, "ground-setons_new.fapack"))
    si, _ = listing(os.path.join(out, "shared.fapack"))
    names = sorted(f["path"] for f in gl["files"])
    check(gi["requires"] == ["ground-setons_new", "shared"] and gi["needs_program"] == 12 and gi["format"] == "fapack 3" and "needs_program" not in listing(os.path.join(out, "shared.fapack"))[0] and gi["scenery"] == ["TX_CORE", "VX_CORE"] and "maps/X1MP_002/overlay/materials.json" in names
          and "maps/SCMP_009/ground.json" in names and "maps/SCMP_009/overlay/materials.json" not in names and gi["title"].endswith("remastered"),
          "packset --core-maps: the maps (which say the program they need) with both sceneries, today's side files only where no new ones are; the pack needs its ground")
    pictures = sorted(f["path"].rsplit("/", 1)[1] for f in cl["files"] if f["path"].endswith("_4k.dds"))
    check(ci["requires"] == ["shared"] and ci["hd_pack"] == "ground-setons_new-hd" and pictures == [f"tx_{n}_{r}_4k.dds" for n in ("even", "rock") for r in ("albedo", "arh", "normal")]
          and sum("reduced" in f for f in cl["files"]) == 6 and ci["ground_materials_needed"] == ["tx_even", "tx_rock"],
          "packset --core-maps: their ground in the New Seton's ground pack, a picture that both hold once, split like it")
    check(si["ground_materials"] == ["tx_even", "tx_rock"] and si["ground_table_core"] == ci["ground_table_core"] == gi["ground_table_core"] != si["ground_table"],
          "packset --core-maps: the shared pack names both grounds, each family under a sum of its own")
    # -- publish: no two of the three without the third
    plain = mk("set_plain")
    code, _ = pkg("packset", "--units", work, "--maps", maps, "--new-maps", new, "--out", plain, "--workers", "4", "--made", MADE, "--game", game)
    other_day = mk("set_core_other")
    put(arh, dds("BC7", 4096, 4096, seed=490)), terrain_record(os.path.join(top, "_terrain"))
    c, _ = run(other_day, tops=(top, more))
    check(c == 0, f"packset --core-maps with one other picture: exit 0 ({c})")
    f = lambda d, *ns: [os.path.join(d, n + ".fapack") for n in ns]
    base, ground = ("maps-setons_r", "maps-setons_new"), "ground-setons_new"
    for what, packs, words in (("the maps without any ground pack", f(out, "shared", "maps-game", "maps-setons_r"), "maps-game requires ground-setons_new"),
                               ("the maps beside the ground pack of before, without theirs", f(out, "shared", "maps-game", *base) + f(plain, ground), "without the ground of the maps in maps-game"),
                               ("the maps and their ground beside a shared pack that does not name it", f(plain, "shared") + f(out, "maps-game", ground, *base), "tx_even"),
                               ("the maps and a ground where one picture is another", f(out, "shared", "maps-game", *base) + f(other_day, ground), "different tables"),
                               ("the full textures of before beside the new ground", f(out, "shared", "maps-game", ground, *base) + f(plain, ground + "-hd"), "does not hold the full textures"),
                               ("its own full textures beside it", f(out, "shared", "maps-game", ground, ground + "-hd", *base), None),
                               ("the New Seton's maps of an earlier release beside them", f(out, "shared", "maps-game", ground) + f(plain, *base), None)):
        c, text = pkg("publish", "--packs", *packs, "--out", mk("pub_core_" + str(len(what))))
        check(code == 0 and (c == 0 if words is None else c != 0 and words in text), f"publish: {what}: {'taken' if words is None else 'refused'} ({c})")


def test_packset_and_fetch(work, mods, maps):
    faf = os.path.join(mods, "faf_base")
    # (units that FAF alone has, beside the game's own in visuals/work: one has an older state in faf_base)
    unit(work, "ZEB9501", seed=110)
    unit(work, "DRLK005", textures=False, seed=111)
    # (a campaign map's look: side files for the map the player has; and a candidate folder, which no pack takes)
    put(os.path.join(maps, "x1ca_002", "look.json"), b"{}")
    put(os.path.join(maps, "x1ca_002", "LICENCES.json"), json.dumps({"files": {
        "look.json": {"licence": "own", "source": "x", "original_derived": False}}}).encode())
    put(os.path.join(maps, "x1ca_002_candidate", "look.json"), b"{}")
    # (the light of the game's own maps: a side file each, a small pack of their own; a candidate's folder is none)
    for stock in ("SCMP_009", "X1MP_002", "SCMP_009_try"):
        put(os.path.join(maps, stock, "overlay", "materials.json"), b"{}")
        put(os.path.join(maps, stock, "LICENCES.json"), json.dumps({"files": {
            "overlay/materials.json": {"licence": "own", "source": "x", "original_derived": False}}}).encode())
    # (it names a prop of its own that no pack holds: the whole set is refused; then the prop lies in the shared pack's _maps)
    look = os.path.join(maps, "x1ca_002", "look.json")
    put(look, b'{"a": "/maps/x1ca_002/env/props/rock_prop.bp", "own": "/maps/x1ca_002/x1ca_002_save.lua"}')
    none = mk("set_missing")
    code, text = pkg("packset", "--units", work, "--units-faf", faf, "--maps", maps, "--out", none, "--workers", "4", "--made", MADE)
    check(code != 0 and "/maps/x1ca_002/env/props/rock_prop.bp" in text and "x1ca_002_save" not in text and not os.listdir(none),
          f"packset: a prop a map names and no pack holds: refused before anything is packed ({code})")
    put(os.path.join(work, "_maps", "x1ca_002", "env", "props", "rock_prop.bp"), b"PropBlueprint { }")
    put(os.path.join(work, "_maps", "x1ca_002", "LICENCES.json"), json.dumps({"files": {
        "env/props/rock_prop.bp": {"licence": "own", "source": "x", "original_derived": False}}}).encode())
    sout, new = mk("set"), mk("new_maps")
    new_maps(new)
    code, text = pkg("packset", "--units", work, "--units-faf", faf, "--maps", maps, "--new-maps", new, "--out", sout, "--workers", "4", "--made", MADE)
    check(code == 0, "packset on the made-up folders: exit 0")
    got = sorted(n[:-7] for n in os.listdir(sout) if n.endswith(".fapack"))
    want = sorted(["maps-setons_r", "maps-campaign", "maps-game", "maps-setons_new", "ground-setons_new", "ground-setons_new-hd", "shared", "shared-hd", "ground-ultra", "units-uef", "units-uef-hd", "units-cybran",
                   "units-cybran-hd", "units-seraphim", "units-aeon", "units-other", "units-faf", "units-faf-hd"])
    check(got == want, f"packset: the fixed names ({got})")
    note("(units-seraphim has no hd pack: its textures are 1024; units-aeon and units-other hold a unit without textures)")
    gi, _ = listing(os.path.join(sout, "ground-ultra.fapack"))
    si, sl = listing(os.path.join(sout, "shared.fapack"))
    check(gi["group"] == "ultra" and gi["requires"] == ["shared"] and not any("_8k" in f["path"] for f in sl["files"]) and si["hd_pack"] == "shared-hd",
          "packset: ground-ultra in group ultra, requires shared; shared without the 8k files, its hd pack shared-hd")
    _, shl_hd = listing(os.path.join(sout, "shared-hd.fapack"))
    ui_files = [f for f in sl["files"] if f["path"].split("/")[1] == "_ui"]
    check([f["path"] for f in ui_files] == ["units/_ui/export/moho64/loading/cybran_load.dds"] and not any("reduced" in f for f in ui_files)
          and not any(f["path"].split("/")[1] == "_ui" for f in shl_hd["files"]),
          "packset: the interface's pictures (_ui) in shared, whole (one level: nothing of them in shared-hd)")
    _, fl = listing(os.path.join(sout, "units-faf.fapack"))
    of = sorted({f["path"].split("/")[1] for f in fl["files"]})
    sums = {f["path"]: f["sha256"] for f in fl["files"]}
    mine = os.path.join("export", "moho64", "ZEB9501_lod0.scm")
    check(of == ["DRLK005", "ZEB9501"] and sums["units-faf/ZEB9501/export/moho64/ZEB9501_lod0.scm"] == sha_file(os.path.join(work, "ZEB9501", mine)) !=
          sha_file(os.path.join(faf, "ZEB9501", mine)), f"packset: FAF's own units in units-faf, visuals/work's state before the older one ({of})")
    strays = [n for n in sorted(os.listdir(sout)) if n.startswith("units-") and not n.startswith("units-faf") and n.endswith(".fapack")
              and any(f["path"].split("/")[1] in of for f in listing(os.path.join(sout, n))[1]["files"])]
    check(not strays, f"packset: and in no other pack ({strays})")
    mi, ml = listing(os.path.join(sout, "maps-setons_r.fapack"))
    check(mi["kind"] == "maps" and "hd_pack" not in mi and not any("reduced" in f for f in ml["files"]), "packset: the map whole (no split)")
    ci, cl = listing(os.path.join(sout, "maps-campaign.fapack"))
    of = sorted({f["path"].split("/")[1] for f in cl["files"]})
    check(ci["kind"] == "maps" and ci.get("side_maps") == ["x1ca_002"] and of == ["x1ca_002"] and not any("x1ca" in f["path"].lower() for f in ml["files"]),
          f"packset: the campaign maps' looks in a pack of their own, no candidate folder in it ({of})")
    gm, gl = listing(os.path.join(sout, "maps-game.fapack"))
    of = sorted({f["path"].split("/")[1] for f in gl["files"]}, key=str.lower)
    check(gm["kind"] == "maps" and [n.lower() for n in of] == ["scmp_009", "x1mp_002"], f"packset: the light of the game's own maps in a pack of its own ({of})")
    check(mi["requires"] == ["shared"] and ci["requires"] == ["shared"] and gm["requires"] == ["shared"], "packset: the map packs require the shared one")
    ni, nl = listing(os.path.join(sout, "maps-setons_new.fapack"))
    hi, hl = listing(os.path.join(sout, "ground-setons_new.fapack"))
    check(ni["requires"] == ["ground-setons_new", "maps-setons_r", "shared"] and ni["scenery"] == ["TX_SCENERY"] and ni["maps"] == ["TX_SCENERY", "TX_SETONS20"]
          and hi["requires"] == ["shared"] and hi["hd_pack"] == "ground-setons_new-hd" and hi["units"] == [] and hi["shared"] == ["_terrain"]
          and sum("reduced" in f for f in hl["files"]) == 3 and len(hl["files"]) == 5,
          "packset: the new maps with their scenery, their ground in a pack of its own, split like the shared ground")
    # (the shared ground and the new maps' in one folder: remap.json names both, and nothing of the one is written over by the other)
    into = mk("into_new")
    code, text = pkg("unpack", "--pack", *[os.path.join(sout, n + ".fapack") for n in ("shared", "shared-hd", "maps-setons_r", "ground-setons_new", "ground-setons_new-hd",
                                                                                        "maps-setons_new")], "--into", into)
    code2, text2 = pkg("verify", "--folder", into)
    ter = os.path.join(into, "units", "_terrain", "export", "moho64")
    with open(os.path.join(ter, "remap.json"), encoding="utf-8") as f:
        named = json.load(f)["materials"]
    with open(os.path.join(ter, "env", "remaster", "tx_rock", "tx_rock_albedo_4k.dds"), "rb") as f, \
            open(os.path.join(new, "_terrain", "export", "moho64", "env", "remaster", "tx_rock", "tx_rock_albedo_4k.dds"), "rb") as g:
        same = f.read() == g.read()
    check(code == 0 and code2 == 0 and "tx_rock" in named and same, f"the two grounds installed side by side, full textures the same bytes, verified ({code}, {code2})")
    # (a shared pack made without the new maps does not name their materials: never published beside their ground)
    old = os.path.join(mk("old_shared"), "shared.fapack")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects,_terrain", "--except-files", "*8k*.dds", "--out", old, "--made", MADE)
    news = [os.path.join(sout, n + ".fapack") for n in ("maps-setons_r", "maps-setons_new", "ground-setons_new", "ground-setons_new-hd")]
    code1, text1 = pkg("publish", "--packs", old, *news, "--out", mk("pub_old"))
    code2, text2 = pkg("publish", "--packs", os.path.join(sout, "shared.fapack"), *news, "--out", mk("pub_new"))
    check(code == 0 and code1 != 0 and "tx_rock" in text1 and "--new-maps" in text1 and code2 == 0,
          f"publish: the new maps' ground beside a shared pack that does not name its materials: refused; with the set's own: taken ({code}, {code1}, {code2})")
    # (and the maps beside the ground of another day's table, which holds one material more: the three belong together)
    more = os.path.join(new, "_terrain", "remap_materials.json")
    with open(more, encoding="utf-8") as f:
        table = json.load(f)
    table["tx_rock"]["real_size_m"] = 7
    put(more, json.dumps(table).encode())
    set2 = mk("set2")
    code, text = pkg("packset", "--units", work, "--units-faf", faf, "--maps", maps, "--new-maps", new, "--out", set2, "--workers", "4", "--made", MADE)
    code1, text1 = pkg("publish", "--packs", *[os.path.join(sout, n + ".fapack") for n in ("shared", "maps-setons_r", "ground-setons_new", "ground-setons_new-hd")],
                       os.path.join(set2, "maps-setons_new.fapack"), "--out", mk("pub_mixed"))
    check(code == 0 and code1 != 0 and "different tables" in text1, f"publish: the new maps beside the ground of another run's table: refused ({code}, {code1})")
    # -- publish + fetch of a split pair (and the ultra pack) through pack_server on 127.0.0.1
    pub = mk("pub")
    packs = [os.path.join(sout, n + ".fapack") for n in ("units-uef", "units-uef-hd", "shared", "shared-hd", "ground-ultra")]
    code, text = pkg("publish", "--packs", *packs, "--out", pub, "--part-bytes", str(1 << 20))
    check(code == 0, "publish of units-uef, units-uef-hd, shared, shared-hd, ground-ultra")
    lst = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
    by = {p["name"]: p for p in lst["packs"]}
    check(by["units-uef-hd"]["group"] == "hd" and by["units-uef-hd"]["base"] == "units-uef" and by["units-uef-hd"]["optional"] is True
          and by["units-uef-hd"]["requires"] == ["units-uef"] and by["ground-ultra"]["group"] == "ultra" and by["ground-ultra"]["optional"] is True
          and by["ground-ultra"]["requires"] == ["shared"] and by["units-uef"]["group"] == "" and by["units-uef"]["optional"] is False
          and by["units-uef"]["base"] == "", "packs.json: group, base, requires and optional from each pack.json")
    _, hl = listing(os.path.join(sout, "units-uef-hd.fapack"))
    check(by["units-uef-hd"]["installed_bytes"] == sum(f["full_bytes"] for f in hl["files"]),
          "packs.json: an hd pack's installed_bytes = the originals it writes (the space its install needs)")
    port_file = os.path.join(mk("logs"), "srv.port")
    log = open(os.path.join(mk("logs"), "srv.out"), "w")
    srv = subprocess.Popen([sys.executable, "-B", SRV, "--folder", pub, "--port", "0", "--port-file", port_file], stdout=log, stderr=subprocess.STDOUT)
    try:
        t0 = time.time()
        port = None
        while port is None:
            if srv.poll() is not None or time.time() - t0 > 15:
                raise RuntimeError("pack_server did not start")
            try:
                with open(port_file) as f:
                    port = int(f.read())
            except (OSError, ValueError):
                time.sleep(0.1)
        url = f"http://127.0.0.1:{port}/packs.json"
        inst = mk("inst", "fetch")
        code, text = pkg("fetch", "--list", url, "--into", inst)
        rec = json.load(open(os.path.join(inst, "packs", "units-uef.json"), encoding="utf-8"))
        check(code == 0 and rec["textures"] == "standard" and not os.path.isfile(os.path.join(inst, "packs", "units-uef-hd.json"))
              and not os.path.isfile(os.path.join(inst, "packs", "ground-ultra.json")),
              "fetch by default: the base packs (standard textures), not the hd or ultra packs")
        code, text = pkg("fetch", "--list", url, "--into", inst, "--packs", "units-uef-hd,shared-hd,ground-ultra")
        check(code == 0 and "units-uef: up to date" in text and "shared: up to date" in text, f"fetch of the hd and ultra packs: exit 0, the bases up to date")
        _, ul = listing(os.path.join(sout, "units-uef.fapack"))
        _, shl = listing(os.path.join(sout, "shared.fapack"))
        _, gl = listing(os.path.join(sout, "ground-ultra.fapack"))
        allp = [f["path"] for f in ul["files"] + shl["files"] + gl["files"]]
        bad = [p for p in allp if sha_file(os.path.join(inst, *p.split("/"))) != sha_file(source_of(p, work, faf, maps))]
        lists = [p for p in bad if p.endswith("/remap.json")]  # (it has the new maps' materials added, and nothing else changed)
        with open(os.path.join(inst, *lists[0].split("/")), encoding="utf-8") as f, open(source_of(lists[0], work, faf, maps), encoding="utf-8") as g:
            now, was = json.load(f), json.load(g)
        added = now["materials"].pop("tx_rock", None)
        check(len(lists) == 1 and added is not None and now == {**was, "materials": was.get("materials", {})}, "the ground's list is the original with the new maps' material added")
        bad = [p for p in bad if p not in lists]
        check(not bad, f"after the fetch of base + hd + ultra: all {len(allp)} files the originals{': ' + str(bad[:3]) if bad else ''}")
        code, text = pkg("fetch", "--list", url, "--into", inst, "--packs", "units-uef-hd")
        check(code == 0 and "units-uef-hd: up to date" in text, "fetch of the hd pack again: up to date")
        code, text = pkg("verify", "--folder", inst)
        check(code == 0 and "units-uef: textures full" in text and "shared: textures full" in text, "verify after the fetches: exit 0, textures full")
        # (the base fetched again into a fresh folder, then hd: the same; an hd pack whose base is standard again is not "up to date")
        pkg("unpack", "--pack", os.path.join(sout, "units-uef.fapack"), "--into", inst)
        code, text = pkg("fetch", "--list", url, "--into", inst, "--packs", "units-uef-hd")
        check(code == 0 and "units-uef-hd: installed" in text, "the base installed again: the hd pack is no longer up to date and is installed again")
    finally:
        if srv.poll() is None:
            srv.terminate()  # (this test's own server, by its process)
            try:
                srv.wait(10)
            except subprocess.TimeoutExpired:
                srv.kill()
        log.close()
    check(srv.poll() is not None, "the test's server is stopped")


kCredits = b"# sources\n\n## export/moho64/\n\n| Folder | Where its pictures come from |\n|---|---|\n| textures/particles, effects/Entities/Shield, Section (this) | own |\n| env/common/decals, other (this, that) | own |\n"


def lua(v):
    if isinstance(v, dict):
        return "{\n" + "".join(f"{k} = {lua(x)},\n" for k, x in v.items()) + "}"
    if isinstance(v, list):
        return "{" + ", ".join(lua(x) for x in v) + "}"
    return repr(v).lower() if isinstance(v, bool) else f"'{v}'" if isinstance(v, str) else repr(v)


def test_game_text(top):
    """No file that is mostly the game's own goes into a pack; an effect blueprint that is the game's with a field of ours goes as
    that field alone. The game's texts are read from this PC's installed game, now: none of them stands in this file."""
    import game_text
    game = game_text.Game(game_text.STEAM)
    name = next(n for n in sorted(game.effects["faf"]) if n.startswith("/effects/emitters/") and b"Texture = " in game.effects["faf"][n]
                and n in game.effects["game"] and len(game.effects["faf"][n]) > 2000)
    theirs = game.effects["faf"][name].decode()
    ours = re.sub(r"\n\s*Texture = [^\n]*", "\n\tTexture = '/textures/particles/test.dds',\n\tLightStrength = 0.6,", theirs, count=1)
    fields = game_text.read_blueprint(theirs.encode())[1]
    curve = next(k for k, v in fields.items() if k.endswith("Curve") and isinstance(v, dict) and v.get("Keys"))
    changed = {**fields, "Texture": "/textures/particles/test.dds", "LightStrength": 0.6}
    changed[curve] = json.loads(json.dumps(fields[curve]))
    changed[curve]["Keys"][0]["y"] = fields[curve]["Keys"][0]["y"] + 7.25
    ours = "EmitterBlueprint " + lua(changed)
    work = os.path.join(top, "text", "work")
    put(os.path.join(top, "text", "work_mods", "MODS.json"), b'{"mods": {}}')
    fx = os.path.join(work, "_effects", "export", "moho64")
    rel = "effects/emitters/uef/" + os.path.basename(name)
    put(os.path.join(fx, rel), ours.encode())
    put(os.path.join(fx, "effects/emitters/of_ours_emit.bp"), b"EmitterBlueprint {\n\tTexture = '/textures/particles/test.dds',\n}\n")
    put(os.path.join(fx, "textures", "particles", "spark.dds"), dds("BC3", 64, 64, dx10=False, seed=7))
    put(os.path.join(work, "_effects", "CREDITS.md"), kCredits)
    put(os.path.join(work, "_effects", "FROM_GAME.txt"), b"# the game's own reworked\n")
    out = os.path.join(top, "text.fapack")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code == 0, f"effects: packed ({text.splitlines()[-1] if text else ''})")
    listed = [f["path"].split("/moho64/")[-1] for f in listing(out)[1]["files"]]
    check(rel not in listed and "effects/emitters/of_ours_emit.bp" in listed and any(p.lower() == "stock_builds.json" for p in listed),
          f"effects: the game's with a field of ours is left out, ours stays, the list comes along: {listed}")
    into = mk("text_into")
    code, _ = pkg("unpack", "--pack", out, "--into", into)
    made = {}
    for r, _, fs in os.walk(into):
        for f in fs:
            if f.lower() == "stock_builds.json":
                with open(os.path.join(r, f), encoding="utf-8") as h:
                    made = json.load(h)["files"]
    want = {"Texture": "/textures/particles/test.dds", "LightStrength": 0.6, f"{curve}.Keys.1.y": changed[curve]["Keys"][0]["y"]}
    check(list(made) == [rel] and made[rel]["base"] == name and made[rel]["set"] == want and set(made[rel]) <= {"base", "set", "faf"},
          f"effects: the list holds the two fields of ours, the one number of the curve and nothing else: {made}")
    lost = os.path.join(fx, "textures", "unknown", "a.dds")
    put(lost, dds("BC3", 64, 64, dx10=False, seed=8))
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and "textures/unknown" in text and "textures/particles" not in text, "refused: a picture folder whose source nobody wrote down, by its name")
    os.remove(lost)
    names = {"textures/particles", "textures/particles/below", "env/common/decals", "effects/Entities/Shield/Any", "effects/Entities/Section/this"}
    strange = {"textures/new/this", "textures/new/section", "effects/Entities/Section/that", "textures", "env/common/decals2"}
    check(game_text.folders_without_source(kCredits.decode(), names | strange) == sorted(strange), "a source line speaks for its own place alone")
    glow, ours_too = os.path.join(fx, "textures", "particles", "glow.dds"), os.path.join(work, "_effects", "stock_pictures.json")
    put(glow, dds("BC3", 64, 64, dx10=False, seed=9))
    put(os.path.join(work, "_effects", "FROM_GAME.txt"), b"textures/particles/GLOW.dds | the game's glow, larger\n")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and "glow.dds" in text and "spark.dds" not in text, "refused: a picture of the game's reworked, with no word on how to make it")
    for line in (b"/textures/particles/glow.dds   the game's glow", b"./Textures\\Particles\\glow.dds\tthe game's", b"D:\\fx\\_effects\\Export\\moho64\\textures\\particles\\glow.dds"):
        put(os.path.join(work, "_effects", "FROM_GAME.txt"), line + b"\n")
        code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
        check(code != 0 and "glow.dds: begins with" in text, f"refused as well, written so: {line.decode()}")
    for line in (b"textures/particles/glow", b"textures/particles/glwo.dds"):
        put(os.path.join(work, "_effects", "FROM_GAME.txt"), line + b"\n")
        code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
        check(code != 0 and line.decode() + ":" in text, f"refused: a line that names no picture there is: {line.decode()}")
    put(os.path.join(work, "_effects", "FROM_GAME.txt"), b"textures/particles/glow.dds\n")
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--files", "*/glow.dds", "--out", out, "--made", MADE)
    check(code != 0 and "glow.dds: begins with" in text, "refused: the game's picture in a pack of pictures alone")
    put(ours_too, b'{"pictures": {"textures/particles/glow.dds": {"from": "/textures/particles/glow.dds", "steps": [["match"]]}}}')
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    listed = {f["path"].split("/moho64/")[-1] for f in listing(out)[1]["files"]} if code == 0 else set()
    check(code == 0 and "textures/particles/glow.dds" not in listed and {"stock_pictures.json", "textures/particles/spark.dds"} <= listed,
          f"with its recipe it is left out and the recipe goes along: {sorted(listed)}")
    put(ours_too, b'{"pictures": {"textures/particles/glow.dds": {"from": "/textures/particles/glow.dds", "steps": [["merge", "maker/own.dds", "own.r"]]}}}')
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and "maker/own.dds" in text, "refused: a recipe that needs a picture of ours which is not there")
    os.remove(os.path.join(work, "_effects", "FROM_GAME.txt"))
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and "FROM_GAME.txt" in text, "refused: no list of the game's pictures at all")
    put(os.path.join(work, "_effects", "FROM_GAME.txt"), b"")
    os.remove(ours_too)
    os.remove(glow)
    packed = io.BytesIO()
    with zipfile.ZipFile(packed, "w") as z:
        z.writestr("a_emit.bp", theirs)
    put(os.path.join(fx, "more.scd"), packed.getvalue())
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and "more.scd" in text, "refused: an archive in a pack")
    os.remove(os.path.join(fx, "more.scd"))
    broken = "    VolumeReplaces = true,\n" + ours
    put(os.path.join(fx, rel), broken.encode())
    code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code != 0 and os.path.basename(name) in text, "effects: one that is no plain blueprint stops the pack and is named")
    put(os.path.join(fx, rel), ours.encode())
    plain = theirs.encode()
    long = re.sub(r"\s*\n\s*", " ", re.sub(r"(--|#)[^\n]*", "", theirs)).encode()
    keys = re.sub(r"(\w+)(\s*=)", r"['\1']\2", theirs).encode()
    for where, copy, what in ((os.path.join(fx, "effects", "emitters", "another_name_emit.bp"), plain, "a copy of the game's effect under a name of ours"),
                              (os.path.join(fx, "notes.txt"), plain, "the game's text in a file of another kind"),
                              (os.path.join(fx, "notes.bp_old"), plain, "in a file of an unknown kind"),
                              (os.path.join(fx, "notes"), plain, "in a file without a kind"),
                              (os.path.join(fx, "a_emit.bp"), long, "written on one line"),
                              (os.path.join(fx, "b_emit.bp"), keys, "with its names in brackets"),
                              (os.path.join(fx, "c.txt"), theirs.encode("utf-16"), "in another writing")):
        put(where, copy)
        code, text = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
        check(code != 0 and "mostly the game's own" in text and os.path.basename(where) in text, f"refused: {what}")
        os.remove(where)
    code, _ = pkg("pack", "--kind", "units", "--from", work, "--only", "_effects", "--out", out, "--made", MADE)
    check(code == 0, "effects: packed again without them")


def test_game_points(top):
    """No model of a pack holds a point, a bone's rest or a triangle that is the game's own; what goes comes out again byte for byte.
    The game's models are read from this PC's installed game, now: nothing of them stands in this file."""
    import numpy as np
    import game_models as gm, game_text
    models = gm.Models(game_text.STEAM, game_text.FAF)
    bases = [(p, gm._read(a, n)) for p, a, n in models.of("uel0201")]
    path, theirs = bases[0]
    (at, n), (bat, bn) = gm.shape(theirs)
    size = float(np.ptp(gm._records(theirs, at, n, 17)[:, :3].copy().view("<f4"), axis=0).max())

    def changed(which):  # (the game's model with its points changed: `which` gets the records as numbers and changes them)
        rec = gm._records(theirs, at, n, 17).copy()
        f = rec[:, :16].copy().view("<f4")
        which(f)
        rec[:, :16] = f.view("<u4")
        return theirs[:at] + rec.tobytes() + theirs[at + n * 68:]

    def half(f):
        f[: n // 2, 0] += size * 0.013  # (ours: moved far)
        f[n // 2:, 1] += size * 1e-6    # (the game's, but for the last bits)
    turn = [0, 0, 1.5, 0.25 * size, 0, 1.5, 0, 0, -1.5, 0, 0, 0]

    def turned(f):
        x, z = f[:, 0].copy(), f[:, 2].copy()
        f[:, 0], f[:, 1], f[:, 2] = 1.5 * z + 0.25 * size, 1.5 * f[:, 1], -1.5 * x
    work = os.path.join(top, "points", "work")
    put(os.path.join(top, "points", "work_mods", "MODS.json"), b'{"mods": {}}')
    m = os.path.join(work, "UEL0201", "export", "moho64")
    files = {"UEL0201_lod0.scm": changed(half), "UEL0201_lod1.scm": theirs, "UEL0201_lod2.scm": changed(turned)}
    for name, data in files.items():
        put(os.path.join(m, name), data)
    out = os.path.join(top, "points.fapack")

    def packed(*more):
        code, text = pkg("pack", "--kind", "units", "--from", work, "--out", out, "--made", MADE, *more)
        into = mk("points_into")
        if code == 0:
            code, more = pkg("unpack", "--pack", out, "--into", into)
            text += more
        got = {}
        for name in files:
            p = os.path.join(into, "units", "UEL0201", "export", "moho64", name)
            got[name] = open(p, "rb").read() if code == 0 else b""
        p = os.path.join(into, "units", "UEL0201", "export", "moho64", "game_points.txt")
        return code, text, got, open(p).read() if os.path.isfile(p) else ""

    def read(p, length, crc):
        return next((b for q, b in bases if q == p and len(b) == length and zlib.crc32(b) == crc), None)
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", out, "--made", MADE)
    check(code != 0 and "--moves" in text, "units without a list of the game's moved parts: refused, unless told that there are none")
    code, text, got, needs = packed("--no-moves")
    check(code == 0 and all(b[:8] == gm.MAGIC for b in got.values()), f"models that hold the game's points go in the form without them ({text.splitlines()[-1] if text else ''})")
    check(all(gm.whole(got[k], read) == files[k] for k in files), "models: each comes out again byte for byte")
    check(gm.left_in(files["UEL0201_lod1.scm"], bases) == n and not any(gm.left_in(b, bases) for b in got.values()), f"models: none of the game's {n} points is left in a pack")
    tail = {k: b[len(b) - len(files[k]):] for k, b in got.items()}
    rest = gm._records(theirs, bat, bn, 27)[:, :23]
    check(all(not gm._records(b, bat, bn, 27)[:, :23].any() for b in tail.values()) and rest.any(), "models: nor the rest of a bone of the game's")
    tat, tn, wide = gm.triangles(theirs)
    # (what stands there is 0, or the way from the first point at a corner's place to another at the same place)
    same = (np.frombuffer(tail["UEL0201_lod1.scm"], "<u2", tn * 3, tat).reshape(-1, 3) == np.frombuffer(theirs, "<u2", tn * 3, tat).reshape(-1, 3)).all(axis=1)
    check(wide == 2 and tn > 100 and not same.any(), f"models: nor one of its {tn} triangles")
    check(needs == f"{len(theirs)} {zlib.crc32(theirs)} {path}\n", f"models: the list names the one model of the game's they need: {needs!r}")
    moves = os.path.join(top, "points", "moves.json")
    put(moves, json.dumps([{"u": "UEL0201", "moves": [{"to": "", "frm": "fa:" + path[1:], "m": turn}]}]).encode())
    plain = got["UEL0201_lod2.scm"]
    code, text, got, _ = packed("--moves", moves)
    b = got["UEL0201_lod2.scm"]
    where = gm._records(b[len(b) - len(theirs):] if b else theirs, at, n, 17)[:, :3].astype("<i4")
    check(code == 0 and gm._head(b)[3] == 1 and gm.whole(b, read) == files["UEL0201_lod2.scm"] and int(np.abs(where).max()) < 4096 and gm._head(plain)[3] == 0,
          "models: a part of the game's turned and sized as a whole goes as that move")
    put(moves, json.dumps([{"u": "UEL0201", "moves": [{"to": "", "frm": "fa:" + path[1:], "m": k} for k in (turn, [1, 0, 0, 9 * size, 0, 1, 0, 0, 0, 0, 1, 0])]}]).encode())
    check("moves of the list" not in packed("--moves", moves)[1], "models: one of a unit's two moves used: nothing said")
    put(moves, json.dumps([{"u": "UEL0201", "moves": [{"to": "", "frm": "fa:" + path[1:], "m": [1, 0, 0, 9 * size, 0, 1, 0, 0, 0, 0, 1, 0]}]}]).encode())
    check("used, 1 unit(s): UEL0201 1 of 1" in packed("--moves", moves)[1], "models: a list of which no file of the unit used a move is named")
    # FAF's own version of a model of the game's (read from this PC's FAF, now): its new points must not go out unseen
    theirs_too = [(p, *models.faf[p]) for p in sorted(models.faf) if p.startswith("/units/ueb0101/") and p in models.game]
    if theirs_too:
        top_faf = os.path.join(top, "points_faf")
        for p, a, name in theirs_too:
            put(os.path.join(top_faf, "UEB0101", "export", "moho64", os.path.basename(p)), gm._read(a, name))
        put(os.path.join(top, "points_faf_mods", "MODS.json"), b'{"mods": {}}')
        job = ["pack", "--kind", "units", "--from", top_faf, "--mods-json", os.path.join(top, "points_faf_mods", "MODS.json"), "--out", out, "--made", MADE, "--no-moves"]
        code, text = pkg(*job)
        check(code != 0 and "only FAF's version" in text and "UEB0101" in text, "models: points that only FAF's version has: refused")
        code, text = pkg(*job, "--faf-points")
        check(code == 0 and "WARNING" in text, "models: with --faf-points they go, with a warning")
    odd = os.path.join(m, "UEL0201_lod3.scm")

    def with_odd(data):  # (the unit with a fourth model)
        put(odd, data)
        code, text = pkg("pack", "--kind", "units", "--from", work, "--out", out, "--made", MADE, "--no-moves")
        into = mk("points_odd")
        if code == 0:
            pkg("unpack", "--pack", out, "--into", into)
            return code, text, open(os.path.join(into, "units", "UEL0201", "export", "moho64", "UEL0201_lod3.scm"), "rb").read()
        return code, text, b""
    names = bytearray(theirs)
    for i in range(1, bn):  # (every bone under the first one's name)
        names[bat + i * 108 + 92:bat + i * 108 + 96] = theirs[bat + 92:bat + 96]
    code, text, b = with_odd(bytes(names))
    check(code == 0 and bn > 2 and not gm._records(b[len(b) - len(theirs):], bat, bn, 27)[:, :23].any() and gm.whole(b, read) == bytes(names) if b else False, "models: bones of the game's under one name go too")
    far = bytearray(theirs)
    far[44:48] = (100000).to_bytes(4, "little")
    code, text, _ = with_odd(bytes(far))
    check(code != 0 and "header" in text, "a model whose header counts more bones than it has: refused")
    other = models.of("url0107")[0]
    code, text, _ = with_odd(gm._read(*other[1:]))
    check(code != 0 and "to the bit" in text, "a model with points of another unit of the game's: refused")
    put(odd, theirs)
    put(os.path.join(work, "QQL0402", "export", "moho64", "QQL0402_lod0.scm"), theirs)
    code, text = pkg("pack", "--kind", "units", "--from", work, "--out", out, "--made", MADE, "--no-moves")
    check(code != 0 and "QQL0402" in text and "UEL0201" not in text.splitlines()[-1], "a unit that neither the game nor FAF has and MODS.json does not name: refused by its name")


def main():
    global T
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--core-only", action="store_true", help="only the packing of the game's own maps (packset --core-maps)")
    a = ap.parse_args()
    T = os.path.join(os.path.abspath(a.out), "test2-" + time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(T)
    t0 = time.time()
    print(f"TEST folder {T} ({time.strftime('%Y-%m-%d %H:%M:%S')}, the PC's clock)", flush=True)
    try:
        test_filters()
        work, mods, maps, out, _ = test_world()
        if a.core_only:
            test_program_number(work, mods, maps)
            test_core_maps(work, mods, maps)
            raise SystemExit
        test_damage(work, out)
        test_determinism(work, out)
        test_level(work)
        test_game_ground(T, out)
        test_game_text(T)
        test_game_points(T)
        test_new_maps(work, mods, maps)
        test_program_number(work, mods, maps)
        test_core_maps(work, mods, maps)
        test_packset_and_fetch(work, mods, maps)
    except SystemExit:
        pass
    except Exception as e:  # (the test itself broke: one failure, named)
        import traceback
        traceback.print_exc()
        check(False, f"the test itself broke: {type(e).__name__}: {e}")
    print(f"TEST done: {len(FAILS)} failed ({len(OKS)} ok) in {time.time() - t0:.1f} s", flush=True)
    sys.exit(len(FAILS))


if __name__ == "__main__":
    main()
