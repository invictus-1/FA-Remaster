#!/usr/bin/env python3
"""build_setup.py - build FARemasteredSetup.exe, the installer, with zig's bundled clang (as ui/build_ui.py does).

    py -X utf8 ui/installer/build_setup.py --out <folder>                    -> <folder>/FARemasteredSetup.exe, no payload
    py -X utf8 ui/installer/build_setup.py --out <folder> --payload <stage>  -> the same with the program's files inside

Both also write <folder>/FARemasteredSetup-test.exe: the same program compiled with -DFAS_TEST_HOOKS (the test switches
/crashat=, /testfree=, /cancelafter=, /cancelin= and the FAR_SETUP_TEST_SHORTCUT_DIRS / _RETRY_WAIT / _STALL /
_TEST_PAUSE variables), without payload, for test_setup.py only. The release exe has none of them. Never ship it.

The program: C++20, Win32 + Direct2D + DirectWrite + WIC + COM shell interfaces, the repository's zlib (inflate only),
statically linked, GUI subsystem, a manifest asking for no administrator rights and per-monitor DPI awareness, and two
icons, launcher.ico and game.ico (make_icon.py).

--payload <stage>: the staged program folder (FA Remastered.exe, data/, ..., manifest.json). Its manifest.json is checked
against the folder first (every file named is there with its size and SHA-256, and the folder holds nothing else), then
the folder is zipped (deflate) and appended to the exe, followed by a 16-byte trailer: b"FARSETUP" and the zip's offset
from the start of the file as a little-endian 64-bit number.

Incremental: an object is compiled again when its source, any header of ui/installer or the compile line changed.
"""
import argparse, concurrent.futures as cf, glob, hashlib, json, os, struct, subprocess, sys, time, zipfile

HERE = os.path.abspath(os.path.dirname(__file__))
UI = os.path.dirname(HERE)
ROOT = os.path.dirname(UI)
ZLIB = os.path.join(ROOT, "third_party", "zlib")
TARGET = "x86_64-windows-gnu"
VERSION = "1.3.0.0"  # the version information's; the release it belongs to (v1.3): package.py takes the release's address from it
# Only DLLs of Windows' KnownDLLs list are imported (and the CRT's API sets, which Windows 10 always takes from
# System32): d2d1, dwrite, dwmapi, bcrypt and winhttp are loaded from System32 at the start (sysdll.cpp), so that a
# same-named DLL beside the setup in a Downloads folder is never loaded.
LIBS = ["-lole32", "-loleaut32", "-luuid", "-lshell32", "-lshcore", "-ladvapi32", "-luser32", "-lgdi32"]


def zig(*args):
    return [sys.executable, "-m", "ziglang", *args]


