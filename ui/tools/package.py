#!/usr/bin/env python3
"""package.py - the packaging step for FA Remastered's installer (Chris, 2026-11-27: "small installer plus art packs").

Python's standard library only. Six subcommands (publish and fetch at the end):

    py ui/tools/package.py program --out <stage> [--exe <built exe> | --build] [--shaders <folder>] [--dxc <dll>] [--faf <folder>]
        The folder a player gets before any art: the program under the product's name, Microsoft's shader compiler,
        the compiled shaders, our own Lua (data/), our mods (mods/), the engine's licence, a README and a manifest of
        every file. --build builds the program first (build_ui.py --lto --gui into <stage>/../build). --faf writes an
        install.cfg as the installer would (a test stage); without it the installer writes that file.

    py ui/tools/package.py pack --kind maps|units|units-faf|units-mods --from <folder> --out <file>.fapack
                                [--name <text>] [--only <id,id,...>] [--deflate] [--mods-json <MODS.json>]
        One art pack: one zip file (ZIP64, streamed file by file, so a pack of 30 GB never sits in memory), entries
        stored (no compression; --deflate compresses, off by default until compression is decided). At its root
        pack.json (what the pack is) first, the files under the folder the installed program reads them from, and
        pack-files.json (every file's size and sha256) last.

    py ui/tools/package.py unpack --pack <file>.fapack --into <installed folder>
        What the installer does with a pack (a reference and for tests): checks pack.json and every entry's name,
        extracts the files below the folder, checks each against pack-files.json, and writes
        <installed folder>/packs/<pack name>.json (the pack.json and the list of its files, for a later uninstall).

    py ui/tools/package.py verify --folder <stage or installed folder>
        Checks the folder against its manifest.json and the packs/*.json of the packs unpacked into it: files missing,
        files changed (size or sha256) and files no list names.

    py ui/tools/package.py publish --packs <file>.fapack [...] --out <folder> [--part-bytes N] [--base-url URL]
                                   [--title name=Text ...] [--requires name=other,other ...] [--optional name ...]
        Fills a folder with what one GitHub release of the art packs holds (at most 1000 files, each under 2 GiB):
        every pack file <file>.fapack cut into parts <file>.fapack.001, .002, ... (named after the FILE, which must be
        letters, digits, '.', '_', '-': pack.json's name may hold spaces) and the list packs.json (format "fapack-list 1":
        each pack's size, sha256, parts with their sizes, sha256 and addresses). An unchanged pack's parts are not
        written again; nothing in the folder is deleted. NOTHING is uploaded: the upload is a separate, manual step.

    py ui/tools/package.py fetch --list <url or file> --into <installed folder> [--packs name,name | --all]
                                 [--work <folder>] [--keep-parts]
        The reference client, the behaviour the installer copies: reads the list, downloads the parts with resume
        (HTTP Range, across redirects, a few retries), checks each part's size and sha256, then installs the pack by
        reading the zip across its parts (no joined copy) with unpack's checks, every file checked before any is
        written, and the record packs/<pack name>.json (with the pack's sha256: a second fetch says "up to date").
        Exit codes: 0 ok, 2 list unreadable, 3 a part failed, 4 no space, 5 a pack failed its checks.

Where the files go is what ui/app/main.cpp reads beside the program (its `installed` copy, main 85357a7a):
    data/          our own Lua: ui/data (its hook/ is the program's own folder, `ownFolder`), and the engine's script
                   fixes and our AI's scripts, the repository's data/fixes and data/ai (src/sim/sim.cpp
                   FixesHookFolder and src/ai/scripts.cpp look for <program>/data/fixes/hook and <program>/data/ai)
    mods/<name>/   our mods (modCandidates: <program>/mods/m28-variant/mod_info.lua; fixCandidates: <program>/mods/
                   ultra-shields-fix/mod_info.lua)
    shaders_shipped/  the compiled shaders (main.cpp: <program>/shaders_shipped)
    maps/ units/ units-faf/ units-mods/   the art packs' folders (--maps, --remasters, --remasters-faf, --remasters-mods;
                   units-mods/MODS.json names each mod's folder and mod_uid: GameSession::MountModRemasters)

What never goes into a package: anything of the original game's or of FAF's files; the private faction (a folder or a
unit named "mitsurugi", or listed under it in MODS.json); the remasters of other people's mods that MODS.json marks
"NEVER ships"; tests, object files and debug files.
"""
import argparse, bisect, datetime, fnmatch, hashlib, http.client, json, os, re, shutil, struct, subprocess, sys, time
import urllib.parse, zipfile

TOOLS = os.path.abspath(os.path.dirname(__file__))
UI = os.path.dirname(TOOLS)
ROOT = os.path.dirname(UI)

PRODUCT_EXE = "FA Remastered.exe"
CHUNK = 4 * 1024 * 1024  # (the size of each read and write while copying, packing and hashing)
PRIVATE = "mitsurugi"    # (Chris's own faction: never in any package)

# The LICENSE file of M28AI v326 as maudlin27 ships it (the copy in the lab's offline/vault/mods/M28AI, checked
# 2026-11-28): the sha256 of its text with its line ends as LF, so that git's CRLF checkout of the same text passes.
# A later M28 version with another LICENSE text needs this number changed, after a look at the new text.
M28_LICENSE_SHA256_LF = "e5df618c0aace116e8e37ed68c9ccf5020c68ac70395f40597072589a2ec3114"
M28_ORIGINAL_URL = "github.com/maudlin27/M28AI"

# The kinds of art pack and the folder each one's files go under in the installed folder.
KINDS = {"maps": "maps", "units": "units", "units-faf": "units-faf", "units-mods": "units-mods"}

# Files and folders that are never packed or staged: notes, scripts and their caches, editors' backups, object files.
SKIP_NAMES = {"__pycache__", "Thumbs.db", "desktop.ini", ".DS_Store"}
SKIP_PATTERNS = ["*.pyc", "*.py", "*.md", "*.blend", "*.blend1", "*.pdb", "*.o", "*.obj", "*.ilk", "*.tmp",
                 "*.bak", "*.bak_*"]  # (the art pipeline's backups: 96 files, 175 MB in the units of 2026-11-28)


def say(text):
    print("package: " + text, flush=True)


def fail(text):
    sys.exit("package: REFUSED: " + text)


def skipped(name):
    return name in SKIP_NAMES or any(fnmatch.fnmatch(name.lower(), p) for p in SKIP_PATTERNS)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(CHUNK)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def git(*args):
    return subprocess.run(["git", "-C", ROOT, *args], capture_output=True, text=True, check=True).stdout


def commit_info():
    """The repository's commit (12 letters, "-dirty" when tracked files differ from it) and that commit's date."""
    try:
        rev = git("rev-parse", "--short=12", "HEAD").strip()
        dirty = git("status", "--porcelain", "--untracked-files=no").strip()
        date = git("log", "-1", "--format=%cs").strip()
        return rev + ("-dirty" if dirty else ""), date
    except (OSError, subprocess.CalledProcessError):
        return "unknown", ""


def now_text():
    # (the PC's clock, as every date the lab writes)
    return datetime.datetime.now().astimezone().strftime("%Y-%m-%d %H:%M %z")


def tracked_files(folder):
    """The files git tracks below a folder of the repository, as paths relative to that folder (the checkout's
    copies; a stray file in the folder is not staged)."""
    rel = os.path.relpath(folder, ROOT).replace(os.sep, "/")
    out = git("ls-files", "-z", "--", rel)
    files = []
    for p in out.split("\0"):
        if p:
            files.append(p[len(rel) + 1:])
    return sorted(files)


def pe_subsystem(path):
    """The Subsystem field of a Windows program's PE header: 2 = GUI (no console), 3 = console."""
    with open(path, "rb") as f:
        head = f.read(4096)
    pe = struct.unpack_from("<I", head, 0x3C)[0]
    if head[pe:pe + 4] != b"PE\0\0":
        return None
    return struct.unpack_from("<H", head, pe + 24 + 68)[0]


def exe_stamp(path):
    """The build stamp the program carries (src/core/build_stamp.cpp: "<commit>, moho64ui, x86-64-v2[, LTO]"), or None."""
    with open(path, "rb") as f:
        data = f.read()
    m = re.search(rb"([0-9a-f]{7,40}(?:-dirty)?|unknown), moho64ui, x86-64-v2(, LTO)?", data)
    return m.group(0).decode("ascii") if m else None


def copy_file(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)


def walk_files(top):
    """Every file below a folder, as paths relative to it with "/", skipping SKIP_NAMES / SKIP_PATTERNS, sorted."""
    found = []
    for base, dirs, files in os.walk(top):
        dirs[:] = sorted(d for d in dirs if not skipped(d))
        for name in sorted(files):
            if not skipped(name):
                found.append(os.path.relpath(os.path.join(base, name), top).replace(os.sep, "/"))
    return found


# ---- program ------------------------------------------------------------------------------------------------------

def check_m28(folder):
    """The rules for the bundled M28AI variant (CLAUDE.md, "M28AI's license"): M28's LICENSE unchanged, and a README
    that credits maudlin27 and links the original repository. Refuses to package otherwise."""
    lic = os.path.join(folder, "LICENSE")
    if not os.path.isfile(lic):
        fail(f"{folder} has no LICENSE (M28AI's own licence must ship with the variant, unchanged)")
    with open(lic, "rb") as f:
        text = f.read().replace(b"\r\n", b"\n")
    if hashlib.sha256(text).hexdigest() != M28_LICENSE_SHA256_LF:
        fail(f"{lic} is not M28AI v326's LICENSE as maudlin27 ships it (sha256 of its LF text "
             f"{hashlib.sha256(text).hexdigest()}, expected {M28_LICENSE_SHA256_LF})")
    readme = next((os.path.join(folder, n) for n in ("README.md", "README.txt", "README") if os.path.isfile(os.path.join(folder, n))), None)
    if not readme:
        fail(f"{folder} has no README crediting maudlin27")
    with open(readme, encoding="utf-8", errors="replace") as f:
        words = f.read()
    if "maudlin27" not in words:
        fail(f"{readme} does not credit maudlin27")
    if M28_ORIGINAL_URL not in words:
        fail(f"{readme} does not link the original repository ({M28_ORIGINAL_URL})")
    if "CC BY-NC-SA 4.0" not in words:
        fail(f"{readme} does not say the variant is under CC BY-NC-SA 4.0")
    say(f"mods/m28-variant: M28AI's LICENSE unchanged (v326's text), its README credits maudlin27 and links {M28_ORIGINAL_URL}")


