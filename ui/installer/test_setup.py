#!/usr/bin/env python3
"""test_setup.py - the installer's tests: silent installs and uninstalls into a work folder, the formats of
ui/tools/package.py, bad and damaged packs, rollbacks, ZIP64, and the offscreen pictures.

    py -X utf8 ui/installer/test_setup.py --exe <FARemasteredSetup.exe without payload> --work <folder> [--no-big]

Everything happens under --work: a staged program folder in package.py's manifest shape and a setup built from it
(build_setup.py's own payload code), packs made by package.py `pack` itself from small made-up source folders (and
bad ones made here with zipfile in the same format), a fake FAF and game folder, fake settings folders, the installs
and their logs. No test writes the registry, the Start menu or the Desktop (every install and uninstall runs with
/noregistry /noshortcuts), shows a window (/shot draws offscreen) or touches the network. One line per check, the
last `TEST done: N failed (M ok)`. --no-big leaves out the 4.3 GB sparse ZIP64 pack (it writes 4.3 GB of real data
into the work folder for a moment).
"""
import argparse, ctypes, hashlib, json, msvcrt, os, random, re, shutil, struct, subprocess, sys, threading, time, winreg, zipfile, zlib

HERE = os.path.abspath(os.path.dirname(__file__))
PACKAGE = os.path.join(os.path.dirname(HERE), "tools", "package.py")
# The publishing side (package.py publish / fetch, pack_server.py): this checkout's own ui/tools (on main since
# f8f1609b; while it lay in a side worktree the test read it there, and broke when that worktree was edited).
SIDE_TOOLS = os.path.join(os.path.dirname(HERE), "tools")
PUBLISH = os.path.join(SIDE_TOOLS, "package.py")
# No run of these tests may reach outside this PC: the setup refuses any other address before a lookup (net.h).
os.environ["FAR_SETUP_NO_NET"] = "1"
os.environ["FAR_SETUP_RETRY_WAIT"] = "0.2"
sys.path.insert(0, HERE)
import build_setup  # noqa: E402  (its append_payload is the payload code under test)

FAILED, OK = [], []
SHOTS = ["welcome", "welcome_unfolded", "checks_pass", "checks_faf_missing", "checks_plain", "checks_plain_missing", "options_two_packs", "options_no_space",
         "options_six_packs", "options_six_packs_scrolled", "options_reading_list", "options_skipped", "options_list_failed", "options_from_list",
         "options_download_cancelled", "installing_40", "installing_downloading", "installing_checking", "done", "done_downloaded",
         "failed", "failed_part", "uninstall_confirm", "uninstall_no_install", "uninstall_left", "options_textures_standard", "options_textures_full",
         "options_add_full", "installing_rebuilding", "done_standard", "done_full", "options_beside", "options_missing", "installing_add_full",
         "installing_placing", "done_beside", "uninstall_done",
         "launcher_home", "launcher_looking", "launcher_new_version", "launcher_newer_parts", "launcher_new_part", "launcher_no_net", "launcher_no_faf", "launcher_said",
         "launcher_starting", "launcher_parts", "launcher_parts_no_list", "launcher_news", "launcher_help", "launcher_help_damaged",
         "launcher_help_fine", "launcher_help_back", "launcher_updating", "launcher_checking", "launcher_failed"]
LAUNCHER = "FA Remastered Launcher.exe"  # (install.h kLauncherName)
MARKER_NAME = "FA Remastered setup work folder.marker"  # (install.cpp kWorkMarker)
STRIPS = ["transition_welcome_to_checks_strip.png", "transition_options_to_installing_strip.png"]


def check(name, cond, detail=""):
    (OK if cond else FAILED).append(name)
    print(f"{'ok  ' if cond else 'FAIL'} {name}" + (f": {detail}" if detail else ""), flush=True)
    return cond


def info(text):
    print(f"info {text}", flush=True)


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def only_program(t, ran, log):
    """What an uninstaller leaves that ran from the install itself: its own file, to be seen and named in its log, and nothing else
    (it cannot delete itself). `ran`: the program that ran; a recovery may have had to move it aside (.fa-setup-old.exe)."""
    have = [os.path.relpath(os.path.join(dp, n), t) for dp, dn, fn in os.walk(t) for n in dn + fn]
    return (len(have) == 1 and have[0] in (os.path.basename(ran), ".fa-setup-old.exe") and not os.stat(os.path.join(t, have[0])).st_file_attributes & 6
            and f"{have[0]} stays in the folder" in log_text(log))


def snapshot(root, skip=()):
    """Every file under root (relative path -> size, sha-256), leaving out the given sub-folders."""
    out = {}
    skip = [os.path.normcase(os.path.join(root, s)) for s in skip]
    for dp, dn, fn in os.walk(root):
        if any(os.path.normcase(dp) == s or os.path.normcase(dp).startswith(s + os.sep) for s in skip):
            dn[:] = []
            continue
        dn[:] = [d for d in dn if os.path.normcase(os.path.join(dp, d)) not in skip]
        for n in fn:
            p = os.path.join(dp, n)
            out[os.path.relpath(p, root)] = (os.path.getsize(p), sha(p))
        if not fn and not dn and dp != root:
            out[os.path.relpath(dp, root) + os.sep] = ("dir", "")
    return out


def run(exe, *args, timeout=900):
    """A run of the setup. A packs.json lying beside it is taken only where the release's own list cannot be read:
    where a test put its list there, it is named here."""
    beside = os.path.join(os.path.dirname(exe), "packs.json")
    if os.path.isfile(beside) and "/offline" not in args and not any(x.startswith("/list=") for x in args):
        args = (*args, "/list=" + beside)
    # (a removal takes the pictures the program made out of the settings folder: never the real one's)
    if "/silent" in args and not any(x.startswith("/settings=") for x in args) and ("/uninstall" in args or os.path.basename(exe).lower() in ("uninstall.exe", ".fa-setup-old.exe")):
        args = (*args, "/settings=" + os.path.join(os.environ["TEMP"], "ui-op2", "no settings here"))
    t0 = time.time()
    r = subprocess.run([exe, *args], capture_output=True, timeout=timeout)
    return r.returncode, time.time() - t0


def package(*args):
    r = subprocess.run([sys.executable, "-X", "utf8", PACKAGE, *args], capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr)


def publish(*args):
    r = subprocess.run([sys.executable, "-X", "utf8", PUBLISH, "publish", "--mods-packs", *args], capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr)


def log_text(p):
    try:
        return open(p, encoding="utf-8", errors="replace").read()
    except OSError:
        return ""


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


# ---- Making the inputs -------------------------------------------------------------------------------------------

def make_stage(stage, files, date="2026-11-28", commit="test00000000"):
    """A staged program folder with a manifest.json in package.py program's shape."""
    if os.path.exists(stage):
        shutil.rmtree(stage)
    entries = []
    for rel, data in files.items():
        write(os.path.join(stage, *rel.split("/")), data)
        entries.append({"path": rel, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    entries.sort(key=lambda e: e["path"])
    man = {"product": "FA Remastered", "commit": commit, "commit_date": date, "made": date + " 12:00 +0000",
           "program_stamp": None, "pe_subsystem": 2, "file_count": len(entries), "bytes": sum(e["bytes"] for e in entries), "files": entries}
    with open(os.path.join(stage, "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(man, f, indent=1)
    return man


def hand_pack(path, name, kind, files, pack_json=None, listing=None, fmt="fapack 1", root=None, method=zipfile.ZIP_STORED, more=None):
    """A pack in package.py's format, written here so that it can be wrong on purpose: pack.json first, the files,
    pack-files.json last. `listing` (list of dicts) replaces the true list of files and hashes."""
    true_list = [{"path": p, "bytes": len(d), "sha256": hashlib.sha256(d).hexdigest()} for p, d in files.items()]
    info = {"format": fmt, "name": name, "kind": kind, "root": root or kind, "made": "2026-11-28 12:00 +0000", "commit": "test",
            "commit_date": "2026-11-28", "file_count": len(files), "bytes": sum(len(d) for d in files.values()), "compression": "stored", **(more or {})}
    with zipfile.ZipFile(path, "w", method, allowZip64=True) as z:
        z.writestr(zipfile.ZipInfo("pack.json"), pack_json if pack_json is not None else json.dumps(info, indent=1))
        for p, d in files.items():
            zi = zipfile.ZipInfo(p)  # (a ZipInfo keeps the name as given: the bad packs need their bad names)
            zi.compress_type = method
            z.writestr(zi, d)
        if listing is not False:
            z.writestr(zipfile.ZipInfo("pack-files.json"), json.dumps({"name": name, "files": listing if listing is not None else true_list}))


def pack_listing(path):
    with zipfile.ZipFile(path) as z:
        return json.loads(z.read("pack-files.json"))["files"], json.loads(z.read("pack.json"))


def rewrite_listing(src, dst, change):
    """A copy of a pack whose pack-files.json is changed by `change(list)` (the files themselves stay intact)."""
    with zipfile.ZipFile(src) as zi, zipfile.ZipFile(dst, "w", zipfile.ZIP_STORED, allowZip64=True) as zo:
        for m in zi.infolist():
            data = zi.read(m)
            if m.filename == "pack-files.json":
                doc = json.loads(data)
                change(doc["files"])
                data = json.dumps(doc).encode()
            zo.writestr(m, data)


def corrupt_stored_entry(path, entry_name):
    """Flips one byte in the middle of a stored entry's data (its CRC then fails at extraction, nothing else)."""
    with zipfile.ZipFile(path) as z:
        zi = z.getinfo(entry_name)
    with open(path, "r+b") as f:
        f.seek(zi.header_offset)
        lh = f.read(30)
        n, x = struct.unpack("<HH", lh[26:30])
        at = zi.header_offset + 30 + n + x + zi.compress_size // 2
        f.seek(at)
        b = f.read(1)
        f.seek(at)
        f.write(bytes([b[0] ^ 0xFF]))


def make_big_sparse_pack(path, big_size):
    """A pack in package.py's format with a stored entry larger than 4 GB of zeros, written as a sparse file (the zeros
    take no disk space), and entries after it whose local headers lie beyond 4 GB (pack-files.json among them).
    Written by hand, as zipfile cannot skip."""
    small = b"before the big one\n"
    after = b"after the big one, at an offset past 4 GB\n"
    zero = bytes(16 << 20)
    crc_zero, h = 0, hashlib.sha256()
    left = big_size
    while left:
        n = min(left, len(zero))
        chunk = zero if n == len(zero) else zero[:n]
        crc_zero = zlib.crc32(chunk, crc_zero)
        h.update(chunk)
        left -= n
    listing = [{"path": "maps/BIG/a.txt", "bytes": len(small), "sha256": hashlib.sha256(small).hexdigest()},
               {"path": "maps/BIG/huge.bin", "bytes": big_size, "sha256": h.hexdigest()},
               {"path": "maps/BIG/after/b.txt", "bytes": len(after), "sha256": hashlib.sha256(after).hexdigest()}]
    pj = json.dumps({"format": "fapack 1", "name": "Maps BIG", "kind": "maps", "root": "maps", "made": "2026-11-28 12:00 +0000",
                     "commit": "test", "commit_date": "2026-11-28", "file_count": 3, "bytes": len(small) + big_size + len(after),
                     "compression": "stored", "maps": ["BIG"], "left_out": []}).encode()
    pf = json.dumps({"name": "Maps BIG", "files": listing}).encode()
    entries = [("pack.json", pj, None), ("maps/BIG/a.txt", small, None), ("maps/BIG/huge.bin", None, (big_size, crc_zero)),
               ("maps/BIG/after/b.txt", after, None), ("pack-files.json", pf, None)]
    cd = b""
    with open(path, "wb") as f:
        hnd = msvcrt.get_osfhandle(f.fileno())
        ret = ctypes.c_ulong(0)
        if not ctypes.windll.kernel32.DeviceIoControl(ctypes.c_void_p(hnd), 0x900C4, None, 0, None, 0, ctypes.byref(ret), None):
            raise OSError("FSCTL_SET_SPARSE failed")
        for name, data, big in entries:
            off = f.tell()
            nb = name.encode()
            size, crc = (big if big else (len(data), zlib.crc32(data)))
            if big:
                lx = struct.pack("<HHQQ", 1, 16, size, size)
                f.write(struct.pack("<IHHHHHIIIHH", 0x04034b50, 45, 0, 0, 0, 0x21, crc, 0xFFFFFFFF, 0xFFFFFFFF, len(nb), len(lx)) + nb + lx)
                f.seek(size, 1)
            else:
                f.write(struct.pack("<IHHHHHIIIHH", 0x04034b50, 20, 0, 0, 0, 0x21, crc, size, size, len(nb), 0) + nb + data)
            fields, csz, loc = b"", size, off
            if size >= 0xFFFFFFFF:
                fields += struct.pack("<QQ", size, size)
                csz = 0xFFFFFFFF
            if off >= 0xFFFFFFFF:
                fields += struct.pack("<Q", off)
                loc = 0xFFFFFFFF
            extra = struct.pack("<HH", 1, len(fields)) + fields if fields else b""
            cd += struct.pack("<IHHHHHHIIIHHHHHII", 0x02014b50, 45, 45, 0, 0, 0, 0x21, crc, csz, csz, len(nb), len(extra), 0, 0, 0, 0, loc) + nb + extra
        cd_off = f.tell()
        f.write(cd)
        z64 = f.tell()
        f.write(struct.pack("<IQHHIIQQQQ", 0x06064b50, 44, 45, 45, 0, 0, len(entries), len(entries), len(cd), cd_off))
        f.write(struct.pack("<IIQI", 0x07064b50, 0, z64, 1))
        f.write(struct.pack("<IHHHHIIH", 0x06054b50, 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0))
    return small, after


def pe_info(path):
    """The PE's subsystem and imported DLL names (to show what the exe needs from Windows)."""
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    opt = pe + 24
    subsystem = struct.unpack_from("<H", d, opt + 68)[0]
    imp_rva = struct.unpack_from("<I", d, opt + 112 + 8)[0]
    secs = []
    so = opt + struct.unpack_from("<H", d, pe + 20)[0]
    for i in range(nsec):
        vs, va = struct.unpack_from("<II", d, so + i * 40 + 8)
        raw = struct.unpack_from("<I", d, so + i * 40 + 20)[0]
        secs.append((va, max(vs, 1), raw))

    def off(rva):
        for va, vs, raw in secs:
            if va <= rva < va + vs:
                return rva - va + raw
        return None
    dlls = []
    o = off(imp_rva)
    while o is not None:
        name_rva = struct.unpack_from("<I", d, o + 12)[0]
        if name_rva == 0:
            break
        no = off(name_rva)
        dlls.append(d[no:d.index(b"\0", no)].decode())
        o += 20
    return subsystem, sorted(set(x.lower() for x in dlls))


def safety_tests(W, setup, faf, logs, inst, rb):
    """Part 1 of 2026-11-28's round: what the setup deletes. Each case is safe to run against an older exe too (that is
    how the cases were shown to fail before the fixes): nothing here can reach outside the work folder, and the one
    case that makes real shortcuts runs only when the exe proves it honours the test's shortcut folders."""
    import _winapi
    std = ["/silent", "/noregistry", "/noshortcuts"]
    out_dir = os.path.join(W, "outside")
    os.makedirs(out_dir, exist_ok=True)
    outside = {n: os.path.join(out_dir, n) for n in ("outside_1.txt", "outside_2.txt", "outside_3.txt", "outside_4.txt")}
    for p in outside.values():
        write(p, b"not the setup's\n")

    def add_to_records(t):
        # The three records each name files outside the folder: relative with "..", and absolute.
        rel_up = os.path.relpath(outside["outside_1.txt"], t).replace("\\", "/")
        m = json.load(open(os.path.join(t, "manifest.json"), encoding="utf-8"))
        m["files"] += [{"path": rel_up, "bytes": 16, "sha256": "0" * 64}, {"path": outside["outside_2.txt"], "bytes": 16, "sha256": "0" * 64}]
        json.dump(m, open(os.path.join(t, "manifest.json"), "w", encoding="utf-8"))
        pr = os.path.join(t, "packs", "units-test.json")
        r = json.load(open(pr, encoding="utf-8"))
        r["files"] += [{"path": "units/../../" + os.path.basename(out_dir) + "/outside_3.txt", "bytes": 16, "sha256": "0" * 64},
                       {"path": outside["outside_3.txt"].replace("\\", "/"), "bytes": 16, "sha256": "0" * 64}]
        json.dump(r, open(pr, "w", encoding="utf-8"))
        s = json.load(open(os.path.join(t, "setup.json"), encoding="utf-8"))
        s["files"] += ["..\\..\\outside\\outside_4.txt", outside["outside_4.txt"], "C:outside_4.txt", "data/CON"]
        json.dump(s, open(os.path.join(t, "setup.json"), "w", encoding="utf-8"))

    def all_outside_there():
        return all(open(p, "rb").read() == b"not the setup's\n" for p in outside.values())

    # 1a. Records naming files outside the folder: a re-install and an uninstall leave them all in place.
    tA = os.path.join(inst, "records")
    c0, _ = run(setup, *std, "/dir=" + tA, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "safe_records_install.log"))
    add_to_records(tA)
    c1, _ = run(setup, *std, "/dir=" + tA, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "safe_records_reinstall.log"))
    add_to_records(tA)
    c2, _ = run(setup, "/uninstall", *std, "/dir=" + tA, "/log=" + os.path.join(logs, "safe_records_uninstall.log"))
    lt = log_text(os.path.join(logs, "safe_records_uninstall.log"))
    m = re.search(r"not ours left, (\d+) record entr(?:y|ies) ignored", lt)
    check("safety 1: records naming files outside the folder (.., absolute, drive, device): a re-install and an uninstall leave them all",
          c0 == 0 and c1 == 0 and c2 == 0 and all_outside_there(), f"exits {c0} {c1} {c2}; uninstall: {m.group(0) if m else 'no count in the log'}")

    # 1b. A junction inside the folder leading outside: nothing written, replaced or removed through it.
    tJ = os.path.join(inst, "junction")
    jt = os.path.join(W, "junction_target")
    write(os.path.join(jt, "x.lua"), b"-- the player's own, outside the install\n")
    write(os.path.join(jt, "keep.lua"), b"-- also the player's\n")
    c0, _ = run(setup, *std, "/dir=" + tJ, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "safe_junction_install.log"))
    lua = os.path.join(tJ, "data", "lua")
    shutil.rmtree(lua)
    _winapi.CreateJunction(jt, lua)
    before = snapshot(jt)
    c1, _ = run(setup, *std, "/dir=" + tJ, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "safe_junction_reinstall.log"))
    lt = log_text(os.path.join(logs, "safe_junction_reinstall.log"))
    m = re.search(r"install FAILED.*", lt)
    check("safety 1: a re-install refuses to write through a junction that leads outside (exit 6), the outside folder unchanged",
          c0 == 0 and c1 == 6 and snapshot(jt) == before, f"exits {c0} {c1}; {m.group(0) if m else ''}")
    c2, _ = run(setup, "/uninstall", *std, "/dir=" + tJ, "/log=" + os.path.join(logs, "safe_junction_uninstall.log"))
    lt = log_text(os.path.join(logs, "safe_junction_uninstall.log"))
    check("safety 1: uninstall deletes nothing through that junction (the outside files stay; the junction itself stays)",
          c2 == 0 and snapshot(jt) == before and os.path.isdir(lua), f"exit {c2}; " + "; ".join(re.findall(r"record entry ignored: [^\r\n]*", lt))[:200])
    try:
        os.rmdir(lua)  # (the junction only: its target stays)
    except OSError:
        pass

    # 2. Shortcuts: setup.json naming .lnk files the setup does not make. Uninstall runs with shortcuts allowed; the
    # test's two shortcut folders are its own (FAR_SETUP_TEST_SHORTCUT_DIRS), so the real Start menu and Desktop are
    # never a place this test makes or removes anything.
    lnk_start, lnk_desk = os.path.join(W, "lnk_start"), os.path.join(W, "lnk_desk")
    os.makedirs(lnk_start, exist_ok=True)
    os.makedirs(lnk_desk, exist_ok=True)
    env = dict(os.environ, FAR_SETUP_TEST_SHORTCUT_DIRS=lnk_start + "|" + lnk_desk)
    foreign = [os.path.join(W, "lnk_other", "FA Remastered.lnk"), os.path.join(lnk_start, "Other.lnk"), os.path.join(W, "lnk_other", "notes.txt")]
    for p in foreign:
        write(p, b"not the setup's shortcut")
    tL = os.path.join(inst, "links")
    c0, _ = run(setup, *std, "/dir=" + tL, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "safe_links_install.log"))
    s = json.load(open(os.path.join(tL, "setup.json"), encoding="utf-8"))
    s["shortcuts"] = foreign
    json.dump(s, open(os.path.join(tL, "setup.json"), "w", encoding="utf-8"))
    r = subprocess.run([setup, "/uninstall", "/silent", "/noregistry", "/dir=" + tL, "/log=" + os.path.join(logs, "safe_links_uninstall.log")], env=env, timeout=300)
    check("safety 2: uninstall (shortcuts allowed) leaves .lnk and other files that are not exactly the setup's own shortcuts",
          c0 == 0 and r.returncode == 0 and all(os.path.isfile(p) for p in foreign), f"exits {c0} {r.returncode}; left {[os.path.isfile(p) for p in foreign]}")
    # The setup's own shortcut, made and removed, only with an exe that proves it honours the test's folders.
    probe_log = os.path.join(logs, "safe_links_probe.log")
    subprocess.run([setup, "/bogus", "/log=" + probe_log], env=env, timeout=60)
    if "TEST OVERRIDE (FAR_SETUP_TEST_SHORTCUT_DIRS)" not in log_text(probe_log):
        info("safety 2: this exe does not honour FAR_SETUP_TEST_SHORTCUT_DIRS: the case that makes a real shortcut is skipped")
    else:
        tL2 = os.path.join(inst, "links2")
        r1 = subprocess.run([setup, "/silent", "/noregistry", "/dir=" + tL2, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "safe_links2_install.log")], env=env, timeout=300)
        made = os.path.isfile(os.path.join(lnk_start, "FA Remastered.lnk"))
        # What each entry starts and whose icon it shows: the launcher its own (0), the game the second one in the
        # launcher's program (1), which must be there and another picture.
        ask = ("$w=New-Object -ComObject WScript.Shell; foreach($n in 'FA Remastered','FA Remastered (without the launcher)'){"
               "$s=$w.CreateShortcut((Join-Path $env:FAR_LNK ($n+'.lnk'))); (Split-Path -Leaf $s.TargetPath)+'|'+$s.IconLocation}")
        said = subprocess.run(["powershell", "-NoProfile", "-Command", ask], env=dict(env, FAR_LNK=lnk_start), capture_output=True,
                              text=True, timeout=120).stdout.split("\n")
        said = [x.strip().lower() for x in said if x.strip()]
        starter = os.path.join(tL2, "FA Remastered Launcher.exe").lower()
        check("icons: the Start menu's two entries show the launcher's icon and the game's, both out of the launcher's program",
              said == [f"fa remastered launcher.exe|{starter},0", f"fa remastered.exe|{starter},1"], str(said))
        want = [ico_pictures(os.path.join(HERE, n)) for n in ("launcher.ico", "game.ico")]
        got = icon_groups(os.path.join(tL2, "FA Remastered Launcher.exe"))
        check("icons: the launcher's program holds launcher.ico and game.ico, in this order and nothing else",
              got == want and want[0] != want[1], f"{len(got)} icons, equal {[g == w for g, w in zip(got, want)]}")
        r2 = subprocess.run([setup, "/uninstall", "/silent", "/noregistry", "/dir=" + tL2, "/log=" + os.path.join(logs, "safe_links2_uninstall.log")], env=env, timeout=300)
        check("safety 2: the setup's own Start menu shortcut (IShellLink, in the test's folder) is made, and removed by uninstall",
              r1.returncode == 0 and made and r2.returncode == 0 and not os.path.exists(os.path.join(lnk_start, "FA Remastered.lnk")),
              f"exits {r1.returncode} {r2.returncode}; made {made}")

    # 3. Settings removal: only a folder named "FA Remastered" that is not the install folder or a parent of it.
    cases = [("a folder of another name", os.path.join(W, "safe_settings", "MySettings"), None, False),
             ("a parent of the install folder", os.path.join(inst, "FA Remastered"), os.path.join(inst, "FA Remastered", "inner"), False),
             ("<temp>\\...\\FA Remastered", os.path.join(W, "safe_settings2", "FA Remastered"), None, True)]
    for what, folder, target, removable in cases:
        write(os.path.join(folder, "Game.prefs"), b"prefs\n")
        write(os.path.join(folder, "replays", "r.fafreplay"), rb(100))
        t = target or os.path.join(inst, "settings_" + str(len(what)))
        c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "safe_settings_install.log"))
        log = os.path.join(logs, "safe_settings_%d.log" % len(what))
        c1, _ = run(setup, "/uninstall", *std, "/dir=" + t, "/settings=" + folder, "/removesettings", "/log=" + log)
        kept = re.search(r"KEPT although its removal was asked: (.*)", log_text(log))
        gone = not os.path.exists(folder)
        if removable:
            check(f"safety 3: /removesettings removes {what}", c0 == 0 and c1 == 0 and gone, f"exits {c0} {c1}")
        else:
            check(f"safety 3: /removesettings refuses {what} holding files (exit 0, the summary says why)",
                  c0 == 0 and c1 == 0 and not gone and os.path.isfile(os.path.join(folder, "Game.prefs")) and kept is not None,
                  f"exits {c0} {c1}; {kept.group(1).strip() if kept else 'no KEPT line'}")


def ico_pictures(path):
    """Every picture of an .ico file, as it lies there."""
    b = open(path, "rb").read()
    return [b[at:at + n] for n, at in (struct.unpack_from("<II", b, 6 + 16 * i + 8) for i in range(struct.unpack_from("<H", b, 4)[0]))]


def icon_groups(exe):
    """The icons of a program in Windows' order, each as its pictures' bytes."""
    k = ctypes.WinDLL("kernel32")
    ptr, each = ctypes.c_void_p, ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)
    k.LoadLibraryExW.argtypes, k.LoadLibraryExW.restype = [ctypes.c_wchar_p, ptr, ctypes.c_uint], ptr
    for f, args in ((k.FindResourceW, [ptr] * 3), (k.LoadResource, [ptr] * 2), (k.LockResource, [ptr])):
        f.argtypes, f.restype = args, ptr
    k.SizeofResource.argtypes, k.SizeofResource.restype = [ptr, ptr], ctypes.c_uint
    k.EnumResourceNamesW.argtypes, k.FreeLibrary.argtypes = [ptr, ptr, each, ptr], [ptr]
    h = k.LoadLibraryExW(exe, None, 2)  # (as data: nothing of it runs)
    if not h:
        return []

    def bytes_of(name, kind):
        r = k.FindResourceW(h, name, kind)
        return ctypes.string_at(k.LockResource(k.LoadResource(h, r)), k.SizeofResource(h, r))
    names = []
    k.EnumResourceNamesW(h, 14, each(lambda module, kind, name, extra: names.append(name) or 1), None)
    out = []
    for n in names:
        g = bytes_of(n, 14)
        out.append([bytes_of(struct.unpack_from("<H", g, 6 + 14 * i + 12)[0], 3) for i in range(struct.unpack_from("<H", g, 4)[0])])
    k.FreeLibrary(h)
    return out


DUMMY_DLL_C = r"""
#include <windows.h>
/* A DLL that only says it was loaded: a file <its own path>.loaded, written in DllMain. */
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) {
    if (why == DLL_PROCESS_ATTACH) {
        wchar_t p[1100];
        DWORD n = GetModuleFileNameW(h, p, 1024);
        if (n > 0 && n < 1024) {
            lstrcatW(p, L".loaded");
            HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        }
    }
    return TRUE;
}
"""

OUR_CODES = {0, 1, 2, 3, 4, 5, 6, 7, 8, 11, 12, 13}


def fnv_mutex_name(target):
    # (the name FolderLock gives the folder's mutex: FNV-1a over the lower-case full path's UTF-16 units)
    h = 1469598103934665603
    for ch in os.path.abspath(target).lower():
        h ^= ord(ch)
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return "Global\\FARemasteredSetup-%016x" % h


def review_tests(W, base_exe, setup, setup3, dist, faf, game, logs, inst, rb, files):
    """The independent review of 2026-11-28 (REVIEW.md), finding by finding. Each case is safe to run against the
    older exe (that is how each was shown to fail before the fixes): nothing reaches outside the work folder."""
    std = ["/silent", "/noregistry", "/noshortcuts"]
    R = os.path.join(W, "review")
    os.makedirs(R, exist_ok=True)

    # 1. A folder with a manifest.json (or setup.json) of another program is not an install of ours.
    other = os.path.join(R, "other_program")
    write(os.path.join(other, "victim.txt"), b"another program's file\n")
    write(os.path.join(other, "manifest.json"), json.dumps({"files": [{"path": "victim.txt", "bytes": 23, "sha256": "0" * 64}]}).encode())
    write(os.path.join(other, "setup.json"), json.dumps({"files": ["victim.txt"], "shortcuts": []}).encode())
    before = snapshot(other)
    c1, _ = run(setup, *std, "/dir=" + other, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r1_install.log"))
    c2, _ = run(setup, "/uninstall", *std, "/dir=" + other, "/log=" + os.path.join(logs, "r1_uninstall.log"))
    check("review 1: a folder whose manifest.json / setup.json lack the setup's marker: install refused (3), uninstall refused (8), nothing touched",
          c1 == 3 and c2 == 8 and snapshot(other) == before, f"exits {c1} {c2}")

    # 2. A NUL (or another control character) in a record's string is never a path.
    t = os.path.join(inst, "r2")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r2_install.log"))
    victim = os.path.join(R, "thesis.docx")
    write(victim, b"the player's document\n")
    victim2 = os.path.join(t, "victim2.txt")
    write(victim2, b"the player's own\n")
    rec = json.load(open(os.path.join(t, "setup.json"), encoding="utf-8"))
    rec["shortcuts"] = [victim + "\u0000.lnk"]
    rec["files"] += ["victim2.txt\u0000x"]
    json.dump(rec, open(os.path.join(t, "setup.json"), "w", encoding="utf-8"))
    env = dict(os.environ, FAR_SETUP_TEST_SHORTCUT_DIRS=os.path.join(R, "lnk_s") + "|" + os.path.join(R, "lnk_d"))
    r = subprocess.run([setup, "/uninstall", "/silent", "/noregistry", "/dir=" + t, "/log=" + os.path.join(logs, "r2_uninstall.log")], env=env, timeout=300)
    check("review 2: a record's shortcut or file with a \\u0000 in it deletes nothing (shortcuts allowed)",
          c0 == 0 and r.returncode == 0 and os.path.isfile(victim) and os.path.isfile(victim2), f"exits {c0} {r.returncode}")

    # 3. Settings removal: FAF's folder (or anything in it) is never removed, even named "FA Remastered".
    t = os.path.join(inst, "r3")
    in_faf = os.path.join(faf, "FA Remastered")
    write(os.path.join(in_faf, "keep.txt"), b"inside FAF's folder\n")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r3_install.log"))
    c1, _ = run(setup, "/uninstall", *std, "/dir=" + t, "/settings=" + in_faf, "/removesettings", "/log=" + os.path.join(logs, "r3_uninstall.log"))
    kept = re.search(r"KEPT although its removal was asked: (.*)", log_text(os.path.join(logs, "r3_uninstall.log")))
    check("review 3: /removesettings refuses a folder named FA Remastered inside FAF's folder (exit 0, says why)",
          c0 == 0 and c1 == 0 and os.path.isfile(os.path.join(in_faf, "keep.txt")) and kept is not None, f"exits {c0} {c1}; {kept.group(1).strip() if kept else ''}")
    shutil.rmtree(in_faf, ignore_errors=True)

    # 4. /uninstall without /dir= from a folder that is not an install: no side effect at all, no self-delete.
    dl = os.path.join(R, "downloads")
    os.makedirs(dl)
    shutil.copy(base_exe, os.path.join(dl, "FARemasteredSetup.exe"))
    write(os.path.join(dl, "manifest.json"), json.dumps({"files": [{"path": "holiday.jpg", "bytes": 3, "sha256": "0" * 64}]}).encode())
    write(os.path.join(dl, "holiday.jpg"), b"jpg")
    before = snapshot(dl)
    c, _ = run(os.path.join(dl, "FARemasteredSetup.exe"), "/uninstall", *std, "/log=" + os.path.join(logs, "r4_uninstall.log"))
    time.sleep(4)
    check("review 4: /uninstall without /dir= from a Downloads-like folder with a foreign manifest: exit 8, nothing touched, the exe stays",
          c == 8 and snapshot(dl) == before, f"exit {c}")
    # ... and a setup lying inside an install (not its uninstall.exe) never deletes itself.
    t = os.path.join(inst, "r4")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r4b_install.log"))
    inside = os.path.join(t, "FARemasteredSetup.exe")
    shutil.copy(base_exe, inside)
    c1, _ = run(inside, "/uninstall", *std, "/log=" + os.path.join(logs, "r4b_uninstall.log"))
    time.sleep(4)
    check("review 4: a setup exe (not uninstall.exe) inside an install removes the install and NOT itself",
          c0 == 0 and c1 == 0 and os.path.isfile(inside) and not os.path.isfile(os.path.join(t, "uninstall.exe")), f"exits {c0} {c1}")

    # 5. A junction inside the folder that leads to another place INSIDE the folder: still refused (any link on the way).
    import _winapi
    t = os.path.join(inst, "r5")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r5_install.log"))
    elsewhere = os.path.join(t, "elsewhere")
    write(os.path.join(elsewhere, "mine.txt"), b"the player's\n")
    shutil.rmtree(os.path.join(t, "shaders_shipped"))
    _winapi.CreateJunction(elsewhere, os.path.join(t, "shaders_shipped"))
    before = snapshot(elsewhere)
    c1, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r5_reinstall.log"))
    check("review 5: a junction inside the folder that leads inside it is refused too (exit 6), its far end unchanged",
          c0 == 0 and c1 == 6 and snapshot(elsewhere) == before, f"exits {c0} {c1}")
    os.rmdir(os.path.join(t, "shaders_shipped"))

    # 6a. One run per folder: the lock file held, or the folder's mutex held, makes a second run stop at once.
    t = os.path.join(inst, "r6")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_install.log"))
    snap = snapshot(t)
    held = open(os.path.join(t, ".fa-setup-work.lock"), "wb")
    c1, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_busy_file.log"))
    held.close()
    os.remove(os.path.join(t, ".fa-setup-work.lock"))
    k32 = ctypes.windll.kernel32
    k32.CreateMutexW.restype = ctypes.c_void_p
    m = k32.CreateMutexW(None, True, fnv_mutex_name(t))
    c2, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_busy_mutex.log"))
    k32.ReleaseMutex(ctypes.c_void_p(m))
    k32.CloseHandle(ctypes.c_void_p(m))
    # (a lock file that cannot be written is not another setup)
    write(os.path.join(t, ".fa-setup-work.lock"), b"")
    os.chmod(os.path.join(t, ".fa-setup-work.lock"), 0o444)
    c3, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_denied.log"))
    os.chmod(os.path.join(t, ".fa-setup-work.lock"), 0o666)
    os.remove(os.path.join(t, ".fa-setup-work.lock"))
    lt = log_text(os.path.join(logs, "r6_denied.log"))
    check("review 6: a folder that cannot be written is said so, with Windows' number, not as another setup at work (exit 6)",
          c3 == 6 and "cannot be written (error 5)" in lt and "Another FA Remastered setup" not in lt and snapshot(t) == snap, f"exit {c3}")
    check("review 6: a second run on the same folder (lock file held / mutex held) stops with exit 13 and changes nothing",
          c0 == 0 and c1 == 13 and c2 == 13 and snapshot(t) == snap, f"exits {c0} {c1} {c2}")
    # 6b. Killed in the middle of the commit: the next run rolls back first; the old install is whole and verifies.
    c3, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/crashat=5", "/log=" + os.path.join(logs, "r6_crash.log"))
    journal_there = os.path.isfile(os.path.join(t, ".fa-setup-work", "journal"))
    c4, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/testfree=1000", "/log=" + os.path.join(logs, "r6_recover.log"))
    rec_line = re.search(r"recovery: (.*)", log_text(os.path.join(logs, "r6_recover.log")))
    cv, out = package("verify", "--folder", t)
    vline = re.search(r"missing (\d+), changed (\d+)", out)
    old_whole = vline and vline.groups() == ("0", "0") and snapshot(t) == snap
    c5, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_after.log"))
    cv2, out2 = package("verify", "--folder", t)
    vline2 = re.search(r"missing (\d+), changed (\d+)", out2)
    check("review 6: a hard end after 5 renames of the commit (exit 99, journal on disk); the next run rolls back first: the old install whole and verifying; then the install succeeds",
          c3 == 99 and journal_there and c4 == 4 and old_whole and c5 == 0 and vline2 and vline2.groups() == ("0", "0") and
          not os.path.exists(os.path.join(t, ".fa-setup-work")),
          f"exits {c3} {c4} {c5}; journal {journal_there}; {rec_line.group(1).strip() if rec_line else 'no recovery line'}; old verify {vline.group(0) if vline else '?'}")
    # 6c. A work folder from before a commit (marker, no journal) is cleared; one without the marker stops the run.
    w = os.path.join(t, ".fa-setup-work")
    write(os.path.join(w, "FA Remastered setup work folder.marker"), b"x")
    write(os.path.join(w, "n3"), rb(1000))
    c6, _ = run(setup3, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r6_leftover.log"))
    check("review 6: an earlier run's work folder (marker, no journal) is cleared before the install", c6 == 0 and not os.path.exists(w), f"exit {c6}")

    # 7. DLL planting: same-named DLLs beside the setup are never loaded.
    plant = os.path.join(R, "plant")
    os.makedirs(plant)
    src = os.path.join(plant, "dummy.c")
    open(src, "w").write(DUMMY_DLL_C)
    # (the compiler fails now and then on a busy PC, with other builds sharing its cache: tried up to three times, and
    # a failure is a NO RESULT line with the compiler's own words, not a crash of the test: seen by the lead 2026-11-28)
    for attempt in range(3):
        built = subprocess.run([sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu", "-shared", "-O1", "-o",
                                os.path.join(plant, "dummy.dll"), src], capture_output=True, text=True)
        if os.path.isfile(os.path.join(plant, "dummy.dll")):
            break
        print(f"info the dummy DLL did not build (attempt {attempt + 1}, exit {built.returncode}): {(built.stderr or '').strip()[-300:]}", flush=True)
        time.sleep(5)
    if not os.path.isfile(os.path.join(plant, "dummy.dll")):
        check("review 7: NO RESULT, the dummy DLL could not be built", False, (built.stderr or "").strip()[-300:])
        return
    names = ["d2d1.dll", "dwrite.dll", "dwmapi.dll", "bcrypt.dll", "winhttp.dll", "windowscodecs.dll", "uxtheme.dll", "propsys.dll",
             "version.dll", "cryptbase.dll", "dwrite.dll", "textshaping.dll", "ucrtbase.dll", "profapi.dll", "wtsapi32.dll"]
    for n in set(names):
        shutil.copy(os.path.join(plant, "dummy.dll"), os.path.join(plant, n))
    os.remove(os.path.join(plant, "dummy.dll"))
    exe = os.path.join(plant, "FARemasteredSetup.exe")
    shutil.copy(base_exe, exe)
    p1 = subprocess.run([exe, "/shot=" + os.path.join(plant, "shots")], timeout=300).returncode
    p2 = subprocess.run([exe, *std, "/dir=" + os.path.join(plant, "inst"), "/faf=" + faf, "/packs=none", "/offline", "/log=" + os.path.join(logs, "r7_install.log")], timeout=300).returncode
    p3 = subprocess.run([exe, *std, "/dir=" + os.path.join(plant, "inst2"), "/faf=" + faf, "/packs=none", "/list=http://127.0.0.1:9/packs.json",
                         "/log=" + os.path.join(logs, "r7_net.log")], timeout=300).returncode
    markers = [n for n in os.listdir(plant) if n.endswith(".loaded")]
    check("review 7: with 14 same-named DLLs planted beside it, the setup draws, installs and asks the net (exits 0 0 0) and loads none of them",
          built.returncode == 0 and (p1, p2, p3) == (0, 0, 0) and not markers, f"exits {p1} {p2} {p3}; loaded {markers}")

    # 8. A pack beside the setup that the list does not name: not chosen by "all", installed when named; runnable files refused.
    d8 = os.path.join(R, "dist8")
    os.makedirs(d8)
    shutil.copy(setup, d8)
    shutil.copy(os.path.join(dist, "units-test.fapack"), d8)
    c8, out8 = publish("--packs", os.path.join(d8, "units-test.fapack"), "--out", os.path.join(R, "pub8"))
    shutil.copy(os.path.join(R, "pub8", "packs.json"), d8)
    d8b = os.path.join(R, "dist8_nolist")
    os.makedirs(d8b)
    shutil.copy(setup, d8b)
    shutil.copy(os.path.join(dist, "units-test.fapack"), d8b)
    hand_pack(os.path.join(d8, "extra-test.fapack"), "extra-test", "maps", {"maps/extra/a.txt": b"unlisted"})
    hand_pack(os.path.join(d8, "dll-test.fapack"), "dll-test", "maps", {"maps/x/a.txt": b"ok", "maps/x/evil.dll": b"MZ"})
    hand_pack(os.path.join(d8, "base-test.fapack"), "base-test", "units", {"units/x/a.txt": b"ok"}, fmt="fapack 2", more={"group": "hd", "base": "..\\..\\x"})
    e8 = os.path.join(d8, "FARemasteredSetup.exe")
    t = os.path.join(inst, "r8")
    c1, _ = run(e8, *std, "/dir=" + t, "/faf=" + faf, "/packs=all", "/log=" + os.path.join(logs, "r8_all.log"))
    lt = log_text(os.path.join(logs, "r8_all.log"))
    all_ok = c1 == 0 and not os.path.exists(os.path.join(t, "maps", "extra")) and os.path.isfile(os.path.join(t, "packs", "units-test.json")) and \
        "extra-test: beside the setup but not in the list" in lt
    c2, _ = run(e8, *std, "/dir=" + t, "/faf=" + faf, "/packs=extra-test", "/log=" + os.path.join(logs, "r8_named.log"))
    t0 = os.path.join(inst, "r8_offline")
    c3, _ = run(os.path.join(d8b, "FARemasteredSetup.exe"), *std, "/dir=" + t0, "/faf=" + faf, "/offline", "/log=" + os.path.join(logs, "r8_offline.log"))
    c4, _ = run(e8, *std, "/dir=" + os.path.join(inst, "r8_dll"), "/faf=" + faf, "/packs=dll-test", "/log=" + os.path.join(logs, "r8_dll.log"))
    why = re.search(r"dll-test\.fapack: REFUSED: (.*)", log_text(os.path.join(logs, "r8_dll.log")))
    check("review 8: /packs=all installs the listed packs only (an unlisted pack beside the setup is named in the log, not installed)", all_ok, f"exit {c1}")
    check("review 8: the unlisted pack installs when named", c2 == 0 and os.path.isfile(os.path.join(t, "maps", "extra", "a.txt")), f"exit {c2}")
    check("review 8: with no list (/offline), /packs=all installs no pack", c3 == 0 and not os.path.isdir(os.path.join(t0, "packs")), f"exit {c3}")
    check("review 8: a pack holding a .dll is refused whole (exit 5)", c4 == 5 and why is not None, f"exit {c4}; {why.group(1).strip() if why else ''}")

    c5, _ = run(e8, *std, "/dir=" + os.path.join(inst, "r8_base"), "/faf=" + faf, "/packs=base-test", "/log=" + os.path.join(logs, "r8_base.log"))
    why = re.search(r"base-test\.fapack: REFUSED: (.*)", log_text(os.path.join(logs, "r8_base.log")))
    check("review 8: full textures whose base is a path, not a pack's name: refused whole (exit 5)", c5 == 5 and why is not None, f"exit {c5}; {why.group(1).strip() if why else ''}")

    # A packs.json beside the setup, the net refused: that list is taken, and with "none" nothing of it is installed.
    tb = os.path.join(inst, "r8_beside")
    lb = os.path.join(logs, "r8_beside.log")
    cb = [subprocess.run([e8, *std, "/dir=" + tb, "/faf=" + faf, "/packs=" + w, "/log=" + lb]).returncode for w in ("none", "none")]
    check("review 8: a packs.json beside the setup is used only after the release's own list was asked for; with /packs=none nothing of it is installed",
          cb[1] == 0 and not os.path.exists(os.path.join(tb, "packs")) and "the packs.json beside the setup, and only the files" in log_text(lb)
          and "REFUSED https://github.com/" in log_text(lb), f"exits {cb}")

    # 9. Targets: through \\?\ into the game's folder, a drive root, the profile folder itself.
    cases = [("\\\\?\\" + os.path.join(game, "FA Remastered"), "\\\\?\\ into the game's folder", os.path.join(game, "FA Remastered")),
             ("\\\\?\\C:\\", "\\\\?\\C:\\ (a drive root)", None),
             (os.environ["USERPROFILE"], "the profile folder itself", None),
             (os.path.join(os.environ["USERPROFILE"], "Documents"), "Documents itself", None)]
    res = []
    for target, what, must_not_exist in cases:
        c, _ = run(setup, *std, "/dir=" + target, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r9_%d.log" % len(res)))
        res.append((what, c, must_not_exist is None or not os.path.exists(must_not_exist)))
    check("review 9: refused (exit 3, nothing written): " + "; ".join(w for w, _, _ in res), all(c == 3 and ok for _, c, ok in res),
          "; ".join(f"{w}: {c}" for w, c, _ in res))

    # 10. A file two packs share stays when one of them drops it.
    shared = b"a file two packs share\n"
    steps = [("a1", "shared-a", {"units/S/x.bin": shared, "units/S/a.bin": b"a", "units/S/old/gone.bin": b"only the older one has it"}), ("b", "shared-b", {"units/S/x.bin": shared, "units/S/b.bin": b"b"}),
             ("a2", "shared-a", {"units/S/a.bin": b"a2"})]
    t = os.path.join(inst, "r10")
    codes = []
    for tag, name, fs in steps:
        d = os.path.join(R, "dist10_" + tag)
        os.makedirs(d)
        shutil.copy(setup, d)
        hand_pack(os.path.join(d, name + ".fapack"), name, "units", fs)
        c, _ = run(os.path.join(d, "FARemasteredSetup.exe"), *std, "/dir=" + t, "/faf=" + faf, "/packs=" + name, "/log=" + os.path.join(logs, "r10_%s.log" % tag))
        codes.append(c)
    check("review 10: a file pack B also lists stays when pack A's newer version drops it",
          codes == [0, 0, 0] and os.path.isfile(os.path.join(t, "units", "S", "x.bin")) and open(os.path.join(t, "units", "S", "a.bin"), "rb").read() == b"a2",
          f"exits {codes}")
    check("review 10: a file that only pack A's older version had is gone, and its folder", not os.path.exists(os.path.join(t, "units", "S", "old")))

    # 11. A shortcut taken over by a second install is left alone by the first one's uninstall.
    probe = os.path.join(logs, "r11_probe.log")
    lnk_s, lnk_d = os.path.join(R, "r11_start"), os.path.join(R, "r11_desk")
    os.makedirs(lnk_s)
    os.makedirs(lnk_d)
    env = dict(os.environ, FAR_SETUP_TEST_SHORTCUT_DIRS=lnk_s + "|" + lnk_d)
    subprocess.run([setup, "/bogus", "/log=" + probe], env=env, timeout=60)
    if "TEST OVERRIDE (FAR_SETUP_TEST_SHORTCUT_DIRS)" not in log_text(probe):
        check("review 11: (skipped: this exe does not honour the test's shortcut folders, so no shortcut is made)", False)
    else:
        ta, tb = os.path.join(inst, "r11a"), os.path.join(inst, "r11b")
        ra = subprocess.run([setup, "/silent", "/noregistry", "/dir=" + ta, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r11a.log")], env=env, timeout=300)
        rb_ = subprocess.run([setup, "/silent", "/noregistry", "/dir=" + tb, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r11b.log")], env=env, timeout=300)
        took = "taken over" in log_text(os.path.join(logs, "r11b.log"))
        ru = subprocess.run([setup, "/uninstall", "/silent", "/noregistry", "/dir=" + ta, "/log=" + os.path.join(logs, "r11a_uninstall.log")], env=env, timeout=300)
        lnk = os.path.join(lnk_s, "FA Remastered.lnk")
        still = os.path.isfile(lnk)
        rec_b = json.load(open(os.path.join(tb, "setup.json"), encoding="utf-8")).get("shortcuts", [])
        check("review 11: the second install takes the shortcut over (log), and the first one's uninstall leaves it (it starts the second)",
              ra.returncode == 0 and rb_.returncode == 0 and took and ru.returncode == 0 and still and len(rec_b) == 2,
              f"exits {ra.returncode} {rb_.returncode} {ru.returncode}; taken over {took}; kept {still}")
        subprocess.run([setup, "/uninstall", "/silent", "/noregistry", "/dir=" + tb, "/log=" + os.path.join(logs, "r11b_uninstall.log")], env=env, timeout=300)
        check("review 11: and the second install's uninstall removes it", not os.path.isfile(lnk))

    # 12. Fuzz: 300 damaged packs; every run ends with one of the setup's own exit codes and writes nothing outside its folder.
    fz = os.path.join(R, "fuzz")
    os.makedirs(fz)
    fexe = os.path.join(fz, "FARemasteredSetup.exe")
    shutil.copy(base_exe, fexe)
    good = os.path.join(R, "fuzz_good.fapack")
    hand_pack(good, "fuzz-test", "units", {"units/F/one.bin": rb(3000), "units/F/two.txt": b"two\n" * 50, "units/F/sub/three.bin": rb(500)},
              method=zipfile.ZIP_DEFLATED)
    data = open(good, "rb").read()
    frnd = random.Random(1128)
    bad_codes, crashed = [], []
    keep_out = snapshot(R, skip=("fuzz",))
    t0 = time.time()
    for k in range(300):
        b = bytearray(data)
        how = k % 4
        if how == 0:      # bytes flipped in the zip's structure: the start (pack.json, a local header) or the end (the directory)
            for _ in range(frnd.randint(1, 6)):
                at = frnd.randrange(0, 600) if frnd.random() < 0.5 else frnd.randrange(max(0, len(b) - 700), len(b))
                b[at] ^= 1 << frnd.randrange(8)
        elif how == 1:    # cut off
            b = b[:frnd.randrange(1, len(b))]
        elif how == 2:    # any byte anywhere
            for _ in range(frnd.randint(1, 20)):
                b[frnd.randrange(len(b))] = frnd.randrange(256)
        else:             # a field of pack.json or pack-files.json edited
            files = {"units/F/one.bin": rb(3000), "units/F/two.txt": b"two\n" * 50}
            pj = {"format": "fapack 1", "name": "fuzz-test", "kind": "units", "root": "units", "file_count": 2, "bytes": 3200}
            key = frnd.choice(list(pj))
            pj[key] = frnd.choice([None, -1, 2 ** 63, "", "x" * 300, [], {}, "../..", "fapack 9", "maps", 0.5, "con", "a\u0000b"])
            listing = [{"path": p, "bytes": len(d), "sha256": hashlib.sha256(d).hexdigest()} for p, d in files.items()]
            if frnd.random() < 0.5:
                e = frnd.choice(listing)
                e[frnd.choice(["path", "bytes", "sha256"])] = frnd.choice([None, -5, "units/F/../../x", "Z" * 64, 10 ** 20, "units/F/ONE.BIN"])
            tmp = os.path.join(fz, "fuzz_tmp.fapack")
            hand_pack(tmp, "fuzz-test", "units", files, pack_json=json.dumps(pj), listing=listing)
            b = bytearray(open(tmp, "rb").read())
        open(os.path.join(fz, "fuzz-test.fapack"), "wb").write(bytes(b))
        tgt = os.path.join(fz, "t%03d" % k)
        flog = os.path.join(fz, "l%03d.log" % k)
        c = subprocess.run([fexe, *std, "/dir=" + tgt, "/faf=" + faf, "/packs=fuzz-test.fapack", "/log=" + flog], timeout=120).returncode
        if c not in OUR_CODES:
            crashed.append((k, how, c))
        elif not os.path.isfile(flog) or "exit" not in log_text(flog):
            bad_codes.append((k, how, c))
        if os.path.isdir(tgt):
            shutil.rmtree(tgt)
    outside_ok = snapshot(R, skip=("fuzz",)) == keep_out
    check(f"review 12: 300 damaged packs (structure flips, cuts, random bytes, pack.json / pack-files.json field edits): every run one of the setup's exit codes with its log, nothing written outside ({time.time() - t0:.0f} s)",
          not crashed and not bad_codes and outside_ok, f"crashes {crashed[:5]}; no log {bad_codes[:5]}; outside unchanged {outside_ok}")

    # 13. Names NTFS treats as one, and device names Windows still reads as devices.
    d13 = os.path.join(R, "dist13")
    os.makedirs(d13)
    shutil.copy(setup, d13)
    cases13 = {"case-test": {"units/N/\u00e4.dds": b"a", "units/N/\u00c4.dds": b"b"},
               "sup-test": {"units/N/COM\u00b9.txt": b"x"}, "spc-test": {"units/N/CON .txt": b"x"}, "conin-test": {"units/N/CONIN$": b"x"}}
    out13 = []
    for n, fs in cases13.items():
        hand_pack(os.path.join(d13, n + ".fapack"), n, "units", fs)
    for n in cases13:
        tg = os.path.join(inst, "r13_" + n)
        c, _ = run(os.path.join(d13, "FARemasteredSetup.exe"), *std, "/dir=" + tg, "/faf=" + faf, "/packs=" + n, "/log=" + os.path.join(logs, "r13_%s.log" % n))
        out13.append((n, c, not os.path.exists(tg)))
    check("review 13: refused whole (exit 5, nothing written): \u00e4/\u00c4 twice, COM\u00b9, 'CON .txt', CONIN$",
          all(c == 5 and ok for _, c, ok in out13), "; ".join(f"{n}: {c}" for n, c, _ in out13))

    # 14. A payload file without its sha256 is refused; /log= never empties the file it names.
    stage = os.path.join(R, "stage_nosha")
    m = make_stage(stage, {"FA Remastered.exe": b"MZ" + rb(100), "data/x.lua": b"x"})
    m["files"][1]["sha256"] = ""
    json.dump(m, open(os.path.join(stage, "manifest.json"), "w", encoding="utf-8"))
    nosha = os.path.join(R, "nosha", "FARemasteredSetup.exe")
    os.makedirs(os.path.dirname(nosha))
    zpath = os.path.join(R, "nosha.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(stage, "manifest.json"), "manifest.json")
        for rel in ("FA Remastered.exe", "data/x.lua"):
            z.write(os.path.join(stage, *rel.split("/")), rel)
    with open(nosha, "wb") as o:
        o.write(open(base_exe, "rb").read())
        o.write(open(zpath, "rb").read())
        o.write(b"FARSETUP" + struct.pack("<Q", os.path.getsize(base_exe)))
    tg = os.path.join(inst, "r14")
    c, _ = run(nosha, *std, "/dir=" + tg, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r14.log"))
    m14 = re.search(r"payload is damaged: (.*)", log_text(os.path.join(logs, "r14.log")))
    check("review 14: a payload file without its sha256 is refused (exit 6), nothing written", c == 6 and not os.path.exists(tg) and m14 is not None,
          f"exit {c}; {m14.group(1).strip() if m14 else ''}")
    important = os.path.join(R, "important.txt")
    write(important, b"the player's notes\n")
    c, _ = run(setup, "/bogus", "/log=" + important)
    check("review 14: /log= naming another file appends to it and never empties it", c == 1 and open(important, "rb").read().startswith(b"the player's notes\n"))

    # 15. Rollback AFTER files are in place (a file held open stops the commit midway), and the deflate errors.
    t = os.path.join(inst, "r15")
    c0, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "r15_install.log"))
    snap = snapshot(t)
    d15 = os.path.join(R, "dist15")
    os.makedirs(d15)
    shutil.copy(setup3, d15)
    shutil.copy(os.path.join(dist, "units-test.fapack"), d15)
    held = open(os.path.join(t, "units", "UEL0101", "export", "moho64", "UEL0101_lod0.scm"), "rb")
    c1, _ = run(os.path.join(d15, "FARemasteredSetup.exe"), *std, "/dir=" + t, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "r15_held.log"))
    held.close()
    lt = log_text(os.path.join(logs, "r15_held.log"))
    check("review 15: a file in use stops the commit after other files were placed (exit 6); the rollback puts the folder back exactly",
          c0 == 0 and c1 == 6 and "rollback complete" in lt and snapshot(t) == snap and "Could not replace" in lt, f"exits {c0} {c1}")
    # 12-22 (the renderer's read): the setup and the uninstall while the game runs, and while a file is held that only
    # shows at the very end. A running program can be renamed and not deleted: ping stands in for the game, copied into the
    # install as an .exe (seen before anything is begun) and under another ending (met only when it is to be cleared).
    ping = open(os.path.join(os.environ["SystemRoot"], "System32", "PING.EXE"), "rb").read()

    def runs(p):
        r = subprocess.Popen([p, "-n", "600", "127.0.0.1"], executable=p, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.5)
        return r

    def held_setup(tag, extra):
        st = os.path.join(R, "stage_" + tag)
        make_stage(st, {"FA Remastered.exe": ping, "data/x.lua": b"x " + tag.encode(), "data/tool.bin": ping + extra, "data/z.lua": b"z"})
        ex = os.path.join(R, "exe_" + tag, "FARemasteredSetup.exe")
        os.makedirs(os.path.dirname(ex))
        shutil.copy(os.path.join(dist, "units-test.fapack"), os.path.dirname(ex))
        build_setup.append_payload(base_exe, st, ex, W)
        return ex

    h1, h2 = held_setup("run1", b""), held_setup("run2", b"2")
    t = os.path.join(inst, "running")
    lg = lambda n: os.path.join(logs, "running_" + n + ".log")
    c0, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("first"))
    snap = snapshot(t)
    g = runs(os.path.join(t, "FA Remastered.exe"))
    c1, _ = run(h2, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("update"))
    same1 = snapshot(t) == snap
    c2, _ = run(h2, "/uninstall", *std, "/dir=" + t, "/log=" + lg("remove"))
    same2 = snapshot(t) == snap
    alive = g.poll() is None
    g.kill(), g.wait()
    check("running: a setup while the game runs changes nothing and says to close it", c0 == 0 and alive and c1 == 6 and same1
          and "is running from this folder (FA Remastered.exe)" in log_text(lg("update")), f"exits {c0} {c1}, same {same1}, alive {alive}")
    check("running: an uninstall while the game runs removes nothing and says to close it", c2 == 8 and same2
          and "is running (FA Remastered.exe)" in log_text(lg("remove")), f"exit {c2}, same {same2}")
    g = runs(os.path.join(t, "data", "tool.bin"))
    c1, _ = run(h2, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("held"))
    new = open(os.path.join(t, "data", "x.lua"), "rb").read() == b"x run2"
    work = os.path.join(t, ".fa-setup-work")
    kept = os.path.exists(os.path.join(work, "journal")) and any(n.endswith(".marker") for n in os.listdir(work)) if os.path.isdir(work) else False
    c2, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("held_again"))
    alive = g.poll() is None
    g.kill(), g.wait()
    c3, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("held_after"))
    check("running: a file held to the end of an install leaves the work folder known as the setup's own", c1 == 0 and new and kept and alive,
          f"exit {c1}, new {new}, kept {kept}, alive {alive}")
    check("running: the next setup says what holds it, and works once it is let go", c2 == 6 and "still held by another program" in log_text(lg("held_again"))
          and c3 == 0 and not os.path.exists(work) and {k: v for k, v in snapshot(t).items() if not k.startswith("previous") and k != "setup.json"}
          == {k: v for k, v in snap.items() if k != "setup.json"}, f"exits {c2} {c3}")
    g = runs(os.path.join(t, "data", "tool.bin"))
    c1, _ = run(h1, "/uninstall", *std, "/dir=" + t, "/log=" + lg("remove_held"))
    left = sorted(snapshot(t))
    g.kill(), g.wait()
    c2, _ = run(h1, "/uninstall", *std, "/dir=" + t, "/log=" + lg("remove_after"))
    names = [n.replace("\\", "/").lower() for n in left]
    check("running: an uninstall with a file held keeps the folder an install (setup.json, uninstall.exe), and the next one finishes it",
          c1 == 8 and all(n in names for n in ("setup.json", "uninstall.exe", "install.cfg", "data/tool.bin")) and c2 == 0 and not os.path.exists(t),
          f"exits {c1} {c2}, left {left}")

    # The same with a pack (the independent read of 12-22): an uninstall stopped by a held file has taken the pack's files
    # away; installing again must not take the pack for installed, and leaves nothing of the old install behind.
    t = os.path.join(inst, "running_pack")
    c0, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=units-test", "/log=" + lg("pack"))
    snap = snapshot(t)
    g = runs(os.path.join(t, "data", "tool.bin"))
    c1, _ = run(h1, "/uninstall", *std, "/dir=" + t, "/log=" + lg("pack_remove"))
    g.kill(), g.wait()
    rec = json.load(open(os.path.join(t, "setup.json"), encoding="utf-8"))
    gone = not any(n.lower().startswith("units") for n in snapshot(t))
    cfg = os.path.exists(os.path.join(t, "install.cfg"))
    c2, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("pack_again_none"))
    after = snapshot(t)
    clean = not any(n.lower().replace("\\", "/").startswith(("units", "packs/")) for n in after) and not json.load(open(os.path.join(t, "setup.json"), encoding="utf-8")).get("removing")
    c3, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=units-test", "/log=" + lg("pack_again"))
    strip = lambda s: {k: v for k, v in s.items() if not k.lower().endswith(".json")}  # (the records hold times)
    check("running: an uninstall stopped by a held file: setup.json says so and lists every file, install.cfg stays", c0 == 0 and c1 == 8 and gone and cfg
          and rec.get("removing") is True and any("UEL0101" in f for f in rec["files"]), f"exits {c0} {c1}, gone {gone}, cfg {cfg}, {len(rec['files'])} files")
    check("running: installing again without the pack: nothing of it counts as installed or is left", c2 == 0 and clean, f"exit {c2}, clean {clean}")
    check("running: and with the pack: the folder as at first", c3 == 0 and strip(snapshot(t)) == strip(snap) and set(snapshot(t)) == set(snap), f"exit {c3}")
    # an empty work folder (the power went between its marker's end and its own) is no other thing in a folder
    t = os.path.join(inst, "running_empty")
    os.makedirs(os.path.join(t, ".fa-setup-work"))
    c1, _ = run(h1, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("empty"))
    check("running: a folder with nothing but an empty work folder is installed into", c1 == 0 and not os.path.exists(os.path.join(t, ".fa-setup-work")), f"exit {c1}")

    # A damaged deflated payload entry (the text file compresses: its data is real deflate codes) and a bad trailer.
    import io
    raw = bytearray(open(setup, "rb").read())
    zoff = struct.unpack("<Q", raw[-8:])[0]
    zipped = bytes(raw[zoff:-16])
    with zipfile.ZipFile(io.BytesIO(zipped)) as zz:
        zi = zz.getinfo("data/lua/ui/y.lua")
    lh = zoff + zi.header_offset
    n, x = struct.unpack("<HH", raw[lh + 26:lh + 30])
    at = lh + 30 + n + x + 2
    raw[at] ^= 0x5A
    raw[at + 1] ^= 0xA5
    dmg = os.path.join(R, "damaged", "FARemasteredSetup.exe")
    os.makedirs(os.path.dirname(dmg))
    open(dmg, "wb").write(bytes(raw))
    tg = os.path.join(inst, "r15_deflate")
    c2, _ = run(dmg, *std, "/dir=" + tg, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r15_deflate.log"))
    m2 = re.search(r"install FAILED.*", log_text(os.path.join(logs, "r15_deflate.log")))
    check("review 15: a damaged deflated payload file: exit 6, a plain line, nothing left", c2 == 6 and m2 is not None and not os.path.exists(tg),
          f"exit {c2}; {m2.group(0)[:160] if m2 else ''}")
    raw2 = bytearray(open(setup, "rb").read())
    raw2[-8:] = struct.pack("<Q", len(raw2) + 5)
    badt = os.path.join(R, "badtrailer", "FARemasteredSetup.exe")
    os.makedirs(os.path.dirname(badt))
    open(badt, "wb").write(bytes(raw2))
    c3, _ = run(badt, *std, "/dir=" + os.path.join(inst, "r15_trailer"), "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "r15_trailer.log"))
    check("review 15: a damaged payload trailer: exit 6 with a log line, nothing written", c3 == 6 and "payload is damaged" in log_text(os.path.join(logs, "r15_trailer.log"))
          and not os.path.exists(os.path.join(inst, "r15_trailer")), f"exit {c3}")


SERVER = os.path.join(SIDE_TOOLS, "pack_server.py")
SERVERS = []


class PackServer:
    """pack_server.py on 127.0.0.1 (the side worktree's), this test's own child process, stopped by its handle."""

    def __init__(self, folder, log, *flags):
        self.log = log
        pf = log + ".port"
        if os.path.exists(pf):
            os.remove(pf)
        self.p = subprocess.Popen([sys.executable, "-X", "utf8", SERVER, "--folder", folder, "--port", "0", "--port-file", pf, "--log", log, *flags],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        SERVERS.append(self)
        # (the server writes the file and renames it into place: on a busy PC a read can meet it mid-rename
        # (PermissionError) or still empty; waited for up to 30 s, the lead 2026-11-28)
        self.port = 0
        for _ in range(600):
            try:
                self.port = int(open(pf).read())
                break
            except (OSError, ValueError):
                time.sleep(0.05)
        if not self.port:
            raise RuntimeError("pack_server.py did not name its port within 30 s: " + pf)
        self.base = f"http://127.0.0.1:{self.port}/"
        self.list = self.base + "packs.json"

    def lines(self):
        return [l for l in log_text(self.log).splitlines() if l.strip()]

    def stop(self):
        if self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(10)
            except subprocess.TimeoutExpired:
                self.p.kill()


def stop_servers():
    for s in SERVERS:
        s.stop()
    SERVERS.clear()


def run_measured(args, env=None, timeout=1800):
    """A run of the setup with its peak working set and processor time (Windows' own counters of the child)."""
    t0 = time.time()
    p = subprocess.Popen(args, env=env)
    p.wait(timeout)
    wall = time.time() - t0

    class PMC(ctypes.Structure):
        _fields_ = [("cb", ctypes.c_ulong), ("PageFaultCount", ctypes.c_ulong), ("PeakWorkingSetSize", ctypes.c_size_t),
                    ("WorkingSetSize", ctypes.c_size_t), ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                    ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]
    m = PMC()
    m.cb = ctypes.sizeof(PMC)
    h = ctypes.c_void_p(int(p._handle))
    ctypes.windll.kernel32.K32GetProcessMemoryInfo(h, ctypes.byref(m), m.cb)
    ft = [ctypes.c_ulonglong() for _ in range(4)]
    ctypes.windll.kernel32.GetProcessTimes(h, *[ctypes.byref(x) for x in ft])
    cpu = (ft[2].value + ft[3].value) / 1e7
    return p.returncode, wall, m.PeakWorkingSetSize, cpu


def part_requests(lines, stem):
    # (the server's lines asking for the parts of the pack file <stem>.fapack, directly or through /_storage)
    return [l for l in lines if (stem + ".fapack.") in l]


def download_tests(W, setup, dist, faf, logs, inst, rb):
    """Part 2 of 2026-11-28's round: the packs from the list, against pack_server.py on 127.0.0.1 only
    (FAR_SETUP_NO_NET=1 for every run). One check per case of the lead's list g, and the journal / lock cover."""
    std = ["/silent", "/noregistry", "/noshortcuts"]
    D = os.path.join(W, "dl")
    os.makedirs(D, exist_ok=True)
    dl_logs = os.path.join(D, "logs")
    os.makedirs(dl_logs, exist_ok=True)
    try:
        # The release: the four good packs in parts of 1 MiB (the 20 MB map pack in 21 parts), a list of relative names.
        pub = os.path.join(D, "pub")
        c, out = publish("--packs", *[os.path.join(dist, n + ".fapack") for n in ("maps-test", "units-test", "mods-a", "mods-b")],
                         "--out", pub, "--part-bytes", "1048576", "--title", "Maps TESTMAP=Seton's test map")
        doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
        by = {p["name"]: p for p in doc["packs"]}
        check("dl: publish cut the four packs into parts (1 MiB)", c == 0 and len(by["Maps TESTMAP"]["parts"]) > 15, f"{len(by['Maps TESTMAP']['parts'])} parts")
        sd = os.path.join(D, "setup_only")
        os.makedirs(sd)
        shutil.copy(setup, sd)
        sx = os.path.join(sd, "FARemasteredSetup.exe")
        ref = os.path.join(W, "ref_unpack")

        def records_equal_unpack(t, names):
            ok = True
            for n in names:
                ours = json.load(open(os.path.join(t, "packs", n + ".json"), encoding="utf-8"))
                theirs = json.load(open(os.path.join(ref, "packs", n + ".json"), encoding="utf-8"))
                ok = ok and ours["files"] == theirs["files"] and ours.get("pack_sha256") == by[n]["sha256"] and \
                    {k: v for k, v in ours.items() if k not in ("installed", "files", "pack_file", "pack_sha256")} == \
                    {k: v for k, v in theirs.items() if k not in ("installed", "files")}
                for f in ours["files"]:
                    p = os.path.join(t, *f["path"].split("/"))
                    ok = ok and os.path.isfile(p) and sha(p) == f["sha256"]
            return ok

        def verify(t):
            c, out = package("verify", "--folder", t)
            m = re.search(r"missing (\d+), changed (\d+)", out)
            return bool(m) and m.groups() == ("0", "0")

        # A. A clean download and install of all four: equal to package.py unpack; parts removed after; verify.
        srv = PackServer(pub, os.path.join(D, "srv_a.log"))
        ta = os.path.join(inst, "dl_a")
        c, secs = run(sx, *std, "/dir=" + ta, "/faf=" + faf, "/list=" + srv.list, "/log=" + os.path.join(dl_logs, "a.log"))
        check("dl A: a clean download and install of the four listed packs equals package.py unpack (files, sizes, sha256, records + pack_sha256), verifies, parts removed",
              c == 0 and records_equal_unpack(ta, ["Maps TESTMAP", "units-test", "mods-a", "mods-b"]) and verify(ta) and not os.path.exists(os.path.join(ta, "packs", "download")),
              f"exit {c}, {secs:.1f} s")
        # I (installed): the same run again asks only for the list.
        n0 = len(srv.lines())
        c, _ = run(sx, *std, "/dir=" + ta, "/faf=" + faf, "/list=" + srv.list, "/log=" + os.path.join(dl_logs, "i.log"))
        new = srv.lines()[n0:]
        check("dl I: installed with the same sha256: 'up to date', only packs.json asked of the server", c == 0 and len(new) == 1 and "packs.json" in new[0] and
              log_text(os.path.join(dl_logs, "i.log")).count("up to date") == 4, f"exit {c}; {len(new)} requests")
        srv.stop()

        # B. Through redirects (every file a 302 to /_storage/...): relative part names read against the list's own address.
        srv = PackServer(pub, os.path.join(D, "srv_b.log"), "--redirect")
        tb = os.path.join(inst, "dl_b")
        c, _ = run(sx, *std, "/dir=" + tb, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "b.log"))
        lines = srv.lines()
        check("dl B: through 302s to /_storage/ (a part read against the list's own address, not the redirect's): installed",
              c == 0 and any("status=302" in l for l in lines) and any("/_storage/" in l and "status=200" in l for l in lines) and records_equal_unpack(tb, ["units-test"]),
              f"exit {c}; {len(lines)} requests")
        srv.stop()

        # C. A connection dropped in the middle: resumed in the same run with a Range request (the server's log).
        srv = PackServer(pub, os.path.join(D, "srv_c.log"), "--drop-after", "300000", "--redirect")
        tc = os.path.join(inst, "dl_c")
        c, _ = run(sx, *std, "/dir=" + tc, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "c.log"))
        lines = part_requests(srv.lines(), "maps-test")
        resumed = [l for l in lines if "range=bytes=300000-" in l and "status=206" in l]
        both_hops = [l for l in lines if "range=bytes=300000-" in l and "status=302" in l]
        check("dl C: a connection cut after 300,000 bytes of each part is resumed in the same run: 'Range: bytes=300000-' answered 206, on both hops of the redirect",
              c == 0 and len(resumed) >= 15 and len(both_hops) >= 15 and records_equal_unpack(tc, ["Maps TESTMAP"]), f"exit {c}; {len(resumed)} resumed 206, {len(both_hops)} Range on the 302 hop")
        srv.stop()

        # C2. A line that breaks again and again, the 20 MB pack as ONE part: while each attempt brings a megabyte or more it
        # goes on (more breaks than the six attempts), also over a leftover longer than the part; one that brings next to
        # nothing, and one that breaks on a server without Range, end after six.
        one = os.path.join(D, "pub_one")
        c, out = publish("--packs", os.path.join(dist, "maps-test.fapack"), "--out", one, "--part-bytes", str(64 << 20), "--title", "Maps TESTMAP=Seton's test map")
        part = [n for n in os.listdir(one) if ".fapack." in n]
        size = os.path.getsize(os.path.join(one, part[0]))
        got = {}
        for name, flags in (("barely", ["--drop-after", "100000:999"]), ("norange", ["--no-range", "--drop-after", "1500000:99"]), ("moves", ["--drop-after", "1500000:99"])):
            t = os.path.join(inst, "dl_c2_" + ("norange" if name == "norange" else "line"))
            if name == "moves":
                os.truncate(os.path.join(t, "packs", "download", part[0] + ".partial"), size + 1)
            srv = PackServer(one, os.path.join(D, f"srv_c2_{name}.log"), *flags)
            c, _ = run(sx, *std, "/dir=" + t, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, f"c2_{name}.log"))
            got[name] = (c, len(part_requests(srv.lines(), "maps-test")))
            srv.stop()
        check("dl C2: a line that breaks every 1.5 MB of a 20 MB part gets to its end (over a leftover one byte too long); one that brings 100 KB each time, and one without Range, are given up after 6 attempts (exit 12)",
              len(part) == 1 and got["moves"][0] == 0 and got["moves"][1] > 6 and got["barely"] == (12, 6) and got["norange"] == (12, 6) and records_equal_unpack(t, ["Maps TESTMAP"]), f"{got}")

        # D. Across two runs: a Cancel in the middle of a download (over an existing install), then the next run resumes.
        srv = PackServer(pub, os.path.join(D, "srv_d.log"), "--slow", "500")
        td = os.path.join(inst, "dl_d")
        c0, _ = run(sx, *std, "/dir=" + td, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "d0.log"))
        snap = snapshot(td)
        c1, _ = run(sx, *std, "/dir=" + td, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/cancelafter=2600000", "/log=" + os.path.join(dl_logs, "d1.log"))
        dl_dir = os.path.join(td, "packs", "download")
        kept = sorted(os.listdir(dl_dir)) if os.path.isdir(dl_dir) else []
        partial = [n for n in kept if n.endswith(".partial")]
        whole_install = snapshot(td, skip=(os.path.join("packs", "download"),)) == {k: v for k, v in snap.items()} and verify(td)
        n0 = len(srv.lines())
        c2, _ = run(sx, *std, "/dir=" + td, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "d2.log"))
        later = part_requests(srv.lines()[n0:], "maps-test")
        ranged = [l for l in later if "range=bytes=" in l and "status=206" in l]
        check("dl D: a Cancel mid-download (exit 7) keeps the finished and .partial parts and leaves the install whole (verifies); the next run resumes the .partial with a Range request and installs",
              c0 == 0 and c1 == 7 and partial and whole_install and c2 == 0 and len(ranged) == 1 and records_equal_unpack(td, ["Maps TESTMAP", "units-test"]),
              f"exits {c0} {c1} {c2}; kept {len(kept)} files ({partial}); later Range requests {len(ranged)}; parts asked again {len(later)}")
        srv.stop()

        # Kill: the process ended from outside while a part arrives; the next run resumes it.
        srv = PackServer(pub, os.path.join(D, "srv_k.log"), "--slow", "300")
        tk = os.path.join(inst, "dl_kill")
        p = subprocess.Popen([sx, *std, "/dir=" + tk, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "k1.log")])
        killed_at = None
        for _ in range(1200):
            ks = os.path.join(tk, "packs", "download")
            if os.path.isdir(ks):
                parts_done = [n for n in os.listdir(ks) if n.endswith(tuple("0123456789"))]
                partial = [n for n in os.listdir(ks) if n.endswith(".partial") and 200000 < os.path.getsize(os.path.join(ks, n)) < 700000]
                if parts_done and partial:
                    p.kill()
                    killed_at = (len(parts_done), partial[0])
                    break
            time.sleep(0.05)
        if p.poll() is None and killed_at is None:
            p.kill()  # (the moment was missed: the case fails below, and the child is not left running)
        p.wait(60)
        n0 = len(srv.lines())
        c2, _ = run(sx, *std, "/dir=" + tk, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "k2.log"))
        later = part_requests(srv.lines()[n0:], "maps-test")
        check("dl kill: the setup killed while a part arrives; the next run uses the finished parts, resumes the .partial (Range) and installs",
              killed_at is not None and c2 == 0 and any("range=bytes=" in l and "status=206" in l for l in later) and records_equal_unpack(tk, ["Maps TESTMAP"]) and
              "already on disk and right" in log_text(os.path.join(dl_logs, "k2.log")),
              f"killed at {killed_at}; exit {c2}; {len(later)} part requests after")
        srv.stop()

        # E. A server without Range (and a cut): the part is started again from zero (200), and installed.
        srv = PackServer(pub, os.path.join(D, "srv_e.log"), "--no-range", "--drop-after", "300000")
        te = os.path.join(inst, "dl_e")
        c, _ = run(sx, *std, "/dir=" + te, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "e.log"))
        lt = log_text(os.path.join(dl_logs, "e.log"))
        check("dl E: a server that ignores Range: each cut part is started again from zero (200 to a Range request) and installed",
              c == 0 and lt.count("no Range): from zero") >= 15 and records_equal_unpack(te, ["Maps TESTMAP"]), f"exit {c}; {lt.count('no Range): from zero')} parts from zero")
        srv.stop()

        # F. A part corrupted on the wire, every time: fetched again once from zero, then a clean failure; nothing half-installed.
        maps_parts = [q["name"] for q in by["Maps TESTMAP"]["parts"]]
        srv = PackServer(pub, os.path.join(D, "srv_f.log"), "--corrupt", maps_parts[2] + ":always")
        tf = os.path.join(inst, "dl_f")
        c0, _ = run(sx, *std, "/dir=" + tf, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "f0.log"))
        snap = snapshot(tf)
        c1, _ = run(sx, *std, "/dir=" + tf, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "f1.log"))
        lt = log_text(os.path.join(dl_logs, "f1.log"))
        dlf = os.path.join(tf, "packs", "download")
        left = sorted(os.listdir(dlf)) if os.path.isdir(dlf) else []
        asked = [l for l in srv.lines() if maps_parts[2] in l]
        check("dl F: a part corrupted every time: fetched again once from zero (2 requests), then exit 12 naming it; the install outside packs/download exactly as before; the good parts kept, the bad .partial gone",
              c0 == 0 and c1 == 12 and len(asked) == 2 and snapshot(tf, skip=(os.path.join("packs", "download"),)) == snap and
              maps_parts[0] in left and maps_parts[1] in left and not any(n.startswith(maps_parts[2]) for n in left) and maps_parts[2] in lt,
              f"exits {c0} {c1}; {len(asked)} requests for {maps_parts[2]}; kept {left[:3]}")
        srv.stop()

        # G. 404 / 503: on the list, and on a part.
        srv = PackServer(pub, os.path.join(D, "srv_g1.log"), "--status", "packs.json=404")
        c1, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_g1"), "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "g1.log"))
        c1b, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_g1b"), "/faf=" + faf, "/list=" + srv.list, "/log=" + os.path.join(dl_logs, "g1b.log"))
        srv.stop()
        srv = PackServer(pub, os.path.join(D, "srv_g2.log"), "--status", "packs.json=503:2")
        c2, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_g2"), "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "g2.log"))
        srv.stop()
        up = by["units-test"]["parts"][0]["name"]
        srv = PackServer(pub, os.path.join(D, "srv_g3.log"), "--status", up + "=404")
        tg3 = os.path.join(inst, "dl_g3")
        c3, _ = run(sx, *std, "/dir=" + tg3, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "g3.log"))
        srv.stop()
        srv = PackServer(pub, os.path.join(D, "srv_g4.log"), "--status", up + "=503:2")
        c4, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_g4"), "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "g4.log"))
        srv.stop()
        check("dl G: the list 404 with a named pack not beside the setup: exit 11; the list 404 with /packs=all: exit 0, nothing chosen",
              c1 == 11 and c1b == 0, f"exits {c1} {c1b}")
        check("dl G: the list answered 503 twice: tried again, installed (exit 0)", c2 == 0, f"exit {c2}")
        check("dl G: a part 404: exit 12 at once, nothing installed; a part 503 twice: tried again, installed", c3 == 12 and not os.path.isdir(os.path.join(tg3, "units"))
              and c4 == 0, f"exits {c3} {c4}")

        # H. requires: a pack's requires installed with it, first.
        pubr = os.path.join(D, "pub_requires")
        c, out = publish("--packs", os.path.join(dist, "maps-test.fapack"), os.path.join(dist, "units-test.fapack"), "--out", pubr, "--part-bytes", "1048576",
                         "--requires", "units-test=Maps TESTMAP")
        srv = PackServer(pubr, os.path.join(D, "srv_h.log"))
        th = os.path.join(inst, "dl_h")
        c, _ = run(sx, *std, "/dir=" + th, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "h.log"))
        lt = log_text(os.path.join(dl_logs, "h.log"))
        first_maps = lt.find("pack Maps TESTMAP: ") < lt.find("pack units-test: ") if "pack Maps TESTMAP: " in lt else False
        check("dl H: requires: units-test needs Maps TESTMAP: both installed, Maps TESTMAP first", c == 0 and os.path.isfile(os.path.join(th, "packs", "Maps TESTMAP.json"))
              and os.path.isfile(os.path.join(th, "packs", "units-test.json")) and "chosen, as units-test needs it" in lt and first_maps, f"exit {c}")
        srv.stop()

        # I (changed): a new version of a pack in the release: fetched and installed again, the others up to date.
        changed_src = os.path.join(D, "units_changed")
        write(os.path.join(changed_src, "UEL0101", "export", "moho64", "UEL0101_lod0.scm"), rb(130000))
        write(os.path.join(changed_src, "UEL0101", "export", "moho64", "UEL0101_albedo.dds"), rb(90000))
        empty = os.path.join(D, "MODS_empty.json")
        write(empty, json.dumps({"mods": {}}).encode())
        changed = os.path.join(D, "changed", "units-test.fapack")
        os.makedirs(os.path.dirname(changed))
        package("pack", "--kind", "units", "--from", changed_src, "--out", changed, "--mods-json", empty, "--name", "units-test")
        pubc = os.path.join(D, "pub_changed")
        publish("--packs", os.path.join(dist, "maps-test.fapack"), changed, os.path.join(dist, "mods-a.fapack"), os.path.join(dist, "mods-b.fapack"),
                "--out", pubc, "--part-bytes", "1048576")
        new_sha = {p["name"]: p["sha256"] for p in json.load(open(os.path.join(pubc, "packs.json"), encoding="utf-8"))["packs"]}["units-test"]
        srv = PackServer(pubc, os.path.join(D, "srv_i.log"))
        c, _ = run(sx, *std, "/dir=" + ta, "/faf=" + faf, "/list=" + srv.list, "/log=" + os.path.join(dl_logs, "i2.log"))
        lt = log_text(os.path.join(dl_logs, "i2.log"))
        rec = json.load(open(os.path.join(ta, "packs", "units-test.json"), encoding="utf-8"))
        asked = srv.lines()
        check("dl I: a changed pack ('update') is fetched and installed again, the other three are up to date (not asked for)",
              c == 0 and rec.get("pack_sha256") == new_sha and lt.count("up to date") == 3 and not part_requests(asked, "maps-test") and part_requests(asked, "units-test")
              and verify(ta), f"exit {c}")
        srv.stop()

        # J. A pack beside the setup that is the listed one: used from disk; the server is never asked for its parts.
        sj = os.path.join(D, "setup_beside")
        os.makedirs(sj)
        shutil.copy(setup, sj)
        shutil.copy(os.path.join(dist, "maps-test.fapack"), sj)
        srv = PackServer(pub, os.path.join(D, "srv_j.log"))
        tj = os.path.join(inst, "dl_j")
        c, _ = run(os.path.join(sj, "FARemasteredSetup.exe"), *std, "/dir=" + tj, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP,units-test",
                   "/log=" + os.path.join(dl_logs, "j.log"))
        asked = srv.lines()
        check("dl J: the pack beside the setup with the list's sha256 is used from disk (no request for its parts); the other is downloaded",
              c == 0 and not part_requests(asked, "maps-test") and part_requests(asked, "units-test") and records_equal_unpack(tj, ["Maps TESTMAP", "units-test"]),
              f"exit {c}; {len(asked)} requests")
        srv.stop()

        # K. /offline: nothing is asked of any server.
        srv = PackServer(pub, os.path.join(D, "srv_k2.log"))
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_k"), "/faf=" + faf, "/offline", "/log=" + os.path.join(dl_logs, "k.log"))
        check("dl K: /offline asks nothing of the net (the server's log stays empty), installs no pack (exit 0)", c == 0 and not srv.lines()
              and "/offline: no list" in log_text(os.path.join(dl_logs, "k.log")), f"exit {c}")
        srv.stop()

        # K2. Without a connection (GitHub issue 38): the packs.json and its parts beside the setup. The release's own address is
        # refused here (the no-net switch), or not asked for (/offline); the addresses in the list are never asked.
        srv = PackServer(pub, os.path.join(D, "srv_k3.log"))
        sk = os.path.join(D, "setup_alone")
        os.makedirs(sk)
        shutil.copy(setup, sk)
        doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
        names = [q["name"] for p in doc["packs"] for q in p["parts"]]
        for q in [q for p in doc["packs"] for q in p["parts"]]:
            q["url"] = srv.list.rsplit("/", 1)[0] + "/" + q["name"]
        json.dump(doc, open(os.path.join(sk, "packs.json"), "w", encoding="utf-8"))
        for n in names:
            shutil.copy(os.path.join(pub, n), sk)
        every = [p["name"] for p in doc["packs"]]
        def alone(tag, *more):
            t, lg = os.path.join(inst, "dl_k_" + tag), os.path.join(dl_logs, f"k_{tag}.log")
            c = subprocess.run([os.path.join(sk, "FARemasteredSetup.exe"), *std, "/dir=" + t, "/faf=" + faf, "/log=" + lg, *more]).returncode
            return c, t, log_text(lg)
        for tag, more in (("refused", ()), ("offline", ("/offline",))):
            c, t, lt = alone(tag, *more)
            check(f"dl K2: no connection ({tag}): all files beside the setup are installed, nothing asked of the net", c == 0 and not srv.lines()
                  and records_equal_unpack(t, every) and verify(t) and ("REFUSED https://github.com/" in lt) == (tag == "refused"), f"exit {c}")
        away, last = os.path.join(sk, names[-1]), doc["packs"][-1]["name"]
        os.rename(away, away + ".away")
        c, t, lt = alone("missing")
        check("dl K2: one file missing: it is named, nothing is installed (exit 11), nothing asked of the net",
              c == 11 and not srv.lines() and "not beside the setup: " + names[-1] in lt and not os.path.exists(os.path.join(t, "FA Remastered.exe")), f"exit {c}")
        c, t, lt = alone("named", "/packs=" + doc["packs"][0]["name"])
        check("dl K2: a pack that lies there whole installs when it is named", c == 0 and not srv.lines() and records_equal_unpack(t, [doc["packs"][0]["name"]]), f"exit {c}")
        c, t, lt = alone("named_gone", "/packs=" + last)
        check("dl K2: the one that does not is refused (exit 11)", c == 11 and not srv.lines() and "does not lie whole beside the setup" in lt, f"exit {c}")
        c, t, lt = alone("capitals", "/packs=ALL")
        check("dl K2: /packs=ALL is the same as all (exit 11)", c == 11 and not srv.lines(), f"exit {c}")
        b = bytearray(open(away + ".away", "rb").read())
        b[len(b) // 2] ^= 1
        open(away, "wb").write(b)
        c, t, lt = alone("damaged")
        check("dl K2: one file damaged: it is named, nothing is installed (exit 12), nothing asked of the net",
              c == 12 and not srv.lines() and f"the file {names[-1]} beside the setup is damaged" in lt and not os.path.exists(os.path.join(t, "FA Remastered.exe")), f"exit {c}")
        srv.stop()

        # L. The no-net switch: a made-up outside host is refused before any name lookup or connection.
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_l"), "/faf=" + faf, "/list=https://made-up-host.invalid/packs.json", "/packs=units-test",
                   "/log=" + os.path.join(dl_logs, "l.log"))
        lt = log_text(os.path.join(dl_logs, "l.log"))
        check("dl L: FAR_SETUP_NO_NET=1: https://made-up-host.invalid refused before any lookup (log), no request line for it, exit 11",
              c == 11 and "REFUSED https://made-up-host.invalid/packs.json" in lt and "before any name lookup or connection" in lt and "net: GET https://made-up-host" not in lt,
              f"exit {c}")
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_l2"), "/faf=" + faf, "/list=http://example.com/packs.json", "/packs=units-test",
                   "/log=" + os.path.join(dl_logs, "l2.log"))
        check("dl L: plain http to an outside host is refused too (exit 11)", c == 11 and "REFUSED http://example.com/packs.json" in log_text(os.path.join(dl_logs, "l2.log")),
              f"exit {c}")

        # M. Too little space: exit 4 before anything is downloaded.
        srv = PackServer(pub, os.path.join(D, "srv_m.log"))
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "dl_m"), "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/testfree=1000",
                   "/log=" + os.path.join(dl_logs, "m.log"))
        check("dl M: too little space: exit 4, only the list asked for, no part", c == 4 and not part_requests(srv.lines(), "maps-test"), f"exit {c}")
        srv.stop()

        # O. A crawling line (bytes keep coming, so the receive timeout never fires): the stall rule (under 64 KB in 30 s;
        # here, for the server's 64 KB blocks, under 256 KB in 2 s against 20 KB a second) breaks it, resumes with a
        # Range, gives up after 6 attempts with exit 12, the .partial kept.
        srv = PackServer(pub, os.path.join(D, "srv_o.log"), "--slow", "20")
        to = os.path.join(inst, "dl_o")
        os.environ["FAR_SETUP_STALL"] = "2000:262144"
        try:
            t0 = time.time()
            c, _ = run(sx, *std, "/dir=" + to, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "o.log"))
            secs = time.time() - t0
        finally:
            del os.environ["FAR_SETUP_STALL"]
        lt = log_text(os.path.join(dl_logs, "o.log"))
        stalls = len(re.findall(r"net: GET \S+: a stalled line: under 256 KB in 2 s", lt))
        dd = os.path.join(to, "packs", "download")
        partials = [n for n in (os.listdir(dd) if os.path.isdir(dd) else []) if n.endswith(".partial")]
        check("dl O: a crawling line is broken by the stall rule (not the 60 s timeout, which would take six minutes), resumed with a Range, given up after 6 attempts (exit 12), the .partial kept",
              c == 12 and stalls == 6 and "gave up after 6 attempts" in lt and bool(re.search(r"range=\d+ -> 206", lt)) and bool(partials) and secs < 200,
              f"exit {c}; {stalls} stalls; {secs:.0f} s; partials {len(partials)}")
        srv.stop()

        # O2. A line that was quick and falls to a trickle above that rule (40 KB a second after the first 12 MB; the rule's
        # 16 KB in 2 s never fires): broken off once, the rest over a new connection, which is quick again. Left alone,
        # with one request a part: a line that is slow from its start (O3), one from a server without Range, where the file
        # would begin anew (O4), and one with a single dip (O5: 5 s, so one whole window of 2 s is under the rule).
        for name, flags, want, what in (("o2", ("--crawl", "12582912:40"), 1, "a quick line that falls to a trickle is broken off and the rest comes over a new one"),
                                        ("o3", ("--slow", "1500"), 0, "a line that is slow all the time is left alone"),
                                        ("o4", ("--crawl", "17825792:80", "--no-range"), 0, "a fallen line is left alone when the server cannot go on in the middle"),
                                        ("o5", ("--crawl", "12582912:40:5"), 0, "a quick line with one short dip is left alone")):
            srv = PackServer(one, os.path.join(D, f"srv_{name}.log"), *flags)
            to = os.path.join(inst, "dl_" + name)
            os.environ["FAR_SETUP_STALL"] = "1000:262144" if name == "o3" else "2000:16384"
            try:
                t0 = time.time()
                c, _ = run(sx, *std, "/dir=" + to, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, name + ".log"))
                secs = time.time() - t0
            finally:
                del os.environ["FAR_SETUP_STALL"]
            lt = log_text(os.path.join(dl_logs, name + ".log"))
            fell, stalled = len(re.findall(r"net: GET \S+: a line fallen to a trickle: \d+ KB in", lt)), lt.count("a stalled line")
            asked = len(re.findall(r"net: GET \S*maps-test\.fapack\.\S* range=\S+ -> 20\d", lt))  # (the server writes its own line only after its last pause)
            check(f"dl {name.upper()}: {what}", c == 0 and fell == want and asked == 1 + want and not stalled and records_equal_unpack(to, ["Maps TESTMAP"]),
                  f"exit {c}; fell {fell}, stalled {stalled}, requests {asked}; {secs:.0f} s")
            srv.stop()

        # Journal across a download run: a hard end in the middle of the commit of downloaded packs; the next run rolls back.
        srv = PackServer(pub, os.path.join(D, "srv_j2.log"))
        tjr = os.path.join(inst, "dl_journal")
        c0, _ = run(sx, *std, "/dir=" + tjr, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "jr0.log"))
        snap = snapshot(tjr)
        c1, _ = run(sx, *std, "/dir=" + tjr, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/crashat=3", "/log=" + os.path.join(dl_logs, "jr1.log"))
        c2, _ = run(sx, *std, "/dir=" + tjr, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/testfree=1000", "/log=" + os.path.join(dl_logs, "jr2.log"))
        rolled = "rolled back" in log_text(os.path.join(dl_logs, "jr2.log"))
        whole = snapshot(tjr, skip=(os.path.join("packs", "download"),)) == snap and verify(tjr)
        n0 = len(srv.lines())
        c3, _ = run(sx, *std, "/dir=" + tjr, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "jr3.log"))
        again = part_requests(srv.lines()[n0:], "maps-test")
        check("dl journal: a hard end mid-commit of a downloaded pack (99); the next run rolls back first (the install whole, verifying); then installs with the kept parts (no part asked again)",
              c0 == 0 and c1 == 99 and c2 == 4 and rolled and whole and c3 == 0 and not again and verify(tjr), f"exits {c0} {c1} {c2} {c3}; rolled back {rolled}; parts asked again {len(again)}")
        # The lock during a download: a second run while the first one downloads stops at once.
        srv.stop()
        srv = PackServer(pub, os.path.join(D, "srv_lock.log"), "--slow", "2000")
        tl = os.path.join(inst, "dl_lock")
        p = subprocess.Popen([sx, *std, "/dir=" + tl, "/faf=" + faf, "/list=" + srv.list, "/packs=Maps TESTMAP", "/log=" + os.path.join(dl_logs, "lock1.log")])
        for _ in range(200):
            if os.path.isdir(os.path.join(tl, "packs", "download")):
                break
            time.sleep(0.05)
        c, _ = run(sx, *std, "/dir=" + tl, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(dl_logs, "lock2.log"))
        p.wait(300)
        check("dl lock: a second run while the first downloads into the same folder stops at once (exit 13); the first finishes (exit 0)",
              c == 13 and p.returncode == 0, f"exits {c} {p.returncode}")
        srv.stop()

        # N. ZIP64 across parts past 4 GB: a sparse 4.3 GB pack cut by hand into sparse parts of 1 GiB lying beside the setup
        # (read across them, checked part by part, installed): the parts' path without the server.
        if os.environ.get("TEST_SETUP_NO_BIG") != "1":
            sn = os.path.join(D, "setup_big")
            os.makedirs(sn)
            shutil.copy(setup, sn)
            big = os.path.join(D, "big-test.fapack")
            big_size = (4 << 30) + (300 << 20)
            small, after = make_big_sparse_pack(big, big_size)
            total = os.path.getsize(big)
            part = 1 << 30
            parts, whole_h = [], hashlib.sha256()
            zero = bytes(16 << 20)
            with open(big, "rb") as f:
                i = 0
                while f.tell() < total:
                    i += 1
                    name = "big-test.fapack.%03d" % i
                    n = min(part, total - f.tell())
                    h = hashlib.sha256()
                    with open(os.path.join(sn, name), "wb") as w:
                        hnd = msvcrt.get_osfhandle(w.fileno())
                        ctypes.windll.kernel32.DeviceIoControl(ctypes.c_void_p(hnd), 0x900C4, None, 0, None, 0, ctypes.byref(ctypes.c_ulong(0)), None)
                        left = n
                        while left:
                            b = f.read(min(left, len(zero)))
                            h.update(b)
                            whole_h.update(b)
                            if b == zero[:len(b)]:
                                w.seek(len(b), 1)
                            else:
                                w.write(b)
                            left -= len(b)
                        w.truncate()
                    parts.append({"name": name, "bytes": n, "sha256": h.hexdigest(), "url": name})
            os.remove(big)
            listing = {"format": "fapack-list 1", "product": "FA Remastered", "made": "2026-11-28T23:00:00Z", "commit": "test",
                       "packs": [{"name": "Maps BIG", "kind": "maps", "title": "Maps BIG", "bytes": total, "sha256": whole_h.hexdigest(),
                                  "installed_bytes": len(small) + big_size + len(after), "file_count": 3, "pack_made": "", "pack_commit": "",
                                  "requires": [], "optional": False, "parts": parts}]}
            open(os.path.join(sn, "packs.json"), "w", encoding="utf-8").write(json.dumps(listing, indent=1))
            tn = os.path.join(inst, "dl_big")
            c, secs = run(os.path.join(sn, "FARemasteredSetup.exe"), *std, "/dir=" + tn, "/faf=" + faf, "/packs=Maps BIG", "/log=" + os.path.join(dl_logs, "n.log"))
            ok = c == 0 and os.path.getsize(os.path.join(tn, "maps", "BIG", "huge.bin")) == big_size and \
                open(os.path.join(tn, "maps", "BIG", "after", "b.txt"), "rb").read() == after
            check(f"dl N: a 4.3 GB ZIP64 pack in {len(parts)} parts of 1 GiB (the central directory in the last, an entry across the 4 GiB boundary) read across its parts and installed",
                  ok, f"exit {c}, {secs:.1f} s")
            run(setup, "/uninstall", *std, "/dir=" + tn, "/log=" + os.path.join(dl_logs, "n_uninstall.log"))
            for q in parts:
                os.remove(os.path.join(sn, q["name"]))
    finally:
        stop_servers()


class TinyServer:
    """A small http server on 127.0.0.1 inside this test's own process (a thread), for what pack_server.py does not do
    (a body that never ends, a request never answered, a long Location, a redirect to another scheme, a Content-Range
    of odd bytes). `routes` maps a path to a function (handler, server)."""

    def __init__(self, routes):
        import http.server
        self.routes = routes
        self.stop_ev = threading.Event()
        self.seen = []
        outer = self

        class H(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.0"

            def log_message(self, *args):
                pass

            def do_GET(self):
                outer.seen.append((self.path, self.headers.get("Range")))
                fn = outer.routes.get(self.path.split("?")[0])
                try:
                    if not fn:
                        self.send_response(404)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    fn(self, outer)
                except OSError:
                    pass

        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        self.srv.daemon_threads = True
        self.port = self.srv.server_address[1]
        self.base = f"http://127.0.0.1:{self.port}"
        self.t = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.t.start()

    def stop(self):
        self.stop_ev.set()
        self.srv.shutdown()
        self.srv.server_close()


def r_bytes(data, status=200, headers=()):
    def f(h, s):
        h.send_response(status)
        h.send_header("Content-Length", str(len(data)))
        for k, v in headers:
            h.send_header(k, v)
        h.end_headers()
        h.wfile.write(data)
    return f


def r_endless(data):
    # (the part's bytes, then zeros for ever: no Content-Length, the body ends only when the client goes)
    def f(h, s):
        h.send_response(200)
        h.end_headers()
        h.wfile.write(data)
        z = bytes(65536)
        while not s.stop_ev.is_set():
            h.wfile.write(z)
    return f


def r_redirect(location, status=302):
    def f(h, s):
        h.send_response(status)
        h.send_header("Location", location)
        h.send_header("Content-Length", "0")
        h.end_headers()
    return f


def r_hang():
    # (the connection is taken and never answered)
    def f(h, s):
        s.stop_ev.wait(180)
    return f


def wait_file(p, secs=120):
    for _ in range(int(secs * 20)):
        if os.path.exists(p):
            return True
        time.sleep(0.05)
    return False


def review2_tests(W, setup, setup3, dist, faf, logs, inst, rb, files):
    """The second independent review (REVIEW2.md, 2026-11-28 18:00), by its numbers. Every run is the test build's
    (setup, setup3: the test build with build one's and build two's payload)."""
    import _winapi
    std = ["/silent", "/noregistry", "/noshortcuts"]
    R = os.path.join(W, "r2")
    os.makedirs(R, exist_ok=True)
    rl = os.path.join(R, "logs")
    os.makedirs(rl, exist_ok=True)
    servers = []

    def verify(t):
        c, out = package("verify", "--folder", t)
        m = re.search(r"missing (\d+), changed (\d+)", out)
        return bool(m) and m.groups() == ("0", "0")

    def outside_files(d, n=3):
        os.makedirs(d, exist_ok=True)
        for k in range(n):
            write(os.path.join(d, f"victim{k}.txt"), (f"outside {k}\n" * 500).encode())
        return snapshot(d)

    def fresh_install(name, exe=setup, packs="none"):
        t = os.path.join(inst, name)
        c, _ = run(exe, *std, "/dir=" + t, "/faf=" + faf, "/packs=" + packs, "/log=" + os.path.join(rl, name.replace(os.sep, "_") + "_first.log"))
        return t, c

    try:
        # ---- 1. A planted work folder: a crafted journal naming outside paths (absolute, "..", through a junction inside the
        # install folder, a UNC path) and a non-n/o source in the work folder. Nothing outside is touched, nothing is made
        # from the work folder's foreign file.
        t, c0 = fresh_install("r2_plant")
        O = os.path.join(R, "outside_plant")
        before_o = outside_files(O)
        _winapi.CreateJunction(O, os.path.join(t, "J"))
        work = os.path.join(t, ".fa-setup-work")
        os.makedirs(work)
        write(os.path.join(work, "FA Remastered setup work folder.marker"), b"planted\n")
        write(os.path.join(work, "evil.txt"), b"evil\n")
        write(os.path.join(work, "o1"), b"a copy\n")
        J = "\n".join(["FA Remastered setup journal 2",
                       f"place\t1\t{work}\\n1\t{O}\\victim0.txt", "done\t1",
                       f"place\t2\t{work}\\n2\t{t}\\J\\victim1.txt", "done\t2",
                       f"backup\t3\t{t}\\..\\{os.path.basename(R)}\\outside_plant\\victim2.txt\t{work}\\o1", "done\t3",
                       f"backup\t4\t{t}\\x.txt\t{work}\\evil.txt", "done\t4",
                       f"place\t5\t{work}\\evil.txt\t{t}\\y.txt", "done\t5",
                       f"mkdir\t{t}\\J\\sub",
                       f"backup\t6\t\\\\made-up-host.invalid\\share\\z.txt\t{work}\\o1", "done\t6",
                       f"place\t7\t{work}\\..\\..\\n3\t{t}\\README.txt", "done\t7",
                       # (the form of the journal before this round, which the code of 18:00 followed by letters only:
                       # through the junction it deleted the outside file)
                       f"place\t{work}\\n9\t{t}\\J\\victim1.txt", ""])
        write(os.path.join(work, "journal"), J.encode())
        c, _ = run(setup, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "plant.log"))
        lt = log_text(os.path.join(rl, "plant.log"))
        ignored = lt.count("journal line ignored")
        check("r2 1: a planted work folder with a crafted journal (outside paths: absolute, '..', a junction inside the folder, UNC; "
              "a source in the work folder not named n<digits>/o<digits>): nothing outside touched, x.txt / y.txt not made, every bad line ignored and logged",
              c0 == 0 and snapshot(O) == before_o and os.path.isdir(os.path.join(t, "J")) and not os.path.exists(os.path.join(t, "x.txt"))
              and not os.path.exists(os.path.join(t, "y.txt")) and not os.path.isdir(os.path.join(O, "sub")) and ignored >= 16
              and os.path.isfile(os.path.join(t, "README.txt")),
              f"exits {c0} {c}; {ignored} lines ignored; outside {'same' if snapshot(O) == before_o else 'CHANGED'}")
        # The work folder itself a junction to elsewhere: refused, nothing there followed.
        t2, c0 = fresh_install("r2_workjunction")
        O2 = os.path.join(R, "outside_work")
        before_o2 = outside_files(O2, 2)
        write(os.path.join(O2, "FA Remastered setup work folder.marker"), b"planted\n")
        write(os.path.join(O2, "journal"), ("FA Remastered setup journal 2\n" + f"place\t1\t{O2}\\n1\t{t2}\\README.txt\ndone\t1\n").encode())
        before_o2 = snapshot(O2)
        before_t2 = snapshot(t2)
        _winapi.CreateJunction(O2, os.path.join(t2, ".fa-setup-work"))
        c, _ = run(setup, *std, "/dir=" + t2, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "workjunction.log"))
        os.rmdir(os.path.join(t2, ".fa-setup-work"))  # (the junction itself)
        check("r2 1: a work folder that is a junction to elsewhere is refused (exit 6); what it leads to and the install are untouched",
              c == 6 and snapshot(O2) == before_o2 and snapshot(t2) == before_t2 and "link or junction" in log_text(os.path.join(rl, "workjunction.log")),
              f"exit {c}")
        # A garbage journal: not followed at all, the folder left as it is (exit 6).
        t3, c0 = fresh_install("r2_garbage")
        w3 = os.path.join(t3, ".fa-setup-work")
        os.makedirs(w3)
        write(os.path.join(w3, "FA Remastered setup work folder.marker"), b"x\n")
        write(os.path.join(w3, "o0"), b"old\n")
        write(os.path.join(w3, "journal"), rb(5000))
        before = snapshot(t3)
        c, _ = run(setup, *std, "/dir=" + t3, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "garbage.log"))
        check("r2 1: a garbage journal is not followed: exit 6 'not one this setup writes', the folder exactly as it was",
              c == 6 and snapshot(t3) == before and "not one this setup writes" in log_text(os.path.join(rl, "garbage.log")), f"exit {c}")
        # A journal cut in the middle of its last line (a real crash of an update, its last line half written): the whole
        # lines are followed, the install of build one comes back whole.
        t4, c0 = fresh_install("r2_cut")
        snap4 = snapshot(t4)
        c1, _ = run(setup3, *std, "/dir=" + t4, "/faf=" + faf, "/packs=none", "/crashat=5", "/log=" + os.path.join(rl, "cut1.log"))
        jp = os.path.join(t4, ".fa-setup-work", "journal")
        jt = open(jp, "rb").read()
        cut = jt.rstrip(b"\n")
        cut = cut[:len(cut) - max(1, len(cut.split(b"\n")[-1]) // 2)]
        open(jp, "wb").write(cut)
        c2, _ = run(setup3, *std, "/dir=" + t4, "/faf=" + faf, "/packs=none", "/testfree=1000", "/log=" + os.path.join(rl, "cut2.log"))
        check("r2 1: a journal cut mid-line after a crash (99): the next run rolls back by the whole lines; build one whole again (same files, verifies)",
              c0 == 0 and c1 == 99 and c2 == 4 and snapshot(t4) == snap4 and verify(t4), f"exits {c0} {c1} {c2}")

        # ---- 2. A rollback whose undo fails for one file (held open), then the next run: every old file back, verifying.
        t6, c0 = fresh_install("r2_undo")
        snap6 = snapshot(t6)
        flag = os.path.join(R, "flags_undo")
        os.makedirs(flag)
        env = dict(os.environ, FAR_SETUP_TEST_PAUSE="commit-4|" + flag)
        p = subprocess.Popen([setup3, *std, "/dir=" + t6, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "undo1.log")], env=env)
        paused = wait_file(os.path.join(flag, "paused-commit-4"))
        held, chosen = [], []
        if paused:
            jtext = open(os.path.join(t6, ".fa-setup-work", "journal"), encoding="utf-8").read()
            done = set(re.findall(r"^done\t(\d+)$", jtext, re.M))
            placed = [m.group(2) for m in re.finditer(r"^place\t(\d+)\t[^\t]+\t(.+)$", jtext, re.M) if m.group(1) in done]
            named = set(re.findall(r"^(?:place|backup)\t\d+\t([^\t]+)\t(.+)$", jtext, re.M))
            named = {x for pair in named for x in pair}
            later = [os.path.join(t6, *r.split("/")) for r in sorted(files) if os.path.join(t6, *r.split("/")) not in named]
            later = [x for x in later if os.path.isfile(x)]
            if placed and later:
                chosen = [placed[-1], later[-1]]
                held = [open(x, "rb") for x in chosen]  # (Python's open shares read and write, not delete: no rename, no delete)
        write(os.path.join(flag, "go-commit-4"), b"go\n")
        c1 = p.wait(300)
        lt1 = log_text(os.path.join(rl, "undo1.log"))
        kept_work = os.path.isdir(os.path.join(t6, ".fa-setup-work"))
        for h in held:
            h.close()
        c2, _ = run(setup3, *std, "/dir=" + t6, "/faf=" + faf, "/packs=none", "/testfree=1000", "/log=" + os.path.join(rl, "undo2.log"))
        lt2 = log_text(os.path.join(rl, "undo2.log"))
        check("r2 2: an update fails while putting files in place and one undo fails (its new file held open): exit 6, 'rollback INCOMPLETE', the record kept; "
              "the next run (after the file is let go) puts every old file back: build one exactly as before, verifying",
              paused and len(chosen) == 2 and c1 == 6 and "rollback INCOMPLETE" in lt1 and kept_work and c2 == 4 and "rolled back" in lt2
              and snapshot(t6) == snap6 and verify(t6),
              f"paused {paused}; held {[os.path.relpath(x, t6) for x in chosen]}; exits {c1} {c2}")

        # ---- 3. A crash during a FIRST install: the next run recovers to an empty folder, then installs.
        t5 = os.path.join(inst, "r2_first")
        c1, _ = run(setup, *std, "/dir=" + t5, "/faf=" + faf, "/packs=units-test", "/crashat=3", "/log=" + os.path.join(rl, "first1.log"))
        left1 = sorted(os.listdir(t5)) if os.path.isdir(t5) else []
        c2, _ = run(setup, *std, "/dir=" + t5, "/faf=" + faf, "/packs=units-test", "/testfree=1000", "/log=" + os.path.join(rl, "first2.log"))
        left2 = [os.path.relpath(os.path.join(dp, n), t5) for dp, dn, fn in os.walk(t5) for n in fn + dn] if os.path.isdir(t5) else []
        c3, _ = run(setup, *std, "/dir=" + t5, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(rl, "first3.log"))
        check("r2 3: a crash during a FIRST install (99, placed files and no setup.json): the next run recovers it to an empty folder "
              "(no file, no folder left), then a run installs (exit 0, verifies)",
              c1 == 99 and ".fa-setup-work" in left1 and c2 == 4 and left2 == [] and "rolled back" in log_text(os.path.join(rl, "first2.log"))
              and c3 == 0 and verify(t5),
              f"exits {c1} {c2} {c3}; after the crash {left1}; after recovery {left2}")

        # ---- 4. A server that keeps sending after a part is complete (and never stops).
        pub = os.path.join(R, "pub")
        c, out = publish("--packs", os.path.join(dist, "units-test.fapack"), "--out", pub)
        doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
        part = doc["packs"][0]["parts"][0]
        pdata = open(os.path.join(pub, part["name"]), "rb").read()
        listb = open(os.path.join(pub, "packs.json"), "rb").read()
        ts = TinyServer({"/packs.json": r_bytes(listb), "/" + part["name"]: r_endless(pdata)})
        servers.append(ts)
        sd = os.path.join(R, "setup_only")
        os.makedirs(sd)
        shutil.copy(setup, sd)
        sx = os.path.join(sd, "FARemasteredSetup.exe")
        t7 = os.path.join(inst, "r2_endless")
        try:
            c, secs = run(sx, *std, "/dir=" + t7, "/faf=" + faf, "/list=" + ts.base + "/packs.json", "/packs=units-test",
                          "/log=" + os.path.join(rl, "endless.log"), timeout=120)
        except subprocess.TimeoutExpired:
            c, secs = "timeout (killed after 120 s)", 120
        check("r2 4: a server that never stops sending after the part is complete: the part's bytes are taken, the rest is not read, the pack installs (exit 0) at once",
              c == 0 and secs < 60 and verify(t7), f"exit {c}, {secs if isinstance(secs, int) else round(secs, 1)} s; "
              + ("the log names the extra bytes" if "sent more than the part" in log_text(os.path.join(rl, "endless.log")) else "the last read ended on the part's end"))
        ts.stop()

        # ---- 5. A part and a pack beside the setup swapped between their check and the install.
        lf = os.path.join(R, "listfile")
        shutil.copytree(pub, lf)
        flag5 = os.path.join(R, "flags_swap")
        os.makedirs(flag5)
        t8 = os.path.join(inst, "r2_swap_part")
        env = dict(os.environ, FAR_SETUP_TEST_PAUSE="checked|" + flag5)
        p = subprocess.Popen([sx, *std, "/dir=" + t8, "/faf=" + faf, "/list=" + os.path.join(lf, "packs.json"), "/packs=units-test",
                              "/keepparts", "/log=" + os.path.join(rl, "swap1.log")], env=env)
        paused = wait_file(os.path.join(flag5, "paused-checked"))
        dpart = os.path.join(t8, "packs", "download", part["name"])
        swapped = False
        if paused and os.path.isfile(dpart):
            write(dpart + ".new", rb(os.path.getsize(dpart)))
            os.replace(dpart + ".new", dpart)
            swapped = True
        write(os.path.join(flag5, "go-checked"), b"go\n")
        c = p.wait(300)
        check("r2 5: a downloaded part swapped after its check (same size, other bytes): caught when it is held for the install (exit 12), nothing installed, the bad part removed",
              paused and swapped and c == 12 and not os.path.exists(os.path.join(t8, "units")) and not os.path.exists(os.path.join(t8, "packs", "units-test.json"))
              and not os.path.exists(dpart) and "sha256 changed after it was checked" in log_text(os.path.join(rl, "swap1.log")), f"exit {c}")
        # Held: once the files are held, a swap or a write is impossible, and the install reads the checked bytes.
        t9 = os.path.join(inst, "r2_swap_held")
        env = dict(os.environ, FAR_SETUP_TEST_PAUSE="locked|" + flag5)
        p = subprocess.Popen([sx, *std, "/dir=" + t9, "/faf=" + faf, "/list=" + os.path.join(lf, "packs.json"), "/packs=units-test",
                              "/keepparts", "/log=" + os.path.join(rl, "swap2.log")], env=env)
        paused = wait_file(os.path.join(flag5, "paused-locked"))
        dpart = os.path.join(t9, "packs", "download", part["name"])
        refused = []
        if paused:
            write(dpart + ".new", rb(os.path.getsize(dpart)))
            for what, fn in (("replace", lambda: os.replace(dpart + ".new", dpart)), ("write", lambda: open(dpart, "r+b").close()),
                             ("delete", lambda: os.remove(dpart))):
                try:
                    fn()
                except PermissionError:
                    refused.append(what)
        write(os.path.join(flag5, "go-locked"), b"go\n")
        c = p.wait(300)
        check("r2 5: once held for the install, the part cannot be replaced, written or deleted (all three refused by Windows); the install reads the checked bytes (exit 0, verifies)",
              paused and refused == ["replace", "write", "delete"] and c == 0 and verify(t9), f"exit {c}; refused {refused}")
        # A pack lying beside the setup (the listed one), swapped after the list's check: caught, nothing installed.
        sdb = os.path.join(R, "setup_beside")
        os.makedirs(sdb)
        shutil.copy(setup, sdb)
        shutil.copy(os.path.join(dist, "units-test.fapack"), sdb)
        shutil.copy(os.path.join(pub, "packs.json"), sdb)
        t10 = os.path.join(inst, "r2_swap_beside")
        env = dict(os.environ, FAR_SETUP_TEST_PAUSE="checked|" + flag5)
        os.remove(os.path.join(flag5, "paused-checked"))
        os.remove(os.path.join(flag5, "go-checked"))
        p = subprocess.Popen([os.path.join(sdb, "FARemasteredSetup.exe"), *std, "/dir=" + t10, "/faf=" + faf, "/packs=units-test",
                              "/list=" + os.path.join(sdb, "packs.json"), "/log=" + os.path.join(rl, "swap3.log")], env=env)
        paused = wait_file(os.path.join(flag5, "paused-checked"))
        bp = os.path.join(sdb, "units-test.fapack")
        if paused:
            write(bp + ".new", rb(os.path.getsize(bp)))
            os.replace(bp + ".new", bp)
        write(os.path.join(flag5, "go-checked"), b"go\n")
        c = p.wait(300)
        lt = log_text(os.path.join(rl, "swap3.log"))
        check("r2 5: the listed pack beside the setup swapped after its check: caught when held (exit 5), nothing installed, no request to any server",
              paused and c == 5 and not os.path.exists(os.path.join(t10, "units")) and "the file beside the setup is the listed one" in lt, f"exit {c}")

        # ---- 6. Links on the download folder's way and as its files.
        srv = PackServer(pub, os.path.join(R, "srv6.log"))
        servers.append(srv)
        # (a) packs a junction to elsewhere
        t11 = os.path.join(inst, "r2_packs_junction")
        os.makedirs(t11)
        O3 = os.path.join(R, "outside_packs")
        os.makedirs(O3)
        _winapi.CreateJunction(O3, os.path.join(t11, "packs"))
        c, _ = run(sx, *std, "/dir=" + t11, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(rl, "j_packs.log"))
        check("r2 6: 'packs' a junction to elsewhere: refused before anything is made there (exit 6), the junction's target still empty",
              c == 6 and os.listdir(O3) == [] and "leads outside" in log_text(os.path.join(rl, "j_packs.log")), f"exit {c}; {os.listdir(O3)}")
        # (b) packs\download a junction to elsewhere (with the setup's marker there, so that the folder looks like its own)
        t12 = os.path.join(inst, "r2_download_junction")
        os.makedirs(os.path.join(t12, "packs"))
        O4 = os.path.join(R, "outside_download")
        os.makedirs(O4)
        write(os.path.join(O4, "FA Remastered setup work folder.marker"), b"planted\n")
        before_o4 = snapshot(O4)
        _winapi.CreateJunction(O4, os.path.join(t12, "packs", "download"))
        c, _ = run(sx, *std, "/dir=" + t12, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(rl, "j_download.log"))
        check("r2 6: 'packs\\download' a junction to elsewhere: refused (exit 6), nothing written through it",
              c == 6 and snapshot(O4) == before_o4, f"exit {c}")
        # (c) a hard link as the .partial: the outside file it names is never written
        t13 = os.path.join(inst, "r2_hardlink")
        dd = os.path.join(t13, "packs", "download")
        os.makedirs(dd)
        write(os.path.join(dd, "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
        X = os.path.join(R, "outside_hardlink.bin")
        write(X, b"outside file, not the setup's\n" * 300)
        xs = sha(X)
        os.link(X, os.path.join(dd, part["name"] + ".partial"))
        # (and one at the name a small file is written under before it takes its own)
        X1 = os.path.join(R, "outside_small.bin")
        write(X1, b"outside too\n")
        os.link(X1, os.path.join(dd, "FA Remastered setup work folder.marker.fa-setup-new"))
        c, _ = run(sx, *std, "/dir=" + t13, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(rl, "hardlink.log"))
        check("r2 6: a hard link as the .partial (a second name of a file outside): its name is removed, the part fetched again; the outside file unchanged (exit 0, verifies)",
              c == 0 and sha(X) == xs and open(X1, "rb").read() == b"outside too\n" and os.path.getsize(X) == 30 * 300 and verify(t13) and "hard link" in log_text(os.path.join(rl, "hardlink.log")), f"exit {c}")
        # (d) a symbolic link as the .partial, if this PC lets a user make one
        t14 = os.path.join(inst, "r2_symlink")
        dd = os.path.join(t14, "packs", "download")
        os.makedirs(dd)
        write(os.path.join(dd, "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
        X2 = os.path.join(R, "outside_symlink.bin")
        write(X2, b"outside file, not the setup's\n" * 300)
        xs2 = sha(X2)
        try:
            os.symlink(X2, os.path.join(dd, part["name"] + ".partial"))
            made_link = True
        except OSError as e:
            made_link = False
            info(f"r2 6: a symbolic link could not be made here without elevation ({e.__class__.__name__}: Developer Mode off): that case is not tested")
        if made_link:
            c, _ = run(sx, *std, "/dir=" + t14, "/faf=" + faf, "/list=" + srv.list, "/packs=units-test", "/log=" + os.path.join(rl, "symlink.log"))
            check("r2 6: a symbolic link as the .partial: its name is removed, the part fetched again; what it names unchanged (exit 0)",
                  c == 0 and sha(X2) == xs2 and verify(t14), f"exit {c}")
        # (e) the uninstall with 'packs' a junction to a folder holding part files: none of them deleted
        t15, c0 = fresh_install("r2_uninstall_packs")
        O6 = os.path.join(R, "outside_parts")
        write(os.path.join(O6, "download", "FA Remastered setup work folder.marker"), b"planted\n")
        write(os.path.join(O6, "download", "someone.fapack.001"), b"not the setup's\n")
        write(os.path.join(O6, "download", "someone.fapack.002.partial"), b"not the setup's\n")
        before_o6 = snapshot(O6)
        shutil.rmtree(os.path.join(t15, "packs"), ignore_errors=True)
        _winapi.CreateJunction(O6, os.path.join(t15, "packs"))
        c, _ = run(setup, "/uninstall", *std, "/dir=" + t15, "/log=" + os.path.join(rl, "un_packs.log"))
        if os.path.isdir(os.path.join(t15, "packs")):
            os.rmdir(os.path.join(t15, "packs"))
        check("r2 6: uninstall with 'packs' a junction to a folder of part files and the setup's marker: none of them deleted",
              snapshot(O6) == before_o6, f"exit {c}")
        # (f) the lock file a second name of an outside file, or a junction: refused (exit 6), what they name untouched
        t16, c0 = fresh_install("r2_lock")
        L = os.path.join(R, "outside_lock.txt")
        write(L, b"outside\n")
        os.link(L, os.path.join(t16, ".fa-setup-work.lock"))
        c1, _ = run(setup, *std, "/dir=" + t16, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "lock_hard.log"))
        os.remove(os.path.join(t16, ".fa-setup-work.lock"))
        O7 = os.path.join(R, "outside_lockdir")
        os.makedirs(O7)
        write(os.path.join(O7, "keep.txt"), b"keep\n")
        _winapi.CreateJunction(O7, os.path.join(t16, ".fa-setup-work.lock"))
        c2, _ = run(setup, *std, "/dir=" + t16, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "lock_junction.log"))
        os.rmdir(os.path.join(t16, ".fa-setup-work.lock"))
        check("r2 9: the lock file a hard link to an outside file, or a junction: the run refuses (exit 6 both), the outside file and folder unchanged",
              c1 == 6 and c2 == 6 and open(L, "rb").read() == b"outside\n" and os.listdir(O7) == ["keep.txt"], f"exits {c1} {c2}")
        # The lock by the folder's real place: a run through a junction and a run by the folder's own name are one lock.
        t17, c0 = fresh_install("r2_lock_alias")
        alias = os.path.join(R, "alias_of_lock_alias")
        _winapi.CreateJunction(t17, alias)
        flag9 = os.path.join(R, "flags_lock")
        os.makedirs(flag9)
        env = dict(os.environ, FAR_SETUP_TEST_PAUSE="checked|" + flag9)
        p = subprocess.Popen([setup, *std, "/dir=" + alias, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "alias1.log")], env=env)
        paused = wait_file(os.path.join(flag9, "paused-checked"))
        c2, _ = run(setup, *std, "/dir=" + t17, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "alias2.log"))
        write(os.path.join(flag9, "go-checked"), b"go\n")
        c1 = p.wait(300)
        os.rmdir(alias)
        check("r2 9: the lock is the folder's real place: a run by a junction's name holds it, a run by the folder's own name stops (exit 13); the first finishes (exit 0)",
              paused and c2 == 13 and c1 == 0, f"exits {c1} {c2}")

        # ---- 7. Device names and 8.3 aliases as pack names, part names and entries.
        def list_with(change, name):
            d = json.loads(listb.decode("utf-8"))
            change(d["packs"][0])
            p = os.path.join(R, name + ".json")
            write(p, json.dumps(d).encode())
            return p
        pl1 = list_with(lambda p: p.update(name="CON"), "list_con")
        c1, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_con"), "/faf=" + faf, "/list=" + pl1, "/packs=CON", "/log=" + os.path.join(rl, "dev1.log"))

        def com1(p):
            for q in p["parts"]:
                q["name"] = q["name"].replace("units-test", "COM1")
                q["url"] = q["name"]
        pl2 = list_with(com1, "list_com1")
        c2, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_com1"), "/faf=" + faf, "/list=" + pl2, "/packs=units-test", "/log=" + os.path.join(rl, "dev2.log"))
        sdn = os.path.join(R, "setup_devname")
        os.makedirs(sdn)
        shutil.copy(setup, sdn)
        hand_pack(os.path.join(sdn, "nul-test.fapack"), "NUL", "maps", {"maps/ok.txt": b"ok"})
        hand_pack(os.path.join(sdn, "alias-test.fapack"), "alias-test", "maps", {"maps/ABCDEF~1/x.txt": b"x"})
        sdx = os.path.join(sdn, "FARemasteredSetup.exe")
        c3, _ = run(sdx, *std, "/dir=" + os.path.join(inst, "r2_nul"), "/faf=" + faf, "/offline", "/packs=nul-test", "/log=" + os.path.join(rl, "dev3.log"))
        c4, _ = run(sdx, *std, "/dir=" + os.path.join(inst, "r2_alias"), "/faf=" + faf, "/offline", "/packs=alias-test", "/log=" + os.path.join(rl, "dev4.log"))
        check("r2 7: device names refused: a listed pack named CON (exit 11, the list refused), parts named COM1.fapack.NNN (exit 11), a pack whose pack.json names it NUL (exit 5)",
              c1 == 11 and c2 == 11 and c3 == 5 and "device" in log_text(os.path.join(rl, "dev3.log")), f"exits {c1} {c2} {c3}")
        check("r1 13: an entry with an 8.3 alias (maps/ABCDEF~1/x.txt) refuses its pack (exit 5); the real packs hold no such name (1,455 entries and 56,584 lab art names read)",
              c4 == 5 and "short-name alias" in log_text(os.path.join(rl, "dev4.log")), f"exit {c4}")

        # ---- 8. Network rules: a redirect to another scheme, too many hops, a long Location, network paths under NO_NET.
        ts = TinyServer({"/packs.json": r_bytes(listb), "/" + part["name"]: r_bytes(pdata),
                         "/to-ftp.json": r_redirect("ftp://127.0.0.1/packs.json"),
                         "/loop.json": r_redirect("/loop.json"),
                         "/long.json": r_redirect("/packs.json?" + "p" * 3000)})
        servers.append(ts)
        c1, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_ftp"), "/faf=" + faf, "/list=" + ts.base + "/to-ftp.json", "/packs=units-test", "/log=" + os.path.join(rl, "ftp.log"))
        c2, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_loop"), "/faf=" + faf, "/list=" + ts.base + "/loop.json", "/packs=units-test", "/log=" + os.path.join(rl, "loop.log"))
        t18 = os.path.join(inst, "r2_long")
        c3, _ = run(sx, *std, "/dir=" + t18, "/faf=" + faf, "/list=" + ts.base + "/long.json", "/packs=units-test", "/log=" + os.path.join(rl, "long.log"))
        check("r2 8: a redirect to another scheme is refused (exit 11, 'REFUSED the redirect'); eleven hops stop at 'more than 10 redirects' (exit 11)",
              c1 == 11 and "REFUSED the redirect" in log_text(os.path.join(rl, "ftp.log")) and c2 == 11 and "more than 10 redirects" in log_text(os.path.join(rl, "loop.log")),
              f"exits {c1} {c2}")
        check("r2 8: a Location of 3,000 characters (past the old 2,047 cap) is read whole and followed: installed (exit 0)", c3 == 0 and verify(t18), f"exit {c3}")
        ts.stop()
        unc = r"\\made-up-host.invalid\share"
        res = []
        for what, args in (("/list=", ["/dir=" + os.path.join(inst, "r2_unc1"), "/list=" + unc + r"\packs.json", "/packs=units-test", "/log=" + os.path.join(rl, "unc1.log")]),
                           ("/dir=", ["/dir=" + unc + r"\FA Remastered", "/packs=none", "/log=" + os.path.join(rl, "unc2.log")]),
                           ("/faf=", ["/dir=" + os.path.join(inst, "r2_unc3"), "/packs=none", "/log=" + os.path.join(rl, "unc3.log")])):
            a = list(args)
            a.append("/faf=" + (unc + r"\FAForever" if what == "/faf=" else faf))
            c, secs = run(sx, *std, *a)
            lt = log_text(os.path.join(rl, "unc%d.log" % (len(res) + 1)))
            res.append((what, c, round(secs, 1), "REFUSED " + what in lt and "allows no network path" in lt))
        c4, secs4 = run(sx, *std, "/dir=" + os.path.join(inst, "r2_unc4"), "/faf=" + faf, "/packs=none", "/log=" + unc + r"\setup.log")
        check("r2 8: FAR_SETUP_NO_NET=1 refuses network paths too (\\\\made-up-host.invalid\\share for /list=, /dir=, /faf=): exit 1 with a REFUSED line, "
              "at once (no name lookup: under 3 s each); a /log= there: exit 1 and no log written anywhere",
              all(r[1] == 1 and r[2] < 3 and r[3] for r in res) and c4 == 1 and secs4 < 3 and not os.path.exists(os.path.join(inst, "r2_unc4")),
              f"{res}; /log=: exit {c4}, {secs4:.1f} s")

        # ---- 10. The list's text: a title with control and bidirectional characters, 200 characters long.
        pl3 = list_with(lambda p: p.update(title="Evil\u202etxt.exe\u0007\u200b" + "x" * 200), "list_title")
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_title"), "/faf=" + faf, "/list=" + pl3, "/packs=none", "/log=" + os.path.join(rl, "title.log"))
        m = re.search(r'listed pack units-test, "(.*?)" \(units\)', log_text(os.path.join(rl, "title.log")))
        tt = m.group(1) if m else ""
        check("r2 10: a list title with control and bidirectional characters, 200 long: drawn and logged without them, at most 80 characters",
              c == 0 and m is not None and len(tt) <= 80 and not any(ord(ch) < 32 or 0x200b <= ord(ch) <= 0x202e for ch in tt) and tt.startswith("Evil"),
              f"exit {c}; title {tt[:30]!r}... ({len(tt)} characters)")
        ts = TinyServer({"/packs.json": r_bytes(listb), "/" + part["name"]: r_bytes(pdata[:1000], status=206, headers=(("Content-Range", "bytes \xe9\xe9\xe9/1000"),))})
        servers.append(ts)
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_range"), "/faf=" + faf, "/list=" + ts.base + "/packs.json", "/packs=units-test", "/log=" + os.path.join(rl, "range.log"))
        m = re.search(r'the server sent the range "(.*?)"', log_text(os.path.join(rl, "range.log")))
        check("r2 10: a server's Content-Range of odd bytes goes into the error only as printable ASCII (exit 12)",
              c == 12 and m is not None and all(32 <= ord(ch) < 127 for ch in m.group(1)), f"exit {c}; {m.group(1) if m else '?'}")
        ts.stop()

        # The review's other paths without a test: a 206 for another range, a 416 to a resume, a .partial larger than the
        # part, the whole pack's sha256 wrong while every part is right.
        def r_416_then_whole(h, s):
            if h.headers.get("Range"):
                h.send_response(416)
                h.send_header("Content-Range", "bytes */999999")
                h.send_header("Content-Length", "0")
                h.end_headers()
            else:
                r_bytes(pdata)(h, s)
        ts = TinyServer({"/packs.json": r_bytes(listb),
                         "/" + part["name"]: r_bytes(pdata[100:], status=206, headers=(("Content-Range", f"bytes 100-{len(pdata) - 1}/{len(pdata)}"),))})
        servers.append(ts)
        c1, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_otherrange"), "/faf=" + faf, "/list=" + ts.base + "/packs.json", "/packs=units-test",
                    "/log=" + os.path.join(rl, "otherrange.log"))
        ts.stop()
        ts = TinyServer({"/packs.json": r_bytes(listb), "/" + part["name"]: r_416_then_whole})
        servers.append(ts)
        t24 = os.path.join(inst, "r2_416")
        write(os.path.join(t24, "packs", "download", "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
        write(os.path.join(t24, "packs", "download", part["name"] + ".partial"), pdata[:1000])
        c2, _ = run(sx, *std, "/dir=" + t24, "/faf=" + faf, "/list=" + ts.base + "/packs.json", "/packs=units-test", "/log=" + os.path.join(rl, "r416.log"))
        ts.stop()
        t25 = os.path.join(inst, "r2_bigpartial")
        write(os.path.join(t25, "packs", "download", "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
        write(os.path.join(t25, "packs", "download", part["name"] + ".partial"), rb(len(pdata) + 5000))
        c3, _ = run(sx, *std, "/dir=" + t25, "/faf=" + faf, "/list=" + os.path.join(lf, "packs.json"), "/packs=units-test", "/log=" + os.path.join(rl, "bigpartial.log"))
        pl4 = os.path.join(lf, "wholewrong.json")
        d4 = json.loads(listb.decode("utf-8"))
        d4["packs"][0]["sha256"] = "1" * 64
        write(pl4, json.dumps(d4).encode())
        t26 = os.path.join(inst, "r2_wholewrong")
        c4, _ = run(sx, *std, "/dir=" + t26, "/faf=" + faf, "/list=" + pl4, "/packs=units-test", "/log=" + os.path.join(rl, "wholewrong.log"))
        check("r2 no-test list: a 206 for another range than asked (exit 12, named); a 416 to a resume starts the part from zero and installs; "
              "a .partial larger than the part is cut and fetched again (installs); the whole pack's sha256 wrong while every part is right (exit 12, nothing installed)",
              c1 == 12 and 'asked bytes=0-' in log_text(os.path.join(rl, "otherrange.log")) and c2 == 0 and verify(t24) and "416" in log_text(os.path.join(rl, "r416.log"))
              and c3 == 0 and verify(t25) and c4 == 12 and not os.path.exists(os.path.join(t26, "units")),
              f"exits {c1} {c2} {c3} {c4}")

        # ---- 11. Cancel while WinHTTP waits: the request is closed at once (the window's Cancel through /cancelin=).
        ts = TinyServer({"/packs.json": r_hang(), "/ok.json": r_bytes(listb), "/" + part["name"]: r_hang()})
        servers.append(ts)
        c1, s1 = run(sx, *std, "/dir=" + os.path.join(inst, "r2_cancel_list"), "/faf=" + faf, "/list=" + ts.base + "/packs.json", "/packs=units-test",
                     "/cancelin=1500", "/log=" + os.path.join(rl, "cancel_list.log"))
        t19 = os.path.join(inst, "r2_cancel_part")
        c2, s2 = run(sx, *std, "/dir=" + t19, "/faf=" + faf, "/list=" + ts.base + "/ok.json", "/packs=units-test",
                     "/cancelin=2500", "/log=" + os.path.join(rl, "cancel_part.log"))
        check("r2 11: a Cancel while the list's request waits on a silent server: exit 7 at once (well under the 30 s timeout)",
              c1 == 7 and s1 < 10, f"exit {c1}, {s1:.1f} s")
        check("r2 11: a Cancel while a part's request waits: exit 7 at once, the install folder holds nothing but the kept download folder",
              c2 == 7 and s2 < 10 and not os.path.exists(os.path.join(t19, "units")), f"exit {c2}, {s2:.1f} s")
        ts.stop()

        # ---- 12. The smaller points.
        res = []
        for n, url in (("dotdot", "..%5C..%5Cevil.fapack.001"), ("sub", "sub/units-test.fapack.001"), ("dots", "%2e%2e"), ("drive", "C%3A%5Cx")):
            def bare(p, url=url):
                p["parts"][0]["url"] = url
            pl = list_with(bare, "list_bare_" + n)
            c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_bare_" + n), "/faf=" + faf, "/list=" + pl, "/packs=units-test", "/log=" + os.path.join(rl, f"bare_{n}.log"))
            res.append((n, c, "not a plain file name" in log_text(os.path.join(rl, f"bare_{n}.log"))))
        check("r2 12: a list file's bare part urls are decoded first: '..', a separator, an encoded '..' or a drive refuse the list (exit 11 each)",
              all(r[1] == 11 and r[2] for r in res), str(res))
        # (the list's numbers are read up to 18 digits: 19 packs whose installed bytes add up to 2^64 + 1000, which a plain
        # sum wraps to 1000)
        base = json.loads(listb.decode("utf-8"))["packs"][0]
        many = []
        for i in range(19):
            q = json.loads(json.dumps(base))
            q["name"] = f"units-test-{i:02d}"
            for pp in q["parts"]:
                pp["name"] = f"ut{i:02d}.fapack.001"
            q["installed_bytes"] = 999999999999999999 if i < 18 else (1 << 64) - 18 * 999999999999999999 + 1000
            many.append(q)
        wp = os.path.join(lf, "wrap.json")
        write(wp, json.dumps({"format": "fapack-list 1", "product": "FA Remastered", "made": "2026-11-28", "commit": "test", "packs": many}).encode())
        c, _ = run(sx, *std, "/dir=" + os.path.join(inst, "r2_wrap"), "/faf=" + faf, "/list=" + wp, "/packs=all", "/log=" + os.path.join(rl, "wrap.log"))
        check("r2 12: 19 packs whose installed bytes add up to 2^64 + 1000 (a plain sum wraps to 1000): the sum stops at its top (exit 4, no space)",
              c == 4 and "19 pack(s)" in log_text(os.path.join(rl, "wrap.log")), f"exit {c}")
        # MODS.json's sha256 compared: a units-mods pack whose listing names another sha256 for it is refused.
        mods_bad = os.path.join(sdn, "modsbad-test.fapack")
        mj = json.dumps({"mods": {"modZ": {"mod_uid": "uid-z"}}}).encode()
        hand_pack(mods_bad, "modsbad-test", "units-mods", {"units-mods/MODS.json": mj, "units-mods/modZ/XZZ0001/a.scm": b"z"},
                  listing=[{"path": "units-mods/MODS.json", "bytes": len(mj), "sha256": "0" * 64},
                           {"path": "units-mods/modZ/XZZ0001/a.scm", "bytes": 1, "sha256": hashlib.sha256(b"z").hexdigest()}])
        c, _ = run(sdx, *std, "/dir=" + os.path.join(inst, "r2_modsbad"), "/faf=" + faf, "/offline", "/packs=modsbad-test", "/log=" + os.path.join(rl, "modsbad.log"))
        check("r2 12: a units-mods pack whose MODS.json is not the one its pack-files.json lists (sha256) is refused (exit 5)",
              c == 5 and "MODS.json is not the one" in log_text(os.path.join(rl, "modsbad.log")), f"exit {c}")
        # A key given twice: the last counts (as Python's json reads it): a list whose pack carries a wrong sha256 first and
        # the right one last installs.
        good = json.loads(listb.decode("utf-8"))
        right = good["packs"][0]["sha256"]
        text = json.dumps(good).replace(f'"sha256": "{right}"', f'"sha256": "{"0" * 64}", "sha256": "{right}"', 1)
        pl = os.path.join(lf, "dupkey.json")
        write(pl, text.encode())
        t20 = os.path.join(inst, "r2_dupkey")
        c, _ = run(sx, *std, "/dir=" + t20, "/faf=" + faf, "/list=" + pl, "/packs=units-test", "/log=" + os.path.join(rl, "dupkey.log"))
        check("r2 12: a key given twice in a list counts by its LAST value, as package.py (Python's json) reads it: installed (exit 0, verifies)",
              c == 0 and verify(t20) and json.loads(text)["packs"][0]["sha256"] == right, f"exit {c}")
        # Settings: a folder named "FA Remastered" that holds nothing the program writes, or carries the install marker, stays.
        un_setup = setup
        s_none = os.path.join(R, "settings_none", "FA Remastered")
        write(os.path.join(s_none, "notes.txt"), b"mine\n")
        t21, c0 = fresh_install("r2_settings1")
        c1, _ = run(un_setup, "/uninstall", *std, "/dir=" + t21, "/settings=" + s_none, "/removesettings", "/log=" + os.path.join(rl, "set1.log"))
        t22, c0b = fresh_install("r2_settings2")
        t23, c0c = fresh_install(os.path.join("r2_settings_install", "FA Remastered"))  # (an install of the same name as the settings folder)
        write(os.path.join(t23, "Game.prefs"), b"prefs\n")
        c2, _ = run(un_setup, "/uninstall", *std, "/dir=" + t22, "/settings=" + t23, "/removesettings", "/log=" + os.path.join(rl, "set2.log"))
        check("r1 3: /removesettings keeps a folder named FA Remastered that holds nothing the program writes (no Game.prefs, faf-init, logs\\moho64ui_*.log), "
              "and one that is an install (its setup.json), even with a Game.prefs",
              c1 == 0 and os.path.isfile(os.path.join(s_none, "notes.txt")) and c2 == 0 and os.path.isfile(os.path.join(t23, "setup.json")) and
              "holds nothing the program writes" in log_text(os.path.join(rl, "set1.log")) and "holds an install" in log_text(os.path.join(rl, "set2.log")),
              f"exits {c1} {c2}")
    finally:
        for s in servers:
            try:
                s.stop()
            except Exception:
                pass


def release_tests(W, rel_exe, stage, dist, faf, logs, inst):
    """The release build: an install and an uninstall work; every test switch is unknown there (exit 1, nothing done)
    and every test variable of the environment does nothing (no pause, no override line, no shortcut folder read)."""
    std = ["/silent", "/noregistry", "/noshortcuts"]
    R = os.path.join(W, "release")
    os.makedirs(R, exist_ok=True)
    rd = os.path.join(R, "dist")
    os.makedirs(rd)
    rs = os.path.join(rd, "FARemasteredSetup.exe")
    build_setup.append_payload(rel_exe, stage, rs, R)
    shutil.copy(os.path.join(dist, "units-test.fapack"), rd)
    b = open(rel_exe, "rb").read()
    present = [s for s in ("FAR_SETUP_TEST_SHORTCUT_DIRS", "FAR_SETUP_STALL", "FAR_SETUP_RETRY_WAIT", "FAR_SETUP_TEST_PAUSE", "FAR_SETUP_TEST_JOURNAL", "TEST (/crashat", "TEST (/cancelin",
                           "TEST OVERRIDE", "TEST (FAR_SETUP_TEST_PAUSE)") if s.encode() in b or s.encode("utf-16-le") in b]
    check("release: none of the test variables or test lines is in the release exe at all (FAR_SETUP_TEST_SHORTCUT_DIRS, _STALL, _RETRY_WAIT, _TEST_PAUSE, the TEST lines)",
          not present, ", ".join(present))
    res = []
    for sw in ("/crashat=1", "/testfree=1000", "/cancelafter=1", "/cancelin=1"):
        t = os.path.join(inst, "rel_" + sw[1:].split("=")[0])
        lg = os.path.join(R, sw[1:].split("=")[0] + ".log")
        c, _ = run(rs, *std, "/dir=" + t, "/faf=" + faf, "/packs=none", sw, "/log=" + lg)
        res.append((sw, c, os.path.exists(t), "unknown option" in log_text(lg)))
    check("release: /crashat=, /testfree=, /cancelafter=, /cancelin= are unknown options there: exit 1, nothing made", all(r[1] == 1 and not r[2] and r[3] for r in res), str(res))
    flag = os.path.join(R, "flags")
    os.makedirs(flag)
    t = os.path.join(inst, "rel_install")
    env = dict(os.environ, FAR_SETUP_TEST_PAUSE="checked|" + flag, FAR_SETUP_STALL="100:999999999", FAR_SETUP_RETRY_WAIT="0",
               FAR_SETUP_TEST_SHORTCUT_DIRS=os.path.join(R, "sm") + "|" + os.path.join(R, "desk"))
    t0 = time.time()
    p = subprocess.run([rs, *std, "/dir=" + t, "/faf=" + faf, "/packs=units-test", "/offline", "/log=" + os.path.join(R, "install.log")], env=env, timeout=300)
    secs = time.time() - t0
    lt = log_text(os.path.join(R, "install.log"))
    c, out = package("verify", "--folder", t)
    check("release: an install with every test variable set: they do nothing (no pause file, no TEST line, no shortcut folder made), exit 0, verifies",
          p.returncode == 0 and os.listdir(flag) == [] and "TEST" not in lt and not os.path.exists(os.path.join(R, "sm")) and "missing 0, changed 0" in out and secs < 200,
          f"exit {p.returncode}, {secs:.1f} s")
    c, _ = run(rs, "/uninstall", *std, "/dir=" + t, "/log=" + os.path.join(R, "uninstall.log"))
    check("release: and its uninstall leaves nothing", c == 0 and not os.path.exists(t), f"exit {c}")


def pack2_tests(W, base_exe, faf, logs, inst):
    """"fapack 2" (docs/ui-answers.md): packs made by package.py pack itself (with and without --split-top, from the
    made-up textures of ui/tools/test_packs2.py), every step compared with package.py unpack and verify. Every run is
    the test build's (no payload: packs and the setup's own files only)."""
    sys.path.insert(0, SIDE_TOOLS)
    import test_packs2 as tp2  # (its generators: valid DDS headers, patterned blocks, BC7 modes)
    std = ["/silent", "/noregistry", "/noshortcuts"]
    P2 = os.path.join(W, "p2")
    os.makedirs(P2, exist_ok=True)
    pl = os.path.join(P2, "logs")
    os.makedirs(pl, exist_ok=True)
    MADE = "2026-11-28 12:00 -0700"
    work, mods, maps = tp2.make_world(os.path.join(P2, "world"))
    for m in os.listdir(maps):  # (a map's folder ships only with a licence record: package.py)
        d = os.path.join(maps, m)
        rels = [os.path.relpath(os.path.join(r, f), d).replace("\\", "/") for r, _, fs in os.walk(d) for f in fs]
        write(os.path.join(d, "LICENCES.json"), json.dumps({"files": {
            r: {"licence": "own", "source": "made up by this test", "original_derived": False} for r in rels}}).encode())
    out = os.path.join(P2, "packs")
    os.makedirs(out)
    c1, t1 = package("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "ut2.fapack"), "--made", MADE,
                     "--split-top", os.path.join(out, "ut2-hd.fapack"), "--workers", "2")
    # (the whole pack is the made-up map: its files are no other pack's, so that both may go into one install)
    c2, t2 = package("pack", "--kind", "maps", "--from", maps, "--out", os.path.join(out, "whole.fapack"), "--made", MADE)
    c3, t3 = package("pack", "--kind", "units", "--from", work, "--out", os.path.join(out, "smut2.fapack"), "--made", MADE, "--only", "XSL0001")
    _, lst = tp2.listing(os.path.join(out, "ut2.fapack"))
    _, hlst = tp2.listing(os.path.join(out, "ut2-hd.fapack"))
    filt = {}
    for f in lst["files"] + hlst["files"]:
        filt[f.get("filter", "-")] = filt.get(f.get("filter", "-"), 0) + 1
    check("p2: package.py pack made a split pair (ut2 + ut2-hd), a whole form-2 pack and a small one; the filters t16, t8, bc7m and copies in use",
          c1 == 0 and c2 == 0 and c3 == 0 and all(k in filt for k in ("t16", "t8", "bc7m")) and any("copy_of" in f for f in lst["files"]),
          f"filters {filt}; copies {sum(1 for f in lst['files'] if 'copy_of' in f)}")

    def setup_with(name, packs):
        d = os.path.join(P2, name)
        os.makedirs(d, exist_ok=True)
        shutil.copy(base_exe, os.path.join(d, "FARemasteredSetup.exe"))
        for p in packs:
            if not os.path.exists(os.path.join(d, os.path.basename(p))):
                os.link(p, os.path.join(d, os.path.basename(p)))  # (a second name, not a copy)
        return os.path.join(d, "FARemasteredSetup.exe")

    def unpack_ref(name, *packs):
        ref = os.path.join(P2, "ref_" + name)
        os.makedirs(ref, exist_ok=True)
        c, o = package("unpack", "--pack", *packs, "--into", ref)
        return ref, c

    def files_of(t):
        return {k: v for k, v in snapshot(t).items() if not k.startswith("packs" + os.sep) and k not in ("install.cfg", "setup.json", "uninstall.exe", LAUNCHER)}

    def records(t):
        out_ = {}
        pd = os.path.join(t, "packs")
        for n in sorted(os.listdir(pd)) if os.path.isdir(pd) else []:
            if n.endswith(".json"):
                r = json.load(open(os.path.join(pd, n), encoding="utf-8"))
                out_[n] = {k: v for k, v in r.items() if k not in ("installed", "pack_file", "pack_sha256")}
        return out_

    def verify_text(t):
        # (package.py verify knows no setup.json or uninstall.exe, the setup's own files: those two are its only
        # "not listed", and the code given back is 0 when that is all)
        c, o = package("verify", "--folder", t)
        m = re.search(r"missing (\d+), changed (\d+), not listed (\d+), records disagreeing (\d+)", o)
        extra = sorted(re.findall(r"not listed  (.*)", o))
        good = bool(m) and m.group(1) == "0" and m.group(2) == "0" and m.group(4) == "0" and set(extra) <= {"setup.json", "uninstall.exe"}
        return (0 if good else 1), o

    sx = setup_with("setup_pair", [os.path.join(out, "ut2.fapack"), os.path.join(out, "ut2-hd.fapack"), os.path.join(out, "whole.fapack")])
    # ---- the whole form-2 pack (filters, copies, no split) against unpack
    tw = os.path.join(inst, "p2_whole")
    c, _ = run(sx, *std, "/dir=" + tw, "/faf=" + faf, "/offline", "/packs=whole", "/log=" + os.path.join(pl, "whole.log"))
    ref_w, rc = unpack_ref("whole", os.path.join(out, "whole.fapack"))
    vc, vo = verify_text(tw)
    _, wl = tp2.listing(os.path.join(out, "whole.fapack"))
    info("p2: the whole pack (a map): " + ", ".join(f"{k} {v}" for k, v in sorted({f.get('filter', 'none'): sum(1 for g in wl['files'] if g.get('filter', 'none') == f.get('filter', 'none')) for f in wl["files"]}.items())))
    check("p2 1: a whole form-2 pack (a map: deflate, filtered and stored entries) installs exactly as package.py unpack: the same files, the same record; verify exit 0",
          c == 0 and rc == 0 and files_of(tw) == files_of(ref_w) and records(tw) == records(ref_w) and vc == 0, f"exit {c}")
    # ---- base alone (standard), then hd on top later (full), each against unpack
    tb = os.path.join(inst, "p2_split")
    c, _ = run(sx, *std, "/dir=" + tb, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, "base.log"))
    ref_s, rc = unpack_ref("split", os.path.join(out, "ut2.fapack"))
    vc, vo = verify_text(tb)
    rec = json.load(open(os.path.join(tb, "packs", "ut2.json"), encoding="utf-8")) if c == 0 else {}
    std_files, std_recs = files_of(tb), records(tb)
    check("p2 2: the base pack alone: its reduced textures as they are, the record textures standard (each reduced file state standard and its reduced block); "
          "files and record equal to unpack's; verify 'textures standard'",
          c == 0 and files_of(tb) == files_of(ref_s) and records(tb) == records(ref_s) and rec.get("textures") == "standard" and vc == 0 and "textures standard" in vo,
          f"exit {c}; verify {vc}")
    c, _ = run(sx, *std, "/dir=" + tb, "/faf=" + faf, "/offline", "/packs=ut2-hd", "/log=" + os.path.join(pl, "hd.log"))
    rc2 = package("unpack", "--pack", os.path.join(out, "ut2-hd.fapack"), "--into", ref_s)[0]
    vc, vo = verify_text(tb)
    rec = json.load(open(os.path.join(tb, "packs", "ut2.json"), encoding="utf-8")) if c == 0 else {}
    lt = log_text(os.path.join(pl, "hd.log"))
    orig = {f["path"]: f for f in lst["files"]}
    bad = [p for p in orig if os.path.isfile(os.path.join(tb, *p.split("/"))) and sha(os.path.join(tb, *p.split("/"))) != sha(tp2.source_of(p, work, None, None))]
    check("p2 3: the hd pack later, on top: every reduced file rebuilt to the original (byte for byte, its sha256 checked), through the journal; "
          "the base's record full (state, textures, hd_installed), the hd record's rebuilt list: both equal to unpack's; verify 'textures full'",
          c == 0 and rc2 == 0 and not bad and files_of(tb) == files_of(ref_s) and records(tb) == records(ref_s) and rec.get("textures") == "full"
          and rec.get("hd_installed") == "ut2-hd" and vc == 0 and "textures full" in vo and "rebuilt:" in lt,
          f"exit {c}; {len(bad)} files not the original; verify {vc}")
    m = re.search(r"rebuilt: .*", lt)
    info("p2: " + (m.group(0) if m else "?"))
    # ---- both in one run: the originals directly, no reduced file left behind
    tbo = os.path.join(inst, "p2_both")
    c, _ = run(sx, *std, "/dir=" + tbo, "/faf=" + faf, "/offline", "/packs=ut2", "/textures=full", "/log=" + os.path.join(pl, "both.log"))
    ref_b, rc = unpack_ref("both", os.path.join(out, "ut2.fapack"), os.path.join(out, "ut2-hd.fapack"))
    vc, vo = verify_text(tbo)
    leftovers = [n for dp, dn, fn in os.walk(tbo) for n in fn if n.endswith((".fapart", ".fatop")) or n.startswith(".fa-setup")]
    check("p2 4: base and hd chosen in one run (/textures=full): the originals written directly (nothing reduced placed, no temporary left), "
          "files and records equal to unpack of both; verify 'textures full'",
          c == 0 and files_of(tbo) == files_of(ref_b) and records(tbo) == records(ref_b) and vc == 0 and "textures full" in vo and not leftovers,
          f"exit {c}; leftovers {leftovers[:3]}")
    # ---- a file of the player's where a part with its full textures goes, both in one run: put aside once, the install through
    tf = os.path.join(inst, "p2_foreign")
    first = run(sx, *std, "/dir=" + tf, "/faf=" + faf, "/offline", "/packs=none", "/log=" + os.path.join(pl, "foreign0.log"))[0]
    dds = sorted(os.path.relpath(os.path.join(dp, n), tbo) for dp, dn, fn in os.walk(tbo) for n in fn if n.endswith(".dds"))
    for r in dds:
        write(os.path.join(tf, r), b"the player's own " + r.encode())
    c, _ = run(sx, *std, "/dir=" + tf, "/faf=" + faf, "/offline", "/packs=ut2", "/textures=full", "/log=" + os.path.join(pl, "foreign.log"))
    aside = sorted(os.path.relpath(os.path.join(dp, n), os.path.join(tf, "your files")) for dp, dn, fn in os.walk(os.path.join(tf, "your files")) for n in fn)
    check("p2 4b: the player's own files at the places of a part with full textures, both in one run: each put aside once, the originals in place",
          first == 0 and c == 0 and len(dds) > 1 and aside == dds and all(open(os.path.join(tf, "your files", r), "rb").read() == b"the player's own " + r.encode() for r in dds) and all(open(os.path.join(tf, r), "rb").read() == open(os.path.join(tbo, r), "rb").read() for r in dds),
          f"exits {first} {c}; {len(aside)} aside of {len(dds)}")
    # ---- an hd pack without its base installed or chosen
    sl = setup_with("setup_lone", [os.path.join(out, "ut2-hd.fapack")])
    tl = os.path.join(inst, "p2_lone")
    c, _ = run(sl, *std, "/dir=" + tl, "/faf=" + faf, "/offline", "/packs=ut2-hd", "/log=" + os.path.join(pl, "lone.log"))
    m = re.search(r"install FAILED.*", log_text(os.path.join(pl, "lone.log")))
    check("p2 5: an hd pack without its base installed or chosen: refused with a plain line (exit 5), nothing written",
          c == 5 and not os.path.exists(tl) and m and "neither installed here nor chosen" in m.group(0), m.group(0)[:200] if m else f"exit {c}")
    # ---- a crash in the middle of the hd's commit, and the recovery to a verifying STANDARD install
    tc = os.path.join(inst, "p2_crash")
    c0, _ = run(sx, *std, "/dir=" + tc, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, "crash0.log"))
    snap_c = snapshot(tc)
    c1, _ = run(sx, *std, "/dir=" + tc, "/faf=" + faf, "/offline", "/packs=ut2-hd", "/crashat=7", "/log=" + os.path.join(pl, "crash1.log"))
    mid = [n for dp, dn, fn in os.walk(tc) for n in fn if n.startswith("n") and os.path.basename(dp) == ".fa-setup-work"]
    c2, _ = run(sx, *std, "/dir=" + tc, "/faf=" + faf, "/offline", "/packs=ut2-hd", "/testfree=1000", "/log=" + os.path.join(pl, "crash2.log"))
    vc, vo = verify_text(tc)
    check("p2 6: a crash (99) in the middle of the hd pack's commit (some files rebuilt in place, others not): the next run rolls back to the STANDARD "
          "install exactly (files, records), verify 'textures standard'",
          c0 == 0 and c1 == 99 and c2 == 4 and "rolled back" in log_text(os.path.join(pl, "crash2.log")) and snapshot(tc) == snap_c and vc == 0
          and "textures standard" in vo, f"exits {c0} {c1} {c2}; verify {vc}")
    # ---- the base installed again over a full install with standard: standard again, the stale hd record gone, verify
    c, _ = run(sx, *std, "/dir=" + tb, "/faf=" + faf, "/offline", "/packs=ut2", "/textures=standard", "/log=" + os.path.join(pl, "again.log"))
    vc, vo = verify_text(tb)
    check("p2 7: the base installed again with /textures=standard over a full install: its files standard again and the hd record removed "
          "(package.py leaves it, and its verify then fails); verify exit 0, 'textures standard'",
          c == 0 and files_of(tb) == std_files and records(tb) == std_recs and vc == 0 and not os.path.exists(os.path.join(tb, "packs", "ut2-hd.json")),
          f"exit {c}; verify {vc}")
    # (and an update without the switch keeps the state: full stays full)
    c, _ = run(sx, *std, "/dir=" + tbo, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, "keep.log"))
    vc, vo = verify_text(tbo)
    check("p2 7: the base installed again WITHOUT /textures over a full install: kept full (its hd pack comes with it); verify 'textures full'",
          c == 0 and vc == 0 and "textures full" in vo and "kept full" in log_text(os.path.join(pl, "keep.log")), f"exit {c}; verify {vc}")
    # ---- uninstall in both states
    tu = os.path.join(inst, "p2_un_std")
    run(sx, *std, "/dir=" + tu, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, "un1.log"))
    c1, _ = run(sx, "/uninstall", *std, "/dir=" + tu, "/log=" + os.path.join(pl, "un1u.log"))
    c2, _ = run(sx, "/uninstall", *std, "/dir=" + tbo, "/log=" + os.path.join(pl, "un2u.log"))
    check("p2 8: uninstall of a standard and of a full install: everything gone (no file, no folder)", c1 == 0 and c2 == 0 and not os.path.exists(tu) and not os.path.exists(tbo),
          f"exits {c1} {c2}")

    # ---- damaged form-2 packs: every one refused, nothing written (a refusal before the write: exit 5; damage met while
    # writing: exit 6, rolled back)
    dmg = os.path.join(P2, "damaged")
    os.makedirs(dmg)
    base_p, hd_p = os.path.join(out, "ut2.fapack"), os.path.join(out, "ut2-hd.fapack")
    first = lambda pred, files: next(f for f in files if pred(f))
    filtered = first(lambda f: "copy_of" not in f and "filter" in f, lst["files"])
    copied = first(lambda f: "copy_of" in f, lst["files"])
    results = []

    def try_pack(name, src, change, codes, need=None, on_base=False, raw=False):
        p = os.path.join(dmg, name + ".fapack")
        if raw:
            change(p)
        else:
            tp2.rezip(src, p, change)
        sd = os.path.join(dmg, "s_" + name)
        os.makedirs(sd)
        shutil.copy(base_exe, sd)
        os.replace(p, os.path.join(sd, os.path.basename(p)))
        if on_base:
            os.link(base_p, os.path.join(sd, "ut2.fapack"))
        t = os.path.join(inst, "p2d_" + name)
        if on_base:
            run(os.path.join(sd, "FARemasteredSetup-test.exe"), *std, "/dir=" + t, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, f"d_{name}_0.log"))
        before = snapshot(t) if os.path.exists(t) else None
        t0 = time.time()
        c, _ = run(os.path.join(sd, "FARemasteredSetup-test.exe"), *std, "/dir=" + t, "/faf=" + faf, "/offline", "/packs=" + name,
                   "/log=" + os.path.join(pl, f"d_{name}.log"), timeout=300)
        lt = log_text(os.path.join(pl, f"d_{name}.log"))
        after = snapshot(t) if os.path.exists(t) else None
        ok = c in codes and after == before and (need is None or need in lt)
        results.append((name, c, ok, round(time.time() - t0, 1)))
        return ok

    def flip(ents, l):
        for e in ents:
            if e[0] == filtered["path"]:
                b = bytearray(e[4]); b[len(b) // 2] ^= 0xFF; e[4] = bytes(b)
    try_pack("flip", base_p, flip, (6,), "damaged")

    def wrong_sha(ents, l):
        first(lambda f: f["path"] == filtered["path"], l["files"])["sha256"] = "0" * 64
    try_pack("sha", base_p, wrong_sha, (6,), "sha256")
    for nm, val in (("copymissing", "units/NOPE0001/export/moho64/none.scm"), ("copyoutside", "units/../../outside.scm"),
                    ("copyother", "units/ZEB9501/export/moho64/ZEB9501_lod0.scm"), ("copyself", copied["path"])):
        def cm(ents, l, val=val):
            first(lambda f: f["path"] == copied["path"], l["files"])["copy_of"] = val
        try_pack(nm, base_p, cm, (5,), "copy_of")

    def copy_of_copy(ents, l):
        fs = l["files"]
        cp = [f for f in fs if "copy_of" in f]
        if len(cp) >= 2:
            cp[1]["copy_of"] = cp[0]["path"]
    if sum(1 for f in lst["files"] if "copy_of" in f) >= 2:
        try_pack("copyofcopy", base_p, copy_of_copy, (5,), "copy_of")
    for h in (100000, 12, 129, -1):
        def absurd(ents, l, h=h):
            first(lambda f: f["path"] == filtered["path"], l["files"])["filter_header"] = h
        try_pack(f"hdr{h if h >= 0 else 'm1'}", base_p, absurd, (5,), "filter_header")

    def unknown_filter(ents, l):
        first(lambda f: f["path"] == filtered["path"], l["files"])["filter"] = "lzma"
    try_pack("lzma", base_p, unknown_filter, (5,), "filter")

    def wrong_inflated(ents, l):
        # (the zip's size and the listing's both 16 bytes short of what the stream inflates to)
        for e in ents:
            if e[0] == filtered["path"]:
                e[3] -= 16
        first(lambda f: f["path"] == filtered["path"], l["files"])["bytes"] -= 16
    try_pack("inflatedsize", base_p, wrong_inflated, (6,), "more data")

    def bomb(p):
        # A deflate bomb: 200 MB of zeros in a stream of a few hundred KB, stated as 1,000 bytes; and the reverse.
        z = __import__("zlib").compressobj(9, 8, -15)
        data = z.compress(bytes(200 << 20)) + z.flush()
        src = base_p
        ents = tp2.raw_entries(src)
        lstd = json.loads(zipfile.ZipFile(src).read("pack-files.json"))
        e = first(lambda e: e[0] == filtered["path"], ents)
        e[1], e[2], e[3], e[4] = 8, 0, 1000, data
        f = first(lambda f: f["path"] == filtered["path"], lstd["files"])
        f["bytes"] = 1000
        f.pop("filter", None)
        f.pop("filter_header", None)
        zo = tp2.package.ZipOut(p)
        for name, method, crc, size, d, dt in ents:
            if name == "pack-files.json":
                text = json.dumps(lstd).encode()
                zo.add(name, 0, tp2.package.zlib.crc32(text), len(text), text, dt)
            else:
                zo.add(name, method, crc, size, d, dt)
        zo.close()
    try_pack("bomb", base_p, bomb, (6,), "more data than its size", raw=True)

    def bomb_reverse(p):
        z = __import__("zlib").compressobj(9, 8, -15)
        data = z.compress(b"x" * 1000) + z.flush()
        ents = tp2.raw_entries(base_p)
        lstd = json.loads(zipfile.ZipFile(base_p).read("pack-files.json"))
        e = first(lambda e: e[0] == filtered["path"], ents)
        e[1], e[2], e[3], e[4] = 8, 0, 50 << 20, data
        f = first(lambda f: f["path"] == filtered["path"], lstd["files"])
        f["bytes"] = 50 << 20
        zo = tp2.package.ZipOut(p)
        for name, method, crc, size, d, dt in ents:
            if name == "pack-files.json":
                text = json.dumps(lstd).encode()
                zo.add(name, 0, tp2.package.zlib.crc32(text), len(text), text, dt)
            else:
                zo.add(name, method, crc, size, d, dt)
        zo.close()
    try_pack("bombreverse", base_p, bomb_reverse, (6,), "size differs", raw=True)
    # (hd: a blob too short; a blob's sha256 wrong; an hd entry whose original is not the base's: on an installed base)
    hf = first(lambda f: "copy_of" not in f and f["path"] not in {g.get("copy_of") for g in hlst["files"]}, hlst["files"])

    def short(ents, l):
        with zipfile.ZipFile(hd_p) as z:
            blob = tp2.decode(z, hf["path"], hf)[:-16]
        for e in ents:
            if e[0] == hf["path"]:
                e[1], e[2], e[3], e[4] = 0, tp2.package.zlib.crc32(blob), len(blob), blob
        f = first(lambda f: f["path"] == hf["path"], l["files"])
        f.pop("filter", None)
        f.pop("filter_header", None)
        f["bytes"], f["sha256"] = len(blob), hashlib.sha256(blob).hexdigest()
    try_pack("ut2-hd-short", hd_p, short, (5,), "original's size", on_base=True)

    def hd_sha(ents, l):
        first(lambda f: f["path"] == hlst["files"][-1]["path"], l["files"])["sha256"] = "1" * 64
    try_pack("ut2-hd-sha", hd_p, hd_sha, (6,), "sha256", on_base=True)

    def hd_other(ents, l):
        first(lambda f: True, l["files"])["full_sha256"] = "2" * 64
    try_pack("ut2-hd-other", hd_p, hd_other, (5,), "completes", on_base=True)
    # The names: the damaged packs keep the pack.json name "all" / "ut2-hd"; each is named by its file.
    check("p2 9: damaged form-2 packs refused, nothing written: flipped deflate bytes, a wrong sha256, copy_of missing / outside / of another pack / itself / of a copy, "
          "filter_header 100000 / 12 / 129 / -1, an unknown filter, an entry whose inflated size is not the file's, a deflate bomb (1,000 stated, 200 MB in the stream) "
          "and the reverse, an hd blob too short / with a wrong sha256 / for another original",
          all(r[2] for r in results), "; ".join(f"{r[0]} {r[1]}{'' if r[2] else ' FAIL'} {r[3]}s" for r in results))
    # Unknown top-level fields: ignored, named in the log once.
    def future(p):
        ents = tp2.raw_entries(os.path.join(out, "smut2.fapack"))
        pjd = json.loads(ents[0][4])
        pjd["future_field"] = {"x": 1}
        pjd["another_new_one"] = 2
        txt = json.dumps(pjd).encode()
        ents[0][1], ents[0][2], ents[0][3], ents[0][4] = 0, tp2.package.zlib.crc32(txt), len(txt), txt
        zo = tp2.package.ZipOut(p)
        for name, method, crc, size, d, dt in ents:
            zo.add(name, method, crc, size, d, dt)
        zo.close()
    fp = os.path.join(dmg, "future.fapack")
    future(fp)
    sdf = os.path.join(dmg, "s_future")
    os.makedirs(sdf)
    shutil.copy(base_exe, sdf)
    os.replace(fp, os.path.join(sdf, "future.fapack"))
    tf = os.path.join(inst, "p2_future")
    c, _ = run(os.path.join(sdf, "FARemasteredSetup-test.exe"), *std, "/dir=" + tf, "/faf=" + faf, "/offline", "/packs=future.fapack", "/log=" + os.path.join(pl, "future.log"))
    lt = log_text(os.path.join(pl, "future.log"))
    check("p2 9: unknown fields in pack.json are ignored and named in the log once (exit 0, verifies)",
          c == 0 and lt.count("does not know (ignored): future_field, another_new_one") == 1 and verify_text(tf)[0] == 0, f"exit {c}")

    # ---- the fuzz: 300 damaged form-2 packs (a small real pack: deflate, the filters)
    small = open(os.path.join(out, "smut2.fapack"), "rb").read()
    fz = os.path.join(P2, "fuzz")
    os.makedirs(fz)
    fexe = os.path.join(fz, "FARemasteredSetup.exe")
    shutil.copy(base_exe, fexe)
    _, slst = tp2.listing(os.path.join(out, "smut2.fapack"))
    frnd = random.Random(20261128)
    crashed, nolog = [], []
    keep_out = snapshot(P2, skip=("fuzz", "logs"))
    t0 = time.time()
    for k in range(300):
        how = k % 4
        if how == 0:
            b = bytearray(small)
            for _ in range(frnd.randint(1, 6)):
                at = frnd.randrange(0, 2000) if frnd.random() < 0.5 else frnd.randrange(max(0, len(b) - 2000), len(b))
                b[at] ^= 1 << frnd.randrange(8)
        elif how == 1:
            b = bytearray(small[:frnd.randrange(1, len(small))])
        elif how == 2:
            b = bytearray(small)
            for _ in range(frnd.randint(1, 20)):
                b[frnd.randrange(len(b))] = frnd.randrange(256)
        else:
            def edit(ents, l):
                f = frnd.choice(l["files"])
                key = frnd.choice(["path", "bytes", "sha256", "filter", "filter_header", "copy_of", "reduced", "top_of"])
                f[key] = frnd.choice([None, -1, 2 ** 63, "", "x" * 300, [], {}, "../..", "units/XSL0001", "t16", "bc7m", 128, 148, 0, "con", "a\u0000b",
                                      f["path"], l["files"][0]["path"]])
            tmp = os.path.join(fz, "fuzz_tmp.fapack")
            tp2.rezip(os.path.join(out, "smut2.fapack"), tmp, edit)
            b = bytearray(open(tmp, "rb").read())
        open(os.path.join(fz, "smut2.fapack"), "wb").write(bytes(b))
        tgt = os.path.join(fz, "t%03d" % k)
        flog = os.path.join(fz, "l%03d.log" % k)
        c = subprocess.run([fexe, *std, "/dir=" + tgt, "/faf=" + faf, "/offline", "/packs=smut2.fapack", "/log=" + flog], timeout=120).returncode
        if c not in OUR_CODES:
            crashed.append((k, how, c))
        elif "exit" not in log_text(flog):
            nolog.append((k, how, c))
        if os.path.isdir(tgt):
            shutil.rmtree(tgt)
    check(f"p2 10: 300 damaged form-2 packs (structure flips, cuts, random bytes, pack-files.json field edits incl. filter / copy_of / reduced / top_of): "
          f"every run one of the setup's exit codes with its log, nothing written outside ({time.time() - t0:.0f} s)",
          not crashed and not nolog and snapshot(P2, skip=("fuzz", "logs")) == keep_out, f"crashes {crashed[:5]}; no log {nolog[:5]}")

    # ---- downloads: a split pair published in parts; /textures=full in one run; and a standard install that later adds
    # the full textures, fetching only the hd parts
    pub = os.path.join(P2, "pub")
    c, o = publish("--packs", base_p, hd_p, os.path.join(out, "whole.fapack"), "--out", pub, "--part-bytes", str(1 << 20))
    doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
    by = {p["name"]: p for p in doc["packs"]}
    check("p2 11: publish lists the pair with group / base / optional (the hd pack optional, requires its base)",
          c == 0 and by["ut2-hd"]["group"] == "hd" and by["ut2-hd"]["base"] == "ut2" and by["ut2-hd"]["optional"] is True and by["ut2"]["optional"] is False,
          o.strip().splitlines()[-1][:150] if o.strip() else "")
    sdl = os.path.join(P2, "setup_dl")
    os.makedirs(sdl)
    shutil.copy(base_exe, sdl)
    sdx = os.path.join(sdl, "FARemasteredSetup-test.exe")
    srv = PackServer(pub, os.path.join(P2, "srv.log"))
    try:
        t1 = os.path.join(inst, "p2_dl_full")
        c, secs = run(sdx, *std, "/dir=" + t1, "/faf=" + faf, "/list=" + srv.list, "/textures=full", "/log=" + os.path.join(pl, "dl_full.log"))
        vc, vo = verify_text(t1)
        check("p2 12: a download run of the split pair with /textures=full: both fetched, the originals installed; verify 'textures full'; "
              "the whole pack too (the default: every pack not optional)",
              c == 0 and vc == 0 and "ut2: textures full" in vo and os.path.isfile(os.path.join(t1, "packs", "whole.json")), f"exit {c}, {secs:.1f} s; verify {vc}")
        t2 = os.path.join(inst, "p2_dl_std")
        c1, _ = run(sdx, *std, "/dir=" + t2, "/faf=" + faf, "/list=" + srv.list, "/log=" + os.path.join(pl, "dl_std.log"))
        vc1, vo1 = verify_text(t2)
        n0 = len(srv.lines())
        c2, _ = run(sdx, *std, "/dir=" + t2, "/faf=" + faf, "/list=" + srv.list, "/textures=full", "/log=" + os.path.join(pl, "dl_add.log"))
        asked = [l for l in srv.lines()[n0:] if ".fapack." in l]
        vc2, vo2 = verify_text(t2)
        check("p2 12: a standard install from the list (the default), then /textures=full: only the hd pack's parts asked of the server "
              f"({len(asked)} requests, all ut2-hd.fapack.NNN), the base up to date; verify standard, then full",
              c1 == 0 and vc1 == 0 and "ut2: textures standard" in vo1 and c2 == 0 and asked and all("ut2-hd.fapack." in l for l in asked)
              and vc2 == 0 and "ut2: textures full" in vo2, f"exits {c1} {c2}; asked {[l.split()[2] for l in asked][:3]}")
    finally:
        srv.stop()
    # ---- a part that is only NEEDED by the one asked for, due for its new version, on an install with full textures: it stays full. (Until
    # 2026-12-23 only a pack asked for by name brought its hd pack: adding a map set the shared ground back to standard.)
    new_, pub2 = os.path.join(P2, "new_version"), os.path.join(P2, "pub2")
    os.makedirs(new_)
    n1, _ = package("pack", "--kind", "units", "--from", work, "--out", os.path.join(new_, "ut2.fapack"), "--made", "2027-01-05 12:00 -0800",
                    "--split-top", os.path.join(new_, "ut2-hd.fapack"), "--mods-json", os.path.join(mods, "MODS.json"))
    n2, o = publish("--packs", os.path.join(new_, "ut2.fapack"), os.path.join(new_, "ut2-hd.fapack"), os.path.join(out, "whole.fapack"),
                    "--requires", "whole=ut2", "--out", pub2, "--part-bytes", str(1 << 20))
    t3 = os.path.join(inst, "p2_needed_full")
    c1, _ = run(sx, *std, "/dir=" + t3, "/faf=" + faf, "/offline", "/packs=ut2", "/textures=full", "/log=" + os.path.join(pl, "needed1.log"))
    srv = PackServer(pub2, os.path.join(P2, "srv2.log"))
    try:
        c2, _ = run(sdx, *std, "/dir=" + t3, "/faf=" + faf, "/list=" + srv.list, "/packs=whole", "/log=" + os.path.join(pl, "needed2.log"))
        vc, vo = verify_text(t3)
        rec = json.load(open(os.path.join(t3, "packs", "ut2.json"), encoding="utf-8")) if c1 == 0 else {}
        check("p2 13: a pack added that needs one due for its new version, over full textures: the needed one is updated and stays full",
              n1 == 0 and n2 == 0 and c1 == 0 and c2 == 0 and vc == 0 and "ut2: textures full" in vo and str(rec.get("made", "")).startswith("2027")
              and os.path.isfile(os.path.join(t3, "packs", "whole.json")), f"exits {n1} {n2} {c1} {c2}; verify {vc}; made {rec.get('made')}")
        t4 = os.path.join(inst, "p2_needed_std")
        c1, _ = run(sx, *std, "/dir=" + t4, "/faf=" + faf, "/offline", "/packs=ut2", "/log=" + os.path.join(pl, "needed3.log"))
        n0 = len(srv.lines())
        c2, _ = run(sdx, *std, "/dir=" + t4, "/faf=" + faf, "/list=" + srv.list, "/packs=whole", "/log=" + os.path.join(pl, "needed4.log"))
        vc, vo = verify_text(t4)
        check("p2 13: the same over standard textures: it stays standard, and no full textures are fetched",
              c1 == 0 and c2 == 0 and vc == 0 and "ut2: textures standard" in vo and not any("ut2-hd" in l for l in srv.lines()[n0:]), f"exits {c1} {c2}; verify {vc}")
    finally:
        srv.stop()
    # ---- a part that is NEW here and only needed by the one asked for: with the textures the install has (until 2027-01-01 always standard)
    more, pub3 = os.path.join(P2, "more_work"), os.path.join(P2, "pub3")
    tp2.unit(more, "UEL0201", seed=210)
    n1, _ = package("pack", "--kind", "units", "--from", more, "--out", os.path.join(new_, "ut3.fapack"), "--made", MADE, "--split-top", os.path.join(new_, "ut3-hd.fapack"),
                    "--mods-json", os.path.join(mods, "MODS.json"))
    n2, _ = publish("--packs", *[os.path.join(out, f) for f in ("ut2.fapack", "ut2-hd.fapack", "whole.fapack")], os.path.join(new_, "ut3.fapack"), os.path.join(new_, "ut3-hd.fapack"),
                    "--requires", "whole=ut3", "--out", pub3, "--part-bytes", str(1 << 20))
    srv = PackServer(pub3, os.path.join(P2, "srv3.log"))
    try:
        for have, word, want in (("full", "", "full"), ("standard", "", "standard"), ("full", "standard", "standard")):
            t5 = os.path.join(inst, "p2_new_" + have + word)
            c1, _ = run(sx, *std, "/dir=" + t5, "/faf=" + faf, "/offline", "/packs=ut2", "/textures=" + have, "/log=" + os.path.join(pl, "new1.log"))
            n0 = len(srv.lines())
            c2, _ = run(sdx, *std, "/dir=" + t5, "/faf=" + faf, "/list=" + srv.list, "/packs=whole", *(["/textures=" + word] if word else []), "/log=" + os.path.join(pl, "new2.log"))
            vc, vo = verify_text(t5)
            check(f"p2 14: a pack added that needs a part new here, over {have} textures{' with /textures=' + word if word else ''}: the new part is {want}, the other stays {have}",
                  n1 == 0 and n2 == 0 and c1 == 0 and c2 == 0 and vc == 0 and "ut3: textures " + want in vo and "ut2: textures " + have in vo
                  and any("ut3-hd" in l for l in srv.lines()[n0:]) == (want == "full"), f"exits {n1} {n2} {c1} {c2}; verify {vc}")
        # ---- three lists in one, and a pack that needs a newer program: it and what requires it are left out, the rest goes on
        lp = os.path.join(pub3, "packs.json")
        doc = json.load(open(lp, encoding="utf-8"))
        full = doc["packs"]
        for p in full:
            if p["name"] == "ut3":
                p["needs_program"] = 99
        write(lp, json.dumps({**doc, "packs": [], "packs_now": [], "packs_all": full}).encode())
        t6 = os.path.join(inst, "p2_program")
        c1, _ = run(sdx, *std, "/dir=" + t6, "/faf=" + faf, "/list=" + srv.list, "/packs=all", "/log=" + os.path.join(pl, "prog1.log"))
        vc, vo = verify_text(t6)
        c2, _ = run(sdx, *std, "/dir=" + t6, "/faf=" + faf, "/list=" + srv.list, "/packs=whole", "/log=" + os.path.join(pl, "prog2.log"))
        here = sorted(f for f in os.listdir(os.path.join(t6, "packs")) if f.endswith(".json"))
        check("p2 15: packs_all is read before the two others; a pack that needs a newer program is not taken, nor the one that requires it; the rest is",
              c1 == 0 and vc == 0 and here == ["ut2.json"] and log_text(os.path.join(pl, "prog1.log")).count("needs a newer program than this: not offered") == 3, f"exit {c1}; verify {vc}; {here}")
        check("p2 15: asked for by name: refused in words, nothing taken", c2 != 0 and sorted(f for f in os.listdir(os.path.join(t6, "packs")) if f.endswith(".json")) == here and "needs a newer FA Remastered than this one" in log_text(os.path.join(pl, "prog2.log")), f"exit {c2}")
        for p in full:
            if p["name"] == "ut3":
                p["needs_program"] = PROGRAM
        write(lp, json.dumps({**doc, "packs": [], "packs_all": full}).encode())
        c3, _ = run(sdx, *std, "/dir=" + t6, "/faf=" + faf, "/list=" + srv.list, "/packs=whole", "/log=" + os.path.join(pl, "prog3.log"))
        vc, _ = verify_text(t6)
        check("p2 15: one that needs this program: taken", c3 == 0 and vc == 0 and os.path.isfile(os.path.join(t6, "packs", "ut3.json")), f"exit {c3}; verify {vc}")
    finally:
        srv.stop()


def round4_tests(W, setup, base_exe, faf, logs, inst):
    """Chris's first real install (2026-12-04): the set's titles and the shared pack's label (package.py packset and
    publish), packs beside the setup said so, the program kept when it is unchanged. The window's states are the /shot=
    pictures (options_beside, installing_add_full, installing_placing, done_beside, done_full, uninstall_done)."""
    sys.path.insert(0, SIDE_TOOLS)
    import test_packs2 as tp2
    std = ["/silent", "/noregistry", "/noshortcuts"]
    R4 = os.path.join(W, "r4")
    os.makedirs(R4, exist_ok=True)
    rl = os.path.join(R4, "logs")
    os.makedirs(rl, exist_ok=True)
    MADE = "2026-12-04 12:00 -0700"
    work, mods, maps = tp2.make_world(os.path.join(R4, "world"))
    sdir = os.path.join(R4, "set")
    c, out = package("packset", "--units", work, "--units-faf", os.path.join(mods, "faf_base"), "--maps", maps, "--out", sdir, "--workers", "4", "--made", MADE)
    want = {"maps-setons_r": "Seton's Clutch, remastered", "shared": "Ground and effects", "units-uef": "UEF units", "units-cybran": "Cybran units",
            "units-aeon": "Aeon units", "units-seraphim": "Seraphim units", "units-faf": "FAF's own units", "units-other": "Other units",
            "ground-ultra": "Ultra ground (8k)"}
    titles, bad = {}, []
    for n in sorted(os.listdir(sdir)) if os.path.isdir(sdir) else []:
        if n.endswith(".fapack"):
            info_, _ = tp2.listing(os.path.join(sdir, n))
            titles[info_["name"]] = (info_.get("title"), info_.get("label"))
    for name, (t, lab) in titles.items():
        base = name[:-3] if name.endswith("-hd") else name
        expect = ("Full textures: " + want[base]) if name.endswith("-hd") else want.get(name)
        if t != expect or (lab or None) != ({"shared": "Shared"}.get(name)):
            bad.append((name, t, lab))
    check("r4 1: package.py packset gives every pack of the set its title (an hd pack 'Full textures: ' + its base's), and the shared pack the label 'Shared'",
          c == 0 and len(titles) >= 10 and not bad, f"{len(titles)} packs; wrong {bad[:3]}")
    # publish carries them into packs.json (the title when no --title is given; the label as it is)
    pub = os.path.join(R4, "pub")
    c, o = publish("--packs", *[os.path.join(sdir, n + ".fapack") for n in ("maps-setons_r", "shared", "shared-hd", "units-uef", "units-uef-hd")],
                   "--out", pub, "--part-bytes", str(1 << 20))
    doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8")) if c == 0 else {"packs": []}
    by = {p["name"]: p for p in doc["packs"]}
    check("r4 1: publish carries the titles and the label into packs.json",
          c == 0 and by.get("shared", {}).get("title") == "Ground and effects" and by.get("shared", {}).get("label") == "Shared"
          and by.get("units-uef-hd", {}).get("title") == "Full textures: UEF units" and by.get("maps-setons_r", {}).get("title") == "Seton's Clutch, remastered",
          str({k: (v.get("title"), v.get("label")) for k, v in by.items()})[:300])
    # Chris's way: the setup with the release's packs.json and parts beside it. The setup shows the titles and the label,
    # says every pack lies beside it, and downloads nothing.
    sd = os.path.join(R4, "setup_beside")
    os.makedirs(sd)
    shutil.copy(base_exe, os.path.join(sd, "FARemasteredSetup.exe"))
    for n in os.listdir(pub):
        os.link(os.path.join(pub, n), os.path.join(sd, n))
    t = os.path.join(inst, "r4_beside")
    c, _ = run(os.path.join(sd, "FARemasteredSetup.exe"), *std, "/dir=" + t, "/faf=" + faf, "/log=" + os.path.join(rl, "beside.log"))
    lt = log_text(os.path.join(rl, "beside.log"))
    check("r4 1-3: the list beside the setup with its parts beside it: the titles and the label in use ('Ground and effects' [Shared]), every pack's parts "
          "beside the setup, 'from beside the setup: 3 pack(s); downloaded: 0 pack(s)' (exit 0)",
          c == 0 and 'listed pack shared, "Ground and effects" [Shared]' in lt and lt.count("its parts lie beside the setup") == 5
          and "from beside the setup: 3 pack(s); downloaded: 0 pack(s)" in lt, f"exit {c}")
    # 5. The program unchanged: before 2026-12-04 a run over an install wrote every program file again (a run of the old
    # build over the same install: "plan: 16 items ... commit: 32 renames"); now they are kept, byte for byte checked.
    tp = os.path.join(inst, "r4_program")
    c0, _ = run(setup, *std, "/dir=" + tp, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "prog0.log"))
    snap = {k: v for k, v in snapshot(tp).items() if not k.startswith(("packs", "setup.json", "install.cfg", "uninstall.exe", LAUNCHER, "previous"))}
    c1, _ = run(setup, *std, "/dir=" + tp, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "prog1.log"))
    l1 = log_text(os.path.join(rl, "prog1.log"))
    plan1 = re.search(r"plan: (\d+) items", l1)
    ren1 = re.search(r"commit: (\d+) renames", l1)
    with open(os.path.join(tp, "data", "lua", "x.lua"), "wb") as f:
        f.write(b"changed by hand\n")
    c2, _ = run(setup, *std, "/dir=" + tp, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(rl, "prog2.log"))
    l2 = log_text(os.path.join(rl, "prog2.log"))
    c3, vo = package("verify", "--folder", tp)
    snap2 = {k: v for k, v in snapshot(tp).items() if not k.startswith(("packs", "setup.json", "install.cfg", "uninstall.exe", LAUNCHER, "previous"))}
    check("r4 5: a run over an install with the same program keeps every program file (no write, no rename: 'program: 12 of 12 ... kept', "
          "only the setup's own 2 files placed: 4 renames); a file changed by hand is written again alone (11 of 12 kept); verify clean",
          c0 == 0 and c1 == 0 and "program: 12 of 12 files already in place" in l1 and plan1 and plan1.group(1) == "2" and ren1 and ren1.group(1) == "4"
          and c2 == 0 and "program: 11 of 12 files already in place" in l2 and snap2 == snap and "missing 0, changed 0" in vo,
          f"exits {c0} {c1} {c2}; plan {plan1.group(1) if plan1 else '?'} items, {ren1.group(1) if ren1 else '?'} renames")


# The number of this release's program, as the setup knows it.
PROGRAM = int(re.search(r"constexpr int kProgram = (\d+);", open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "install.h"), encoding="utf-8").read()).group(1))


def launcher_tests(W, base_exe, rel_exe, faf, game, logs, inst, rb):
    """The launcher (2026-12-22, ui/installer/launcher.h): its acts without its window, each by the launcher's own file in
    the install, against pack_server.py on 127.0.0.1. Three versions of a small program; the list's setup as package.py
    publish --setup writes it."""
    std = ["/silent", "/noregistry", "/noshortcuts"]
    L = os.path.join(W, "launcher")
    os.makedirs(L)
    lg = lambda n: os.path.join(L, n + ".log")
    ping = open(os.path.join(os.environ["SystemRoot"], "System32", "PING.EXE"), "rb").read()
    news = lambda *days: ("Entries = {\n" + "".join('  { date = "%s", lines = { "%s" } },\n' % d for d in days) + "}\n").encode()
    LONG = "data/" + "n" * 70 + ".bin"
    v1 = {"FA Remastered.exe": ping, "README.txt": b"one\n", "data/lua/whatsnew.lua": news(("2027-01-01", "The first release.")), "data/same.bin": rb(3 << 20),
          LONG: b"long one", "data/changes.bin": rb(700000), "data/lua/old.lua": b"-- goes in two\n", "shaders_shipped/a.dxil": rb(4000)}
    v2 = dict(v1, **{"README.txt": b"two\n", LONG: b"long two", "data/changes.bin": rb(900000), "data/lua/new.lua": b"-- new in two\n",
                     "data/lua/whatsnew.lua": news(("2027-01-09", 'Say \\"hello\\" to two.'), ("2027-01-01", "The first release."))})
    del v2["data/lua/old.lua"]
    v3 = dict(v2, **{"README.txt": b"three\n", "data/lua/three.lua": b"-- three\n"})
    setups = {}
    # (three's own program is the release build: another launcher than one's and two's)
    for n, fs, day, exe in ((1, v1, "2027-01-01", base_exe), (2, v2, "2027-01-09", base_exe), (3, v3, "2027-01-15", rel_exe)):
        st = os.path.join(L, f"stage{n}")
        make_stage(st, fs, date=day, commit=f"abcdef{n:06d}")
        os.makedirs(os.path.join(L, f"v{n}"))
        setups[n] = os.path.join(L, f"v{n}", "FARemasteredSetup.exe")
        build_setup.append_payload(exe, st, setups[n], W)
    units, maps = {"units/T1/a.bin": rb(50000), "units/T1/b.bin": rb(20000)}, {"maps/M/m.bin": rb(60000)}
    packs = {}
    for tag, name, kind, fs in (("u1", "test-units", "units", units), ("u2", "test-units", "units", dict(units, **{"units/T1/a.bin": rb(51000)})), ("m", "test-maps", "maps", maps)):
        os.makedirs(os.path.join(L, tag))
        packs[tag] = os.path.join(L, tag, name + ".fapack")
        hand_pack(packs[tag], name, kind, fs, more={"maps_licence_checked": True} if kind == "maps" else None)
    pubs = {}
    for n, u in ((1, "u1"), (2, "u2"), (3, "u2")):
        pubs[n] = os.path.join(L, f"pub{n}")
        c, out = publish("--packs", packs[u], packs["m"], "--setup", setups[n], "--out", pubs[n])
        core = json.load(open(os.path.join(pubs[n], "packs.json"), encoding="utf-8")).get("core", {}) if c == 0 else {}
        check(f"launcher: publish --setup names version {n} in the list", c == 0 and core.get("commit") == f"abcdef{n:06d}" and core.get("news") and
              os.path.isfile(os.path.join(pubs[n], "FARemasteredSetup.exe")), out.strip().splitlines()[-1][:160] if c else "")
    # (the reference client takes the parts of a list that names the program too, and leaves the program alone)
    ft = os.path.join(L, "fetched")
    os.makedirs(ft)
    c, out = package("fetch", "--list", os.path.join(pubs[2], "packs.json"), "--into", ft)
    check("launcher: package.py fetch over a list with the program in it: the parts alone", c == 0 and os.path.isfile(os.path.join(ft, "maps", "M", "m.bin"))
          and not os.path.exists(os.path.join(ft, "FA Remastered.exe")), out.strip()[-160:] if c else "")
    is_v = lambda t, fs: all(os.path.isfile(os.path.join(t, *r.split("/"))) and open(os.path.join(t, *r.split("/")), "rb").read() == d for r, d in fs.items())
    gone = lambda t, *rels: not any(os.path.exists(os.path.join(t, *r.split("/"))) for r in rels)
    clean = lambda t: not os.path.exists(os.path.join(t, ".fa-setup-work")) and not os.path.exists(os.path.join(t, "packs", "download"))
    verified = lambda t: "missing 0, changed 0, not listed 0" in package("verify", "--folder", t)[1]

    verified_but_yours = lambda t: "missing 0, changed 0, not listed 1" in package("verify", "--folder", t)[1]  # (the file put aside)

    def fresh(name, n=1, packs_="all"):
        t = os.path.join(inst, "l_" + name)
        c, _ = run(setups[n], *std, "/dir=" + t, "/faf=" + faf, "/list=" + os.path.join(pubs[n], "packs.json"), "/packs=" + packs_, "/log=" + lg(name + "_install"))
        if c:
            check(f"launcher: the install for '{name}'", False, f"exit {c}")
        return t

    def act(t, name, *args, exe=None):
        return run(exe or os.path.join(t, LAUNCHER), "/silent", *args, "/log=" + lg(name))[0]

    # The install: the launcher beside the program, nothing kept yet.
    t = fresh("main")
    plain = open(base_exe, "rb").read()
    check("launcher: installed as the setup without its payload; no version kept yet", os.path.isfile(os.path.join(t, LAUNCHER)) and
          open(os.path.join(t, LAUNCHER), "rb").read() == plain and not os.path.exists(os.path.join(t, "previous")) and verified(t))
    check("launcher: nothing to go back to: said, nothing changed", act(t, "back_none", "/goback") == 6 and "No earlier version is kept" in log_text(lg("back_none")))

    # The update: only what changed is fetched, a newer part with it, the version before kept.
    srv = PackServer(pubs[2], os.path.join(L, "srv2.log"))
    whole = os.path.getsize(setups[2])
    c = act(t, "update", "/update", "/list=" + srv.list)
    sent = sum(int(m.group(1)) for l in srv.lines() if "FARemasteredSetup.exe" in l for m in [re.search(r"sent=(\d+)", l)] if m)
    check("launcher: an update: version two in place, the older part renewed, what version two dropped is gone, verifies", c == 0 and is_v(t, v2) and gone(t, "data/lua/old.lua")
          and os.path.getsize(os.path.join(t, "units", "T1", "a.bin")) == 51000 and clean(t) and verified(t), f"exit {c}")
    check("launcher: and it fetched the changed files alone", 0 < sent < whole - (3 << 20) + 200000, f"{sent} of {whole} bytes")
    prev = {k.replace("\\", "/"): v for k, v in snapshot(os.path.join(t, "previous")).items()}
    check("launcher: the version before is kept: its changed files and its manifest, no more", sorted(prev) == ["README.txt", "data/changes.bin", "data/lua/old.lua",
          "data/lua/whatsnew.lua", LONG, "manifest.json"], str(sorted(prev)))
    n0 = len(srv.lines())
    c = act(t, "update_again", "/update", "/list=" + srv.list)
    check("launcher: again: nothing to do, only the list is read", c == 0 and "nothing to do" in log_text(lg("update_again")) and len(srv.lines()) == n0 + 1, f"exit {c}")

    # Back, and forth again; the parts stay.
    c = act(t, "back", "/goback")
    check("launcher: back to version one, without the net; version two is kept", c == 0 and is_v(t, v1) and gone(t, "data/lua/new.lua") and clean(t) and verified(t)
          and json.load(open(os.path.join(t, "previous", "manifest.json")))["commit"] == "abcdef000002"
          and json.load(open(os.path.join(t, "setup.json"), encoding="utf-8")).get("commit") == "abcdef000001", f"exit {c}")
    c = act(t, "forth", "/goback")
    check("launcher: and forth to version two", c == 0 and is_v(t, v2) and gone(t, "data/lua/old.lua") and verified(t), f"exit {c}")

    # A part that needs the newer program (form 3): never beside an older one.
    k = os.path.join(L, "ahead")
    os.makedirs(os.path.join(k, "pub")), os.makedirs(os.path.join(k, "v12"))
    st = os.path.join(k, "stage")
    make_stage(st, v2, date="2027-01-12", commit="abcdef000012")
    m = json.load(open(os.path.join(st, "manifest.json"), encoding="utf-8"))
    write(os.path.join(st, "manifest.json"), json.dumps(dict(m, program=PROGRAM)).encode())
    s12 = os.path.join(k, "v12", "FARemasteredSetup.exe")
    build_setup.append_payload(base_exe, st, s12, W)
    new_, over = os.path.join(k, "test-new.fapack"), os.path.join(k, "test-over.fapack")
    hand_pack(new_, "test-new", "units", {"units/N/n.bin": rb(30000)}, more={"needs_program": PROGRAM, "title": "The new ones"}, fmt="fapack 3")
    hand_pack(over, "test-over", "units", {"units/O/o.bin": rb(20000)}, more={"requires": ["test-new"]})
    c, out = publish("--packs", packs["u2"], packs["m"], new_, over, "--setup", s12, "--out", os.path.join(k, "pub"))
    lp = os.path.join(k, "pub", "packs.json")
    doc = json.load(open(lp, encoding="utf-8"))
    check("ahead: the list says which program the pack needs", c == 0 and [p.get("needs_program") for p in doc["packs"] if p["name"] == "test-new"] == [PROGRAM], out.strip()[-160:])
    t9 = fresh("ahead")
    names = lambda t: sorted(f[:-5] for f in os.listdir(os.path.join(t, "packs")) if f.endswith(".json"))
    snap = snapshot(t9)
    dev = os.path.join(k, "v12", "parts", "Setup.exe")  # (a setup without the program: parts alone, as a player adds them)
    os.makedirs(os.path.dirname(dev)), shutil.copy(base_exe, dev), shutil.copy(new_, os.path.dirname(dev))
    c, _ = run(dev, *std, "/dir=" + t9, "/faf=" + faf, "/offline", "/packs=test-new", "/log=" + lg("ahead_alone"))
    check("ahead: the pack alone over an older program: refused in words, nothing changed", c != 0 and "update first" in log_text(lg("ahead_alone")) and snapshot(t9) == snap, f"exit {c}")
    c = act(t9, "ahead_up", "/update", "/list=" + lp)
    told = "the part test-new came with this version and is not here"
    c3 = act(t9, "ahead_told", "/update", "/list=" + lp)
    check("ahead: an update leaves out a part that is new with the version; the new launcher names it, and takes nothing by itself", c3 == 0 and
          told not in log_text(lg("ahead_up")) and told in log_text(lg("ahead_told")) and "nothing to do" in log_text(lg("ahead_told")) and names(t9) == ["test-maps", "test-units"],
          f"exit {c3}; {names(t9)}")
    c2, _ = run(s12, *std, "/dir=" + t9, "/faf=" + faf, "/list=" + lp, "/packs=all", "/log=" + lg("ahead_all"))
    act(t9, "ahead_quiet", "/update", "/list=" + lp)
    check("ahead: and once it is here it is not named any more", "came with this version" not in log_text(lg("ahead_quiet")))
    check("ahead: with the newer program: taken; its record is of the form every launcher reads", c == 0 and c2 == 0 and names(t9) == ["test-maps", "test-new", "test-over", "test-units"] and verified(t9)
          and json.load(open(os.path.join(t9, "packs", "test-new.json"), encoding="utf-8"))["format"] == "fapack 2", f"exits {c} {c2}; {names(t9)}")
    rec = os.path.join(t9, "packs", "test-over.json")
    was = open(rec, "rb").read()
    write(rec, was.replace(json.loads(was)["pack_sha256"].encode(), b"0" * 64))  # (not the listed one: it is put in anew)
    snap = snapshot(t9)
    c, _ = run(setups[2], *std, "/dir=" + t9, "/faf=" + faf, "/list=" + lp, "/packs=test-over", "/log=" + lg("ahead_torn"))
    check("ahead: an older setup that would put a part in and take away the one it requires: refused, nothing changed",
          c != 0 and "needs test-new, and the one installed here needs a newer version" in log_text(lg("ahead_torn")) and
          {n: v for n, v in snapshot(t9).items() if not n.replace("\\", "/").startswith("packs/download")} == snap, f"exit {c}")
    write(rec, was)
    shutil.rmtree(os.path.join(t9, "packs", "download"), ignore_errors=True)  # (what the refused run fetched: kept for a next one, by design)
    c, out = publish("--packs", packs["u2"], packs["m"], new_, over, "--setup", setups[2], "--out", os.path.join(k, "pub_low"))
    check("ahead: publish refuses a pack that needs a newer program than the setup's", c != 0 and "nobody could take it" in out, out.strip()[-160:])
    write(os.path.join(t9, "packs", "test-new-hd.json"), json.dumps({"format": "fapack 2", "name": "test-new-hd", "kind": "units", "group": "hd", "base": "test-new",
                                                                     "made": "2026-11-28 12:00 +0000", "files": [], "rebuilt": []}).encode())
    c = act(t9, "ahead_back", "/goback")
    check("ahead: going back takes it away, and what requires it; the rest stays, and it is said", c == 0 and is_v(t9, v1) and names(t9) == ["test-maps", "test-units"] and verified(t9) and clean(t9)
          and gone(t9, "units/N/n.bin", "units/O/o.bin") and "Taken away, as it needs the newer version: The new ones, test-over" in log_text(lg("ahead_back")), f"exit {c}; {names(t9)}")
    # (a repair there: a damaged part whose listed version needs the newer program is named and left, the others are put right)
    lp2 = os.path.join(k, "pub", "packs_maps12.json")
    write(lp2, json.dumps({**doc, "packs": [dict(p, needs_program=PROGRAM) if p["name"] == "test-maps" else p for p in doc["packs"]]}).encode())
    write(os.path.join(t9, "maps", "M", "m.bin"), b"broken"), write(os.path.join(t9, "units", "T1", "b.bin"), b"broken")
    c = act(t9, "ahead_repair", "/repair", "/list=" + lp2)
    check("ahead: a repair leaves and names the part that needs the newer program, and puts the other right", c == 0 and "The part test-maps was left as it is" in log_text(lg("ahead_repair"))
          and os.path.getsize(os.path.join(t9, "units", "T1", "b.bin")) == 20000 and os.path.getsize(os.path.join(t9, "maps", "M", "m.bin")) == 6, f"exit {c}")
    c = act(t9, "ahead_repair2", "/repair", "/list=" + lp)
    check("ahead: and a list that fits puts that one right too", c == 0 and verified(t9), f"exit {c}")
    snap = snapshot(t9)
    c, _ = run(dev, *std, "/dir=" + t9, "/faf=" + faf, "/list=" + lp, "/packs=test-over", "/log=" + lg("ahead_add"))
    check("ahead: added again over the older program: refused, nothing changed", c != 0 and "update first" in log_text(lg("ahead_add")) and
          {n: v for n, v in snapshot(t9).items() if not n.replace("\\", "/").startswith("packs/download")} == snap, f"exit {c}")  # (what was fetched is kept for the next run)
    c = act(t9, "ahead_forth", "/goback")
    c2, _ = run(dev, *std, "/dir=" + t9, "/faf=" + faf, "/list=" + lp, "/packs=test-over", "/log=" + lg("ahead_again"))
    check("ahead: forth, and added again: there", c == 0 and c2 == 0 and names(t9) == ["test-maps", "test-new", "test-over", "test-units"] and verified(t9), f"exits {c} {c2}; {names(t9)}")
    with open(os.path.join(t, "previous", "README.txt"), "wb") as f:
        f.write(b"six\n")  # (as long as the file it was: its sum tells, not its size)
    snap = snapshot(t)
    c = act(t, "back_damaged", "/goback")
    check("launcher: a damaged kept version is refused, nothing changed", c == 6 and snapshot(t) == snap, f"exit {c}")

    # Files damaged, one gone: found and put right, the rest left alone.
    write(os.path.join(t, "data", "changes.bin"), b"damaged")
    os.remove(os.path.join(t, "README.txt"))
    write(os.path.join(t, "units", "T1", "b.bin"), rb(20000))
    write(os.path.join(t, "mine.txt"), b"the player's\n")
    c = act(t, "repair", "/repair", "/list=" + srv.list)
    check("launcher: three damaged files found and put right; the player's own file stays", c == 0 and is_v(t, v2) and "3 not as installed" in log_text(lg("repair"))
          and open(os.path.join(t, "units", "T1", "b.bin"), "rb").read() == units["units/T1/b.bin"] and os.path.isfile(os.path.join(t, "mine.txt")), f"exit {c}")
    os.remove(os.path.join(t, "mine.txt"))
    c = act(t, "repair_fine", "/repair", "/list=" + srv.list)
    check("launcher: a check of a good install finds nothing", c == 0 and "0 not as installed" in log_text(lg("repair_fine")) and verified(t), f"exit {c}")

    own = lambda: sorted(p for p in json.load(open(os.path.join(t, "setup.json"), encoding="utf-8"))["files"] if p.startswith("previous/"))
    kept_one = ["previous/README.txt", "previous/data/changes.bin", "previous/data/lua/old.lua", "previous/data/lua/whatsnew.lua", "previous/" + LONG, "previous/manifest.json"]
    check("launcher: the kept version is still the install's own after a repair", own() == kept_one, str(own()))

    # A part taken away and added again.
    c = act(t, "remove", "/remove=test-units")
    check("launcher: a part taken away: its files and its record gone, the other part and the program stay", c == 0 and gone(t, "units", "packs/test-units.json")
          and os.path.isfile(os.path.join(t, "maps", "M", "m.bin")) and is_v(t, v2) and verified(t) and own() == kept_one, f"exit {c}, {own()}")
    snap = snapshot(t)
    c = act(t, "remove_none", "/remove=test-units")
    check("launcher: one that is not there: refused, nothing changed", c == 5 and snapshot(t) == snap, f"exit {c}")

    # With FAF, without it, and back.
    cfg = lambda: open(os.path.join(t, "install.cfg"), encoding="utf-8").read()
    was = cfg()
    c1 = act(t, "plain", "/switch", "/files=plain", "/game=" + game)
    now = cfg()
    c2 = act(t, "plain_bad", "/switch", "/files=plain", "/game=" + os.path.join(W, "nowhere"))
    same = cfg() == now
    c3 = act(t, "faf", "/switch", "/files=faf", "/faf=" + faf)
    check("launcher: the switch to the plain game and back, a folder without the game refused", c1 == 0 and "files = plain" in now and c2 == 2 and same and c3 == 0 and cfg() == was,
          f"exits {c1} {c2} {c3}")

    # The game runs: nothing is changed. (ping stands in for it)
    srv3 = PackServer(pubs[3], os.path.join(L, "srv3.log"))
    snap = snapshot(t)
    g = subprocess.Popen([os.path.join(t, "FA Remastered.exe"), "-n", "600", "127.0.0.1"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.5)
    c = act(t, "running", "/update", "/list=" + srv3.list)
    g.kill(), g.wait()
    after = {k: v for k, v in snapshot(t).items() if not k.startswith(os.path.join("packs", "download"))}
    check("launcher: an update while the game runs changes nothing and says to close it", c == 6 and after == snap and "is running from this folder" in log_text(lg("running")), f"exit {c}")

    # A version with another launcher: the running one replaces its own file, and the new one clears the old away.
    write(os.path.join(t, "data", "lua", "three.lua"), b"-- the player's own three\n")
    c = act(t, "third", "/update", "/list=" + srv3.list)
    prev = sorted(k.replace("\\", "/") for k in snapshot(os.path.join(t, "previous")))
    check("launcher: the version kept is now version two, nothing of version one is left with it; its record names it", prev == ["README.txt", "manifest.json"]
          and own() == ["previous/README.txt", "previous/manifest.json"] and open(os.path.join(t, "previous", "README.txt"), "rb").read() == b"two\n", f"{prev} {own()}")
    yours = os.path.join(t, "your files", "data", "lua", "three.lua")
    check("launcher: a file of the player's where the new version has one is kept beside it", os.path.isfile(yours) and open(yours, "rb").read() == b"-- the player's own three\n")
    if os.path.isfile(yours):
        shutil.rmtree(os.path.join(t, "your files"))
    new = open(os.path.join(t, LAUNCHER), "rb").read() == open(rel_exe, "rb").read()
    c2 = act(t, "third_after", "/update", "/list=" + srv3.list)
    check("launcher: an update of the launcher itself, from the running launcher; the next start leaves nothing of the old one", c == 0 and new and is_v(t, v3) and c2 == 0
          and clean(t) and verified(t), f"exits {c} {c2}, new {new}")
    c = run(os.path.join(t, "uninstall.exe"), *std, "/log=" + lg("uninstall"))[0]
    check("launcher: the uninstall takes all of it but itself: the launcher, the kept version, every folder", c == 0 and only_program(t, "uninstall.exe", lg("uninstall")), f"exit {c}")
    srv3.stop()

    # An update that brings another launcher, ended hard at each of its last renames: the launcher that is there then (the
    # new one, when it had come that far) puts the old version back and updates again. Between the last two renames there is
    # none at all for an instant: then the setup, run again as a player would, puts the old version back and goes over it.
    srv3 = PackServer(pubs[3], os.path.join(L, "srv3b.log"))
    t = fresh("newlauncher", n=2, packs_="none")
    c = act(t, "newlauncher", "/update", "/list=" + srv3.list)
    last = re.search(r"commit: (\d+) renames", log_text(lg("newlauncher")))
    last = int(last.group(1)) if last else 0
    check("launcher: an update with another launcher: the number of its renames is in the log", c == 0 and last > 4, f"exit {c}, {last}")
    for at in range(max(1, last - 2), last + 1):
        t = fresh(f"newlauncher{at}", n=2, packs_="none")
        c = act(t, f"newlauncher{at}", "/update", "/list=" + srv3.list, f"/crashat={at}")
        exe = os.path.join(t, LAUNCHER)
        there = open(exe, "rb").read() if os.path.isfile(exe) else b""
        # (first only looked at: the version before is whole again, whoever puts it back)
        c1 = act(t, f"newlauncher{at}_look", "/switch", "/files=faf", "/faf=" + faf) if there else \
            run(setups[2], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(f"newlauncher{at}_look"))[0]
        back = os.path.isfile(exe) and (is_v(t, v2) and open(exe, "rb").read() == plain and not os.path.exists(os.path.join(t, ".fa-setup-work")))
        c2 = act(t, f"newlauncher{at}_again", "/update", "/list=" + srv3.list)
        c3 = act(t, f"newlauncher{at}_after", "/update", "/list=" + srv3.list) if os.path.isfile(exe) else -1
        check(f"launcher: ended hard after {at} of {last} renames, the launcher then there ({'none' if not there else 'the old' if there == plain else 'the new'}): undone, then finished",
              c != 0 and c1 == 0 and back and c2 == 0 and c3 == 0 and is_v(t, v3) and clean(t) and not os.path.exists(os.path.join(t, ".fa-setup-old.exe")) and verified(t), f"exits {c} {c1} {c2} {c3}, back {back}")
    # Gone back on purpose, then a damaged file: the version here is not offered any more, the newest is what repairs it.
    t = fresh("oldrepair", packs_="none")
    act(t, "oldrepair_up", "/update", "/list=" + srv3.list), act(t, "oldrepair_back", "/goback")
    write(os.path.join(t, "data", "same.bin"), b"damaged")
    c = act(t, "oldrepair", "/repair", "/list=" + srv3.list)
    check("launcher: a damaged older version is put right by the newest one, whole", c == 0 and is_v(t, v3) and verified(t), f"exit {c}")
    srv3.stop()

    # Without a net, with a list that names nothing of the program, and an install that is newer than the list.
    t = fresh("nonet")
    snap = snapshot(t)
    c = act(t, "nonet", "/update", "/list=http://127.0.0.1:9/packs.json")
    c2 = act(t, "older", "/update", "/list=" + os.path.join(pubs[1], "packs.json"))
    doc = json.load(open(os.path.join(pubs[2], "packs.json"), encoding="utf-8"))
    doc["core"]["head_sha256"] = "none"
    os.makedirs(os.path.join(L, "badcore"))
    json.dump(doc, open(os.path.join(L, "badcore", "packs.json"), "w", encoding="utf-8"))
    os.link(packs["u2"], os.path.join(L, "badcore", "x.fapack"))
    c3 = act(t, "badcore", "/update", "/list=" + os.path.join(L, "badcore", "packs.json"), "/testfree=1")
    check("launcher: no net, the same version, a list whose program cannot be read: nothing changed, each said", c == 11 and c2 == 0 and c3 != 0 and snapshot(t) == snap
          and "nothing to do" in log_text(lg("older")) and "the list's program is passed over" in log_text(lg("badcore")), f"exits {c} {c2} {c3}")

    # A list whose parts are older than the ones here (an earlier release's): no update; the same list with a later day: one.
    names = [n for n in os.listdir(os.path.join(t, "packs")) if n.endswith(".json")]
    said = {}
    for when in ("2000-01-01 00:00 +0000", "2100-01-01 00:00 +0000"):
        doc = json.load(open(os.path.join(pubs[2], "packs.json"), encoding="utf-8"))
        for p in doc["packs"]:
            p["sha256"], p["pack_made"] = "ab" * 32, when
        # (and full textures of the units, as that release had them)
        u = next(p for p in doc["packs"] if p["name"] == "test-units")
        doc["packs"].append(dict(u, name="test-units-hd", group="hd", base="test-units", requires=["test-units"], optional=True,
                                 parts=[dict(q, name="hd" + q["name"][-11:], url="hd" + q["name"][-11:]) for q in u["parts"]]))
        doc["core"] = json.load(open(os.path.join(pubs[1], "packs.json"), encoding="utf-8"))["core"]
        d = os.path.join(L, "made" + when[:4])
        os.makedirs(d)
        json.dump(doc, open(os.path.join(d, "packs.json"), "w", encoding="utf-8"))
        said[when[:4]] = (act(t, "made" + when[:4], "/update", "/list=" + os.path.join(d, "packs.json"), "/testfree=1"), log_text(lg("made" + when[:4])))
    check("launcher: a list with older parts than the installed ones offers no update of them; with newer ones it does", names and said["2000"][0] == 0
          and "nothing to do" in said["2000"][1] and said["2100"][0] == 4 and snapshot(t) == snap, f"exits {said['2000'][0]} {said['2100'][0]}")

    os.link(os.path.join(pubs[1], "FARemasteredSetup.exe"), os.path.join(L, "made2000", "FARemasteredSetup.exe"))
    # With that older list: its full textures are not for the newer part here; and a damaged file of a newer part is not put
    # right with the older one.
    old_list = "/list=" + os.path.join(L, "made2000", "packs.json")
    c, _ = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, old_list, "/textures=full", "/log=" + lg("made_full"))
    c2, _ = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, old_list, "/packs=test-units-hd", "/log=" + lg("made_named"))
    bin_ = os.path.join(t, "units", "T1", "b.bin")
    was = open(bin_, "rb").read()
    write(bin_, b"damaged")
    c3 = act(t, "made_repair", "/repair", old_list)
    kept = open(bin_, "rb").read()
    # (with a damaged file of the program beside it: that one is put right, the part named)
    write(os.path.join(t, "data", "same.bin"), b"damaged")
    c4 = act(t, "made_repair2", "/repair", old_list)
    kept = kept if open(bin_, "rb").read() == kept else b"changed"
    write(bin_, was)
    check("launcher: an older list: its full textures are left out for a newer part (named: refused, exit 5), and it repairs no newer part (exit 6, said)", (c, c2, c3, c4) == (0, 5, 6, 0)
          and "belongs to an older" in log_text(lg("made_named")) and "the one offered for download is older" in log_text(lg("made_repair"))
          and "the one offered for download is older" in log_text(lg("made_repair2")) and is_v(t, v1)
          and kept == b"damaged" and verified(t), f"exits {c} {c2} {c3} {c4}")

    # A list that has only a beginning of the setup checked: the launcher is copied from more than that.
    doc = json.load(open(os.path.join(pubs[2], "packs.json"), encoding="utf-8"))
    whole = open(setups[2], "rb").read()
    doc["core"].update(head_bytes=4096, head_sha256=hashlib.sha256(whole[:4096]).hexdigest(), url="setup2.bin")
    d = os.path.join(L, "shorthead")
    os.makedirs(d)
    write(os.path.join(d, "setup2.bin"), whole)
    json.dump(doc, open(os.path.join(d, "packs.json"), "w", encoding="utf-8"))
    snap = snapshot(t)
    c = act(t, "shorthead", "/update", "/list=" + os.path.join(d, "packs.json"))
    check("launcher: a list that names too little of the setup to check: refused, nothing changed", c == 12 and "checks too little" in log_text(lg("shorthead"))
          and {k: v for k, v in snapshot(t).items() if "download" not in k} == snap, f"exit {c}")

    # A server that knows no ranges; one that redirects and cuts the line; one that sends a wrong byte once, and always.
    for name, flags, good in (("noranges", ["--no-range"], True), ("cut", ["--redirect", "--drop-after", "20000:3"], True),
                              ("wrong_once", ["--corrupt", "FARemasteredSetup.exe:once", "--no-range"], True), ("wrong_always", ["--corrupt", "FARemasteredSetup.exe:always", "--no-range"], False)):
        t = fresh(name, packs_="none")
        # (the wrong byte lies in the setup's middle: a file that is to be fetched must lie there)
        if name.startswith("wrong"):
            write(os.path.join(t, "data", "same.bin"), b"damaged")
        snap = snapshot(t)
        s = PackServer(pubs[2], os.path.join(L, f"srv_{name}.log"), *flags)
        c = act(t, name, "/update", "/list=" + s.list)
        s.stop()
        if good:
            check(f"launcher: an update over a bad line ({name})", c == 0 and is_v(t, v2) and clean(t) and verified(t), f"exit {c}")
        else:
            left = {k: v for k, v in snapshot(t).items() if not k.startswith("packs")}
            check(f"launcher: an update over a bad line ({name}): refused, the program as it was", c == 12 and left == snap, f"exit {c}")

    # Stopped after every single rename of the commit, then the update again, and on a second install the removal instead: by
    # the program that is there then (setup.json itself may be away at that moment). With another launcher and uninstall.exe
    # in the new version the one that runs may have to undo itself.
    def gone_folder(t):
        for _ in range(320):  # (80 s: a virus scanner may hold the exe for some seconds after it ran)
            if not os.path.exists(t):
                return True
            time.sleep(0.25)
        return False
    srv3 = PackServer(pubs[3], os.path.join(L, "srv3c.log"))
    for to, sv, want in ((2, srv, v2), (3, srv3, v3)):
        t = fresh(f"steps{to}", packs_="none")
        act(t, f"steps{to}", "/update", "/list=" + sv.list)
        last = re.search(r"commit: (\d+) renames", log_text(lg(f"steps{to}")))
        last = int(last.group(1)) if last else 0
        bad, bad_rm = [], []
        for at in range(1, last + 1):
            t = fresh(f"step{to}_{at}", packs_="none")
            c = act(t, f"step{to}_{at}", "/update", "/list=" + sv.list, f"/crashat={at}")
            exe = os.path.join(t, LAUNCHER)
            if not os.path.isfile(exe):  # (none between the last two renames: the setup, as a player would)
                c1 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(f"step{to}_{at}_setup"))[0]
            else:
                c1 = 0
            c2 = act(t, f"step{to}_{at}_again", "/update", "/list=" + sv.list)
            act(t, f"step{to}_{at}_after", "/update", "/list=" + sv.list)  # (the next start clears an old launcher away)
            if not (c != 0 and c1 == 0 and c2 == 0 and is_v(t, want) and gone(t, "data/lua/old.lua", ".fa-setup-old.exe") and clean(t) and verified(t)):
                bad.append((at, c, c1, c2))
            t = fresh(f"steprm{to}_{at}", packs_="none")
            c = act(t, f"steprm{to}_{at}", "/update", "/list=" + sv.list, f"/crashat={at}")
            un = os.path.join(t, "uninstall.exe")
            un = un if os.path.isfile(un) else os.path.join(t, LAUNCHER)
            c2 = run(un, "/uninstall", *std, "/log=" + lg(f"steprm{to}_{at}_go"))[0]
            again = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(f"steprm{to}_{at}_in"))[0] if only_program(t, un, lg(f"steprm{to}_{at}_go")) else None
            if not (c != 0 and c2 == 0 and again == 0 and is_v(t, v1) and clean(t) and verified(t) and gone(t, "your files", ".fa-setup-old.exe")):
                bad_rm.append((at, c, c2, again, sorted(snapshot(t))[:4] if os.path.exists(t) else ""))
        check(f"launcher: an update to version {to} ended hard after each of its {last} renames: the next one puts it right and finishes", last > 9 and not bad, str(bad[:4]))
        check(f"launcher: and a removal right after each of them takes all of it but itself, and the folder takes a new install", last > 9 and not bad_rm, str(bad_rm[:4]))
    srv3.stop()

    # The run ended before it had done anything: its work folder without its marker, its journal empty, cut in its first
    # line, or all zeros (the power went before the bytes were written). And the undoing itself ended hard, twice.
    head = b"FA Remastered setup journal 2\n"
    for name, files in (("nomarker", {".marker.fa-setup-new": b""}), ("emptyjournal", {".marker": b"m", "journal": b""}), ("cutjournal", {".marker": b"m", "journal": head[:11]}),
                        ("zerojournal", {".marker": b"m", "journal": bytes(400)})):
        t = fresh("begun_" + name, packs_="none")
        w = os.path.join(t, ".fa-setup-work")
        for n, data in files.items():
            write(os.path.join(w, n.replace(".marker", MARKER_NAME)), data)
        c = act(t, "begun_" + name, "/update", "/list=" + srv.list)
        check(f"launcher: a run that ended before it began ({name}): cleared, and the update goes on", c == 0 and is_v(t, v2) and clean(t) and verified(t), f"exit {c}")
    t = fresh("undo", packs_="none")
    snap = snapshot(t)
    act(t, "undo", "/update", "/list=" + srv.list, "/crashat=12")
    # (each time the last line of its journal is cut as well: the next line must not be joined to it, and it must not become a
    # whole line of another meaning, "the run was complete" or "step 1 is undone", for the start after)
    for n, cut in ((1, b"complete"), (2, b"undone\t1"), (1, b"undone\t2"), (1, b"undo\0\0")):
        flags = os.path.join(L, "undo_" + cut.hex())
        os.makedirs(flags)
        p = subprocess.Popen([os.path.join(t, LAUNCHER), "/silent", "/switch", "/files=faf", "/faf=" + faf, "/log=" + lg(f"undo{n}")],
                             env=dict(os.environ, FAR_SETUP_TEST_PAUSE=f"undone-{n}|{flags}"))
        for _ in range(200):
            if os.path.exists(os.path.join(flags, f"paused-undone-{n}")) or p.poll() is not None:
                break
            time.sleep(0.05)
        there = p.poll() is None
        p.kill(), p.wait()
        check(f"launcher: the undoing ended hard after {n} of its steps", there and os.path.isfile(os.path.join(t, ".fa-setup-work", "journal")))
        with open(os.path.join(t, ".fa-setup-work", "journal"), "ab") as f:
            f.write(cut)
    c = act(t, "undo_look", "/switch", "/files=faf", "/faf=" + faf)
    but_dl = lambda t: {k: v for k, v in snapshot(t).items() if not k.startswith("packs")}  # (what was fetched stays for the next try)
    check("launcher: the next start undoes the rest: exactly the version before", c == 0 and but_dl(t) == snap, f"exit {c}")

    # A stopped update whose folder has another name when it is opened again (an external drive with another letter, a renamed
    # folder), with a file of the player's among those already moved: all of it still goes back.
    bad = []
    for at in range(1, 20, 3):
        t = fresh(f"moved{at}", packs_="none")
        write(os.path.join(t, "data", "lua", "new.lua"), b"-- the player's\n")
        snap = snapshot(t)
        c = act(t, f"moved{at}", "/update", "/list=" + srv.list, f"/crashat={at}")
        t2 = t + " elsewhere"
        os.rename(t, t2)
        exe = os.path.join(t2, LAUNCHER)
        if not os.path.isfile(exe):
            continue
        c1 = act(t2, f"moved{at}_look", "/switch", "/files=faf", "/faf=" + faf)
        back = {k: v for k, v in snapshot(t2).items() if not k.startswith("packs")} == snap
        c2 = act(t2, f"moved{at}_again", "/update", "/list=" + srv.list)
        if not (c == 99 and c1 == 0 and back and c2 == 0 and is_v(t2, v2) and verified_but_yours(t2)):
            bad.append((at, c, c1, back, c2))
    check("launcher: a stopped update whose folder was moved or renamed: undone all the same, the player's file too", not bad, str(bad))

    # The same with a journal that does not say where the install lay (one of an earlier setup, or a damaged second line).
    bad = []
    for at, line in ((4, b""), (9, b"ro#t\t?\n"), (6, b"root\tQ:\\damaged\n")):
        t = fresh(f"noroot{at}", packs_="none")
        snap = snapshot(t)
        c = act(t, f"noroot{at}", "/update", "/list=" + srv.list, f"/crashat={at}")
        j = os.path.join(t, ".fa-setup-work", "journal")
        lines = open(j, "rb").read().split(b"\n", 2)
        write(j, lines[0] + b"\n" + line + lines[2])
        for t2 in (t, t + " elsewhere"):  # (not moved: read as before; then moved)
            if t2 != t:
                act(t, f"noroot{at}_2", "/update", "/list=" + srv.list, f"/crashat={at}")
                write(j, lines[0] + b"\n" + line + open(j, "rb").read().split(b"\n", 2)[2])
                os.rename(t, t2)
            c1 = act(t2, f"noroot{at}_look", "/switch", "/files=faf", "/faf=" + faf)
            if not (c == 99 and lines[1].startswith(b"root\t") and c1 == 0 and but_dl(t2) == snap):
                bad.append((t2, c, c1, lines[1]))
    check("launcher: a stopped update whose journal does not say where it lay: undone all the same, moved or not", not bad, str(bad))

    # The word that ends a run cannot be written: nothing is touched after that, and the next start has a whole install, the new
    # one if the word is on the drive all the same, the old one if not. And where some of the old files' copies are gone with no
    # word (a drive that lost it after a power cut), the run had finished: the new one, whole.
    bad = []
    for how in ("lost", "kept", "gone"):
        t = fresh("last_" + how, packs_="none")
        snap = snapshot(t)
        os.environ["FAR_SETUP_TEST_JOURNAL"] = "complete|" + ("lost" if how == "gone" else how)
        try:
            c = act(t, "last_" + how, "/update", "/list=" + srv.list)
        finally:
            del os.environ["FAR_SETUP_TEST_JOURNAL"]
        w = os.path.join(t, ".fa-setup-work")
        if how == "gone":
            for n in sorted(n for n in os.listdir(w) if re.fullmatch(r"o\d+", n))[::2]:
                os.remove(os.path.join(w, n))
        c1 = act(t, f"last_{how}_look", "/switch", "/files=faf", "/faf=" + faf)
        now = but_dl(t)
        good = (now == snap) if how == "lost" else is_v(t, v2)
        if not (c == 6 and "could not be written to the drive" in log_text(lg("last_" + how)) and c1 == 0 and good and not os.path.exists(w)):
            bad.append((how, c, c1, good, os.path.exists(w)))
    check("launcher: a run whose last word could not be written: the old version whole, or the new one", not bad, str(bad))

    # Somebody puts a file where an old one has to go back to, before the next start: it is put aside, not in the way for ever.
    bad = []
    for at in (1, 2, 5):
        t = fresh(f"retaken{at}", packs_="none")
        snap = snapshot(t)
        act(t, f"retaken{at}", "/update", "/list=" + srv.list, f"/crashat={at}")
        steps = [l.split(b"\t") for l in open(os.path.join(t, ".fa-setup-work", "journal"), "rb").read().splitlines()]
        gone = [f[2].decode() for f in steps if f[0] == b"backup" and not os.path.exists(f[2].decode())]
        if not gone:
            continue
        write(gone[-1], b"-- put there meanwhile\n")
        rel = os.path.relpath(gone[-1], t)
        c1 = act(t, f"retaken{at}_look", "/switch", "/files=faf", "/faf=" + faf)
        aside = os.path.join(t, "your files", rel)
        kept = os.path.isfile(aside) and open(aside, "rb").read() == b"-- put there meanwhile\n"
        now = {k: v for k, v in but_dl(t).items() if not k.startswith("your files")}
        bad.append((at, rel, c1, kept, now == snap))
    check("launcher: a file put where an old one goes back to is kept aside, and the undoing goes on", bad and all(b[2] == 0 and b[3] and b[4] for b in bad), str(bad))

    # A first install stopped while it still wrote (no file in place yet), then removed: its downloads go too.
    t, flags = os.path.join(inst, "l_early"), os.path.join(L, "early")
    os.makedirs(flags)
    p = subprocess.Popen([setups[1], *std, "/dir=" + t, "/faf=" + faf, "/list=" + srv.list, "/packs=test-maps", "/log=" + lg("early")], env=dict(os.environ, FAR_SETUP_TEST_PAUSE=f"commit|{flags}"))
    for _ in range(600):
        if os.path.exists(os.path.join(flags, "paused-commit")) or p.poll() is not None:
            break
        time.sleep(0.05)
    there = p.poll() is None and os.path.isdir(os.path.join(t, "packs", "download")) and not os.path.exists(os.path.join(t, "setup.json"))
    p.kill()
    p.wait()
    c = run(setups[1], "/uninstall", *std, "/dir=" + t, "/log=" + lg("early_rm"))[0]
    check("launcher: a first install stopped while it wrote: a removal takes its downloads too", there and c == 0 and gone_folder(t), f"{there} exit {c} {sorted(snapshot(t)) if os.path.exists(t) else ''}")

    # A run that has to go back while another program holds a file it had just placed: said, not "nothing was changed"; the
    # next start puts the rest right once the file is let go.
    t = fresh("heldback", packs_="none")
    snap = snapshot(t)
    flags = os.path.join(L, "heldback")
    os.makedirs(flags)
    p = subprocess.Popen([os.path.join(t, LAUNCHER), "/silent", "/update", "/list=" + srv.list, "/log=" + lg("heldback")], env=dict(os.environ, FAR_SETUP_TEST_PAUSE=f"commit-2|{flags}"))
    for _ in range(400):
        if os.path.exists(os.path.join(flags, "paused-commit-2")) or p.poll() is not None:
            break
        time.sleep(0.05)
    placed = [l.split(b"\t")[3].decode() for l in open(os.path.join(t, ".fa-setup-work", "journal"), "rb").read().splitlines() if l.startswith(b"place\t")] if p.poll() is None else []
    held = [open(f, "rb") for f in placed + [os.path.join(t, "setup.json")]]
    write(os.path.join(flags, "go-commit-2"), b"")
    c = p.wait()
    c1 = act(t, "heldback_still", "/switch", "/files=faf", "/faf=" + faf)
    for f in held:
        f.close()
    c2 = act(t, "heldback_free", "/switch", "/files=faf", "/faf=" + faf)
    check("launcher: a run that could not put a held file back says so, and the next start does", len(placed) == 1 and c == 6 and "Some files could not be put back" in log_text(lg("heldback"))
          and "not all of it could be undone" in log_text(lg("heldback_still")) and c1 == 2 and c2 == 0 and but_dl(t) == snap, f"{placed} exits {c} {c1} {c2}")

    # A first install ended hard at its last renames, then removed by the uninstall.exe or the launcher it had put there.
    bad = []
    t = os.path.join(inst, "l_first")
    run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/list=" + srv.list, "/packs=test-maps", "/log=" + lg("first_install"))
    last = re.search(r"commit: (\d+) renames", log_text(lg("first_install")))
    last = int(last.group(1)) if last else 0
    for at in range(last - 4, last + 1):
        t = os.path.join(inst, f"l_first{at}")
        # (with a part, fetched: what was downloaded has to go too)
        c = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/list=" + srv.list, "/packs=test-maps", f"/crashat={at}", "/log=" + lg(f"first{at}"))[0]
        fetched = os.path.isdir(os.path.join(t, "packs", "download"))
        exe = next((e for e in (os.path.join(t, "uninstall.exe"), os.path.join(t, LAUNCHER)) if os.path.isfile(e)), None)
        c2 = run(exe, "/uninstall", *std, "/log=" + lg(f"first{at}_rm"))[0] if exe else run(setups[1], "/uninstall", *std, "/dir=" + t, "/log=" + lg(f"first{at}_rm"))[0]
        if c == 0 or c2 != 0 or not fetched or not (only_program(t, exe, lg(f"first{at}_rm")) if exe else gone_folder(t)):
            bad.append((at, c, c2, fetched, sorted(snapshot(t)) if os.path.exists(t) else ""))
    check(f"launcher: a first install ended hard after each of its last renames of {last}: a removal takes all of it (but itself)", last > 5 and not bad, str(bad))

    # What a removal by the install's own program leaves (it cannot delete itself): the next install takes the folder, replaces
    # the file and asks nothing; the launcher as the one that removed; and only a file that is ours is taken for that.
    for name in ("uninstall.exe", LAUNCHER):
        k = "stays_" + name[:2].lower()
        t = fresh(k, packs_="none")
        c = run(os.path.join(t, name), "/uninstall", *std, "/log=" + lg(k + "_rm"))[0]
        alone = only_program(t, name, lg(k + "_rm")) and os.listdir(t) == [name]
        with open(os.path.join(t, name), "ab") as f:  # (as if of another version: other bytes; its process has ended, nothing holds it)
            f.write(b"another version")
        c2 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(k + "_in"))[0]
        good = "0 foreign file(s) replaced" in log_text(lg(k + "_in")) and is_v(t, v1) and clean(t) and verified(t)
        c3 = run(os.path.join(t, name), "/uninstall", *std, "/log=" + lg(k + "_rm2"))[0]
        good = good and only_program(t, name, lg(k + "_rm2"))
        os.remove(os.path.join(t, name))
        check(f"stays: {name} leaves itself alone and says so, a new install replaces it, and it can be deleted", c == 0 and alone and c2 == 0 and c3 == 0 and good,
              f"exits {c} {c2} {c3}, alone {alone}, good {good}")
        write(os.path.join(t, name), b"MZ" + bytes(9000))
        c4 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(k + "_foreign"))[0]
        check(f"stays: another program named {name} alone in a folder: refused, untouched", c4 not in (0, None) and os.listdir(t) == [name] and os.path.getsize(os.path.join(t, name)) == 9002, f"exit {c4}")
    # The next install over such a file, cancelled while it writes, and ended hard after each of its renames.
    t = os.path.join(inst, "l_stays_cut")
    left = open(setups[1], "rb").read(4 << 20)
    left = left[:min(i.header_offset for i in zipfile.ZipFile(setups[1]).infolist())] + b"another version"
    write(os.path.join(t, "uninstall.exe"), left)
    c = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/cancelafter=100", "/log=" + lg("stays_cancel"))[0]
    check("stays: an install over it that is cancelled leaves it as it was", c == 7 and os.listdir(t) == ["uninstall.exe"] and open(os.path.join(t, "uninstall.exe"), "rb").read() == left, f"exit {c}")
    last = re.search(r"commit: (\d+) renames", log_text(lg("stays_un_in")))
    last, bad = int(last.group(1)) if last else 0, []
    for at in range(1, last + 1):
        t = os.path.join(inst, f"l_stays_cut{at}")
        write(os.path.join(t, "uninstall.exe"), left)
        c = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", f"/crashat={at}", "/log=" + lg(f"stays_cut{at}"))[0]
        c2 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg(f"stays_cut{at}_again"))[0]
        # (and a removal right after the same end, by a setup elsewhere: nothing at all is left)
        t2 = os.path.join(inst, f"l_stays_cutrm{at}")
        write(os.path.join(t2, "uninstall.exe"), left)
        run(setups[1], *std, "/dir=" + t2, "/faf=" + faf, "/packs=none", f"/crashat={at}", "/log=" + lg(f"stays_cutrm{at}"))
        c3 = run(setups[1], "/uninstall", *std, "/dir=" + t2, "/log=" + lg(f"stays_cutrm{at}_rm"))[0]
        if not (c != 0 and c2 == 0 and c3 == 0 and gone_folder(t2) and is_v(t, v1) and clean(t) and verified(t) and
                not any(os.path.exists(os.path.join(t, n)) for n in ("your files", ".fa-setup-old.exe"))):
            bad.append((at, c, c2, c3, os.listdir(t2) if os.path.isdir(t2) else ""))
    check(f"stays: an install over it ended hard after each of its {last} renames: the next one finishes, and a removal takes it all", last > 5 and not bad, str(bad))
    t = os.path.join(inst, "l_stays_aside")
    write(os.path.join(t, "aside", ".fa-setup-old.exe"), left)
    c = run(os.path.join(t, "aside", ".fa-setup-old.exe"), *std, "/dir=" + os.path.join(t, "aside"), "/faf=" + faf, "/packs=none", "/log=" + lg("stays_aside"))[0]
    check("stays: a program moved aside opens as the uninstaller, never as a setup", c == 8 and
          os.listdir(os.path.join(t, "aside")) == [".fa-setup-old.exe"] and os.listdir(t) == ["aside"], f"exit {c}")
    # Under a name of its own beside a whole install (one an earlier run had moved aside): it takes the install and names itself.
    t = fresh("stays_other", packs_="none")
    shutil.copyfile(os.path.join(t, "uninstall.exe"), os.path.join(t, ".fa-setup-old.exe"))
    ctypes.windll.kernel32.SetFileAttributesW(os.path.join(t, ".fa-setup-old.exe"), 2)
    c = run(os.path.join(t, ".fa-setup-old.exe"), *std, "/log=" + lg("stays_other"))[0]
    check("stays: the one moved aside, opened beside a whole install, removes it and names itself", c == 0 and only_program(t, ".fa-setup-old.exe", lg("stays_other")), f"exit {c} {os.listdir(t) if os.path.isdir(t) else ''}")
    t = fresh("stays_mine", packs_="none")
    write(os.path.join(t, "my notes.txt"), b"mine")
    c = run(os.path.join(t, "uninstall.exe"), *std, "/log=" + lg("stays_mine"))[0]
    c2 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("stays_mine_in"))[0]
    check("stays: with a file of the player's beside it the folder is refused as before", c == 0 and c2 != 0 and sorted(os.listdir(t)) == ["my notes.txt", "uninstall.exe"], f"exits {c} {c2}")

    # The player's files put aside stay after a removal, and a new install goes into that folder.
    t = fresh("yours", packs_="none")
    write(os.path.join(t, "data", "lua", "new.lua"), b"-- the player's\n")
    c = act(t, "yours", "/update", "/list=" + srv.list)
    c1 = run(os.path.join(t, "uninstall.exe"), *std, "/log=" + lg("yours_rm"))[0]
    left = sorted(k.replace("\\", "/") for k in snapshot(t)) if os.path.exists(t) else []
    c2 = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("yours_again"))[0]
    check("launcher: the player's file put aside stays after a removal; the folder takes a new install", c == 0 and c1 == 0 and left == ["uninstall.exe", "your files/data/lua/new.lua"] and c2 == 0
          and is_v(t, v1) and open(os.path.join(t, "your files", "data", "lua", "new.lua"), "rb").read() == b"-- the player's\n", f"exits {c} {c1} {c2}, left {left}")

    # A full drive; a cancel, and on from what was fetched.
    t = fresh("full", packs_="none")
    snap = snapshot(t)
    c = act(t, "full", "/update", "/list=" + srv.list, "/testfree=100000")
    left = {k: v for k, v in snapshot(t).items() if not k.startswith("packs")}
    check("launcher: too little room: said before anything is changed", c == 4 and left == snap, f"exit {c}")
    c = act(t, "cancel", "/update", "/list=" + srv.list, "/cancelafter=700000")
    left = {k: v for k, v in snapshot(t).items() if not k.startswith("packs")}
    kept = os.path.isfile(os.path.join(t, "packs", "download", "program-update.bin"))
    total = lambda: sum(int(m.group(1)) for l in srv.lines() if "FARemasteredSetup.exe" in l for m in [re.search(r"sent=(\d+)", l)] if m)
    n0 = total()
    c2 = act(t, "cancel_again", "/update", "/list=" + srv.list)
    check("launcher: a cancel while it downloads changes nothing; the next update finishes", c == 7 and left == snap and kept and c2 == 0 and is_v(t, v2) and clean(t), f"exits {c} {c2}")
    check("launcher: and it goes on from what was fetched", 0 < total() - n0 < sent - 300000, f"{total() - n0} bytes the second time, {sent} for the whole update")
    # An install changed by hand before the update is not kept as a version to go back to.
    t = fresh("byhand", packs_="none")
    write(os.path.join(t, "README.txt"), b"by hand\n")
    c = act(t, "byhand", "/update", "/list=" + srv.list)
    check("launcher: a version changed by hand is updated and not kept, and the reason said", c == 0 and is_v(t, v2) and not os.path.exists(os.path.join(t, "previous"))
          and "is not kept: README.txt was not as it was installed" in log_text(lg("byhand")), f"exit {c}")
    # So deep a folder that a second copy of a file would pass Windows' limit for a path: updated, not kept.
    # (a folder of 175 letters and a file of 79: all of the install fits under Windows' own limit of 259, a second copy does not)
    t = os.path.join(inst, "l_deep", *["d" * 40] * 9)[:175]
    t = t[:-1] + "d" if t.endswith("\\") else t
    c = run(setups[1], *std, "/dir=" + t, "/faf=" + faf, "/packs=none", "/log=" + lg("deep_install"))[0]
    top = max(len(os.path.join(dp, n)) for dp, dn, fn in os.walk(t) for n in fn)
    c2 = act(t, "deep", "/update", "/list=" + srv.list) if c == 0 else -1
    check("launcher: in a very deep folder an update goes through without a kept version", c == 0 and c2 == 0 and is_v(t, v2) and not os.path.exists(os.path.join(t, "previous"))
          and "too deep" in log_text(lg("deep")) and 250 < top < 260, f"exits {c} {c2}, {len(t)} letters, {top}")
    srv.stop()


def pieces_tests(W, base_exe, faf, logs, inst, rb):
    """An update in pieces (2026-12-31, download.cpp PackFetch): of a newer pack only the files that have changed are fetched.
    Two versions of a split pair made by package.py pack; the older list as an earlier release has it, the newer one as
    package.py publish --before writes it. Every result is compared with package.py unpack of the whole new packs."""
    sys.path.insert(0, SIDE_TOOLS)
    import test_packs2 as tp2
    std = ["/silent", "/noregistry", "/noshortcuts"]
    Q = os.path.join(W, "pieces")
    os.makedirs(Q)
    lg = lambda n: os.path.join(Q, n + ".log")
    ping = open(os.path.join(os.environ["SystemRoot"], "System32", "PING.EXE"), "rb").read()
    work, _, _ = tp2.make_world(os.path.join(Q, "world"))
    at = lambda u, *r: os.path.join(work, u, "export", "moho64", *r)
    write(at("XSL0001", "XSL0001_gone.scm"), rb(30000))
    write(at("XSL0001", "XSL0001_kept.scm"), b"this one is copied later on " * 900)
    write(at("XSL0001", "XSL0001_wide.scm"), rb(3 << 20))  # (what an update of the whole would bring again)
    packs, setups, pubs = {}, {}, {}
    for v in (1, 2):
        if v == 2:
            # What the newer version changes: a texture with its full size in the other pack, a model, a new file, a new copy of a
            # file that stays, and one file goes.
            write(at("UEL0001", "textures", "UEL0001_lab_ao.dds"), tp2.dds("BC7", 2048, 2048, seed=511))
            write(at("UAL0001", "UAL0001_lod0.scm"), rb(45000))
            write(at("UAL0001", "UAL0001_new.scm"), rb(12000))
            write(at("UAL0001", "UAL0001_copy.scm"), b"this one is copied later on " * 900)
            os.remove(at("XSL0001", "XSL0001_gone.scm"))
        d = os.path.join(Q, f"packs{v}")
        os.makedirs(d)
        packs[v] = [os.path.join(d, "ut2.fapack"), os.path.join(d, "ut2-hd.fapack")]
        c, out = package("pack", "--kind", "units", "--from", work, "--out", packs[v][0], "--split-top", packs[v][1], "--made", f"2027-01-0{v} 12:00 -0700", "--workers", "2")
        st = os.path.join(Q, f"stage{v}")
        make_stage(st, {"FA Remastered.exe": ping, "README.txt": b"one\n" if v == 1 else b"two\n", "data/lua/whatsnew.lua": b"Entries = {\n}\n"},
                   date=f"2027-01-0{v}", commit=f"abcdef{v:06d}")
        setups[v] = os.path.join(Q, f"v{v}", "FARemasteredSetup.exe")
        os.makedirs(os.path.dirname(setups[v]))
        build_setup.append_payload(base_exe, st, setups[v], W)
        pubs[v] = os.path.join(Q, f"pub{v}")
        before = [] if v == 1 else ["--before", os.path.join(pubs[1], "packs.json"), "--before-url", "http://127.0.0.1:9/v1", "--before-packs", os.path.join(Q, "packs1")]
        c2, out2 = publish("--packs", *packs[v], "--setup", setups[v], "--out", pubs[v], "--part-bytes", str(1 << 20), *before)
        check(f"pieces: version {v} packed and published", c == 0 and c2 == 0, (out + out2).strip()[-300:] if c or c2 else "")
    doc1, doc2 = (json.load(open(os.path.join(pubs[v], "packs.json"), encoding="utf-8")) for v in (1, 2))
    new = {p["name"]: p for p in doc2["packs_now"]}
    plain = lambda p: {k: v for k, v in p.items() if k != "parts"}
    check("pieces: the newer list names the earlier release's packs at that release's address under 'packs', its own under 'packs_now', with about how much has changed",
          [plain(p) for p in doc2["packs"]] == [plain(p) for p in doc1["packs"]] and all(q["url"] == "http://127.0.0.1:9/v1/" + q["name"] for p in doc2["packs"] for q in p["parts"])
          and all(len(p["from"]) == 1 and 0 < p["from"][0]["bytes"] < p["bytes"] for p in new.values()) and "packs_now" not in doc1,
          str({n: (p["from"][0], p["bytes"]) for n, p in new.items()}))
    # (the reference client: the newest packs whole, from the same list)
    ft = os.path.join(Q, "fetched")
    os.makedirs(ft)
    c, out = package("fetch", "--list", os.path.join(pubs[2], "packs.json"), "--into", ft, "--all")
    ref = {}
    for how, n in (("standard", 1), ("full", 2)):
        ref[how] = os.path.join(Q, "ref_" + how)
        os.makedirs(ref[how])
        package("unpack", "--pack", *packs[2][:n], "--into", ref[how])

    def units(t):
        return {k: v for k, v in snapshot(t).items() if k.startswith("units" + os.sep)}

    def records(t):
        r = {}
        for n in sorted(os.listdir(os.path.join(t, "packs"))):
            if n.endswith(".json"):
                r[n] = {k: v for k, v in json.load(open(os.path.join(t, "packs", n), encoding="utf-8")).items()
                        if k not in ("installed", "pack_file", "pack_sha256", "already_full")}
        return r

    is_new = lambda t, how: units(t) == units(ref[how]) and records(t) == records(ref[how]) and not os.path.exists(os.path.join(t, "packs", "download")) and \
        not os.path.exists(os.path.join(t, ".fa-setup-work")) and "missing 0, changed 0, not listed 0, records disagreeing 0" in package("verify", "--folder", t)[1]
    check("pieces: package.py fetch takes the newest packs out of that list", c == 0 and units(ft) == units(ref["full"]), out.strip()[-200:] if c else "")

    def fresh(name, how, v=1):
        t = os.path.join(inst, "q_" + name)
        c, _ = run(setups[v], *std, "/dir=" + t, "/faf=" + faf, "/list=" + os.path.join(pubs[v], "packs.json"), "/packs=ut2", "/textures=" + how, "/log=" + lg(name + "_install"))
        if c:
            check(f"pieces: the install for '{name}'", False, f"exit {c}")
        return t

    def act(t, name, *args):
        return run(os.path.join(t, LAUNCHER), "/silent", *args, "/log=" + lg(name))[0]

    def sent(lines, stem="ut2"):
        return sum(int(m.group(1)) for l in lines if stem in l for m in [re.search(r"sent=(\d+)", l)] if m)

    whole = {"standard": new["ut2"]["bytes"], "full": new["ut2"]["bytes"] + new["ut2-hd"]["bytes"]}
    about = {"standard": new["ut2"]["from"][0]["bytes"], "full": new["ut2"]["from"][0]["bytes"] + new["ut2-hd"]["from"][0]["bytes"]}
    ends = sum(p["head_bytes"] + p["bytes"] - p["tail_at"] for p in new.values())
    # A. The update, standard and full, through redirects.
    for how in ("standard", "full"):
        t = fresh("a_" + how, how)
        srv = PackServer(pubs[2], os.path.join(Q, f"srv_a_{how}.log"), "--redirect")
        c = act(t, "a_" + how, "/update", "/list=" + srv.list)
        got = sent(srv.lines())
        check(f"pieces A ({how} textures): the update is the new packs as unpack makes them (files, records), verifies, nothing left behind", c == 0 and is_new(t, how), f"exit {c}")
        check(f"pieces A ({how} textures): and only what changed was fetched, about what the list says", 0 < got <= about[how] + ends + (600 << 10) and got < whole[how] * 0.7,
              f"{got} bytes of {whole[how]}, the list said {about[how]} and {ends} for the contents")
        n0 = len(srv.lines())
        c = act(t, "a_again_" + how, "/update", "/list=" + srv.list)
        check(f"pieces A ({how} textures): again: nothing to do, only the list is read", c == 0 and "nothing to do" in log_text(lg("a_again_" + how)) and all("packs.json" in l for l in srv.lines()[n0:]), f"exit {c}")
        # B. Files damaged or gone: put right from their own pieces alone.
        u = os.path.join(t, "units")
        hit = [next(os.path.join(r, n) for r, _, ns in os.walk(u) for n in ns if n == w) for w in ("UEL0001_lab_masks.dds", "XSL0001_kept.scm", "UAL0001_copy.scm", "UEL0001_lod1.scm")]
        b = bytearray(open(hit[0], "rb").read())
        b[len(b) // 2] ^= 255
        write(hit[0], bytes(b))
        for h in hit[1:]:
            os.remove(h)
        n0 = len(srv.lines())
        c = act(t, "b_" + how, "/repair", "/list=" + srv.list)
        got = sent(srv.lines()[n0:])
        check(f"pieces B ({how} textures): a damaged file and three that are gone are put right, and only they are fetched", c == 0 and is_new(t, how) and 0 < got < whole[how] * 0.7
              and "4 not as installed" in log_text(lg("b_" + how)), f"exit {c}, {got} bytes of {whole[how]}")
        c = act(t, "back_" + how, "/goback")
        check(f"pieces A ({how} textures): back to the version before: the program's files go back, the newer parts stay", c == 0 and open(os.path.join(t, "README.txt"), "rb").read() == b"one\n"
              and is_new(t, how), f"exit {c}")
        srv.stop()
    # B2. Without a connection, over an install of the version before (GitHub issue 38): a part whose full textures are not among the
    # files beside the setup stays as it is, and its files are named; with them it is the new one. The list's addresses are never asked.
    srv = PackServer(pubs[2], os.path.join(Q, "srv_b2.log"))
    sk = os.path.join(Q, "alone")
    os.makedirs(sk)
    shutil.copy(setups[2], sk)
    doc = json.load(open(os.path.join(pubs[2], "packs.json"), encoding="utf-8"))
    for q in [q for p in doc["packs_now"] for q in p["parts"]]:
        q["url"] = srv.list.rsplit("/", 1)[0] + "/" + q["name"]
    json.dump(doc, open(os.path.join(sk, "packs.json"), "w", encoding="utf-8"))
    alone = lambda t, n, *more: subprocess.run([os.path.join(sk, "FARemasteredSetup.exe"), *std, "/dir=" + t, "/faf=" + faf, "/log=" + lg(n), *more]).returncode
    full, standard = fresh("b2_full", "full"), fresh("b2_standard", "standard")
    was = units(full)
    hd = [q["name"] for q in new["ut2-hd"]["parts"]]
    c = alone(full, "b2_none", "/packs=ut2")
    check("pieces B2: none of the files is there: refused, nothing changed, nothing asked of the net", c == 11 and units(full) == was and not srv.lines(), f"exit {c}")
    for q in new["ut2"]["parts"]:
        shutil.copy(os.path.join(pubs[2], q["name"]), sk)
    for n, more in (("all", ()), ("named", ("/packs=ut2",)), ("offline", ("/offline",))):
        c = alone(full, "b2_" + n, *more)
        check(f"pieces B2 ({n}): only the full textures are missing: refused, they are named, nothing changed, nothing asked of the net",
              c == 11 and units(full) == was and not srv.lines() and all("not beside the setup: " + h in log_text(lg("b2_" + n)) for h in hd), f"exit {c}")
    c = alone(standard, "b2_std", "/packs=ut2")
    check("pieces B2: an install with standard textures gets the new version", c == 0 and is_new(standard, "standard") and not srv.lines(), f"exit {c}")
    c = alone(standard, "b2_std_full", "/packs=ut2", "/textures=full")
    check("pieces B2: full textures asked for that are not there: refused", c == 11 and is_new(standard, "standard") and not srv.lines(), f"exit {c}")
    for h in hd:
        shutil.copy(os.path.join(pubs[2], h), sk)
    c = alone(full, "b2_full", "/packs=ut2")
    check("pieces B2: with them there the full install is the new version, full", c == 0 and is_new(full, "full") and not srv.lines(), f"exit {c}")
    srv.stop()
    # C. Files that are not as the older version left them: one that changes, one that stays, one that goes, one that is new
    # and already there; the update sets every one right.
    t = fresh("c", "full")
    find = lambda w: next(os.path.join(r, n) for r, _, ns in os.walk(os.path.join(t, "units")) for n in ns if n == w)
    for w in ("UAL0001_lod0.scm", "XSL0001_kept.scm", "UEL0001_lab_spec.dds"):
        write(find(w), b"something else")
    write(os.path.join(os.path.dirname(find("UAL0001_lod0.scm")), "UAL0001_new.scm"), b"the player's own")
    srv = PackServer(pubs[2], os.path.join(Q, "srv_c.log"))
    c = act(t, "c", "/update", "/list=" + srv.list)
    yours = [os.path.join(r, n) for r, _, ns in os.walk(t) for n in ns if open(os.path.join(r, n), "rb").read(20) == b"the player's own"]
    check("pieces C: files changed since the install are set right by the update, the player's own file in the way is put aside",
          c == 0 and units(t) == units(ref["full"]) and len(yours) == 1, f"exit {c}, {yours}")
    srv.stop()
    # D. A line that breaks; a Cancel in the middle, then the rest.
    t = fresh("d", "full")
    srv = PackServer(pubs[2], os.path.join(Q, "srv_d.log"), "--redirect", "--drop-after", "150000:2")
    before = snapshot(t)
    c = act(t, "d_cancel", "/update", "/list=" + srv.list, "/cancelafter=" + str(int(os.path.getsize(base_exe) + 900000)))
    here = {k: v for k, v in snapshot(t).items() if not k.startswith(os.path.join("packs", "download"))}
    n0 = len(srv.lines())
    first = sent(srv.lines())
    check("pieces D: a Cancel in the middle of the pieces: the install is as it was, what came is kept", c == 7 and here == before and
          any(n.endswith(".pieces") for n in os.listdir(os.path.join(t, "packs", "download"))), f"exit {c}")
    c = act(t, "d_rest", "/update", "/list=" + srv.list)
    second = sent(srv.lines()[n0:])
    check("pieces D: the next run fetches the rest, over a line that breaks", c == 0 and is_new(t, "full") and first > 0 and second < about["full"] + (600 << 10), f"exit {c}; {first} then {second} bytes")
    srv.stop()
    # E. What comes is wrong: once (fetched again), always (nothing installed).
    changed = [q["name"] for p in new.values() for q in p["parts"]]
    t = fresh("e", "full")
    before = snapshot(t)
    for name, times, want in (("always", "always", 12), ("once", "once", 0)):
        srv = PackServer(pubs[2], os.path.join(Q, f"srv_e_{name}.log"), *[x for q in changed for x in ("--corrupt", q + ":" + times)])
        c = act(t, "e_" + name, "/update", "/list=" + srv.list)
        here = {k: v for k, v in snapshot(t).items() if not k.startswith(os.path.join("packs", "download"))}
        check(f"pieces E: parts that come wrong {name}: " + ("nothing is installed" if want else "fetched again, installed"),
              c == want and (here == before if want else is_new(t, "full")), f"exit {c}; " + log_text(lg("e_" + name)).strip()[-160:])
        srv.stop()
    # F. A server that knows no pieces sends whole parts: the same result.
    t = fresh("f", "full")
    srv = PackServer(pubs[2], os.path.join(Q, "srv_f.log"), "--no-range")
    c = act(t, "f", "/update", "/list=" + srv.list)
    check("pieces F: a server without Range: whole parts are taken, the same result", c == 0 and is_new(t, "full"), f"exit {c}")
    srv.stop()
    # G. A list whose sums for the pieces are wrong, and one that names no pieces: the whole packs, the same result.
    for name, change in (("wrong", lambda p: p.update(tail_sha256="0" * 64)), ("none", lambda p: [p.pop(k) for k in ("head_bytes", "head_sha256", "tail_at", "tail_sha256", "from")]),
                         ("short", lambda p: p.update(tail_at=p["bytes"] - 30, tail_sha256=hashlib.sha256(b"".join(open(os.path.join(pubs[2], q["name"]), "rb").read() for q in p["parts"])[-30:]).hexdigest()))):
        pub = os.path.join(Q, "pub2_" + name)
        os.makedirs(pub)
        for n in os.listdir(pubs[2]):
            if n != "packs.json":
                os.link(os.path.join(pubs[2], n), os.path.join(pub, n))
        d = json.loads(json.dumps(doc2))
        for p in d["packs_now"]:
            change(p)
        write(os.path.join(pub, "packs.json"), json.dumps(d).encode())
        t = fresh("g_" + name, "full")
        c = act(t, "g_" + name, "/update", "/list=" + os.path.join(pub, "packs.json"))
        check(f"pieces G: a list whose pieces are {name}: the whole packs are fetched, the same result", c == 0 and is_new(t, "full") and ("fetched whole" in log_text(lg("g_" + name))) == (name != "none"),
              f"exit {c}")
    # H. Full textures chosen in the same run as the update; standard ones over full.
    lst = "/list=" + os.path.join(pubs[2], "packs.json")
    for name, was, will in (("up", "standard", "full"), ("down", "full", "standard")):
        t = fresh("h_" + name, was)
        c, _ = run(setups[2], *std, "/dir=" + t, "/faf=" + faf, lst, "/packs=ut2", "/textures=" + will, "/log=" + lg("h_" + name))
        check(f"pieces H: the newer setup over the older install, {was} textures made {will}", c == 0 and is_new(t, will), f"exit {c}")
    # I. A fresh install with the newer setup takes the newest packs, whole.
    t = fresh("i", "full", 2)
    check("pieces I: a fresh install with the newer setup has the newest packs", is_new(t, "full"))
    # J. Too little room: said before anything is installed.
    t = fresh("j", "full")
    before = snapshot(t)
    c = act(t, "j", "/update", lst, "/testfree=200000")
    here = {k: v for k, v in snapshot(t).items() if not k.startswith(os.path.join("packs", "download"))}
    check("pieces J: too little room on the drive: refused, nothing changed", c == 4 and here == before, f"exit {c}")
    # L. Parts of the whole packs are here already, from an earlier run: they are used, and nothing stays behind.
    t = fresh("l", "full")
    for p in new.values():
        for q in p["parts"]:
            write(os.path.join(t, "packs", "download", q["name"]), open(os.path.join(pubs[2], q["name"]), "rb").read())
    write(os.path.join(t, "packs", "download", "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
    srv = PackServer(pubs[2], os.path.join(Q, "srv_l.log"))
    c = act(t, "l", "/update", "/list=" + srv.list)
    check("pieces L: the whole packs' parts are here already: none of them is asked for, the same result, nothing left", c == 0 and is_new(t, "full") and not sent(srv.lines()), f"exit {c}, {sent(srv.lines())} bytes")
    t = fresh("l2", "full")
    write(os.path.join(t, "packs", "download", new["ut2"]["parts"][0]["name"] + ".partial"), b"x" * 5000)
    write(os.path.join(t, "packs", "download", "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
    c = act(t, "l2", "/update", "/list=" + srv.list)
    check("pieces L: the beginning of a part is here: the pieces are taken, and it is gone afterwards", c == 0 and is_new(t, "full"), f"exit {c}")
    t = fresh("l3", "full")
    for q in new["ut2"]["parts"]:
        write(os.path.join(t, "packs", "download", q["name"]), open(os.path.join(pubs[2], q["name"]), "rb").read())
    write(os.path.join(t, "packs", "download", "FA Remastered setup work folder.marker"), b"FA Remastered setup: the folder of its downloads\n")
    n0 = len(srv.lines())
    c = act(t, "l3", "/update", "/list=" + srv.list)
    check("pieces L: only the base pack is here whole: its full textures still come in pieces", c == 0 and is_new(t, "full") and sent(srv.lines()[n0:]) < sum(q["bytes"] for q in new["ut2-hd"]["parts"]) // 2, f"exit {c}, {sent(srv.lines()[n0:])} bytes")
    srv.stop()
    # M. An update that was cancelled, then the removal: nothing of it stays, and the folder takes a new install.
    t = fresh("m", "full")
    c = act(t, "m_cancel", "/update", lst, "/cancelafter=" + str(int(os.path.getsize(base_exe) + 900000)))
    left = [n for n in os.listdir(os.path.join(t, "packs", "download"))]
    c2, _ = run(os.path.join(t, "uninstall.exe"), "/uninstall", "/silent", "/noregistry", "/log=" + lg("m_un"))
    gone = not os.path.exists(os.path.join(t, "packs"))
    fresh("m", "full")
    check("pieces M: a cancelled update, then the removal: nothing of it stays, and a new install goes in", c == 7 and any(n.endswith(".pieces") for n in left) and c2 == 0 and gone
          and os.path.isfile(os.path.join(t, "packs", "ut2.json")), f"exits {c} {c2}, {left}")
    # K. A folder of the install that leads elsewhere: nothing is kept or written through it.
    t = fresh("k", "standard")
    away = os.path.join(Q, "away")
    unit = os.path.join(t, "units", "XSL0001")
    if os.path.isdir(unit):
        os.rename(unit, away)
        subprocess.run(["cmd", "/c", "mklink", "/J", unit, away], stdout=subprocess.DEVNULL, check=True)
        before = snapshot(away)
        c = act(t, "k", "/update", lst)
        check("pieces K: a folder of the install that is a junction to elsewhere: refused, what it leads to untouched", c != 0 and snapshot(away) == before, f"exit {c}")
        os.rmdir(unit)
    else:
        check("pieces K: the unit's folder is where the test looks for it", False, str(os.listdir(os.path.join(t, "units"))[:6]))


def real2_run(set_dir, rel_exe, out):
    """The real "fapack 2" packs, measured: units-faf and units-cybran beside the setup (hard links: a second name in
    `out`, never a copy and never a write in the set's folder), first STANDARD, then their hd packs on top (FULL);
    package.py verify after each; the uninstall. The release build without payload (packs only)."""
    std = ["/silent", "/noregistry", "/noshortcuts"]
    os.makedirs(out, exist_ok=True)
    sd = os.path.join(out, "setup")
    os.makedirs(sd, exist_ok=True)
    sx = os.path.join(sd, "FARemasteredSetup.exe")
    shutil.copy(rel_exe, sx)
    names = ["units-faf", "units-faf-hd", "units-cybran", "units-cybran-hd"]
    for n in names:
        dst = os.path.join(sd, n + ".fapack")
        if not os.path.exists(dst):
            os.link(os.path.join(set_dir, n + ".fapack"), dst)
    faf = os.path.join(out, "fake", "FAForever")
    game = os.path.join(out, "fake", "Game")
    write(os.path.join(faf, "bin", "init_faf.lua"), b"-- a fake init_faf.lua\n")
    write(os.path.join(faf, "fa_path.lua"), ('fa_path = "' + game.replace("\\", "/") + '"\n').encode())
    write(os.path.join(faf, "gamedata", "x.nx2"), b"PK\x05\x06" + bytes(18))
    write(os.path.join(game, "gamedata", "units.scd"), b"fake")
    target = os.path.join(out, "FA Remastered")
    if os.path.exists(target):
        shutil.rmtree(target)
    stamp = time.strftime("%H%M%S")
    try:
        for step, packs in (("standard", "units-faf,units-cybran"), ("full", "units-faf-hd,units-cybran-hd")):
            log = os.path.join(out, f"install_{step}_{stamp}.log")
            code, wall, peak, cpu = run_measured([sx, *std, "/dir=" + target, "/faf=" + faf, "/offline", "/packs=" + packs, "/log=" + log])
            lt = log_text(log)
            c, vo = package("verify", "--folder", target)
            m = re.search(r"missing (\d+), changed (\d+), not listed (\d+), records disagreeing (\d+)", vo)
            extra = sorted(re.findall(r"not listed  (.*)", vo))
            good = bool(m) and m.group(1) == "0" and m.group(2) == "0" and m.group(4) == "0" and set(extra) <= {"setup.json", "uninstall.exe"}
            tex = re.findall(r"(units-\w+): textures (\w+) \((\d+) standard, (\d+) full\)", vo)
            check(f"real2 {step}: exit 0; package.py verify: missing 0, changed 0, records agreeing; textures {step} for both base packs",
                  code == 0 and good and len(tex) == 2 and all(t[1] == step for t in tex), f"exit {code}; {tex}; {m.group(0) if m else vo[-200:]}")
            for rx in (r"pack units-\S+: .*", r"filtered files: .*", r"rebuilt: .*", r"commit: .*", r"phases: .*", r"packs held for the install: .*",
                       r"install done: .*"):
                for mm in re.finditer(rx, lt):
                    info(f"real2 {step}: {mm.group(0)}")
            size = sum(os.path.getsize(os.path.join(dp, f)) for dp, dn, fn in os.walk(target) for f in fn)
            info(f"real2 {step}: wall {wall:.1f} s; peak working set {peak / 1048576:.1f} MB; processor {cpu:.1f} s ({cpu / max(wall, 1e-3):.2f} of one core); "
                 f"the folder {size / 1e9:.2f} GB")
        c, _ = run(sx, "/uninstall", *std, "/dir=" + target, "/log=" + os.path.join(out, f"uninstall_{stamp}.log"))
        check("real2: the uninstall leaves nothing", c == 0 and not os.path.exists(target), f"exit {c}")
    finally:
        for n in names:  # (the second names go; the set's files are as they were)
            p = os.path.join(sd, n + ".fapack")
            if os.path.exists(p):
                os.remove(p)


def real_run(pack, setup_exe, out, faf):
    """ONE real-size run: the real map pack published in parts of 256 MiB into `out`, served on 127.0.0.1 through
    302s with every part's first body cut at 100 MB, installed by the setup with its real payload; times, MB/s, the peak
    working set and the processor time of the setup's process, and package.py verify on the result."""
    os.makedirs(out, exist_ok=True)
    pub = os.path.join(out, "release")
    t0 = time.time()
    c, txt = publish("--packs", pack, "--out", pub, "--part-bytes", str(256 << 20))
    pub_s = time.time() - t0
    doc = json.load(open(os.path.join(pub, "packs.json"), encoding="utf-8"))
    p = doc["packs"][0]
    info(f"real: published {p['name']} ({p['bytes']} bytes) in {len(p['parts'])} parts of 256 MiB in {pub_s:.1f} s (exit {c})")
    sd = os.path.join(out, "setup")
    os.makedirs(sd, exist_ok=True)
    sx = os.path.join(sd, "FARemasteredSetup.exe")
    shutil.copy(setup_exe, sx)
    target = os.path.join(out, "FA Remastered")
    if os.path.exists(target):
        shutil.rmtree(target)
    # (each run its own logs: the setup appends to a log, and so does the server)
    stamp = time.strftime("%H%M%S")
    log = os.path.join(out, "install_" + stamp + ".log")
    try:
        srv = PackServer(pub, os.path.join(out, "server_" + stamp + ".log"), "--redirect", "--drop-after", "100000000")
        code, wall, peak, cpu = run_measured([sx, "/silent", "/noregistry", "/noshortcuts", "/dir=" + target, "/faf=" + faf,
                                              "/list=" + srv.list, "/packs=" + p["name"], "/log=" + log])
        lines = srv.lines()
    finally:
        stop_servers()
    lt = log_text(log)
    dl = re.search(r"downloads: (.*)", lt)
    inst = re.search(r"pack " + re.escape(p["name"]) + r": \d+ files, .*", lt)
    pay = re.search(r"payload: .*", lt)
    done = re.search(r"install done: .*", lt)
    resumed = [l for l in lines if "range=bytes=100000000-" in l and "status=206" in l]
    hops = [l for l in lines if "range=bytes=100000000-" in l and "status=302" in l]
    sent = sum(int(m.group(1)) for l in lines for m in [re.search(r"sent=(\d+)", l)] if m and ".fapack." in l and "status=20" in l)
    check(f"real: exit 0; every part's cut body resumed with 'Range: bytes=100000000-' on both hops ({len(resumed)} x 206, {len(hops)} x on the 302)",
          code == 0 and len(resumed) == len(p["parts"]) and len(hops) == len(p["parts"]), f"exit {code}")
    info(f"real: wall {wall:.1f} s for the whole run (list, download, check, install of the program and the pack)")
    info(f"real: {dl.group(1) if dl else '?'}")
    info(f"real: {inst.group(0) if inst else '?'}; {pay.group(0) if pay else '?'}; {done.group(0) if done else '?'}")
    info(f"real: the server sent {sent} bytes of parts for a pack of {p['bytes']} bytes")
    info(f"real: the setup's process: peak working set {peak / 1048576:.1f} MB, processor time {cpu:.1f} s in {wall:.1f} s "
         f"(= {cpu / max(wall, 1e-3):.2f} of one core on average)")
    c2, out2 = package("verify", "--folder", target)
    m = re.search(r"verify .*", out2)
    check("real: package.py verify on the result: missing 0, changed 0 (not listed: only setup.json and uninstall.exe)",
          bool(re.search(r"missing 0, changed 0", out2)) and sorted(re.findall(r"not listed  (.*)", out2)) == ["setup.json", "uninstall.exe"],
          m.group(0)[:260] if m else out2[-200:])
    c3, _ = run(sx, "/uninstall", "/silent", "/noregistry", "/noshortcuts", "/dir=" + target, "/log=" + os.path.join(out, "uninstall.log"))
    check("real: and the uninstall leaves nothing", c3 == 0 and not os.path.exists(target), f"exit {c3}")


# ---- The tests ---------------------------------------------------------------------------------------------------

def main():
    global FAILED, OK
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, help="the release build (build_setup.py's FARemasteredSetup.exe, no payload)")
    ap.add_argument("--test-exe", help="the test build (default: FARemasteredSetup-test.exe beside --exe)")
    ap.add_argument("--work", required=True)
    ap.add_argument("--no-big", action="store_true")
    ap.add_argument("--real-pack", help="instead of the tests: ONE real-size download run of this pack (with --real-setup, --out)")
    ap.add_argument("--real-setup", help="the setup with its real payload, for --real-pack")
    ap.add_argument("--real2-set", help="instead of the tests: the real fapack 2 set's folder (read only): units-faf and units-cybran, standard then full")
    ap.add_argument("--real-faf", default=r"C:\ProgramData\FAForever", help="FAF's folder for --real-pack (read only)")
    ap.add_argument("--review2-only", action="store_true", help="only the second review's cases and the release build's set")
    ap.add_argument("--pack2-only", action="store_true", help="only the fapack 2 cases (base, hd, both, damage, fuzz, downloads)")
    ap.add_argument("--launcher-only", action="store_true", help="only the launcher's cases")
    ap.add_argument("--pieces-only", action="store_true", help="only the updates in pieces")
    ap.add_argument("--rest-only", action="store_true", help="everything that none of the other \"only\" switches runs (test_setup_all.py runs all of them side by side)")
    ap.add_argument("--round4-only", action="store_true", help="only the cases of Chris's first real install (2026-12-04)")
    ap.add_argument("--downloads-only", action="store_true", help="only the download cases (against pack_server.py on 127.0.0.1)")
    ap.add_argument("--safety-only", action="store_true", help="only the three cases of what the setup deletes (safe against an older exe)")
    ap.add_argument("--old-exe", help="also run the safety and review cases against this older exe (without payload), in a folder of "
                                      "their own, to show which of them fail there; they are reported apart and not counted")
    a = ap.parse_args()
    # --exe is the RELEASE build (no test switch); its folder holds the TEST build FARemasteredSetup-test.exe too
    # (build_setup.py makes both). Every case that needs a test switch runs the test build; the release build gets its
    # own smoke set (release_tests) that also shows each test switch does nothing there.
    rel_exe = os.path.abspath(a.exe)
    base_exe = a.test_exe and os.path.abspath(a.test_exe) or os.path.join(os.path.dirname(rel_exe), "FARemasteredSetup-test.exe")
    if not os.path.isfile(base_exe):
        sys.exit("test_setup: the test build " + base_exe + " is missing (build_setup.py makes it beside the release)")
    W = os.path.abspath(a.work)
    if a.real2_set:
        if not os.path.normcase(W).startswith(os.path.normcase(os.path.join(os.environ["LOCALAPPDATA"], "Temp", "ui-op2", "setup"))):
            sys.exit("test_setup: --work must lie under %LOCALAPPDATA%\\Temp\\ui-op2\\setup")
        real2_run(os.path.abspath(a.real2_set), rel_exe, W)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.real_pack:
        if not os.path.normcase(W).startswith(os.path.normcase(os.path.join(os.environ["LOCALAPPDATA"], "Temp", "ui-op2", "setup"))):
            sys.exit("test_setup: --work must lie under %LOCALAPPDATA%\\Temp\\ui-op2\\setup")
        real_run(os.path.abspath(a.real_pack), os.path.abspath(a.real_setup), W, a.real_faf)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if not os.path.normcase(W).startswith(os.path.normcase(os.path.join(os.environ["LOCALAPPDATA"], "Temp", "ui-op2", "setup"))):
        sys.exit("test_setup: --work must lie under %LOCALAPPDATA%\\Temp\\ui-op2\\setup")
    if os.path.exists(W):
        shutil.rmtree(W)
    os.makedirs(W)
    logs = os.path.join(W, "logs")
    inst = os.path.join(W, "installs")
    os.makedirs(logs)
    os.makedirs(inst)
    rnd = random.Random(20261128)
    rb = lambda n: rnd.randbytes(n)

    # What must stay untouched outside the work folder (read only checks).
    key = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\FARemastered"
    def reg_exists():
        try:
            winreg.CloseKey(winreg.OpenKey(winreg.HKEY_CURRENT_USER, key))
            return True
        except OSError:
            return False
    lnk_start = os.path.join(os.environ["APPDATA"], r"Microsoft\Windows\Start Menu\Programs\FA Remastered.lnk")
    lnk_desk = os.path.join(os.environ["USERPROFILE"], "Desktop", "FA Remastered.lnk")
    default_log = os.path.join(os.environ["LOCALAPPDATA"], "Temp", "FARemasteredSetup.log")
    outside_before = (reg_exists(), os.path.exists(lnk_start), os.path.exists(lnk_desk),
                      os.path.getmtime(default_log) if os.path.exists(default_log) else None)

    # The exes themselves (the release and the test build).
    for label, exe in (("exe", rel_exe), ("test exe", base_exe)):
        size = os.path.getsize(exe)
        subsystem, dlls = pe_info(exe)
        with open(exe, "rb") as f:
            f.seek(-16, 2)
            tail = f.read(16)
        check(f"{label}: built without a payload, under 2 MB", tail[:8] != b"FARSETUP" and size < 2 << 20, f"{size} bytes")
        check(f"{label}: GUI subsystem", subsystem == 2, f"subsystem {subsystem}")
        about = open(exe, "rb").read()
        stamp = struct.unpack_from("<I", about, struct.unpack_from("<I", about, 0x3C)[0] + 8)[0]
        check(f"{label}: the header's time is the build's, and the version information is whole", 1767225600 < stamp < os.path.getmtime(exe) + 5 and
              all((w + "\0").encode("utf-16le") in about for w in ("1.3.0.0", "InternalName", "FA Remastered: setup, launcher and uninstaller")), time.ctime(stamp))
        check(f"{label}: imports only Windows' own DLLs", all(re.match(r"^(api-ms-win-.*|kernel32|user32|gdi32|advapi32|shell32|ole32|oleaut32|"
                                                                      r"d2d1|dwrite|windowscodecs|dwmapi|bcrypt|shcore|ucrtbase|msvcrt|ws2_32|ntdll)\.dll$", d) for d in dlls),
              ", ".join(dlls))
        check(f"{label}: d2d1, dwrite, dwmapi, bcrypt and winhttp are NOT imported (loaded from System32 at the start: no DLL planting)",
              not ({"d2d1.dll", "dwrite.dll", "dwmapi.dll", "bcrypt.dll", "winhttp.dll"} & set(dlls)))
    size = os.path.getsize(base_exe)

    # A fake FAF and game, so no test depends on the real installs.
    faf = os.path.join(W, "fake", "FAForever")
    game = os.path.join(W, "fake", "Game")
    write(os.path.join(faf, "bin", "init_faf.lua"), b"-- a fake init_faf.lua\n")
    write(os.path.join(faf, "fa_path.lua"), ('-- fa_path = "C:/not/this/one"\nfa_path = "' + game.replace("\\", "/") + '"\n').encode())
    write(os.path.join(faf, "gamedata", "x.nx2"), b"PK\x05\x06" + bytes(18))
    write(os.path.join(game, "gamedata", "units.scd"), b"fake")
    settings = os.path.join(W, "settings")
    write(os.path.join(settings, "Game.prefs"), b"prefs\n")
    write(os.path.join(settings, "replays", "a.fafreplay"), rb(1000))

    # The stage (package.py program's manifest shape) and the setup with its payload.
    files = {
        "FA Remastered.exe": open(base_exe, "rb").read(),  # (a valid program: a shortcut to random bytes is not saved)
        "dxcompiler.dll": rb(100000),
        "dxcompiler-LICENSE.txt": b"LLVM Release License (test)\n",
        "LICENSE.txt": b"MIT License (test)\n",
        "README.txt": b"FA Remastered (test build)\n",
        "data/lua/x.lua": b"local x = 1\n",
        "data/lua/ui/y.lua": b"return {}\n" * 200,
        "data/fixes/hook/z.lua": b"-- fix\n",
        "data/big.bin": rb(5 << 20),
        "mods/m28-variant/mod_info.lua": b"name = 'test'\n",
        "shaders_shipped/a.dxil": rb(4000),
        "shaders_shipped/b.dxil": rb(5000),
    }
    stage = os.path.join(W, "stage")
    man = make_stage(stage, files)
    write(os.path.join(stage, "install.cfg"), b"faf = C:/somewhere\n")  # (a test stage's own: never shipped)
    dist = os.path.join(W, "dist")
    os.makedirs(dist)
    setup = os.path.join(dist, "FARemasteredSetup.exe")
    build_setup.append_payload(base_exe, stage, setup, W)
    with open(setup, "rb") as f:
        f.seek(-16, 2)
        tail = f.read(16)
    check("payload: appended with its trailer; a stage's install.cfg left out", tail[:8] == b"FARSETUP" and struct.unpack("<Q", tail[8:])[0] == size
          and "install.cfg" not in zipfile.ZipFile(setup).namelist(), f"{os.path.getsize(setup)} bytes, zip at {struct.unpack('<Q', tail[8:])[0]}")

    # ---- Packs made by package.py itself, from small made-up source folders.
    src = os.path.join(W, "src")
    maps_src = os.path.join(src, "maps")
    maps_files = {"TESTMAP/TESTMAP.scmap": rb(200000), "TESTMAP/TESTMAP_save.lua": b"-- save\n" * 300,
                  "TESTMAP/big.bin": rb(20 << 20), "TESTMAP/env/sky.dds": rb(50000)}
    maps_files["TESTMAP/LICENCES.json"] = json.dumps({"files": {rel.split("/", 1)[1]: {"licence": "own", "source": "made up by this test", "original_derived": False}
                                                                for rel in maps_files}}).encode()
    for rel, d in maps_files.items():
        write(os.path.join(maps_src, *rel.split("/")), d)
    units_src = os.path.join(src, "work")
    units_files = {"UEL0101/export/moho64/UEL0101_lod0.scm": rb(120000), "UEL0101/export/moho64/UEL0101_albedo.dds": rb(90000),
                   "URL0101/export/moho64/URL0101_lod0.scm": rb(40000)}
    for rel, d in units_files.items():
        write(os.path.join(units_src, *rel.split("/")), d)
    empty_mods = os.path.join(src, "MODS_empty.json")
    write(empty_mods, json.dumps({"mods": {}}).encode())
    mods_src = os.path.join(src, "work_mods")
    mods_files = {"modA/XAA0001/export/moho64/XAA0001_lod0.scm": rb(30000), "modB/XBB0001/export/moho64/XBB0001_lod0.scm": rb(30000)}
    for rel, d in mods_files.items():
        write(os.path.join(mods_src, *rel.split("/")), d)
    write(os.path.join(mods_src, "MODS.json"), json.dumps({"mods": {
        "modA": {"mod_uid": "uid-a", "units": ["XAA0001"], "owner": "someone A", "notes": "lab notes"},
        "modB": {"mod_uid": "uid-b", "units": ["XBB0001"], "owner": "someone B"}}}).encode())
    made = []
    for args in (["--kind", "maps", "--from", maps_src, "--out", os.path.join(dist, "maps-test.fapack"), "--name", "Maps TESTMAP"],
                 ["--kind", "units", "--from", units_src, "--out", os.path.join(dist, "units-test.fapack"), "--mods-json", empty_mods],
                 ["--kind", "units-mods", "--from", mods_src, "--out", os.path.join(dist, "mods-a.fapack"), "--only", "modA"],
                 ["--kind", "units-mods", "--from", mods_src, "--out", os.path.join(dist, "mods-b.fapack"), "--only", "modB"]):
        c, out = package("pack", *args)
        made.append(c == 0)
        if c:
            info(out.strip().splitlines()[-1])
    check("packs: package.py pack made the four test packs (maps, units, two units-mods)", all(made))
    expect = {}
    for p in ("maps-test", "units-test", "mods-a", "mods-b"):
        listing, pj = pack_listing(os.path.join(dist, p + ".fapack"))
        for e in listing:
            expect[e["path"]] = e
    good_names = ["Maps TESTMAP", "units-test", "mods-a", "mods-b"]
    pub = os.path.join(W, "pub")
    c, out = publish("--packs", *[os.path.join(dist, n + ".fapack") for n in ("maps-test", "units-test", "mods-a", "mods-b")], "--out", pub)
    check("list: package.py publish (the side worktree's) lists the four good packs", c == 0 and os.path.isfile(os.path.join(pub, "packs.json")),
          out.strip().splitlines()[-1][:200] if out.strip() else "")
    shutil.copy(os.path.join(pub, "packs.json"), dist)
    if a.downloads_only:
        ref = os.path.join(W, "ref_unpack")
        os.makedirs(ref)
        for p in ("maps-test", "units-test", "mods-a", "mods-b"):
            package("unpack", "--pack", os.path.join(dist, p + ".fapack"), "--into", ref)
        if a.no_big:
            os.environ["TEST_SETUP_NO_BIG"] = "1"
        download_tests(W, setup, dist, faf, logs, inst, rb)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.round4_only:
        round4_tests(W, setup, base_exe, faf, logs, inst)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.launcher_only:
        launcher_tests(W, base_exe, rel_exe, faf, game, logs, inst, rb)
        stop_servers()
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.pieces_only:
        pieces_tests(W, base_exe, faf, logs, inst, rb)
        stop_servers()
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.pack2_only:
        pack2_tests(W, base_exe, faf, logs, inst)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0
    if a.review2_only:
        stage2 = os.path.join(W, "stage2")
        files2 = dict(files)
        del files2["shaders_shipped/b.dxil"]
        files2["data/lua/new.lua"] = b"-- new in build two\n"
        files2["README.txt"] = b"FA Remastered (test build two)\n"
        make_stage(stage2, files2, date="2026-11-29")
        dist3 = os.path.join(W, "dist3")
        os.makedirs(dist3)
        setup3 = os.path.join(dist3, "FARemasteredSetup.exe")
        build_setup.append_payload(base_exe, stage2, setup3, W)
        review2_tests(W, setup, setup3, dist, faf, logs, inst, rb, files)
        release_tests(W, rel_exe, stage, dist, faf, logs, inst)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0

    # Bad packs in the same format.
    bad_packs = {
        "evil-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "../evil.txt": b"evil"}),
        "abs-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "/abs_evil.txt": b"evil"}),
        "drive-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "C:/drive_evil.txt": b"evil"}),
        "device-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "maps/AUX.txt": b"evil"}),
        "root-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "units/UEL0101/x.scm": b"another kind's folder"}),
        "format-test": dict(kind="maps", files={"maps/ok.txt": b"ok"}, fmt="fapack 9"),  # (fapack 1 and 2 are read since 2026-11-28)
        "badroot-test": dict(kind="maps", files={"maps/ok.txt": b"ok"}, root="units"),
        "badjson-test": dict(kind="maps", files={"maps/ok.txt": b"ok"}, pack_json="{ not json"),
        "nolist-test": dict(kind="maps", files={"maps/ok.txt": b"ok"}, listing=False),
        "unlisted-test": dict(kind="maps", files={"maps/ok.txt": b"ok", "maps/extra.txt": b"x"},
                              listing=[{"path": "maps/ok.txt", "bytes": 2, "sha256": hashlib.sha256(b"ok").hexdigest()}]),
        "missing-test": dict(kind="maps", files={"maps/ok.txt": b"ok"},
                             listing=[{"path": "maps/ok.txt", "bytes": 2, "sha256": hashlib.sha256(b"ok").hexdigest()},
                                      {"path": "maps/gone.txt", "bytes": 1, "sha256": "0" * 64}]),
    }
    for n, kw in bad_packs.items():
        hand_pack(os.path.join(dist, n + ".fapack"), n, **kw)
    whole = open(os.path.join(dist, "maps-test.fapack"), "rb").read()
    open(os.path.join(dist, "cut-test.fapack"), "wb").write(whole[:len(whole) // 2])
    bad_names = list(bad_packs) + ["cut-test"]

    if a.safety_only:
        safety_tests(W, setup, faf, logs, inst, rb)
        print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
        return 1 if FAILED else 0

    # ---- 1. The pictures (twice: the same page drawn twice must be the same picture).
    from PIL import Image
    shots_a, shots_b = os.path.join(W, "shots"), os.path.join(W, "shots_repeat")
    c1, _ = run(rel_exe, "/shot=" + shots_a)  # (the pictures are the release build's own)
    c2, _ = run(rel_exe, "/shot=" + shots_b)
    check("shot: exit 0 twice", c1 == 0 and c2 == 0, f"{c1}, {c2}")
    bad_size, flat, differ = [], [], []
    for s in SHOTS:
        for suffix, wh in (("_960.png", (960, 600)), ("_1920.png", (1920, 1200))):
            pa, pb = os.path.join(shots_a, s + suffix), os.path.join(shots_b, s + suffix)
            if not os.path.exists(pa) or not os.path.exists(pb):
                bad_size.append(s + suffix + " missing")
                continue
            ia, ib = Image.open(pa).convert("RGBA"), Image.open(pb).convert("RGBA")
            if ia.size != wh:
                bad_size.append(f"{s}{suffix} {ia.size}")
            colours = len(set(ia.convert("RGB").resize((240, 150)).getdata()))
            if colours < 200:
                flat.append(f"{s}{suffix} ({colours} colours)")
            if ia.tobytes() != ib.tobytes():
                differ.append(s + suffix)
    strips_ok = all(os.path.exists(os.path.join(shots_a, n)) and Image.open(os.path.join(shots_a, n)).size == (5760, 600) for n in STRIPS)
    odd = []
    for n, wh in ((144, (1440, 900)), (157, (1570, 981))):
        for name in ("options_textures_full", "options_skipped", "launcher_new_version"):
            f = os.path.join(shots_a, f"{name}_scale{n}.png")
            if not os.path.isfile(f) or Image.open(f).size != wh:
                odd.append(os.path.basename(f))
    check("shot: the window at 150 %, and at 200 % on a screen of 1920 x 1080 as large as fits there (157 of 192)", not odd, "; ".join(odd))
    check(f"shot: all {2 * len(SHOTS)} pictures at 960x600 and 1920x1200, and the two 6-frame strips", not bad_size and strips_ok, "; ".join(bad_size))
    check("shot: no picture blank or one flat colour", not flat, "; ".join(flat))
    check("shot: the same page drawn twice is pixel-identical", not differ, "; ".join(differ))
    if strips_ok:
        im = Image.open(os.path.join(shots_a, STRIPS[0])).convert("RGB")
        frames = [im.crop((k * 960, 0, k * 960 + 960, 600)) for k in range(6)]
        check("shot: the 6 transition frames all differ", len(set(f.tobytes() for f in frames)) == 6)
        # The main button stays in its place: in every frame the pixels at its centre are the accent's cyan (no
        # frame where two buttons cross-fade or it slides away).
        cyan = [frames[k].getpixel((736, 543)) for k in range(6)]  # (inside the button, clear of its word)
        check("shot: the main button stays in place through the page change (its body cyan in all 6 frames)",
              all(p[2] > 180 and p[1] > 150 and p[0] < 120 for p in cyan), str(cyan))
    sa = Image.open(os.path.join(shots_a, "options_six_packs_960.png")).convert("RGB")
    sb = Image.open(os.path.join(shots_a, "options_six_packs_scrolled_960.png")).convert("RGB")
    check("shot: six packs scroll (the list differs scrolled, the rest of the page does not)",
          sa.crop((64, 260, 880, 430)).tobytes() != sb.crop((64, 260, 880, 430)).tobytes() and sa.crop((0, 440, 960, 600)).tobytes() == sb.crop((0, 440, 960, 600)).tobytes())
    t = re.search(r"first frame drawn offscreen .*? ([\d.]+) ms after the process started", log_text(os.path.join(shots_a, "shot.log")))
    t2 = re.search(r"first frame drawn offscreen .*? ([\d.]+) ms after the process started", log_text(os.path.join(shots_b, "shot.log")))
    info(f"start to first frame (offscreen, 1440x900, Welcome): {t.group(1) if t else '?'} ms and {t2.group(1) if t2 else '?'} ms "
         "(the on-screen first present is logged by the window too but is not measured here: no window may be shown)")

    # ---- 2. Bad command lines and refusals: nothing is written.
    c, _ = run(setup, "/bogus", "/log=" + os.path.join(logs, "bogus.log"))
    check("args: an unknown option gives exit 1", c == 1, f"exit {c}")
    std = ["/silent", "/noregistry", "/noshortcuts"]
    t_nofaf = os.path.join(inst, "nofaf")
    c, _ = run(setup, *std, "/dir=" + t_nofaf, "/faf=" + os.path.join(W, "fake", "NoFAF"), "/log=" + os.path.join(logs, "nofaf.log"))
    lt = log_text(os.path.join(logs, "nofaf.log"))
    check("faf: FAF missing gives exit 2 and a log line, nothing written", c == 2 and "FAF missing" in lt and not os.path.exists(t_nofaf),
          f"exit {c}; " + (re.search(r"FAF missing.*", lt).group(0) if "FAF missing" in lt else "no log line"))
    # With FAF or without it (Chris, 2026-12-22): the choice, what it needs, and that a second install keeps it.
    no_faf, t_plain = os.path.join(W, "fake", "NoFAF"), os.path.join(inst, "plain")
    slashed = lambda p: p.replace("\\", "/").lower()
    config = lambda: open(os.path.join(t_plain, "install.cfg"), encoding="utf-8").read().lower().split("\n")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/files=plain", "/faf=" + no_faf, "/game=" + no_faf, "/packs=none", "/log=" + os.path.join(logs, "plain_nogame.log"))
    check("without FAF: a named folder without the game gives exit 2, nothing written, no other folder taken", c == 2 and not os.path.exists(t_plain), f"exit {c}")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/files=plain", "/faf=" + no_faf, "/game=" + game, "/packs=none", "/log=" + os.path.join(logs, "plain.log"))
    got = config() if c == 0 else []
    check("without FAF: the game's folder alone is enough; install.cfg keeps the folder and the choice",
          got == ["faf = " + slashed(no_faf), "game = " + slashed(game), "files = plain", ""], f"exit {c}; {got}")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/packs=none", "/log=" + os.path.join(logs, "plain_again.log"))
    check("without FAF: an install over it asks nothing and keeps the choice", c == 0 and config() == got, f"exit {c}; {config()}")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/files=faf", "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "plain_to_faf.log"))
    check("and /files=faf changes it to FAF", c == 0 and config() == ["faf = " + slashed(faf), "files = faf", ""], f"exit {c}; {config()}")
    # (an install of before the choice: a `faf` line, no `files` line; its player has FAF, and is not moved without a word)
    def write_config(text):
        with open(os.path.join(t_plain, "install.cfg"), "w", encoding="utf-8", newline="") as f:
            f.write(text)
        return text
    old = write_config("# an older install\nfaf = " + no_faf.replace("\\", "/") + "\n")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/packs=none", "/log=" + os.path.join(logs, "plain_older.log"))
    check("an older install whose FAF is gone: exit 2 as before, its choice not changed",
          c == 2 and open(os.path.join(t_plain, "install.cfg"), encoding="utf-8").read() == old, f"exit {c}")
    write_config("\ufeffFILES = \"Plain\"\r\ngame=\"" + game + "\"\r\n")
    c, _ = run(setup, *std, "/dir=" + t_plain, "/packs=none", "/log=" + os.path.join(logs, "plain_hand.log"))
    check("a hand-written install.cfg (a mark first, capitals, quotes, no spaces) is read", c == 0 and config()[1:] == got[1:], f"exit {c}; {config()}")
    c, _ = run(setup, *std, "/dir=" + os.path.join(game, "FA Remastered"), "/files=plain", "/faf=" + no_faf, "/game=" + game, "/log=" + os.path.join(logs, "plain_inside.log"))
    check("without FAF: a folder inside the game's folder is refused (exit 3)", c == 3 and not os.path.exists(os.path.join(game, "FA Remastered")), f"exit {c}")
    for name, d in (("game", os.path.join(game, "FA Remastered")), ("FAF", os.path.join(faf, "FA Remastered"))):
        c, _ = run(setup, *std, "/dir=" + d, "/faf=" + faf, "/log=" + os.path.join(logs, f"inside_{name}.log"))
        check(f"target: a folder inside the {name} folder is refused (exit 3), nothing written", c == 3 and not os.path.exists(d), f"exit {c}")
    pf = os.path.join(os.environ.get("ProgramFiles", r"C:\Program Files"), "FA Remastered setup test")
    if ctypes.windll.shell32.IsUserAnAdmin():
        info("Program Files: this test runs elevated, so the refusal is not tested")
    else:
        c, _ = run(setup, *std, "/dir=" + pf, "/faf=" + faf, "/log=" + os.path.join(logs, "programfiles.log"))
        m = re.search(r"refused: (.*)", log_text(os.path.join(logs, "programfiles.log")))
        check("target: Program Files is refused up front when not elevated (exit 3), nothing written", c == 3 and not os.path.exists(pf),
              f"exit {c}; {m.group(1) if m else ''}")
    t_space = os.path.join(inst, "nospace")
    c, _ = run(setup, *std, "/dir=" + t_space, "/faf=" + faf, "/testfree=1000", "/log=" + os.path.join(logs, "nospace.log"))
    check("space: too little free space gives exit 4, nothing written", c == 4 and not os.path.exists(t_space), f"exit {c}")
    for bp in bad_names:
        d = os.path.join(inst, "named_" + bp)
        c, _ = run(setup, *std, "/dir=" + d, "/faf=" + faf, f"/packs=Maps TESTMAP,{bp}", "/log=" + os.path.join(logs, f"named_{bp}.log"))
        why = re.search(r"pack " + re.escape(bp) + r".*?REFUSED: (.*)", log_text(os.path.join(logs, f"named_{bp}.log")))
        check(f"pack {bp}: named on the command line it is refused whole (exit 5), nothing written",
              c == 5 and not os.path.exists(d), f"exit {c}; " + (why.group(1).strip() if why else "?"))
    check("pack: no escaping entry was written anywhere it could land",
          not any(os.path.exists(os.path.join(x, y)) for x in (W, inst, dist, os.path.dirname(W)) for y in ("evil.txt", "abs_evil.txt", "drive_evil.txt"))
          and not os.path.exists("C:\\drive_evil.txt") and not os.path.exists("C:\\abs_evil.txt"))

    # ---- 3. The silent install: payload, the good packs, the setup's own files; the bad packs refused, the good install.
    t1 = os.path.join(inst, "one")
    before = snapshot(W, skip=("installs", "logs"))
    c, secs = run(setup, *std, "/dir=" + t1, "/faf=" + faf, "/packs=all", "/log=" + os.path.join(logs, "one.log"))
    lt = log_text(os.path.join(logs, "one.log"))
    check("install: exit 0 with /packs=all (bad packs beside it are refused and skipped)", c == 0, f"exit {c}, {secs:.2f} s")
    refused = [bp for bp in bad_names if re.search(r"pack " + re.escape(bp) + r"\.fapack: REFUSED", lt)]
    check(f"install: each of the {len(bad_names)} bad packs is named REFUSED in the log", len(refused) == len(bad_names),
          f"{len(refused)}: " + ", ".join(sorted(set(bad_names) - set(refused))))
    wrong = [rel for rel, data in files.items() if not os.path.isfile(os.path.join(t1, *rel.split("/"))) or sha(os.path.join(t1, *rel.split("/"))) != hashlib.sha256(data).hexdigest()]
    check("install: every payload file is there with the right bytes (sha256)", not wrong, ", ".join(wrong))
    check("install: manifest.json is the stage's", os.path.isfile(os.path.join(t1, "manifest.json")) and
          json.load(open(os.path.join(t1, "manifest.json")))["files"] == man["files"])
    cfg = open(os.path.join(t1, "install.cfg"), encoding="utf-8").read() if os.path.exists(os.path.join(t1, "install.cfg")) else ""
    check("install: install.cfg is the setup's own (names the FAF folder with forward slashes), not the stage's", cfg.strip().lower() == ("faf = " + faf.replace("\\", "/") + "\nfiles = faf").lower(), cfg.strip())
    pk_wrong = [p for p, e in expect.items() if p != "units-mods/MODS.json" and
                (not os.path.isfile(os.path.join(t1, *p.split("/"))) or sha(os.path.join(t1, *p.split("/"))) != e["sha256"])]
    check("install: every good pack's file is there with the sha256 its pack-files.json lists", not pk_wrong and len(expect) > 8, ", ".join(pk_wrong))
    recs = {n: json.load(open(os.path.join(t1, "packs", n + ".json"))) for n in good_names if os.path.exists(os.path.join(t1, "packs", n + ".json"))}
    check("install: packs/<pack.json name>.json for each pack (a name with a space too)", sorted(recs) == sorted(good_names), ", ".join(os.listdir(os.path.join(t1, "packs"))))
    mods = json.load(open(os.path.join(t1, "units-mods", "MODS.json"))) if os.path.exists(os.path.join(t1, "units-mods", "MODS.json")) else {}
    check("install: units-mods/MODS.json merges both mods packs (modA and modB, each with its mod_uid)",
          mods.get("mods", {}).get("modA", {}).get("mod_uid") == "uid-a" and mods.get("mods", {}).get("modB", {}).get("mod_uid") == "uid-b", json.dumps(mods)[:200])
    # The same packs unpacked by package.py itself: the records' files must be the same.
    ref = os.path.join(W, "ref_unpack")
    os.makedirs(ref)
    same = True
    for p in ("maps-test", "units-test", "mods-a", "mods-b"):
        c, out = package("unpack", "--pack", os.path.join(dist, p + ".fapack"), "--into", ref)
        same = same and c == 0
    for n in good_names:
        theirs = json.load(open(os.path.join(ref, "packs", n + ".json"))) if os.path.exists(os.path.join(ref, "packs", n + ".json")) else {}
        ours = recs.get(n, {})
        same = same and theirs.get("files") == ours.get("files") and {k: v for k, v in theirs.items() if k not in ("installed", "files")} == \
            {k: v for k, v in ours.items() if k not in ("installed", "files", "pack_file", "pack_sha256")}
    ref_mods = json.load(open(os.path.join(ref, "units-mods", "MODS.json")))
    check("install: each packs/*.json equals package.py unpack's record (files, sizes, sha256, pack.json fields), MODS.json the same mods",
          same and ref_mods.get("mods") == mods.get("mods"))
    c, out = package("verify", "--folder", t1)
    vline = re.search(r"missing (\d+), changed (\d+), not listed (\d+)", out)
    not_listed = sorted(re.findall(r"not listed  (.*)", out))
    check("install: package.py verify finds missing 0, changed 0, not listed 0 (it knows the setup's own setup.json and uninstall.exe)",
          vline and vline.group(1) == "0" and vline.group(2) == "0" and vline.group(3) == "0" and not not_listed,
          (vline.group(0) if vline else out.strip()[-200:]) + "; not listed: " + ", ".join(not_listed))
    un = os.path.join(t1, "uninstall.exe")
    check("install: uninstall.exe is the setup without its payload (byte-equal to the plain exe)",
          os.path.isfile(un) and open(un, "rb").read() == open(base_exe, "rb").read())
    setup_rec = json.load(open(os.path.join(t1, "setup.json")))
    check("install: setup.json records no shortcut and no registry entry, and MODS.json as its own", setup_rec.get("shortcuts") == [] and
          setup_rec.get("registry") is False and "units-mods/MODS.json" in setup_rec.get("files", []))
    leftovers = [d for d in os.listdir(t1) if d.startswith(".fa-setup")]
    check("install: no work folder left behind", not leftovers, ", ".join(leftovers))
    after = snapshot(W, skip=("installs", "logs", "ref_unpack"))
    check("install: nothing written outside the target folder (the work folder's other parts unchanged)", before == after,
          f"{len(set(before) ^ set(after))} paths differ")
    for what, rx in (("payload", r"payload: .*? = (\d+) MB/s"), ("Maps TESTMAP pack (a 20 MB file)", r"pack Maps TESTMAP: .*? = (\d+) MB/s")):
        m = re.search(rx, lt)
        info(f"install speed, {what}: {m.group(0) if m else '?'}")

    # ---- 4. A failure in the middle leaves the folder as it was: a damaged file (CRC), and a file whose sha256 is not
    # the one pack-files.json lists (CRC good), each after 20 MB of another pack.
    dist2 = os.path.join(W, "dist2")
    os.makedirs(dist2)
    shutil.copy(setup, dist2)
    shutil.copy(os.path.join(dist, "maps-test.fapack"), dist2)
    faf_src = os.path.join(src, "faf_base")
    for k in range(3):
        write(os.path.join(faf_src, f"XEL000{k}", "export", "moho64", f"XEL000{k}_lod0.scm"), rb(300000))
    c, out = package("pack", "--kind", "units-faf", "--from", faf_src, "--out", os.path.join(W, "faf-good.fapack"), "--mods-json", empty_mods)
    corrupt = os.path.join(dist2, "corrupt-test.fapack")
    shutil.copy(os.path.join(W, "faf-good.fapack"), corrupt)
    corrupt_stored_entry(corrupt, "units-faf/XEL0002/export/moho64/XEL0002_lod0.scm")
    badsha = os.path.join(dist2, "badsha-test.fapack")
    def spoil(lst):
        lst[-1]["sha256"] = "f" * 64
    rewrite_listing(os.path.join(W, "faf-good.fapack"), badsha, spoil)
    setup2 = os.path.join(dist2, "FARemasteredSetup.exe")
    snap1 = snapshot(t1)
    for n, word in (("corrupt-test", "CRC-32"), ("badsha-test", "sha256")):
        c, _ = run(setup2, *std, "/dir=" + t1, "/faf=" + faf, f"/packs=Maps TESTMAP,{n}", "/log=" + os.path.join(logs, n + ".log"))
        lt = log_text(os.path.join(logs, n + ".log"))
        m = re.search(r"install FAILED.*", lt)
        check(f"rollback ({word}): a bad file mid-run fails the install (exit 6) with a plain line, the folder exactly as before",
              c == 6 and m is not None and word in m.group(0) and snapshot(t1) == snap1 and "rollback complete" in lt, f"exit {c}; {m.group(0) if m else ''}")
    t_fresh = os.path.join(inst, "fresh_fail")
    c, _ = run(setup2, *std, "/dir=" + t_fresh, "/faf=" + faf, "/packs=Maps TESTMAP,corrupt-test", "/log=" + os.path.join(logs, "fresh_fail.log"))
    check("rollback: a failed install into a new folder leaves no folder at all", c == 6 and not os.path.exists(t_fresh), f"exit {c}")

    # ---- 5. Cancel (the same path as the Cancel button), over an install and into a new folder.
    # (100 bytes: the program is unchanged and kept since 2026-12-04, uninstall.exe and the launcher since 12-22, so a run
    # over this install writes only install.cfg and setup.json)
    c, _ = run(setup, *std, "/dir=" + t1, "/faf=" + faf, "/packs=all", "/cancelafter=100", "/log=" + os.path.join(logs, "cancel.log"))
    check("cancel: exit 7 and the existing install is exactly as before", c == 7 and snapshot(t1) == snap1, f"exit {c}")
    t_fc = os.path.join(inst, "fresh_cancel")
    c, _ = run(setup, *std, "/dir=" + t_fc, "/faf=" + faf, "/packs=all", "/cancelafter=8000000", "/log=" + os.path.join(logs, "fresh_cancel.log"))
    check("cancel: into a new folder, nothing is left (not even the folder)", c == 7 and not os.path.exists(t_fc), f"exit {c}")

    # ---- 6. Installing over an install: our files replaced, a foreign file kept, an older file of ours removed.
    os.makedirs(os.path.join(t1, "user"), exist_ok=True)
    open(os.path.join(t1, "my_notes.txt"), "w").write("mine\n")
    open(os.path.join(t1, "data", "lua", "my_mod.lua"), "w").write("-- mine\n")
    open(os.path.join(t1, "data", "lua", "x.lua"), "wb").write(b"changed by hand\n")
    files2 = dict(files)
    del files2["shaders_shipped/b.dxil"]
    files2["data/lua/new.lua"] = b"-- new in build two\n"
    files2["README.txt"] = b"FA Remastered (test build two)\n"
    stage2 = os.path.join(W, "stage2")
    make_stage(stage2, files2, date="2026-11-29")
    dist3 = os.path.join(W, "dist3")
    os.makedirs(dist3)
    setup3 = os.path.join(dist3, "FARemasteredSetup.exe")
    build_setup.append_payload(base_exe, stage2, setup3, W)
    c, _ = run(setup3, *std, "/dir=" + t1, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "over.log"))
    lt = log_text(os.path.join(logs, "over.log"))
    wrong = [rel for rel, data in files2.items() if sha(os.path.join(t1, *rel.split("/"))) != hashlib.sha256(data).hexdigest()]
    check("over: exit 0, every file of build two in place (our changed x.lua replaced)", c == 0 and not wrong, f"exit {c} " + ", ".join(wrong))
    check("over: the foreign files are kept", open(os.path.join(t1, "my_notes.txt")).read() == "mine\n" and
          open(os.path.join(t1, "data", "lua", "my_mod.lua")).read() == "-- mine\n" and os.path.isdir(os.path.join(t1, "user")))
    check("over: the file build two no longer has is removed", not os.path.exists(os.path.join(t1, "shaders_shipped", "b.dxil")))
    check("over: the packs installed before stay (files, records, MODS.json)", all(os.path.isfile(os.path.join(t1, *p.split("/"))) for p in expect) and
          os.path.isfile(os.path.join(t1, "packs", "Maps TESTMAP.json")) and "units-mods/MODS.json" in json.load(open(os.path.join(t1, "setup.json")))["files"])
    check("over: no file of ours is called foreign", "did not write" not in lt)
    t2 = os.path.join(inst, "two")
    c0, _ = run(setup, *std, "/dir=" + t2, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "two_first.log"))
    open(os.path.join(t2, "keep.txt"), "w").write("keep\n")
    open(os.path.join(t2, "data", "lua", "new.lua"), "w").write("-- the player's own, where build two writes\n")
    c, _ = run(setup3, *std, "/dir=" + t2, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "two.log"))
    lt = log_text(os.path.join(logs, "two.log"))
    check("foreign: a file of the player's at a path a newer build writes is replaced and named in the log", c0 == 0 and c == 0 and
          "replacing a file this setup did not write: data/lua/new.lua" in lt and os.path.isfile(os.path.join(t2, "your files", "data", "lua", "new.lua")) and "1 foreign file(s) replaced" in lt, f"exits {c0} {c}")

    # ---- 7. Uninstall: exactly ours, folders only when empty, settings only when asked.
    pictures = os.path.join(settings, "effect pictures")  # (what the program made from the game's own files goes; nothing else there)
    write(os.path.join(pictures, "plain", "textures", "a.dds"), b"DDS " + bytes(28) + b"FA Remastered   " + rb(200))
    write(os.path.join(pictures, "faf", "textures", "a.dds"), b"DDS " + bytes(28) + b"FA Remastered   " + rb(200))
    write(os.path.join(pictures, "faf", "textures", "mine.dds"), b"DDS " + rb(200))
    c, _ = run(setup, "/uninstall", *std, "/dir=" + t1, "/settings=" + settings, "/log=" + os.path.join(logs, "uninstall_one.log"))
    left = sorted(os.path.relpath(os.path.join(dp, n), t1) for dp, dn, fn in os.walk(t1) for n in fn)
    left_dirs = sorted(os.path.relpath(dp, t1) for dp, dn, fn in os.walk(t1))
    check("uninstall: exit 0, only the foreign files are left", c == 0 and left == sorted(["my_notes.txt", os.path.join("data", "lua", "my_mod.lua")]),
          f"exit {c}; left {left}")
    check("uninstall: only folders that still hold something (or were the player's) remain",
          left_dirs == sorted([".", "data", os.path.join("data", "lua"), "user"]), ", ".join(left_dirs))
    check("uninstall: the settings folder stays without /removesettings", os.path.isfile(os.path.join(settings, "Game.prefs")) and
          os.path.isfile(os.path.join(settings, "replays", "a.fafreplay")))
    check("uninstall: the effects' pictures the program made go, the player's own beside them stays",
          [os.path.join(dp, n) for dp, dn, fn in os.walk(pictures) for n in fn] == [os.path.join(pictures, "faf", "textures", "mine.dds")] and
          not os.path.exists(os.path.join(pictures, "plain")))
    settings2 = os.path.join(W, "settings2", "FA Remastered")
    shutil.copytree(settings, settings2)
    un2 = os.path.join(t2, "uninstall.exe")
    c, _ = run(un2, "/silent", "/noregistry", "/noshortcuts", "/settings=" + settings2, "/removesettings", "/log=" + os.path.join(logs, "uninstall_two.log"))
    check("uninstall.exe: exit 0, /removesettings removes the (test) settings folder", c == 0 and not os.path.exists(settings2), f"exit {c}")
    check("uninstall.exe: starts no other program to delete it: its file stays, and no command line is in it", os.path.isfile(un2) and
          not any(w.encode(e) in open(un2, "rb").read() for w in ("cmd.exe", "ping ", "powershell") for e in ("utf-16le", "ascii")))
    check("uninstall.exe: the foreign keep.txt and the player's file kept aside stay, everything of ours is gone",
          os.path.exists(t2) and sorted(os.listdir(t2)) == ["keep.txt", "uninstall.exe", "your files"], ", ".join(os.listdir(t2)) if os.path.exists(t2) else "folder gone")
    # A folder name full of what a command line would read as syntax.
    odd = os.path.join(inst, "odd 100% & ^x !y (z) %PATH%")
    c, _ = run(setup, *std, "/dir=" + odd, "/faf=" + faf, "/packs=none", "/log=" + os.path.join(logs, "odd.log"))
    around = snapshot(W, skip=("logs", os.path.relpath(odd, W)))
    c2, _ = run(os.path.join(odd, "uninstall.exe"), "/silent", "/noregistry", "/noshortcuts", "/settings=" + settings, "/log=" + os.path.join(logs, "odd_uninstall.log"))
    check("uninstall.exe: in a folder named with % & ^ ! ( ) and spaces, it removes all but itself", c == 0 and c2 == 0 and only_program(odd, "uninstall.exe", os.path.join(logs, "odd_uninstall.log")),
          f"install exit {c}, uninstall exit {c2}; {', '.join(os.listdir(odd)) if os.path.isdir(odd) else 'no folder'}")
    after_odd = snapshot(W, skip=("logs", os.path.relpath(odd, W)))
    check("uninstall.exe: the removal touched nothing else (the whole work area outside that folder: names, sizes, sha256)",
          around == after_odd, f"{len(set(around) ^ set(after_odd))} paths differ")
    c, _ = run(setup, "/uninstall", *std, "/dir=" + os.path.join(W, "fake"), "/log=" + os.path.join(logs, "uninstall_none.log"))
    check("uninstall: a folder without an install is refused (exit 8), nothing removed", c == 8 and os.path.isfile(os.path.join(faf, "fa_path.lua")), f"exit {c}")

    # ---- 7b. What the setup deletes: records naming outside files, a junction, foreign shortcuts, the settings folder.
    safety_tests(W, setup, faf, logs, inst, rb)

    # ---- 7c. The independent review's findings, one test each (each fails on the code before the fixes).
    review_tests(W, base_exe, setup, setup3, dist, faf, game, logs, inst, rb, files)

    if not a.rest_only:
        # ---- 7d. The packs from the list: downloads against pack_server.py on 127.0.0.1.
        if a.no_big:
            os.environ["TEST_SETUP_NO_BIG"] = "1"
        download_tests(W, setup, dist, faf, logs, inst, rb)

        # ---- 7e. The second review's findings (journal recovery first), one test each; and the release build's own set.
        review2_tests(W, setup, setup3, dist, faf, logs, inst, rb, files)
        release_tests(W, rel_exe, stage, dist, faf, logs, inst)

        # ---- 7f. "fapack 2": filters, copies, base + hd (standard / full), damage, fuzz, downloads of a split pair.
        pack2_tests(W, base_exe, faf, logs, inst)

        # ---- 7g. Chris's first real install (2026-12-04): titles, the label, "beside the setup", the program kept.
        round4_tests(W, setup, base_exe, faf, logs, inst)

        # ---- 7h. The launcher (2026-12-22).
        launcher_tests(W, base_exe, rel_exe, faf, game, logs, inst, rb)
        pieces_tests(W, base_exe, faf, logs, inst, rb)
        stop_servers()

    # ---- 8. A setup without payload (a development build) installs the packs and its own files only.
    t3 = os.path.join(inst, "nopayload")
    dist4 = os.path.join(W, "dist4")
    os.makedirs(dist4)
    shutil.copy(base_exe, dist4)
    shutil.copy(os.path.join(dist, "units-test.fapack"), dist4)
    c, _ = run(os.path.join(dist4, os.path.basename(base_exe)), *std, "/dir=" + t3, "/faf=" + faf, "/packs=units-test", "/log=" + os.path.join(logs, "nopayload.log"))
    got = sorted(os.listdir(t3)) if os.path.exists(t3) else []
    check("no payload: exit 0, only the pack and the setup's own files", c == 0 and got == [LAUNCHER, "install.cfg", "packs", "setup.json", "uninstall.exe", "units"],
          f"exit {c}; {got}")

    # ---- 9. ZIP64: a pack over 4 GB, sparse on disk.
    if a.no_big:
        info("ZIP64: the big pack was left out (--no-big)")
    else:
        dist5 = os.path.join(W, "dist5")
        os.makedirs(dist5)
        shutil.copy(setup, dist5)
        big = os.path.join(dist5, "big-test.fapack")
        big_size = (4 << 30) + (300 << 20)
        t0 = time.time()
        small, after_data = make_big_sparse_pack(big, big_size)
        made_s = time.time() - t0
        from ctypes import wintypes
        hi = wintypes.DWORD(0)
        ctypes.windll.kernel32.GetCompressedFileSizeW.restype = wintypes.DWORD
        lo = ctypes.windll.kernel32.GetCompressedFileSizeW(big, ctypes.byref(hi))
        info(f"ZIP64 pack: {os.path.getsize(big)} bytes, {(hi.value << 32) | lo} on disk (sparse), made in {made_s:.1f} s")
        with zipfile.ZipFile(big) as z:
            check("zip64: Python's zipfile reads the hand-made pack's directory too", len(z.infolist()) == 5)
        t4 = os.path.join(inst, "big")
        c, secs = run(os.path.join(dist5, "FARemasteredSetup.exe"), *std, "/dir=" + t4, "/faf=" + faf, "/packs=Maps BIG", "/log=" + os.path.join(logs, "big.log"))
        lt = log_text(os.path.join(logs, "big.log"))
        hb = os.path.join(t4, "maps", "BIG", "huge.bin")
        ok = c == 0 and os.path.getsize(hb) == big_size and open(os.path.join(t4, "maps", "BIG", "after", "b.txt"), "rb").read() == after_data and \
            open(os.path.join(t4, "maps", "BIG", "a.txt"), "rb").read() == small
        m = re.search(r"pack Maps BIG: .*", lt)
        check("zip64: a 4.3 GB entry and entries past 4 GB install, sha256 and CRC checked", ok, f"exit {c}, {secs:.1f} s; {m.group(0) if m else ''}")
        c, _ = run(setup, "/uninstall", *std, "/dir=" + t4, "/log=" + os.path.join(logs, "big_uninstall.log"))
        check("zip64: and uninstall again", c == 0 and not os.path.exists(t4), f"exit {c}")
        os.remove(big)

    # ---- The same safety and review cases against an older exe: which of them fail there (reported, not counted).
    if a.old_exe:
        kept_failed, kept_ok = FAILED, OK
        FAILED, OK = [], []
        O = os.path.join(W, "old")
        od, oi, ol = os.path.join(O, "dist"), os.path.join(O, "installs"), os.path.join(O, "logs")
        for d in (od, oi, ol):
            os.makedirs(d)
        old_setup = os.path.join(od, "FARemasteredSetup.exe")
        build_setup.append_payload(os.path.abspath(a.old_exe), stage, old_setup, O)
        od3 = os.path.join(O, "dist3")
        os.makedirs(od3)
        old_setup3 = os.path.join(od3, "FARemasteredSetup.exe")
        build_setup.append_payload(os.path.abspath(a.old_exe), stage2, old_setup3, O)
        for n in os.listdir(dist):
            if n.endswith(".fapack") or n == "packs.json":
                shutil.copy(os.path.join(dist, n), od)
        print("info ---- the safety and review cases against the OLDER exe " + os.path.abspath(a.old_exe) + " (expected to fail) ----", flush=True)
        try:
            safety_tests(O, old_setup, faf, ol, oi, rb)
            review_tests(O, os.path.abspath(a.old_exe), old_setup, old_setup3, od, faf, game, ol, oi, rb, files)
        except Exception as e:
            print(f"info the older exe's run stopped: {type(e).__name__}: {e}", flush=True)
        print(f"info OLDER exe: {len(FAILED)} of {len(FAILED) + len(OK)} cases fail there: " + " | ".join(FAILED), flush=True)
        FAILED, OK = kept_failed, kept_ok

    # ---- What must not have changed outside the work folder.
    outside_after = (reg_exists(), os.path.exists(lnk_start), os.path.exists(lnk_desk),
                     os.path.getmtime(default_log) if os.path.exists(default_log) else None)
    check("outside: no registry entry, no Start menu or Desktop shortcut, the default %TEMP% log untouched", outside_before == outside_after,
          f"{outside_before} -> {outside_after}")
    print(f"TEST done: {len(FAILED)} failed ({len(OK)} ok)")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
