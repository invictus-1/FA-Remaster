#!/usr/bin/env python3
"""package.py - the packaging step for FA Remastered's installer (Chris, 2026-11-27: "small installer plus art packs").

Python's standard library only. Four subcommands:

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
import argparse, datetime, fnmatch, hashlib, json, os, re, shutil, struct, subprocess, sys, time, zipfile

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
SKIP_PATTERNS = ["*.pyc", "*.py", "*.md", "*.blend", "*.blend1", "*.pdb", "*.o", "*.obj", "*.ilk", "*.tmp"]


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
    a = ap.parse_args()
    {"program": cmd_program, "pack": cmd_pack, "unpack": cmd_unpack, "verify": cmd_verify}[a.cmd](a)


if __name__ == "__main__":
    main()