def readme_text(commit, date, made, stamp):
    lines = [
        "FA Remastered",
        "=============",
        "",
        "FA Remastered is a new, open-source 64-bit engine for Supreme Commander: Forged Alliance, with a",
        "rebuilt renderer and interface. It runs the game's own data, scripts and mods: it is NOT the game.",
        "",
        "What it needs",
        "-------------",
        "Forged Alliance and Forged Alliance Forever (FAF, faforever.com) installed on this PC, FAF started at",
        "least once so that it has fetched its game files. FA Remastered READS them where they are and never",
        "writes, moves or deletes any of their files. Nothing of the original game's files or of FAF's is in this",
        "folder. The file install.cfg beside the program names the FAF folder (the installer writes it).",
        "",
        "What is in this folder",
        "----------------------",
        "  FA Remastered.exe   the program",
        "  dxcompiler.dll      Microsoft's DirectX Shader Compiler, which the program needs to draw; its",
        "                      licence is dxcompiler-LICENSE.txt",
        "  shaders_shipped\\    shaders compiled in advance, so that the first start is quick",
        "  data\\               the program's own scripts",
        "  mods\\               mods that come with it (see Licences below)",
        "  maps\\, units\\, ...  our remastered maps and units, from the art packs, when they are installed",
        "  manifest.json       every file of this folder with its size and checksum",
        "",
        "Settings, logs and replays",
        "--------------------------",
        "In your own folder %LOCALAPPDATA%\\FA Remastered (for example",
        "C:\\Users\\<you>\\AppData\\Local\\FA Remastered): the settings (Game.prefs), the logs (logs\\) and the",
        "replays. Forged Alliance's own settings are never touched.",
        "",
        "Licences",
        "--------",
        "  The engine, renderer and interface (FA Remastered.exe and data\\) are under the MIT licence:",
        "  LICENSE.txt in this folder.",
        "",
        "  mods\\m28-variant is a modified version of M28AI by maudlin27 (https://github.com/maudlin27/M28AI),",
        "  bundled as a separate component. It is NOT under the MIT licence: M28AI and our changes to it are under",
        "  CC BY-NC-SA 4.0 (Attribution-NonCommercial-ShareAlike 4.0 International), non-commercial only. Its",
        "  own licence is in mods\\m28-variant\\LICENSE and its README in mods\\m28-variant\\README.md. Some of its",
        "  files hold other authors' code under their own terms, as their headers say.",
        "",
        "  dxcompiler.dll, Microsoft's DirectX Shader Compiler, is under the LLVM Release License (University of",
        "  Illinois/NCSA Open Source License): dxcompiler-LICENSE.txt in this folder.",
        "",
        "  mods\\ultra-shields-fix is our fix for FreyaGroup's Ultra Shields mod; it holds none of that mod's",
        "  files and does nothing unless that mod is installed and enabled.",
        "",
        "  The game Supreme Commander: Forged Alliance and FAF's files belong to their owners and are not part",
        "  of FA Remastered.",
        "",
        "This build",
        "----------",
        f"  commit   {commit}" + (f" ({date})" if date else ""),
        f"  program  {stamp or 'no build stamp found in the program'}",
        f"  packaged {made}",
        "",
        "FA Remastered is a for-fun project. It is not affiliated with the game's makers or publishers, or with",
        "the FAF project.",
        "",
    ]
    return "\r\n".join(lines)