def git(*args):
    try:
        return subprocess.check_output(["git", "-C", ROOT, *args], text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def compile_all(out, jobs, debug, test_hooks=False):
    # (the test build in its own object folder: every object differs by -DFAS_TEST_HOOKS)
    objdir = os.path.join(out, "obj-test" if test_hooks else "obj")
    os.makedirs(objdir, exist_ok=True)
    common = ["-target", TARGET, "-O2", "-mcpu=x86_64_v2"] + (["-g"] if debug else []) + (["-DFAS_TEST_HOOKS"] if test_hooks else [])
    work = []
    for n in ("adler32", "crc32", "inffast", "inflate", "inftrees", "zutil"):
        work.append((os.path.join(ZLIB, n + ".c"), zig("cc", *common, "-std=c99", "-w", "-I", ZLIB)))
    cxx = ["-std=c++20", "-municode", "-DUNICODE", "-D_UNICODE", "-I", ZLIB, "-Wall", "-Wno-missing-field-initializers"]
    for f in sorted(glob.glob(os.path.join(HERE, "*.cpp"))):
        work.append((f, zig("c++", *common, *cxx)))
    newest_header = max(os.path.getmtime(h) for h in glob.glob(os.path.join(HERE, "*.h")) + [os.path.join(UI, "app", "install_config.h")] + glob.glob(os.path.join(ZLIB, "*.h")))
    flags_path = os.path.join(objdir, "flags.json")
    try:
        kept = json.load(open(flags_path, encoding="utf-8"))
    except (OSError, ValueError):
        kept = {}
    jobs_todo, objs = [], []
    for src, cmd in work:
        obj = os.path.join(objdir, os.path.basename(src) + ".o")
        line = " ".join(cmd[3:]) + " " + src
        objs.append(obj)
        stale = (not os.path.exists(obj) or os.path.getmtime(obj) < max(os.path.getmtime(src), newest_header) or kept.get(obj) != line)
        if stale:
            jobs_todo.append((src, obj, cmd + ["-c", src, "-o", obj], line))
    print(f"build_setup: {len(jobs_todo)} of {len(work)} objects to compile")
    failed = []
    with cf.ThreadPoolExecutor(jobs) as ex:
        futs = {ex.submit(subprocess.run, j[2], capture_output=True, text=True): j for j in jobs_todo}
        for fu in cf.as_completed(futs):
            r, j = fu.result(), futs[fu]
            if r.stderr.strip():
                sys.stderr.write(f"--- {os.path.relpath(j[0], ROOT)}\n{r.stderr}\n")
            if r.returncode != 0:
                failed.append(j[0])
                kept.pop(j[1], None)
            else:
                kept[j[1]] = j[3]
    with open(flags_path, "w", encoding="utf-8") as f:
        json.dump(kept, f, indent=0, sort_keys=True)
    if failed:
        sys.exit(f"build_setup: {len(failed)} file(s) failed")
    return objdir, objs


def make_rc(objdir):
    for name in ("launcher.ico", "game.ico"):  # (made by make_icon.py)
        ico = open(os.path.join(HERE, name), "rb").read()
        copy = os.path.join(objdir, name)
        if not os.path.exists(copy) or open(copy, "rb").read() != ico:
            with open(copy, "wb") as f:
                f.write(ico)
    version = VERSION.replace(".", ",")
    # zig's resource compiler takes paths relative to the .rc file (an absolute one is a BadPathName): the manifest
    # is copied beside it.
    man = open(os.path.join(HERE, "setup.manifest"), "rb").read()
    man_copy = os.path.join(objdir, "setup.manifest")
    if not os.path.exists(man_copy) or open(man_copy, "rb").read() != man:
        with open(man_copy, "wb") as f:
            f.write(man)
    rc = os.path.join(objdir, "setup.rc")
    text = f"""// Written by build_setup.py: the icons (the program's own; the game's, which its shortcut shows), the manifest and the version information.
1 ICON "launcher.ico"
2 ICON "game.ico"
1 24 "setup.manifest"
1 VERSIONINFO
FILEVERSION {version}
PRODUCTVERSION {version}
FILEOS 0x40004
FILETYPE 1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "CompanyName", "FA Remastered"
      VALUE "FileDescription", "FA Remastered: setup, launcher and uninstaller"
      VALUE "FileVersion", "{VERSION}"
      VALUE "InternalName", "FARemasteredSetup"
      VALUE "ProductName", "FA Remastered"
      VALUE "ProductVersion", "{VERSION}"
      VALUE "OriginalFilename", "FARemasteredSetup.exe"
      VALUE "Comments", "https://github.com/invictus-1/FA-Remaster"
      VALUE "LegalCopyright", "MIT License"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
"""
    if not os.path.exists(rc) or open(rc, encoding="utf-8").read() != text:
        with open(rc, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    return rc


def set_build_time(path):
    """The time of the build in the program's header and its debug entry: the linker writes a hash there, which reads as
    a date in another century. (The header's checksum stays 0, "none": the installed launcher is the first part of the
    setup file, and no sum would be right for both.)"""
    with open(path, "rb") as f:
        b = bytearray(f.read())
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    if b[:2] != b"MZ" or b[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", b, pe + 24)[0] != 0x20B:
        sys.exit(f"build_setup: {path} is not a 64-bit program")
    now = struct.pack("<I", int(time.time()))
    b[pe + 8:pe + 12] = now
    rva, size = struct.unpack_from("<II", b, pe + 24 + 112 + 6 * 8)  # the debug directory
    sections = pe + 24 + struct.unpack_from("<H", b, pe + 20)[0]
    for i in range(struct.unpack_from("<H", b, pe + 6)[0]):
        vsize, va, rsize, raw = struct.unpack_from("<IIII", b, sections + 40 * i + 8)
        if size and va <= rva < va + max(vsize, rsize):
            for at in range(raw + rva - va, raw + rva - va + size, 28):
                b[at + 4:at + 8] = now
    with open(path, "wb") as f:
        f.write(b)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def check_stage(stage):
    """The stage's manifest.json against the folder itself; returns the list of files (relative, '/')."""
    man_path = os.path.join(stage, "manifest.json")
    if not os.path.isfile(man_path):
        sys.exit(f"build_setup: {stage} has no manifest.json")
    man = json.load(open(man_path, encoding="utf-8"))
    files = man.get("files")
    if not isinstance(files, list):
        sys.exit("build_setup: manifest.json has no file list")
    named = {}
    total = 0
    for f in files:
        p = f["path"].replace("\\", "/")
        if p.lower() == "manifest.json":
            continue
        full = os.path.join(stage, *p.split("/"))
        if not os.path.isfile(full):
            sys.exit(f"build_setup: the manifest names {p}, which the stage does not hold")
        size = os.path.getsize(full)
        if size != f["bytes"]:
            sys.exit(f"build_setup: {p} is {size} bytes, the manifest says {f['bytes']}")
        if sha256_of(full).lower() != str(f["sha256"]).lower():
            sys.exit(f"build_setup: {p} differs from its manifest SHA-256")
        named[p.lower()] = p
        total += size
    on_disk = []
    for dp, dn, fn in os.walk(stage):
        for n in fn:
            rel = os.path.relpath(os.path.join(dp, n), stage).replace("\\", "/")
            # (install.cfg is written by the setup for each PC: a test stage's copy never ships)
            if rel.lower() == "install.cfg":
                print(f"build_setup: {rel} in the stage is left out (the setup writes it for each PC)")
            elif rel.lower() != "manifest.json":
                on_disk.append(rel)
    extra = [p for p in on_disk if p.lower() not in named]
    if extra:
        sys.exit(f"build_setup: the stage holds {len(extra)} file(s) the manifest does not name, the first {extra[0]}")
    # (ui/tools/package.py program writes "file_count"; "count" in older test stages)
    said = man.get("file_count", man.get("count"))
    if said is not None and said != len(named):
        sys.exit(f"build_setup: manifest file_count {said} but it names {len(named)} files")
    if "bytes" in man and man["bytes"] != total:
        sys.exit(f"build_setup: manifest bytes {man['bytes']} but its files hold {total}")
    print(f"build_setup: stage {stage}: {len(named)} files, {total} bytes, manifest of {man.get('commit_date', man.get('date', '?'))} checked")
    return sorted(named.values())


def append_payload(base_exe, stage, out_exe, objdir):
    files = check_stage(stage)
    zpath = os.path.join(objdir, "payload.zip")
    t0 = time.time()
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as z:
        z.write(os.path.join(stage, "manifest.json"), "manifest.json")
        for rel in files:
            # (videos and pictures are compressed already: stored as they are, which zipread.cpp reads as well)
            stored = rel.lower().endswith((".mp4", ".jpg"))
            z.write(os.path.join(stage, *rel.split("/")), rel, compress_type=zipfile.ZIP_STORED if stored else None)
    exe_size = os.path.getsize(base_exe)
    with open(out_exe + ".tmp", "wb") as o:
        with open(base_exe, "rb") as f:
            o.write(f.read())
        with open(zpath, "rb") as f:
            while True:
                b = f.read(1 << 22)
                if not b:
                    break
                o.write(b)
        o.write(b"FARSETUP" + struct.pack("<Q", exe_size))
    os.replace(out_exe + ".tmp", out_exe)
    os.remove(zpath)
    print(f"build_setup: payload of {len(files) + 1} entries appended in {time.time() - t0:.1f} s; "
          f"{out_exe}: {os.path.getsize(out_exe)} bytes (exe {exe_size})")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="output folder")
    ap.add_argument("--payload", help="a staged program folder with its manifest.json, put inside the exe")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--debug", action="store_true", help="keep debug information (-g)")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)

    def build(test_hooks):
        objdir, objs = compile_all(out, a.jobs, a.debug, test_hooks)
        rc = make_rc(objdir)
        base = os.path.join(objdir, "FARemasteredSetup-nopayload.exe")
        link = zig("c++", "-target", TARGET, "-O2", "-municode", "-Wl,--subsystem,windows", "-static", "-o", base, *objs, rc, *LIBS)
        if not a.debug:
            link.insert(link.index("-o"), "-s")
        r = subprocess.run(link, capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("build_setup: link failed\n" + r.stderr)
        if r.stderr.strip():
            sys.stderr.write(r.stderr)
        set_build_time(base)
        return objdir, base

    # Two programs from one source: the release (FARemasteredSetup.exe) with no test switch at all, and the test build
    # (FARemasteredSetup-test.exe, -DFAS_TEST_HOOKS: /crashat=, /testfree=, /cancelafter=, FAR_SETUP_TEST_SHORTCUT_DIRS,
    # FAR_SETUP_RETRY_WAIT, FAR_SETUP_STALL, FAR_SETUP_TEST_PAUSE) that only the tests run. Never ship the test build.
    tobjdir, tbase = build(True)
    texe = os.path.join(out, "FARemasteredSetup-test.exe")
    with open(tbase, "rb") as f, open(texe + ".tmp", "wb") as o:
        o.write(f.read())
    os.replace(texe + ".tmp", texe)
    print(f"build_setup: {texe}: {os.path.getsize(texe)} bytes, the TEST build (test switches on; never shipped)")
    objdir, base = build(False)
    exe = os.path.join(out, "FARemasteredSetup.exe")
    if a.payload:
        append_payload(base, os.path.abspath(a.payload), exe, objdir)
    else:
        with open(base, "rb") as f, open(exe + ".tmp", "wb") as o:
            o.write(f.read())
        os.replace(exe + ".tmp", exe)
        print(f"build_setup: {exe}: {os.path.getsize(exe)} bytes, no payload")


if __name__ == "__main__":
    main()