def write_manifest(stage, commit, date, made, extra):
    files = []
    total = 0
    for rel in walk_all(stage):
        if rel in ("manifest.json", "install.cfg"):  # (itself, and the installer's own file for this PC)
            continue
        p = os.path.join(stage, rel)
        size = os.path.getsize(p)
        total += size
        files.append({"path": rel, "bytes": size, "sha256": sha256_of(p)})
    man = {"product": "FA Remastered", "commit": commit, "commit_date": date, "made": made, **extra,
           "file_count": len(files), "bytes": total, "files": files}
    with open(os.path.join(stage, "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(man, f, indent=1)
    return len(files), total


def walk_all(top):
    """Every file below a folder (nothing skipped), relative with "/", sorted."""
    found = []
    for base, dirs, files in os.walk(top):
        dirs.sort()
        for name in sorted(files):
            found.append(os.path.relpath(os.path.join(base, name), top).replace(os.sep, "/"))
    return found


def cmd_program(a):
    stage = os.path.abspath(a.out)
    if os.path.exists(stage) and os.listdir(stage):
        fail(f"{stage} is not empty: give an empty or new folder (nothing in it is deleted for you)")
    if bool(a.exe) == bool(a.build):
        fail("give either --exe <built exe> or --build")
    commit, date = commit_info()
    made = now_text()
    t0 = time.time()
    # The program: built here (build_ui.py --lto --gui into <stage>/../build), or the one given.
    if a.build:
        out = os.path.join(os.path.dirname(stage), "build")
        say(f"building: build_ui.py --lto --gui --out {out}")
        r = subprocess.run([sys.executable, "-X", "utf8", os.path.join(UI, "build_ui.py"), "--lto", "--gui", "--out", out])
        if r.returncode != 0:
            fail("the build failed")
        exe = os.path.join(out, "moho64ui.exe")
    else:
        exe = os.path.abspath(a.exe)
    if not os.path.isfile(exe):
        fail(f"no program at {exe}")
    sub = pe_subsystem(exe)
    if sub != 2:
        say(f"WARNING: {exe} is not a GUI-subsystem program (PE Subsystem {sub}): a player's start opens a console window; "
            "the packaged build is build_ui.py --lto --gui")
    stamp = exe_stamp(exe)
    if stamp and not stamp.startswith(commit.split("-")[0]):
        say(f"WARNING: the program's build stamp ({stamp}) is not this checkout's commit ({commit}): data/ and mods/ come "
            "from the checkout")
    # Microsoft's shader compiler: the program does not start without it (main.cpp, ShaderCompilerReady). It ships with
    # its licence beside it (the LLVM Release License, University of Illinois/NCSA, kept in the repository): no
    # package without that text. Both are checked before anything is written.
    dxc = os.path.abspath(a.dxc) if a.dxc else os.path.join(os.path.dirname(exe), "dxcompiler.dll")
    if not os.path.isfile(dxc):
        fail(f"no dxcompiler.dll at {dxc} (--dxc names it): the program does not start without it")
    dxc_licence = os.path.join(ROOT, "render", "third_party", "dxc", "LICENSE-LLVM.txt")
    if not os.path.isfile(dxc_licence):
        fail(f"no licence for dxcompiler.dll at {dxc_licence}: it may not ship without it")
    os.makedirs(stage, exist_ok=True)
    copy_file(exe, os.path.join(stage, PRODUCT_EXE))
    copy_file(dxc, os.path.join(stage, "dxcompiler.dll"))
    copy_file(dxc_licence, os.path.join(stage, "dxcompiler-LICENSE.txt"))
    # The compiled shaders.
    if a.shaders:
        src = os.path.abspath(a.shaders)
        if not os.path.isdir(src):
            fail(f"--shaders {src}: no such folder")
        n = 0
        for rel in walk_files(src):
            copy_file(os.path.join(src, rel), os.path.join(stage, "shaders_shipped", rel))
            n += 1
        say(f"shaders_shipped: {n} files from {src}")
    else:
        say("WARNING: no --shaders: shaders_shipped is left out, and a player's first start compiles every shader "
            "(minutes before a moving picture)")
    # Our own Lua: ui/data whole, and the engine's fixes and our AI's scripts beside it (the repository's data/fixes and
    # data/ai: the program looks for them at <program>/data/fixes and <program>/data/ai).
    data_sources = [(os.path.join(UI, "data"), "data")] + [(os.path.join(ROOT, "data", d), "data/" + d) for d in ("fixes", "ai")]
    staged = {}
    for src, at in data_sources:
        if not os.path.isdir(src):
            fail(f"{src} is missing")
        for rel in tracked_files(src):
            if skipped(os.path.basename(rel)) or "/tests/" in "/" + rel:
                continue
            dst = at + "/" + rel
            if dst.lower() in staged:
                fail(f"{dst} comes from both {staged[dst.lower()]} and {src}")
            staged[dst.lower()] = src
            copy_file(os.path.join(src, rel), os.path.join(stage, dst))
    say(f"data: {len(staged)} files (ui/data, data/fixes, data/ai)")
    # Our mods, each folder of the repository's mods/ with its own files.
    mods = os.path.join(ROOT, "mods")
    for name in sorted(os.listdir(mods)):
        src = os.path.join(mods, name)
        if not os.path.isdir(src):
            continue
        if PRIVATE in name.lower():
            fail(f"mods/{name}: the private faction never goes into a package")
        if name == "m28-variant":
            check_m28(src)
        n = 0
        for rel in tracked_files(src):
            if "/tests/" in "/" + rel or os.path.splitext(rel)[1].lower() in (".pdb", ".o", ".obj"):
                continue
            copy_file(os.path.join(src, rel), os.path.join(stage, "mods", name, rel))
            n += 1
        say(f"mods/{name}: {n} files")
    if not os.path.isfile(os.path.join(stage, "mods", "m28-variant", "mod_info.lua")):
        fail("mods/m28-variant was not staged")
    # The engine's licence and our README.
    lic = os.path.join(ROOT, "LICENSE")
    if not os.path.isfile(lic):
        fail(f"no licence at {lic}")
    with open(lic, "rb") as f:
        head = f.read(200)
    if b"MIT License" not in head:
        fail(f"{lic} does not begin as the MIT licence")
    copy_file(lic, os.path.join(stage, "LICENSE.txt"))
    with open(os.path.join(stage, "README.txt"), "w", encoding="utf-8", newline="") as f:
        f.write(readme_text(commit, date, made, stamp))
    # The installer's own file, for a test stage only.
    if a.faf:
        faf = a.faf.replace("\\", "/").rstrip("/")
        if not (os.path.isfile(os.path.join(faf, "bin", "init_faf.lua")) and os.path.isfile(os.path.join(faf, "fa_path.lua"))):
            say(f"WARNING: --faf {faf}: no bin/init_faf.lua and fa_path.lua there; the program will say FAF is missing")
        with open(os.path.join(stage, "install.cfg"), "w", encoding="utf-8", newline="") as f:
            f.write("# written by package.py --faf (a test stage); the installer writes this file for a player\r\nfaf = " + faf + "\r\n")
    n, total = write_manifest(stage, commit, date, made, {"program_stamp": stamp, "pe_subsystem": sub})
    say(f"staged {stage}: {n} files, {total / 1e6:.1f} MB, in {time.time() - t0:.1f} s (manifest.json)")


# ---- pack ---------------------------------------------------------------------------------------------------------

def read_mods_json(path):
    if not path or not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def mods_json_units(mods_json):
    """Every unit id MODS.json names under a mod (other people's mods and the private faction), upper case -> mod keys."""
    ids = {}
    for key, mod in (mods_json or {}).get("mods", {}).items():
        for u in mod.get("units", []):
            ids.setdefault(u.upper(), []).append(key)
    return ids


def has_hold(folder):
    return os.path.isdir(folder) and any(n.lower() == "hold" for n in os.listdir(folder))


def is_private_unit(unit_folder):
    """A unit of the private faction by its own notes (unit.json names it), whatever MODS.json says."""
    p = os.path.join(unit_folder, "unit.json")
    if os.path.isfile(p):
        with open(p, encoding="utf-8", errors="replace") as f:
            if PRIVATE in f.read().lower():
                return True
    return PRIVATE in os.path.basename(unit_folder).lower()


def unit_entries(root_from, arc_root, only, refused_ids, notes):
    """The files of every unit folder below root_from: (source path, name in the pack); and the ids packed."""
    out, ids, shared = [], [], []
    names = sorted(n for n in os.listdir(root_from) if os.path.isdir(os.path.join(root_from, n)))
    if only:
        missing = [o for o in only if o.lower() not in {n.lower() for n in names}]
        if missing:
            fail(f"--only names what is not in {root_from}: {', '.join(missing)}")
        names = [n for n in names if n.lower() in {o.lower() for o in only}]
    for name in names:
        folder = os.path.join(root_from, name)
        moho = os.path.join(folder, "export", "moho64")
        if PRIVATE in name.lower() or is_private_unit(folder):
            if only:
                fail(f"{name} is the private faction's: never in any package")
            notes.append(f"left out {name}: the private faction's (never in any package)")
            continue
        if name.upper() in refused_ids:
            if only:
                fail(f"{name} is a remaster of a mod unit ({', '.join(refused_ids[name.upper()])} in MODS.json), which never ships")
            notes.append(f"left out {name}: MODS.json lists it under {', '.join(refused_ids[name.upper()])}")
            continue
        if not os.path.isdir(moho):
            notes.append(f"left out {name}: no export/moho64")
            continue
        if has_hold(folder) or has_hold(moho):
            notes.append(f"left out {name}: a HOLD file")
            continue
        files = os.listdir(moho)
        if not name.startswith("_") and not any(f.lower() == name.lower() + "_lod0.scm" for f in files):
            notes.append(f"left out {name}: no {name}_lod0.scm (the renderer would not mount it)")
            continue
        for rel in walk_files(moho):
            out.append((os.path.join(moho, rel), f"{arc_root}/{name}/export/moho64/{rel}"))
        (shared if name.startswith("_") else ids).append(name)
    return out, ids, shared


def cmd_pack(a):
    kind = a.kind
    src = os.path.abspath(getattr(a, "from"))
    if not os.path.isdir(src):
        fail(f"--from {src}: no such folder")
    if PRIVATE in src.lower().replace("\\", "/"):
        fail(f"--from {src}: the private faction's folder never goes into any package")
    only = [o.strip() for o in (a.only or "").split(",") if o.strip()]
    if any(PRIVATE in o.lower() for o in only):
        fail("--only names the private faction: never in any package")
    arc_root = KINDS[kind]
    commit, date = commit_info()
    notes, extra = [], {}
    entries = []  # (source file, name in the pack)
    if kind == "maps":
        left_out = []  # (files of a map's folder that are not packed, with their sizes: pack.json's "left_out")
        names = sorted(n for n in os.listdir(src) if os.path.isdir(os.path.join(src, n)))
        if only:
            missing = [o for o in only if o not in names]
            if missing:
                fail(f"--only names map folders that are not in {src}: {', '.join(missing)}")
            names = [n for n in names if n in only]
        for name in names:
            if PRIVATE in name.lower():
                fail(f"maps/{name}: the private faction's: never in any package")
            folder = os.path.join(src, name)
            own = name.lower() + ".scmap"
            if not any(f.lower() == own for f in os.listdir(folder)):
                notes.append(f"left out {name}: no {name}.scmap in it")
                continue
            # The map is the .scmap named as its folder: the one its scenario file names (map = '/maps/<F>/<F>.scmap'),
            # and the stem the renderer finds the map's side files by (<F>_decor.bin, <F>_fx.json, <F>_surround.json:
            # render/world.cpp). Any other .scmap in the folder is an old working copy, and is left out.
            scenario = os.path.join(folder, name + "_scenario.lua")
            if os.path.isfile(scenario):
                with open(scenario, encoding="utf-8", errors="replace") as f:
                    m = re.search(r"\bmap\s*=\s*['\"]([^'\"]+)['\"]", f.read())
                if m and m.group(1).lower() != f"/maps/{name}/{name}.scmap".lower():
                    fail(f"{scenario} names the map {m.group(1)}, not /maps/{name}/{name}.scmap: which .scmap to pack is not clear")
            for rel in walk_files(folder):
                if rel.lower().endswith(".scmap") and rel.lower() != own:
                    size = os.path.getsize(os.path.join(folder, rel))
                    say(f"left out {name}/{rel}: not the map's own .scmap ({size / 1e6:.1f} MB)")
                    left_out.append({"path": f"{arc_root}/{name}/{rel}", "bytes": size, "why": "an old working copy of the map: not its own .scmap"})
                    continue
                entries.append((os.path.join(folder, rel), f"{arc_root}/{name}/{rel}"))
        extra["maps"] = sorted({e[1].split("/")[1] for e in entries})
        extra["left_out"] = left_out
    elif kind in ("units", "units-faf"):
        # (the lab's layout: visuals/work beside visuals/work_mods/MODS.json; visuals/work_mods/faf_base below it)
        default = (os.path.join(os.path.dirname(src), "work_mods", "MODS.json") if kind == "units"
                   else os.path.join(os.path.dirname(src), "MODS.json"))
        mods_path = os.path.normpath(a.mods_json or default)
        mj = read_mods_json(mods_path)
        if mj is None:
            fail(f"no MODS.json at {mods_path} (--mods-json names it): without it the remasters of other people's mods and of "
                 "the private faction in this folder cannot be told apart")
        refused = mods_json_units(mj)
        entries, ids, shared = unit_entries(src, arc_root, only, refused, notes)
        extra["units"] = ids
        extra["shared"] = shared
        # (the check's word without the folder's path: a pack goes to other people's PCs, and a path names this one's user)
        extra["checked"] = "unit ids of MODS.json's mods (other people's mods, the private faction) left out"
    elif kind == "units-mods":
        mods_path = a.mods_json or os.path.join(src, "MODS.json")
        mj = read_mods_json(mods_path)
        if mj is None:
            fail(f"no MODS.json at {mods_path}: it names each mod's folder and mod_uid, which the program needs")
        folders = sorted(n for n in os.listdir(src) if os.path.isdir(os.path.join(src, n)) and n != "faf_base")
        if only:
            missing = [o for o in only if o not in folders]
            if missing:
                fail(f"--only names mod folders that are not in {src} (or faf_base, which is kind units-faf): {', '.join(missing)}")
            folders = [n for n in folders if n in only]
        packed_mods = {}
        unit_lists = {}
        for name in folders:
            if PRIVATE in name.lower():
                if only:
                    fail(f"{name}: the private faction's: never in any package")
                say(f"LEFT OUT {name}: the private faction's folder; it is never read for a package")
                continue
            mod = mj.get("mods", {}).get(name)
            if mod is None:
                notes.append(f"left out {name}: MODS.json has no entry for it (no mod_uid: the program would never mount it)")
                continue
            owner = str(mod.get("owner", ""))
            if "NEVER" in owner or PRIVATE in owner.lower():
                if only:
                    fail(f"{name}: MODS.json says \"{owner}\"")
                notes.append(f"left out {name}: MODS.json says \"{owner}\"")
                continue
            if not mod.get("mod_uid"):
                notes.append(f"left out {name}: no mod_uid in MODS.json")
                continue
            sub_notes = []
            e, ids, shared = unit_entries(os.path.join(src, name), f"{arc_root}/{name}", [], {}, sub_notes)
            notes += [f"{name}: {n}" for n in sub_notes]
            if not e:
                continue
            entries += e
            unit_lists[name] = ids + shared
            # (what the program reads, mod_uid, and the units: not the lab's own notes on the mod)
            packed_mods[name] = {k: v for k, v in mod.items() if k in ("mod_uid", "units")}
        if not entries:
            for n in notes:
                say(n)
            fail("nothing in this units-mods pack may ship")
        extra["mods"] = unit_lists
        extra["checked"] = "only mods whose MODS.json entry has a mod_uid and is not marked NEVER or private"
        mods_doc = {"made": now_text(), "why": "the mods' remasters of this pack (package.py)", "mods": packed_mods}
    else:
        fail(f"unknown kind {kind}")
    for n in notes:
        say(n)
    if not entries:
        fail("no files to pack")
    total = 0
    for p, _ in entries:
        total += os.path.getsize(p)
    name = a.name or os.path.splitext(os.path.basename(a.out))[0]
    info = {"format": "fapack 1", "name": name, "kind": kind, "root": arc_root, "made": now_text(), "commit": commit,
            "commit_date": date, "file_count": len(entries) + (1 if kind == "units-mods" else 0), "bytes": total,
            "compression": "deflate" if a.deflate else "stored", **extra}
    out = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    tmp = out + ".part"
    method = zipfile.ZIP_DEFLATED if a.deflate else zipfile.ZIP_STORED
    say(f"packing {len(entries)} files, {total / 1e6:.1f} MB, kind {kind}, {info['compression']} -> {out}")
    t0 = last = time.time()
    done = 0
    listed = []
    with zipfile.ZipFile(tmp, "w", compression=method, allowZip64=True) as z:
        z.writestr("pack.json", json.dumps(info, indent=1))
        if kind == "units-mods":
            text = json.dumps(mods_doc, indent=1).encode("utf-8")
            z.writestr(f"{arc_root}/MODS.json", text)
            listed.append({"path": f"{arc_root}/MODS.json", "bytes": len(text), "sha256": hashlib.sha256(text).hexdigest()})
        for path, arc in entries:
            st = os.stat(path)
            zi = zipfile.ZipInfo(arc, date_time=time.localtime(max(st.st_mtime, 315532800 + 86400))[:6])
            zi.compress_type = method
            zi.file_size = st.st_size
            zi.external_attr = 0o644 << 16
            h = hashlib.sha256()
            # (streamed: one chunk at a time from the file into the zip, and into its sha256)
            with open(path, "rb") as f, z.open(zi, "w", force_zip64=st.st_size > 0x7FFFFFFF) as w:
                while True:
                    b = f.read(CHUNK)
                    if not b:
                        break
                    h.update(b)
                    w.write(b)
                    done += len(b)
                    if time.time() - last >= 10:
                        last = time.time()
                        say(f"  {done / 1e6:.0f} of {total / 1e6:.0f} MB, {done / 1e6 / (last - t0):.0f} MB/s")
            listed.append({"path": arc, "bytes": st.st_size, "sha256": h.hexdigest()})
        z.writestr("pack-files.json", json.dumps({"name": name, "files": listed}, indent=0))
    os.replace(tmp, out)
    dt = time.time() - t0
    say(f"packed {out}: {len(listed)} files, {total / 1e6:.1f} MB of files, {os.path.getsize(out) / 1e6:.1f} MB on disk, "
        f"{dt:.1f} s, {total / 1e6 / max(dt, 1e-3):.0f} MB/s")


# ---- unpack -------------------------------------------------------------------------------------------------------

def safe_name(name, root):
    """Whether a name in a pack may be extracted: below the kind's own folder, "/" only, no "..", no absolute path,
    no drive letter or stream (":"), no empty part."""
    if "\\" in name or ":" in name or name.startswith("/") or "\0" in name:
        return False
    parts = name.split("/")
    if parts[-1] == "":
        parts = parts[:-1]  # (a folder's own entry)
    if any(p in ("", ".", "..") for p in parts):
        return False
    return parts[0] == root and len(parts) >= 2


def cmd_unpack(a):
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    t0 = time.time()
    with zipfile.ZipFile(a.pack) as z:
        try:
            info = json.loads(z.read("pack.json"))
            listing = json.loads(z.read("pack-files.json"))
        except KeyError as e:
            fail(f"{a.pack} is not a pack: {e}")
        if info.get("format") != "fapack 1" or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
            fail(f"{a.pack}: pack.json is not one this script knows ({info.get('format')}, {info.get('kind')}, {info.get('root')})")
        name = str(info["name"])
        if not re.fullmatch(r"[A-Za-z0-9._ -]{1,80}", name) or name.strip(" .") != name:
            fail(f"{a.pack}: its name {name!r} cannot be a file name")
        root = info["root"]
        want = {f["path"]: f for f in listing["files"]}
        members = [m for m in z.infolist() if m.filename not in ("pack.json", "pack-files.json")]
        bad = [m.filename for m in members if not safe_name(m.filename, root)]
        if bad:
            fail(f"{a.pack}: {len(bad)} entries would leave {root}/ (first: {bad[0]!r}): nothing extracted")
        files = [m for m in members if not m.filename.endswith("/")]
        if {m.filename for m in files} != set(want):
            fail(f"{a.pack}: its entries are not the ones pack-files.json lists: nothing extracted")
        base = os.path.realpath(into)
        merge_mods = None
        done = 0
        for m in files:
            dst = os.path.realpath(os.path.join(into, *m.filename.split("/")))
            if os.path.commonpath([base, dst]) != base:
                fail(f"{m.filename} would leave {into}")
            if root == "units-mods" and m.filename == "units-mods/MODS.json":
                merge_mods = json.loads(z.read(m))  # (merged with what other packs put there, below)
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            h = hashlib.sha256()
            with z.open(m) as r, open(dst + ".part", "wb") as w:  # (zipfile checks each entry's CRC as it reads)
                while True:
                    b = r.read(CHUNK)
                    if not b:
                        break
                    h.update(b)
                    w.write(b)
            if h.hexdigest() != want[m.filename]["sha256"]:
                os.remove(dst + ".part")
                fail(f"{m.filename}: its sha256 is not the one pack-files.json lists")
            os.replace(dst + ".part", dst)
            done += m.file_size
    if merge_mods is not None:  # (units-mods/MODS.json: one file for every mods pack, each pack's mods merged into it)
        p = os.path.join(into, "units-mods", "MODS.json")
        have = read_mods_json(p) or {"mods": {}}
        have.setdefault("mods", {}).update(merge_mods.get("mods", {}))
        have["made"] = now_text()
        have["why"] = "the mods' remasters installed from packs (package.py unpack)"
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            json.dump(have, f, indent=1)
    record = dict(info)
    record["installed"] = now_text()
    record["files"] = [f for f in listing["files"] if f["path"] != "units-mods/MODS.json"]
    os.makedirs(os.path.join(into, "packs"), exist_ok=True)
    with open(os.path.join(into, "packs", name + ".json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    dt = time.time() - t0
    say(f"unpacked {a.pack} into {into}: {len(record['files'])} files, {done / 1e6:.1f} MB, {dt:.1f} s, "
        f"{done / 1e6 / max(dt, 1e-3):.0f} MB/s; packs/{name}.json")


# ---- verify -------------------------------------------------------------------------------------------------------

def cmd_verify(a):
    top = os.path.abspath(a.folder)
    man_path = os.path.join(top, "manifest.json")
    if not os.path.isfile(man_path):
        fail(f"no manifest.json in {top}")
    with open(man_path, encoding="utf-8") as f:
        man = json.load(f)
    lists = [("manifest.json", man["files"])]
    packs = os.path.join(top, "packs")
    if os.path.isdir(packs):
        for n in sorted(os.listdir(packs)):
            if n.lower().endswith(".json"):
                with open(os.path.join(packs, n), encoding="utf-8") as f:
                    lists.append(("packs/" + n, json.load(f)["files"]))
    known = {"manifest.json", "install.cfg", "units-mods/MODS.json"} | {"packs/" + n for n in (os.listdir(packs) if os.path.isdir(packs) else [])}
    listed = {}
    missing, changed = [], []
    for source, files in lists:
        for e in files:
            listed[e["path"].lower()] = source
            p = os.path.join(top, *e["path"].split("/"))
            if not os.path.isfile(p):
                missing.append((e["path"], source))
            elif os.path.getsize(p) != e["bytes"] or sha256_of(p) != e["sha256"]:
                changed.append((e["path"], source))
    extra = [rel for rel in walk_all(top) if rel.lower() not in listed and rel not in known]
    count = sum(len(f) for _, f in lists)
    say(f"verify {top}: {count} files listed ({', '.join(f'{s} {len(f)}' for s, f in lists)}); "
        f"missing {len(missing)}, changed {len(changed)}, not listed {len(extra)}")
    for p, s in missing[:20]:
        say(f"  missing  {p} ({s})")
    for p, s in changed[:20]:
        say(f"  changed  {p} ({s})")
    for p in extra[:20]:
        say(f"  not listed  {p}")
    sys.exit(1 if missing or changed or extra else 0)


# ---- publish ------------------------------------------------------------------------------------------------------
# The art packs go out as the files of one GitHub release: at most 1000 files a release, each SMALLER than 2 GiB (no
# limit on the total or on the traffic). A pack of 1 to 12 GB and more is cut into parts, and one list, packs.json,
# names every pack and its parts. The installer (and `fetch`, its reference) reads the list, downloads the parts and
# reads the pack across them. docs/ui-answers.md has the list's format field by field.

LIST_NAME = "packs.json"
LIST_FORMAT = "fapack-list 1"
RELEASE_MAX_FILES = 1000             # (GitHub: files of one release)
RELEASE_MAX_BYTES = 2 * 1024 ** 3    # (GitHub: each file must be smaller; 2147483648 bytes itself is too large)
PART_BYTES = 1024 ** 3               # (the default part: 1 GiB)
PART_MIN_BYTES = 1024
PACK_NAME = re.compile(r"[A-Za-z0-9._ -]{1,80}")              # (pack.json's name: unpack's rule; packs/<name>.json)
FILE_STEM = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}")     # (a pack FILE's name before .fapack: its parts' names, URLs)
PART_FILE = re.compile(r"([A-Za-z0-9][A-Za-z0-9._-]{0,79})\.fapack\.(\d{3})")
SHA256_TEXT = re.compile(r"[0-9a-f]{64}")


def utc_text():
    # (the PC's clock, as UTC: the list is read on other people's PCs)
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def part_name(stem, i):
    """The name of a pack's part i (1, 2, ...): the pack FILE's name and .001 and on (<stem>.fapack.001; 999 parts at
    most fit a release). The stem is the pack file's name, not pack.json's name, which may hold spaces (a pack made
    with --name "Maps SETONS_R"): GitHub turns a space of a file it is given into a dot, and the list would be wrong."""
    return f"{stem}.fapack.{i:03d}"


def pack_name_ok(name):
    return bool(PACK_NAME.fullmatch(name)) and name.strip(" .") == name


def pack_identity(path):
    """pack.json and pack-files.json of a pack file, checked as a pack: pack.json its first entry (a reader of the parts
    finds what the pack is at the start of the first part), pack-files.json its last, a format and kind this script
    knows, and a name unpack takes."""
    try:
        with zipfile.ZipFile(path) as z:
            names = [m.filename for m in z.infolist()]
            if not names or names[0] != "pack.json" or names[-1] != "pack-files.json":
                fail(f"{path}: pack.json is not its first entry or pack-files.json not its last (make it with package.py pack)")
            info = json.loads(z.read("pack.json"))
            listing = json.loads(z.read("pack-files.json"))
    except (OSError, zipfile.BadZipFile, ValueError, KeyError) as e:
        fail(f"{path} is not a pack: {e}")
    if info.get("format") != "fapack 1" or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
        fail(f"{path}: pack.json is not one this script knows ({info.get('format')}, {info.get('kind')}, {info.get('root')})")
    name = str(info.get("name", ""))
    if not pack_name_ok(name):
        fail(f"{path}: its name {name!r} cannot be a file name")
    return info, listing


def cut_pack(path, part_bytes, part_paths, write):
    """One pass over a pack: the sha256 of the whole and of each part; with `write`, each part written to <part>.new
    on the way (renamed by the caller once all are written). Streamed, CHUNK at a time."""
    size = os.path.getsize(path)
    whole = hashlib.sha256()
    parts = []
    t0 = last = time.time()
    done = 0
    with open(path, "rb") as f:
        for p in part_paths:
            h = hashlib.sha256()
            n = 0
            w = open(p + ".new", "wb") if write else None
            try:
                while n < part_bytes:
                    b = f.read(min(CHUNK, part_bytes - n))
                    if not b:
                        break
                    whole.update(b)
                    h.update(b)
                    if w:
                        w.write(b)
                    n += len(b)
                    done += len(b)
                    if time.time() - last >= 5:
                        last = time.time()
                        say(f"  {'cutting' if write else 'hashing'} {os.path.basename(path)}: {done / 1e6:.0f} of {size / 1e6:.0f} MB, "
                            f"{done / 1e6 / (last - t0):.0f} MB/s")
            finally:
                if w:
                    w.close()
            parts.append({"name": os.path.basename(p), "bytes": n, "sha256": h.hexdigest()})
        if f.read(1) or done != size:
            fail(f"{path} changed while it was read ({done} bytes read, {size} at the start)")
    return whole.hexdigest(), parts


def name_pairs(values, what):
    """--title name=Text / --requires name=a,b: {name: text}."""
    out = {}
    for v in values or []:
        if "=" not in v:
            fail(f"{what} {v!r}: give name=value")
        k, _, t = v.partition("=")
        out[k.strip()] = t.strip()
    return out


def cmd_publish(a):
    pb = a.part_bytes
    if pb >= RELEASE_MAX_BYTES:
        fail(f"--part-bytes {pb}: GitHub takes only files smaller than 2 GiB ({RELEASE_MAX_BYTES} bytes is already too large; "
             f"{RELEASE_MAX_BYTES - 1} at most)")
    if pb < PART_MIN_BYTES:
        fail(f"--part-bytes {pb}: {PART_MIN_BYTES} at least")
    out = os.path.abspath(a.out)
    packs, stems = {}, {}
    for given in a.packs:
        path = os.path.abspath(given)
        if not os.path.isfile(path):
            fail(f"--packs {path}: no such file")
        base = os.path.basename(path)
        stem = base[:-len(".fapack")] if base.lower().endswith(".fapack") else ""
        if not FILE_STEM.fullmatch(stem):
            fail(f"--packs {path}: its parts are named after the file (<name>.fapack.001): the file must be <name>.fapack, "
                 "the name letters, digits, '.', '_' or '-' (no spaces: GitHub renames such a file and the list would be wrong)")
        info, listing = pack_identity(path)
        name = info["name"]
        if name in packs:
            fail(f"two packs are named {name}: {packs[name]['path']} and {path}")
        if stem.lower() in stems:
            fail(f"two pack files are named {base} (by upper and lower case at most): {stems[stem.lower()]} and {path}")
        stems[stem.lower()] = path
        size = os.path.getsize(path)
        packs[name] = {"path": path, "stem": stem, "info": info, "listing": listing, "size": size,
                       "nparts": max(1, -(-size // pb))}
    titles = name_pairs(a.title, "--title")
    requires = {k: sorted({r.strip() for r in v.split(",") if r.strip()}) for k, v in name_pairs(a.requires, "--requires").items()}
    optional = set(a.optional or [])
    for what, names in (("--title", titles), ("--requires", requires), ("--optional", optional)):
        for n in names:
            if n not in packs:
                fail(f"{what} names {n}, which is not one of the packs given ({', '.join(sorted(packs))})")
    for n, rs in requires.items():
        for r in rs:
            if r == n:
                fail(f"--requires: {n} requires itself")
            if r not in packs:
                fail(f"--requires: {n} requires {r}, which is not one of the packs given (a list names only its own release's packs)")
    nfiles = sum(p["nparts"] for p in packs.values()) + 1
    if nfiles > RELEASE_MAX_FILES:
        fail(f"the release would hold {nfiles} files ({nfiles - 1} parts and {LIST_NAME}): GitHub takes at most "
             f"{RELEASE_MAX_FILES} a release; give a larger --part-bytes (now {pb}) or fewer packs. Nothing written.")
    say(f"publishing {len(packs)} packs into {out}: parts of {pb} bytes, {nfiles} files with {LIST_NAME}")
    os.makedirs(out, exist_ok=True)
    old = {}
    list_path = os.path.join(out, LIST_NAME)
    if os.path.isfile(list_path):
        try:
            with open(list_path, encoding="utf-8") as f:
                old = {p["name"]: p for p in json.load(f).get("packs", [])}
        except (OSError, ValueError, KeyError, TypeError) as e:
            say(f"WARNING: the {LIST_NAME} already there is unreadable ({e}): every pack's parts are written")
    commit, _ = commit_info()
    t0 = time.time()
    entries, states = [], []
    for name in sorted(packs):
        p = packs[name]
        part_paths = [os.path.join(out, part_name(p["stem"], i)) for i in range(1, p["nparts"] + 1)]
        o = old.get(name)
        state = None
        if (o and o.get("bytes") == p["size"] and [q.get("name") for q in o.get("parts", [])] == [os.path.basename(x) for x in part_paths]
                and all(os.path.isfile(x) and os.path.getsize(x) == q.get("bytes") for x, q in zip(part_paths, o["parts"]))):
            # (same size, same cut, the parts there: one pass to compare the sha256 with the list's)
            whole, parts = cut_pack(p["path"], pb, part_paths, write=False)
            if whole == o.get("sha256") and [(q["bytes"], q["sha256"]) for q in parts] == [(q.get("bytes"), q.get("sha256")) for q in o["parts"]]:
                state = "unchanged"
        if state is None:
            whole, parts = cut_pack(p["path"], pb, part_paths, write=True)
            for x in part_paths:
                os.replace(x + ".new", x)
            state = "changed: its parts written again" if o else "new"
        for q in parts:
            q["url"] = (a.base_url.rstrip("/") + "/" + urllib.parse.quote(q["name"])) if a.base_url else q["name"]
        files = p["listing"].get("files", [])
        entries.append({
            "name": name, "kind": p["info"]["kind"], "title": titles.get(name, name), "bytes": p["size"], "sha256": whole,
            "installed_bytes": sum(int(f["bytes"]) for f in files), "file_count": len(files),
            "pack_made": p["info"].get("made", ""), "pack_commit": p["info"].get("commit", ""),
            "requires": requires.get(name, []), "optional": name in optional, "parts": parts})
        states.append((name, state, parts))
        say(f"{name}: {state} ({len(parts)} parts, {p['size'] / 1e6:.1f} MB, sha256 {whole[:16]}...)")
    doc = {"format": LIST_FORMAT, "product": "FA Remastered", "made": utc_text(), "commit": commit, "packs": entries}
    with open(list_path + ".new", "w", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(doc, indent=1, ensure_ascii=False) + "\n")
    os.replace(list_path + ".new", list_path)
    listed = {LIST_NAME} | {q["name"] for e in entries for q in e["parts"]}
    for n in sorted(os.listdir(out)):
        if n not in listed and os.path.isfile(os.path.join(out, n)):
            say(f"not in the list any more (left in place, nothing deleted): {n} ({os.path.getsize(os.path.join(out, n))} bytes)")
    upload = [q["name"] for _, s, parts in states if s != "unchanged" for q in parts]
    total = sum(e["bytes"] for e in entries)
    say(f"published {out}: {len(entries)} packs, {len(listed) - 1} parts and {LIST_NAME}, {total / 1e6:.1f} MB, "
        f"{time.time() - t0:.1f} s. Nothing was uploaded: the upload is a separate, manual step ({LIST_NAME} and the "
        f"{len(upload)} new or changed parts{': ' + ', '.join(upload) if 0 < len(upload) <= 12 else ''})")


# ---- fetch --------------------------------------------------------------------------------------------------------

EXIT_LIST, EXIT_PART, EXIT_SPACE, EXIT_PACK = 2, 3, 4, 5
RETRIES = 5          # (attempts after the first one, for a broken connection or a server's 5xx; waits 1, 2, 4, 8, 16 s)
TIMEOUT = 60         # (seconds without a byte before a connection counts as broken)
REDIRECTS = 10
LIST_MAX_BYTES = 16 * 1024 * 1024
USER_AGENT = "FA-Remastered-fetch/1"


class FetchError(Exception):
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code


class Broken(Exception):
    """A connection that broke, or a server's 5xx: tried again after a wait."""


def retry_wait():
    # (PACKAGE_FETCH_RETRY_WAIT: the first wait in seconds; a test hook, so that a test of five failures is not 31 s)
    try:
        return float(os.environ.get("PACKAGE_FETCH_RETRY_WAIT", "1"))
    except ValueError:
        return 1.0


def is_url(text):
    return urllib.parse.urlsplit(text).scheme.lower() in ("http", "https")


def http_open(url, start):
    """GET url (with Range: bytes=<start>- when start > 0), following redirects (301, 302, 303, 307, 308) by hand
    with the SAME headers, so that the Range survives GitHub's 302 to its storage host. Returns (response,
    connection, the address that answered)."""
    for _ in range(REDIRECTS + 1):
        u = urllib.parse.urlsplit(url)
        if u.scheme.lower() not in ("http", "https") or not u.hostname:
            raise FetchError(EXIT_PART, f"not an http or https address: {url}")
        conn_type = http.client.HTTPSConnection if u.scheme.lower() == "https" else http.client.HTTPConnection
        conn = conn_type(u.hostname, u.port, timeout=TIMEOUT)
        headers = {"User-Agent": USER_AGENT, "Accept-Encoding": "identity"}
        if start > 0:
            headers["Range"] = f"bytes={start}-"
        try:
            conn.request("GET", (u.path or "/") + ("?" + u.query if u.query else ""), headers=headers)
            r = conn.getresponse()
        except (OSError, http.client.HTTPException) as e:
            conn.close()
            raise Broken(f"{type(e).__name__}: {e}")
        if r.status in (301, 302, 303, 307, 308):
            loc = r.getheader("Location")
            r.read()
            conn.close()
            if not loc:
                raise FetchError(EXIT_PART, f"{url}: a redirect ({r.status}) without a Location")
            url = urllib.parse.urljoin(url, loc)
            continue
        return r, conn, url
    raise FetchError(EXIT_PART, f"more than {REDIRECTS} redirects from {url}")


def fetch_list(src):
    """The list (http, https or a local file) and the address its relative part addresses resolve against: the one
    ASKED for, not where a redirect led (GitHub's storage address of packs.json is not where the parts are)."""
    if is_url(src):
        wait, tries = retry_wait(), 0
        while True:
            try:
                r, conn, _ = http_open(src, 0)
                try:
                    if r.status in (500, 502, 503, 504, 429):
                        raise Broken(f"the server answered {r.status} {r.reason}")
                    if r.status != 200:
                        raise FetchError(EXIT_LIST, f"the list {src}: the server answered {r.status} {r.reason}")
                    body = r.read(LIST_MAX_BYTES + 1)
                finally:
                    conn.close()
                break
            except (Broken, OSError, http.client.HTTPException) as e:
                tries += 1
                if tries > RETRIES:
                    raise FetchError(EXIT_LIST, f"the list {src}: {e} ({tries} attempts)")
                say(f"the list: {e}; again in {wait:.1f} s")
                time.sleep(wait)
                wait *= 2
        base = src
    else:
        base = os.path.abspath(src)
        try:
            with open(base, "rb") as f:
                body = f.read(LIST_MAX_BYTES + 1)
        except OSError as e:
            raise FetchError(EXIT_LIST, f"the list {base}: {e}")
    if len(body) > LIST_MAX_BYTES:
        raise FetchError(EXIT_LIST, f"the list {src} is larger than {LIST_MAX_BYTES} bytes")
    try:
        doc = json.loads(body.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as e:
        raise FetchError(EXIT_LIST, f"the list {src} is not JSON: {e}")
    check_list(doc, src)
    return doc, base


def check_list(doc, src):
    """Everything fetch relies on in a list, before anything is downloaded; fields it does not know are ignored."""
    def bad(text):
        raise FetchError(EXIT_LIST, f"the list {src}: {text}")
    if not isinstance(doc, dict) or doc.get("format") != LIST_FORMAT:
        bad(f"format is not {LIST_FORMAT!r}")
    packs = doc.get("packs")
    if not isinstance(packs, list):
        bad("no packs")
    seen, part_names = set(), set()
    for p in packs:
        if not isinstance(p, dict) or not isinstance(p.get("name"), str) or not pack_name_ok(p["name"]):
            bad(f"a pack's name cannot be a file name: {p.get('name') if isinstance(p, dict) else p!r}")
        n = p["name"]
        if n in seen:
            bad(f"two packs are named {n}")
        seen.add(n)
        if p.get("kind") not in KINDS:
            bad(f"{n}: kind {p.get('kind')!r} is not one this script knows")
        for k in ("bytes", "installed_bytes", "file_count"):
            if not isinstance(p.get(k), int) or isinstance(p.get(k), bool) or p[k] < 0:
                bad(f"{n}: {k} is not a whole number")
        if not SHA256_TEXT.fullmatch(str(p.get("sha256", ""))):
            bad(f"{n}: sha256 is not 64 hex digits")
        if not isinstance(p.get("requires", []), list) or not all(isinstance(r, str) for r in p.get("requires", [])):
            bad(f"{n}: requires is not a list of names")
        parts = p.get("parts")
        if not isinstance(parts, list) or not parts:
            bad(f"{n}: no parts")
        total, stem = 0, None
        for i, q in enumerate(parts, 1):
            # (a part's name is a file name of the download folder: checked, so that no list writes outside it)
            m = PART_FILE.fullmatch(str(q.get("name", ""))) if isinstance(q, dict) else None
            if not m or int(m.group(2)) != i or (stem is not None and m.group(1) != stem):
                bad(f"{n}: part {i} is not named <name>.fapack.{i:03d} (with the same <name> as its other parts)")
            stem = m.group(1)
            if q["name"].lower() in part_names:
                bad(f"{q['name']}: named twice in the list")
            part_names.add(q["name"].lower())
            if not isinstance(q.get("bytes"), int) or isinstance(q.get("bytes"), bool) or not 0 < q["bytes"] < RELEASE_MAX_BYTES:
                bad(f"{q['name']}: bytes is not a size from 1 to {RELEASE_MAX_BYTES - 1}")
            if not SHA256_TEXT.fullmatch(str(q.get("sha256", ""))):
                bad(f"{q['name']}: sha256 is not 64 hex digits")
            if not isinstance(q.get("url"), str) or not q["url"]:
                bad(f"{q['name']}: no url")
            total += q["bytes"]
        if total != p["bytes"]:
            bad(f"{n}: its parts hold {total} bytes, the pack {p['bytes']}")


def part_source(base, url):
    """Where a part is: an absolute http(s) address as it is; a relative one against the list's own address (or the
    list file's folder, for a list read from disk)."""
    if is_url(url):
        return url
    if is_url(base):
        return urllib.parse.urljoin(base, url)
    if urllib.parse.urlsplit(url).scheme:
        raise FetchError(EXIT_LIST, f"a part's address is neither http(s) nor relative: {url}")
    return os.path.join(os.path.dirname(base), *urllib.parse.unquote(url).split("/"))


class Progress:
    def __init__(self, total):
        self.total, self.done, self.t0, self.last = total, 0, time.time(), time.time()

    def add(self, n, part, have, size):
        self.done += n
        if time.time() - self.last >= 2:
            self.last = time.time()
            say(f"  {part}: {have / 1e6:.1f} of {size / 1e6:.1f} MB; this pack {self.done / 1e6:.0f} of {self.total / 1e6:.0f} MB "
                f"to download, {self.done / 1e6 / (self.last - self.t0):.1f} MB/s")


def fetch_once(src, partial, size, name, prog):
    """One request for the rest of a part: appended to <part>.partial. Returns "done" when the partial holds `size`
    bytes (or more, which the check then finds wrong), "restart" when it must start again from zero; raises Broken
    for what is tried again, FetchError for what is not."""
    have = os.path.getsize(partial) if os.path.isfile(partial) else 0
    if not is_url(src):  # (a list read from disk: its parts are files beside it)
        try:
            with open(src, "rb") as r, open(partial, "ab") as w:
                r.seek(have)
                while have < size:
                    b = r.read(min(CHUNK, size - have))
                    if not b:
                        break
                    w.write(b)
                    have += len(b)
                    prog.add(len(b), name, have, size)
        except OSError as e:
            raise FetchError(EXIT_PART, f"{name}: {e}")
        if have < size:
            raise FetchError(EXIT_PART, f"{name}: {src} holds {have} bytes, the list says {size}")
        return "done"
    r, conn, where = http_open(src, have)
    try:
        if r.status == 416:  # (the range asked for is past the server's end)
            m = re.fullmatch(r"bytes \*/(\d+)", (r.getheader("Content-Range") or "").strip())
            if have == size and m and int(m.group(1)) == size:
                return "done"  # (all of it was already here: the check decides)
            say(f"  {name}: the server answered 416 to bytes={have}- (its size {m.group(1) if m else 'not given'}): from zero")
            return "restart"
        if r.status in (500, 502, 503, 504, 429):
            raise Broken(f"the server answered {r.status} {r.reason}")
        if r.status not in (200, 206):
            raise FetchError(EXIT_PART, f"{name}: the server answered {r.status} {r.reason} ({where})")
        if r.status == 206:
            m = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+|\*)", (r.getheader("Content-Range") or "").strip())
            if not m or int(m.group(1)) != have:
                raise FetchError(EXIT_PART, f"{name}: the server sent the range {r.getheader('Content-Range')!r}, asked bytes={have}-")
            mode = "ab"
        else:  # (200: the whole part, from a server that ignores Range; the bytes already here are written again)
            if have:
                say(f"  {name}: the server sent the whole part (no Range support): starting it again from zero")
            mode, have = "wb", 0
        with open(partial, mode) as w:
            while have < size:
                b = r.read(min(CHUNK, size - have))
                if not b:
                    break
                w.write(b)
                have += len(b)
                prog.add(len(b), name, have, size)
        if have < size:
            raise Broken(f"the connection broke at {have} of {size} bytes")
        return "done"
    except (OSError, http.client.HTTPException) as e:
        raise Broken(f"{type(e).__name__}: {e} (at {os.path.getsize(partial) if os.path.isfile(partial) else 0} of {size} bytes)")
    finally:
        conn.close()


def fetch_bytes(src, partial, size, name, prog):
    """A part's bytes into <part>.partial, resuming what is there; a broken connection or a 5xx tried again RETRIES
    times with a growing wait, each time resuming where the partial ends."""
    wait, tries, restarts = retry_wait(), 0, 0
    while True:
        if os.path.isfile(partial) and os.path.getsize(partial) > size:
            open(partial, "wb").close()  # (longer than the part: our own download, wrong; from zero)
        try:
            if fetch_once(src, partial, size, name, prog) == "done":
                return
            restarts += 1
            if restarts > 2:
                raise FetchError(EXIT_PART, f"{name}: the server's size is not the list's ({restarts} tries)")
            open(partial, "wb").close()
        except Broken as e:
            tries += 1
            if tries > RETRIES:
                raise FetchError(EXIT_PART, f"{name}: {e}; gave up after {tries} attempts")
            say(f"  {name}: {e}; again in {wait:.1f} s (attempt {tries + 1} of {RETRIES + 1}), resuming")
            time.sleep(wait)
            wait *= 2


def hash_part(path, size, sha, whole):
    """Whether a part file has the list's size and sha256; if it has, `whole` (the pack's sha256 so far) with the part
    fed in, else None."""
    if os.path.getsize(path) != size:
        return None
    w = whole.copy()
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(CHUNK)
            if not b:
                break
            h.update(b)
            w.update(b)
    return w if h.hexdigest() == sha else None


def get_part(q, src, work, whole, prog):
    """One part, downloaded (or found already downloaded), checked, and renamed from .partial to its name. A part
    that is wrong is downloaded again ONCE from zero; wrong again, it is an error naming it, and its .partial removed
    (this command's own download). Returns the pack's sha256 so far with this part in."""
    final = os.path.join(work, q["name"])
    partial = final + ".partial"
    if os.path.isfile(final):
        w = hash_part(final, q["bytes"], q["sha256"], whole)
        if w:
            say(f"  {q['name']}: already downloaded and right")
            return w
        say(f"  {q['name']}: the copy already downloaded is wrong: downloading it again")
        os.replace(final, partial)
        open(partial, "wb").close()
    wrong = 0
    while True:
        fetch_bytes(src, partial, q["bytes"], q["name"], prog)
        w = hash_part(partial, q["bytes"], q["sha256"], whole)
        if w:
            os.replace(partial, final)
            return w
        wrong += 1
        got = os.path.getsize(partial)
        if wrong >= 2:
            os.remove(partial)
            raise FetchError(EXIT_PART, f"{q['name']}: wrong twice (size {got}, the list's {q['bytes']}; sha256 not the "
                                        f"list's): not installed; its download removed")
        say(f"  {q['name']}: size {got} or sha256 not the list's: downloading it again from zero (once)")
        open(partial, "wb").close()


class PartsReader:
    """A pack's parts read as one file (read, seek, tell): zipfile.ZipFile takes it, so the pack is read across its
    parts and never joined into a second full copy."""

    def __init__(self, paths):
        self.paths = list(paths)
        self.sizes = [os.path.getsize(p) for p in self.paths]
        self.starts, t = [], 0
        for s in self.sizes:
            self.starts.append(t)
            t += s
        self.size, self.pos, self.f, self.fi = t, 0, None, -1

    def seekable(self):
        return True

    def readable(self):
        return True

    def writable(self):
        return False

    def tell(self):
        return self.pos

    def seek(self, offset, whence=0):
        p = offset if whence == 0 else self.pos + offset if whence == 1 else self.size + offset
        if p < 0:
            raise OSError("a seek before the start of the pack")
        self.pos = p
        return p

    def read(self, n=-1):
        if n is None or n < 0:
            n = self.size - self.pos
        out = []
        while n > 0 and self.pos < self.size:
            i = bisect.bisect_right(self.starts, self.pos) - 1
            if i != self.fi:
                if self.f:
                    self.f.close()
                self.f, self.fi = open(self.paths[i], "rb"), i
            off = self.pos - self.starts[i]
            self.f.seek(off)
            b = self.f.read(min(n, self.sizes[i] - off))
            if not b:
                raise OSError(f"{self.paths[i]} is shorter than it was")
            out.append(b)
            self.pos += len(b)
            n -= len(b)
        return b"".join(out)

    def flush(self):
        pass

    def close(self):
        if self.f:
            self.f.close()
        self.f, self.fi = None, -1


def install_from_parts(part_paths, into, name, kind, pack_sha256):
    """Installs a pack read across its parts, with unpack's checks and more, EVERY check before anything is written:
    pack.json (format, kind, root, its name and kind the list's), every entry's name below the kind's folder and
    inside `into`, no name twice (also not by case: Windows), the entries exactly pack-files.json's, and every file's
    size, CRC and sha256 read once in full. Only then the files are written, each to <file>.fapart, and when all are
    written they are renamed into place; MODS.json merged as unpack does; the record packs/<name>.json (unpack's,
    plus "pack_sha256") written last. A failure while writing removes this run's own .fapart files and nothing else.
    Returns (files, bytes)."""
    def bad(text):
        raise FetchError(EXIT_PACK, f"{name}: {text}: nothing installed")
    reader = PartsReader(part_paths)
    temps = []
    try:
        try:
            z = zipfile.ZipFile(reader)
        except (zipfile.BadZipFile, OSError) as e:
            bad(f"not a zip across its parts ({e})")
        with z:
            try:
                info = json.loads(z.read("pack.json"))
                listing = json.loads(z.read("pack-files.json"))
            except (KeyError, ValueError, zipfile.BadZipFile) as e:
                bad(f"not a pack ({e})")
            if info.get("format") != "fapack 1" or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
                bad(f"pack.json is not one this script knows ({info.get('format')}, {info.get('kind')}, {info.get('root')})")
            if info.get("name") != name or info.get("kind") != kind:
                bad(f"pack.json names {info.get('name')} ({info.get('kind')}), the list {name} ({kind})")
            root = info["root"]
            want = {f["path"]: f for f in listing.get("files", [])}
            members = [m for m in z.infolist() if m.filename not in ("pack.json", "pack-files.json")]
            escapes = [m.filename for m in members if not safe_name(m.filename, root)]
            if escapes:
                bad(f"{len(escapes)} entries would leave {root}/ (first: {escapes[0]!r})")
            files = [m for m in members if not m.filename.endswith("/")]
            if len({m.filename.lower() for m in files}) != len(files):
                bad("an entry's name is there twice (perhaps only by upper and lower case)")
            if {m.filename for m in files} != set(want) or len(want) != len(listing.get("files", [])):
                bad("its entries are not the ones pack-files.json lists")
            base = os.path.realpath(into)
            dsts = {}
            for m in files:
                dst = os.path.realpath(os.path.join(into, *m.filename.split("/")))
                if os.path.commonpath([base, dst]) != base:
                    bad(f"{m.filename} would leave {into}")
                if m.file_size != want[m.filename]["bytes"]:
                    bad(f"{m.filename}: {m.file_size} bytes, pack-files.json says {want[m.filename]['bytes']}")
                dsts[m.filename] = dst
            # (every file read once in full, against its CRC (zipfile) and pack-files.json's sha256: nothing written yet)
            for m in files:
                h = hashlib.sha256()
                try:
                    with z.open(m) as r:
                        while True:
                            b = r.read(CHUNK)
                            if not b:
                                break
                            h.update(b)
                except (zipfile.BadZipFile, OSError) as e:
                    bad(f"{m.filename}: {e}")
                if h.hexdigest() != want[m.filename]["sha256"]:
                    bad(f"{m.filename}: its sha256 is not the one pack-files.json lists")
            # (now written: each to <file>.fapart, read and hashed again on the way, renamed when all are there)
            merge_mods = None
            done = 0
            try:
                for m in files:
                    dst = dsts[m.filename]
                    if root == "units-mods" and m.filename == "units-mods/MODS.json":
                        merge_mods = json.loads(z.read(m))
                        continue
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    h = hashlib.sha256()
                    temps.append(dst + ".fapart")
                    with z.open(m) as r, open(dst + ".fapart", "wb") as w:
                        while True:
                            b = r.read(CHUNK)
                            if not b:
                                break
                            h.update(b)
                            w.write(b)
                    if h.hexdigest() != want[m.filename]["sha256"]:
                        raise OSError(f"{m.filename} read differently the second time")
                    done += m.file_size
            except (OSError, zipfile.BadZipFile, ValueError) as e:
                for t in temps:
                    if os.path.isfile(t):
                        os.remove(t)
                temps = []
                raise FetchError(EXIT_PACK, f"{name}: writing failed ({e}): this run's .fapart files removed, nothing installed")
    finally:
        reader.close()
    for t in temps:
        os.replace(t, t[:-len(".fapart")])
    if merge_mods is not None:  # (as unpack: units-mods/MODS.json holds every mods pack's mods)
        p = os.path.join(into, "units-mods", "MODS.json")
        have = read_mods_json(p) or {"mods": {}}
        have.setdefault("mods", {}).update(merge_mods.get("mods", {}))
        have["made"] = now_text()
        have["why"] = "the mods' remasters installed from packs (package.py fetch)"
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            json.dump(have, f, indent=1)
    record = dict(info)
    record["installed"] = now_text()
    record["pack_sha256"] = pack_sha256
    record["files"] = [f for f in listing["files"] if f["path"] != "units-mods/MODS.json"]
    os.makedirs(os.path.join(into, "packs"), exist_ok=True)
    with open(os.path.join(into, "packs", name + ".json.new"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    os.replace(os.path.join(into, "packs", name + ".json.new"), os.path.join(into, "packs", name + ".json"))
    return len(record["files"]), done


def free_bytes(path):
    # (PACKAGE_TEST_FREE_BYTES: a test hook that pretends the drive has that much free)
    if os.environ.get("PACKAGE_TEST_FREE_BYTES"):
        return int(os.environ["PACKAGE_TEST_FREE_BYTES"])
    return shutil.disk_usage(path).free


def fetch_pack(p, base, into, work, keep):
    """One pack: up to date, or downloaded, checked and installed. Returns its summary line."""
    name = p["name"]
    rec_path = os.path.join(into, "packs", name + ".json")
    if os.path.isfile(rec_path):
        try:
            with open(rec_path, encoding="utf-8") as f:
                if json.load(f).get("pack_sha256") == p["sha256"]:
                    say(f"{name}: up to date (packs/{name}.json has its sha256)")
                    return f"{name}: up to date"
        except (OSError, ValueError, AttributeError):
            pass
    parts = p["parts"]
    to_get = 0
    for q in parts:
        final = os.path.join(work, q["name"])
        if os.path.isfile(final) and os.path.getsize(final) == q["bytes"]:
            continue
        partial = final + ".partial"
        have = os.path.getsize(partial) if os.path.isfile(partial) else 0
        to_get += q["bytes"] - have if have <= q["bytes"] else q["bytes"]
    drive = lambda x: os.path.splitdrive(os.path.realpath(x))[0].lower()
    needs = {}
    needs[drive(work)] = needs.get(drive(work), 0) + to_get
    needs[drive(into)] = needs.get(drive(into), 0) + p["installed_bytes"]
    for d, need in needs.items():
        at = work if drive(work) == d else into
        free = free_bytes(at)
        if need > free:
            raise FetchError(EXIT_SPACE, f"{name}: needs {need / 1e6:.1f} MB on {d or at} ({to_get / 1e6:.1f} MB of parts still to "
                                         f"download, {p['installed_bytes'] / 1e6:.1f} MB installed), {free / 1e6:.1f} MB free: nothing done")
    say(f"{name}: {len(parts)} parts, {p['bytes'] / 1e6:.1f} MB ({to_get / 1e6:.1f} MB to download), "
        f"{p['installed_bytes'] / 1e6:.1f} MB installed")
    prog = Progress(to_get)
    whole = hashlib.sha256()
    t0 = time.time()
    for q in parts:
        whole = get_part(q, part_source(base, q["url"]), work, whole, prog)
    dt_get = time.time() - t0
    if whole.hexdigest() != p["sha256"]:
        raise FetchError(EXIT_PACK, f"{name}: every part is right but the whole is not the list's sha256 (the list is wrong): "
                                    f"nothing installed; the parts are kept in {work}")
    t1 = time.time()
    n, nbytes = install_from_parts([os.path.join(work, q["name"]) for q in parts], into, name, p["kind"], p["sha256"])
    dt_inst = time.time() - t1
    if not keep:
        for q in parts:  # (only this pack's own downloaded parts, in the work folder)
            os.remove(os.path.join(work, q["name"]))
    line = (f"{name}: installed {n} files, {nbytes / 1e6:.1f} MB; downloaded {prog.done / 1e6:.1f} MB in {dt_get:.1f} s "
            f"({prog.done / 1e6 / max(dt_get, 1e-3):.1f} MB/s), checked and installed in {dt_inst:.1f} s"
            f"{'; parts kept' if keep else ''}")
    say(line)
    return line


def cmd_fetch(a):
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    lines = []
    try:
        doc, base = fetch_list(a.list)
        by = {p["name"]: p for p in doc["packs"]}
        if a.packs:
            want = [n.strip() for n in a.packs.split(",") if n.strip()]
            missing = [n for n in want if n not in by]
            if missing:
                raise FetchError(EXIT_LIST, f"the list does not hold {', '.join(missing)} (it holds {', '.join(by)})")
        elif a.all:
            want = list(by)
        else:
            want = [n for n, p in by.items() if not p.get("optional")]
        order = []

        def add(n, chain):  # (a pack's requires before it)
            if n in order:
                return
            if n in chain:
                raise FetchError(EXIT_LIST, f"the packs require each other in a ring: {' -> '.join(chain + [n])}")
            if n not in by:
                raise FetchError(EXIT_LIST, f"{chain[-1]} requires {n}, which the list does not hold")
            for r in by[n].get("requires", []):
                add(r, chain + [n])
            order.append(n)
        for n in want:
            add(n, [])
        work = os.path.abspath(a.work or os.path.join(into, "packs", "download"))
        os.makedirs(work, exist_ok=True)
        say(f"fetch from {a.list}: {len(doc['packs'])} packs in the list (made {doc.get('made')}, commit {doc.get('commit')}); "
            f"this run: {', '.join(order)}")
        for n in order:
            lines.append(fetch_pack(by[n], base, into, work, a.keep_parts))
    except FetchError as e:
        lines.append("FAILED: " + str(e))
        for x in lines:
            say("summary: " + x)
        sys.exit(e.code)
    for x in lines:
        say("summary: " + x)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("program", help="stage the program's folder (before any art)")
    p.add_argument("--out", required=True, help="the stage folder (new or empty)")
    p.add_argument("--exe", help="the built moho64ui.exe (the packaged build is build_ui.py --lto --gui)")
    p.add_argument("--build", action="store_true", help="build it first: build_ui.py --lto --gui --out <stage>/../build")
    p.add_argument("--shaders", help="the folder of compiled shaders (shaders_shipped)")
    p.add_argument("--dxc", help="dxcompiler.dll (default: beside the program)")
    p.add_argument("--faf", help="a test stage: write install.cfg naming this FAF folder")
    p = sub.add_parser("pack", help="make one art pack")
    p.add_argument("--kind", required=True, choices=sorted(KINDS))
    p.add_argument("--from", required=True, help="maps: visuals/maps; units: visuals/work; units-faf: visuals/work_mods/faf_base; units-mods: visuals/work_mods")
    p.add_argument("--out", required=True, help="the pack file (<name>.fapack)")
    p.add_argument("--name", help="the pack's name (default: the file's name)")
    p.add_argument("--only", help="only these map folders / unit ids / mod folders, comma-separated")
    p.add_argument("--deflate", action="store_true", help="compress the entries (off: stored, until compression is decided)")
    p.add_argument("--mods-json", help="MODS.json (default: units: <from>/../work_mods/MODS.json; units-faf: <from>/../MODS.json; units-mods: <from>/MODS.json)")
    p = sub.add_parser("unpack", help="install one art pack into an installed folder")
    p.add_argument("--pack", required=True)
    p.add_argument("--into", required=True)
    p = sub.add_parser("verify", help="check a stage or an installed folder against its manifest and packs")
    p.add_argument("--folder", required=True)
    p = sub.add_parser("publish", help="cut packs into parts and write packs.json into a folder (upload is a separate, manual step)",
                       description="Fills --out with one GitHub release's files: each pack file <file>.fapack cut into "
                                   "<file>.fapack.001, .002, ... and the list packs.json (--title, --requires and --optional "
                                   "name packs by pack.json's name). Nothing is uploaded by this command: the upload is a "
                                   "separate, manual step. Nothing in --out is deleted; an unchanged pack's parts are not written again.")
    p.add_argument("--packs", required=True, nargs="+", help="the pack files (.fapack)")
    p.add_argument("--out", required=True, help="the folder of the release's files")
    p.add_argument("--part-bytes", type=int, default=PART_BYTES,
                   help=f"the size of a part (default {PART_BYTES} = 1 GiB; under {RELEASE_MAX_BYTES} = 2 GiB, GitHub's limit)")
    p.add_argument("--base-url", help="the release's download address; each part's url is <base>/<part> (without: the bare "
                                      "part name, read against the list's own address)")
    p.add_argument("--title", action="append", help="name=Text: a pack's title for the installer (default: its name)")
    p.add_argument("--requires", action="append", help="name=other,other: packs installed with (before) this one")
    p.add_argument("--optional", action="append", help="a pack not chosen by default")
    p = sub.add_parser("fetch", help="download packs from a list and install them (the installer's reference client)")
    p.add_argument("--list", required=True, help="the list packs.json: an http(s) address or a file")
    p.add_argument("--into", required=True, help="the installed folder")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--packs", help="these packs, comma-separated (and what they require); default: every pack not optional")
    g.add_argument("--all", action="store_true", help="every pack of the list, the optional ones too")
    p.add_argument("--work", help="the download folder (default <into>/packs/download)")
    p.add_argument("--keep-parts", action="store_true", help="keep the downloaded parts after the install")
    a = ap.parse_args()
    {"program": cmd_program, "pack": cmd_pack, "unpack": cmd_unpack, "verify": cmd_verify, "publish": cmd_publish,
     "fetch": cmd_fetch}[a.cmd](a)


if __name__ == "__main__":
    main()
