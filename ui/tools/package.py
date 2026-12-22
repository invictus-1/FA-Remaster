#!/usr/bin/env python3
"""package.py - the packaging step for FA Remastered's installer (Chris, 2026-11-27: "small installer plus art packs").

Python's standard library (packing may use numpy for one filter when it is importable; unpack, fetch and verify never
do). Seven subcommands (publish and fetch at the end):

    py ui/tools/package.py program --out <stage> [--exe <built exe> | --build] (--profile <file.profdata> | --plain)
                                   [--shaders <folder>] [--films <folder>] [--dxc <dll>] [--faf <folder>]
        The folder a player gets before any art: the program under the product's name, Microsoft's shader compiler,
        the compiled shaders, our own Lua (data/), our mods (mods/), the engine's licence, a README and a manifest of
        every file. --build builds the program first (build_ui.py --lto --gui into <stage>/../build). --faf writes an
        install.cfg as the installer would (a test stage); without it the installer writes that file.
        The release program is profile-guided (Chris, 2026-12-17; docs/ui-pgo.md): --profile names the profile made
        for THIS source tree by ui/tools/pgo_record.py (its record <file>.json beside it), and --build adds --pgo-use;
        a profile that is missing, empty or made from other sources REFUSES the stage. --plain is the one-switch
        fallback: the plain build (--build makes it --lto), said in the manifest. With --exe and --profile the program's
        stamp must name that profile (its file and key, a --lto build, this commit); with --plain it must name none.

    py ui/tools/package.py pack --kind maps|units|units-faf|units-mods --from <folder> --out <file>.fapack
                                [--name <text>] [--only <id,...>] [--except <id,...>] [--files <pat,...>]
                                [--except-files <pat,...>] [--faction uef|cybran|aeon|seraphim|other]
                                [--format 2|1] [--workers N] [--level 6] [--split-top <hd file>.fapack [--hd-name ..]]
                                [--group ultra] [--requires-pack <name,...>] [--made <text>] [--mods-json <MODS.json>]
        One art pack: one zip file (ZIP64). At its root pack.json (what the pack is) first, the files under the folder
        the installed program reads them from, and pack-files.json (every file's size and sha256) last. Format 2 (the
        default, "fapack 2"): each entry deflated (zlib level 6) or stored when that saves under 1 %, a block-compressed
        DDS through a reversible block filter where that is smaller (t16, t8, bc7m), identical files stored once
        (copy_of), compressed by --workers processes and written by one writer in a fixed order (the same input and
        --made give the same bytes whatever the count). --split-top writes a second pack: the textures of the positive
        list go into the base pack REDUCED (half the size, one level fewer: a valid DDS) and their top levels into the
        hd pack, from which an install rebuilds the exact originals. --format 1 writes the stored form of before
        (--deflate: zipfile's deflate, no filters). docs/ui-answers.md, "fapack 2", has the format field by field.

    py ui/tools/package.py packset --units <visuals/work> [--units-faf <visuals/work_mods/faf_base>] [--maps <visuals/maps>]
                                   --out <folder> [--workers 8] [--made <text>]
        Today's whole set under fixed names: maps-setons_r, shared (_effects, _terrain, _ui, _maps) + shared-hd, ground-ultra (the ground's 8k tier,
        optional, group "ultra"), units-<faction> + units-<faction>-hd for each faction that holds a unit, units-faf +
        units-faf-hd; a table of files, bytes, pack bytes, times; packset.json.

    py ui/tools/package.py unpack --pack <file>.fapack [<file>.fapack ...] --into <installed folder>
        What the installer does with a pack (a reference and for tests), for each pack in the order given: every check
        that needs no file's bytes, then each file written to <file>.fapart and checked (size, sha256), then all renamed
        into place, and <installed folder>/packs/<pack name>.json written last (pack.json, the files and their state).
        An hd pack goes ON TOP of its installed base (refused without it): each reduced file rebuilt to the original.

    py ui/tools/package.py verify --folder <stage or installed folder>
        Checks the folder against its manifest.json (if there is one) and the packs/*.json of the packs unpacked into
        it: files missing, files changed (size or sha256), files no list names, and a base pack's textures "standard"
        or "full" agreeing with its files and its hd pack's record.

    py ui/tools/package.py publish --packs <file>.fapack [...] --out <folder> [--part-bytes N] [--base-url URL]
                                   [--title name=Text ...] [--requires name=other,other ...] [--optional name ...]
                                   [--group name=hd|ultra ...]
        Fills a folder with what one GitHub release of the art packs holds (at most 1000 files, each under 2 GiB):
        every pack file <file>.fapack cut into parts <file>.fapack.001, .002, ... (named after the FILE, which must be
        letters, digits, '.', '_', '-': pack.json's name may hold spaces) and the list packs.json (format "fapack-list 1":
        each pack's size, sha256, parts with their sizes, sha256 and addresses; its group and base and requires from
        its pack.json, hd and ultra packs optional). An unchanged pack's parts are not written again; nothing in the
        folder is deleted. NOTHING is uploaded: the upload is a separate, manual step.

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
    films/         the main menu's film, menu_<2160|1440|1080>.mp4 and .jpg (--films; game_session.cpp FilmFolder:
                   <program>/films; docs/ui-menuflight.md section 13)
    maps/ units/ units-faf/ units-mods/   the art packs' folders (--maps, --remasters, --remasters-faf, --remasters-mods;
                   units-mods/MODS.json names each mod's folder and mod_uid: GameSession::MountModRemasters)

What never goes into a package: anything of the original game's or of FAF's files; the private faction (a folder or a
unit named "mitsurugi", or listed under it in MODS.json); the remasters of other people's mods that MODS.json marks
"NEVER ships"; tests, object files and debug files.
"""
import argparse, bisect, datetime, fnmatch, hashlib, http.client, json, os, re, shutil, struct, subprocess, sys, tempfile, time
import urllib.parse, zipfile, zlib

TOOLS = os.path.abspath(os.path.dirname(__file__))
UI = os.path.dirname(TOOLS)
ROOT = os.path.dirname(UI)

PRODUCT_EXE = "FA Remastered.exe"
CHUNK = 4 * 1024 * 1024  # (the size of each read and write while copying, packing and hashing)
PRIVATE = "mitsurugi"    # (Chris's own faction: never in any package)
# (bought Fab / Quixel grounds and the map made with them: never in any package; docs/engine-distribution.md 3.6, retired 2026-12-08)
BOUGHT = re.compile(r"setonsr_fab_|setons_?q(?![a-z])", re.I)

# The LICENSE file of M28AI v326 as maudlin27 ships it (the copy in the lab's offline/vault/mods/M28AI, checked
# 2026-11-28): the sha256 of its text with its line ends as LF, so that git's CRLF checkout of the same text passes.
# A later M28 version with another LICENSE text needs this number changed, after a look at the new text.
M28_LICENSE_SHA256_LF = "e5df618c0aace116e8e37ed68c9ccf5020c68ac70395f40597072589a2ec3114"
M28_ORIGINAL_URL = "github.com/maudlin27/M28AI"

# The main menu's film (--films): a video and its first frame for each window height (game_session.cpp FilmFolder,
# draw/film.h FilmPlayer::Find).
FILM_FILES = [f"menu_{h}.{e}" for h in (2160, 1440, 1080) for e in ("mp4", "jpg")]

# The kinds of art pack and the folder each one's files go under in the installed folder.
KINDS = {"maps": "maps", "units": "units", "units-faf": "units-faf", "units-mods": "units-mods"}

# Files and folders that are never packed or staged: notes, scripts and their caches, editors' backups, object files.
SKIP_NAMES = {"__pycache__", "Thumbs.db", "desktop.ini", ".DS_Store"}
MAPS_LAB_NOTES = {"readme.txt", "sha256.txt"}  # (the visuals track's notes in a map's folder of _maps: lab-only, never shipped)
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
    """The build stamp the program carries (src/core/build_stamp.cpp: "<commit>, moho64ui, x86-64-v2[, LTO][, PGO <profile>]"), or None."""
    with open(path, "rb") as f:
        data = f.read()
    m = re.search(rb"([0-9a-f]{7,40}(?:-dirty)?|unknown), moho64ui, x86-64-v2(, LTO)?(, PGO [\x20-\x7e]+)?", data)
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


def stage_m28(src, stage):
    """The variant as the game runs it (tools/lean_mod.py: its named constants written as their values), made from the
    repository's files of it alone, into <stage>/mods/m28-variant. Returns the number of files."""
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    from lean_mod import LeanError, refresh
    with tempfile.TemporaryDirectory(prefix="m28_", dir=os.path.dirname(os.path.abspath(stage)),
                                     ignore_cleanup_errors=True) as work:
        own, lean = os.path.join(work, "src", "m28-variant"), os.path.join(work, "out", "mods", "m28-variant")
        for rel in tracked_files(src):
            if "/tests/" in "/" + rel or os.path.splitext(rel)[1].lower() in (".pdb", ".o", ".obj"):
                continue
            copy_file(os.path.join(src, rel), os.path.join(own, rel))
        try:
            refresh(own, lean)
        except LeanError as e:
            fail(str(e))
        check_m28(lean)
        n = 0
        for d, _, names in os.walk(lean):
            for f in names:
                at = os.path.join(d, f)
                copy_file(at, os.path.join(stage, "mods", "m28-variant", os.path.relpath(at, lean)))
                n += 1
    return n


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
        "Supreme Commander: Forged Alliance installed on this PC (on Steam). You choose how to play:",
        "  With FAF (Forged Alliance Forever, faforever.com): FAF installed too, and any game or replay opened in",
        "  it once, so that it has fetched its game files. M28AI, our Remastered AI and FAF's mods need FAF.",
        "  Without FAF: the original game and its own AIs, nothing else to install.",
        "Replays and saved games open only the way they were played. To change the choice, run the installer again;",
        "it is kept in the file install.cfg beside the program, in the line files = faf or files = plain.",
        "FA Remastered READS the game's and FAF's files where they are and never writes, moves or deletes any of",
        "them. Nothing of the original game's files or of FAF's is in this folder.",
        "",
        "What is in this folder",
        "----------------------",
        "  FA Remastered.exe   the program",
        "  dxcompiler.dll      Microsoft's DirectX Shader Compiler, which the program needs to draw; its",
        "                      licence is dxcompiler-LICENSE.txt",
        "  shaders_shipped\\    shaders compiled in advance, so that the first start is quick",
        "  films\\              the main menu's film (a video and its first frame for each screen height)",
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


# What the program is compiled from (build_ui.py): a profile is for these as they were. Not the rest of ui/ (tests, Lua,
# tools, notes): a change there leaves the program's code as it was.
PGO_SOURCES = ("src", "render", "third_party", ":(glob)ui/**/*.cpp", ":(glob)ui/**/*.h", ":(glob)ui/**/*.inc", ":(glob)ui/**/*.c",
               "ui/build_ui.py")


def profile_key(path):
    """The profile's key as build_ui.py --pgo-use puts it in the program's stamp (", PGO <name> <key>")."""
    with open(path, "rb") as f:
        return hashlib.sha1(f.read()).hexdigest()[:16]


def check_profile(path):
    """The release's profile (docs/ui-pgo.md): there, not empty, every training run in its record with counts, and
    made from the same sources as this checkout's (its record's commit, git diff over PGO_SOURCES, and no uncommitted
    change there). Its record (the dict) or a REFUSED stop: an older profile would build silently slower."""
    path = os.path.abspath(path)
    if not os.path.isfile(path) or os.path.getsize(path) == 0:
        fail(f"no profile at {path} (or an empty one): record it (docs/ui-pgo.md), or --plain for the plain build")
    try:
        with open(path + ".json", encoding="utf-8") as f:
            rec = json.load(f)
    except (OSError, ValueError) as e:
        fail(f"the profile's record {path}.json is missing or unreadable ({e}): record the profile with ui/tools/pgo_record.py")
    if not isinstance(rec, dict) or not isinstance(rec.get("runs", []), list) or not all(isinstance(r, dict) for r in rec.get("runs", [])):
        fail(f"the profile's record {path}.json is not a record of ui/tools/pgo_record.py: record the profile again")
    if not re.fullmatch(r"[0-9a-f]{40}", str(rec.get("commit", ""))):
        fail(f"the profile's record names no full commit ({rec.get('commit')!r}): record the profile again")
    if rec.get("sha256") != sha256_of(path):
        fail(f"{path} is not the file its record describes (sha256): record it again")
    runs = rec.get("runs") or []
    empty = [r.get("name") for r in runs if not r.get("bytes")]
    if not runs or empty:
        fail(f"the profile's record has {'no training runs' if not runs else 'empty runs: ' + ', '.join(map(str, empty))}: record it again")
    made_from = rec.get("commit", "")
    try:
        git("cat-file", "-e", made_from + "^{commit}")
        changed = git("diff", "--name-only", made_from, "HEAD", "--", *PGO_SOURCES).split()
    except (OSError, subprocess.CalledProcessError):
        fail(f"the profile was made from commit {made_from!r}, which this checkout does not have: record it again")
    # (untracked files too: the build compiles a new source file that git does not know yet)
    dirty = git("status", "--porcelain", "--untracked-files=normal", "--", *PGO_SOURCES).split("\n")
    dirty = [l for l in dirty if l.strip()]
    if changed or dirty:
        fail(f"the profile is stale: {len(changed)} source file(s) changed since its commit {made_from[:12]} "
             f"({', '.join(changed[:3])}{' ...' if len(changed) > 3 else ''}){' and uncommitted changes' if dirty else ''}: "
             "record it again on this checkout (docs/ui-pgo.md), or --plain")
    say(f"the profile {os.path.basename(path)}: {len(runs)} training runs, made {rec.get('made', '?')} from {made_from[:12]}, the same sources")
    return rec


def cmd_program(a):
    stage = os.path.abspath(a.out)
    if os.path.exists(stage) and os.listdir(stage):
        fail(f"{stage} is not empty: give an empty or new folder (nothing in it is deleted for you)")
    if bool(a.exe) == bool(a.build):
        fail("give either --exe <built exe> or --build")
    if bool(a.profile) == bool(a.plain):
        fail("give either --profile <file.profdata> (the release: profile-guided, docs/ui-pgo.md) or --plain (the fallback)")
    profile = check_profile(a.profile) if a.profile else None
    commit, date = commit_info()
    made = now_text()
    t0 = time.time()
    # The program: built here (build_ui.py --lto --gui into <stage>/../build), or the one given.
    if a.build:
        out = os.path.join(os.path.dirname(stage), "build")
        pgo = ["--pgo-use", os.path.abspath(a.profile)] if profile else []
        say(f"building: build_ui.py --lto --gui {' '.join(pgo)} --out {out}")
        r = subprocess.run([sys.executable, "-X", "utf8", os.path.join(UI, "build_ui.py"), "--lto", "--gui", *pgo, "--out", out])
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
    if profile:
        # (the program built with THIS profile, by --lto, at this checkout's commit: a training build, another profile or
        # another commit is refused)
        want = f", LTO, PGO {os.path.basename(a.profile)} {profile_key(a.profile)}"
        if not (stamp or "").endswith(want) or "-dirty" in (stamp or ""):
            fail(f"the program's stamp ({stamp}) is not a --lto build with the profile named ({want.lstrip(', ')}): build it "
                 "with --build, or give --plain")
        if not commit.startswith(stamp.split(",")[0]):
            fail(f"the program was built at {stamp.split(',')[0]}, this checkout is {commit}: the profile is checked for this checkout")
    if a.plain and ", PGO " in (stamp or ""):
        fail(f"--plain, but the program is profile-guided ({stamp})")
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
    # The main menu's film (the default Menu Background since 2026-12-18): all six files or none, checked here too.
    films = os.path.abspath(a.films) if a.films else None
    if films:
        missing = [n for n in FILM_FILES if not os.path.isfile(os.path.join(films, n))]
        if missing:
            fail(f"--films {films}: {', '.join(missing)} missing (all of {', '.join(FILM_FILES)} ship together)")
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
    # The main menu's film (checked above).
    if films:
        for n in FILM_FILES:
            copy_file(os.path.join(films, n), os.path.join(stage, "films", n))
        say(f"films: {len(FILM_FILES)} files from {films}")
    else:
        say("WARNING: no --films: the main menu's film is left out, and the menu plays the live flight instead")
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
            say(f"mods/{name}: {stage_m28(src, stage)} files (the lean copy, tools/lean_mod.py)")
            continue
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
    n, total = write_manifest(stage, commit, date, made, {"program_stamp": stamp, "pe_subsystem": sub,
        "profile": ({"sha256": profile["sha256"], "key": profile_key(a.profile), "commit": profile.get("commit"), "made": profile.get("made"),
                     "recipe": profile.get("recipe"), "runs": len(profile["runs"])} if profile else "plain (--plain)")})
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
        if name.lower() == "_maps":
            # (the maps' drawn-only files, laid out as under /maps, a folder per map: no export/moho64 of their own;
            # mounted from <root>/_maps, render/remasters.cpp [mapprops], so they keep that path in the pack)
            if has_hold(folder):
                notes.append(f"left out {name}: a HOLD file")
                continue
            for rel in walk_files(folder):
                low = rel.lower()
                if PRIVATE in low:  # (at any depth: a map's folder or file of the private faction's refuses the pack)
                    fail(f"{name}/{rel} is the private faction's: never in any package")
                if os.path.basename(low) in MAPS_LAB_NOTES:
                    continue
                out.append((os.path.join(folder, rel), f"{arc_root}/{name}/{rel}"))
            shared.append(name)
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


def name_list(text):
    return [o.strip() for o in (text or "").split(",") if o.strip()]


def inner_path(arc):
    """A packed file's path inside its unit's export/moho64 folder (units/<ID>/export/moho64/<this>) or its map's
    folder (maps/<map>/<this>): what --files / --except-files match."""
    parts = arc.split("/")
    if len(parts) > 4 and parts[2:4] == ["export", "moho64"]:
        return "/".join(parts[4:])
    return "/".join(parts[2:])


def files_match(arc, patterns):
    """Whether a packed file matches one of the patterns (fnmatch, case ignored): against its path inside the unit's
    or map's folder, and against its file name alone."""
    rel = inner_path(arc).lower()
    base = rel.rsplit("/", 1)[-1]
    return any(fnmatch.fnmatchcase(rel, p.lower()) or fnmatch.fnmatchcase(base, p.lower()) for p in patterns)


# The faction of a unit by its id's letters (the original game's scheme: U = the game, X = Forged Alliance, D and Z =
# FAF's additions and support factories, S = FAF-only units such as SRL0310; the SECOND letter is the faction). Any
# other id (other people's mods, which are refused anyway, or a new scheme) is "other".
FACTION_FIRST = "UXDZS"
FACTION_LETTER = {"E": "uef", "R": "cybran", "A": "aeon", "S": "seraphim"}
FACTIONS = ("uef", "cybran", "aeon", "seraphim", "other")
FACTION_WORDS = {"uef": "uef", "cybran": "cybran", "aeon": "aeon", "seraphim": "seraphim"}


def faction_of(unit_id):
    u = unit_id.upper()
    if len(u) >= 3 and u[0] in FACTION_FIRST and u[1] in FACTION_LETTER:
        return FACTION_LETTER[u[1]]
    return "other"


def faction_doubt(folder, faction):
    """A word on the unit's own notes (unit.json "name") naming another faction than its id's letters, or None."""
    p = os.path.join(folder, "unit.json")
    try:
        with open(p, encoding="utf-8", errors="replace") as f:
            name = str(json.load(f).get("name", "")).lower()
    except (OSError, ValueError, AttributeError):
        return None
    said = [w for w in FACTION_WORDS if re.search(r"\b" + w + r"\b", name)]
    if said and faction not in said:
        return f"its unit.json names {', '.join(said)} ({name!r}), its id says {faction}"
    return None


# The maps' drawn-only files (_maps) ship only with a licence record per map folder (the engine's release condition,
# 2026-12-16): <map>/LICENCES.json, {"files": {"<path below the map's folder>": {"licence": "CC0-1.0" | "own", "source":
# "<where it came from: a CC0 library's page, or who made it>", "original_derived": false}}}, one entry for every file the
# pack takes. Nothing made from the original game's own files (its textures, models) may ship, so original_derived must
# be written out: false, or "stock_heights" for a file computed from a map's stock heightfield (masks, surround
# heights), which ships by Chris's word (2026-12-16, to visuals: "ship as is"), and then with a "basis" naming that word;
# or another mark of MAPS_STOCK_CLASSES below (stock_data, stock_skeleton), each for its file types only, each with its
# basis: Chris 2026-10-18, docs/engine-distribution.md 3.1 answer 2, "Assets with GPG data: ship them", repeated 12-16
# ("ship everything as is"). The game's own textures, models and sounds stay refused. FAF's files have no mark:
# FAForever/fa has no licence (3.1 answer 1), so they are never shipped. The pack counts each mark (pack.json
# maps_<mark>). --maps-unverified packs without the check for the lab only: the
# pack says "lab_only" and publish refuses it.
MAPS_LICENCES = "licences.json"
# Forged Alliance's own map folders (the Steam install's maps/, 2026-12-16): a map folder WITHOUT its .scmap ships only
# as side files for one of these, which the player has.
STOCK_MAPS = ({f"SCMP_{i:03d}" for i in range(1, 41)} | {f"X1CA_{i:03d}" for i in range(1, 7)} | {"X1CA_TUT"}
              | {f"X1MP_{i:03d}" for i in list(range(1, 13)) + [14, 17]})
# Shared folders of the units' tree under the same licence record as a map's folder, one LICENCES.json at the folder
# (the engine, 12-16: every shipped file recorded before the first public release, each folder gated as its record
# lands: _terrain first; _effects, _ui and the units' textures / meshes to follow).
RECORDED_FOLDERS = ("_terrain",)
# What a side folder may hold: files the renderer reads, never one the game loads as a map, script or blueprint.
SIDE_FILE_TYPES = {".json", ".bin", ".png", ".dds", ".jpg", ".scm"}
MAPS_LICENCE_KINDS = {"CC0-1.0", "own"}
# The marks for our files that carry something of the original's, each shipped only with a basis (whose word), each
# for the file types named (None: any). stock_heights: computed from a map's stock heightfield (Chris 12-16);
# stock_data: data carrying the original's values (3.1 answer 2, 10-18 + 12-16); stock_skeleton: our model geometry on
# the original's bone table, .scm only (the engine, 12-16, on 3.1 answer 2).
MAPS_STOCK_CLASSES = {"stock_heights": None, "stock_data": {".lua", ".bp"}, "stock_skeleton": {".scm"}}


def map_file_of(src, map_roots=()):
    """Which map's folder a packed file lies in: (folder, path below it), "loose" for a file directly in a _maps folder,
    or None for a file of no map. A map's folder is the one below a folder named _maps on the file's path as written
    or as resolved (junctions), or below one of map_roots (the maps kind's --from)."""
    if not isinstance(src, str):
        return None
    for path in (os.path.abspath(src), os.path.realpath(src)):
        parts = os.path.normpath(path).replace("\\", "/").split("/")
        at = [k for k, p in enumerate(parts) if p.lower() == "_maps"]
        if at:
            i = at[-1]
            break
        rec = [k for k, p in enumerate(parts) if p.lower() in RECORDED_FOLDERS]
        if rec and rec[-1] + 1 < len(parts):  # (a recorded shared folder: its record sits in the folder itself)
            return "/".join(parts[:rec[-1] + 1]), "/".join(parts[rec[-1] + 1:])
    else:
        written = os.path.normcase(os.path.normpath(os.path.abspath(src)))
        roots = [os.path.normcase(os.path.normpath(os.path.abspath(r))) for r in map_roots]
        root = next((r for r in roots if written.startswith(r + os.sep)), None)
        if root is None:
            return None
        parts = os.path.normpath(os.path.abspath(src)).replace("\\", "/").split("/")
        i = len(root.replace("\\", "/").split("/")) - 1
    if i + 2 >= len(parts):
        return "loose"
    return "/".join(parts[:i + 2]), "/".join(parts[i + 2:])


# A map's STOCK_BUILDS.json names blueprints that are not shipped but built on the player's PC, in memory at every
# start (ui/app/stock_builds.cpp, main.cpp), from the player's own env.nx2 (FAF) or env.scd (Steam) plus our fields (Chris via visuals 2026-12-16, "that is
# fine": FAForever/fa has no licence, so no byte or number of FAF's ships): {"files": {"<path below the map>.bp":
# {"base": "/<path in env.nx2 / env.scd>.bp", "set": {"<dotted field>": <JSON value, replacing the field whole>},
# "unset": ["<dotted field>"]}}}. The pack leaves the named .bp out, ships STOCK_BUILDS.json (in the licence record like
# any file) and says pack.json stock_builds: N.
STOCK_BUILDS = "stock_builds.json"


def stock_builds(entries, extra, map_roots=()):
    """The entries without the blueprints their maps' STOCK_BUILDS.json build on the player's PC (each such file
    checked: every target a .bp of the map's folder, with a base .bp path, a "set" of fields and an "unset" list)."""
    def no_constant(name):
        raise ValueError(name + " is no number")

    def no_twice(pairs):
        if len({k for k, _ in pairs}) != len(pairs):
            raise ValueError("a name given twice: " + ", ".join(sorted({k for k, _ in pairs if [p[0] for p in pairs].count(k) > 1})[:3]))
        return dict(pairs)

    def value_ok(v):  # (what ui/app/stock_builds.cpp writes: no null, no control characters but \n and \t)
        if isinstance(v, str):
            return not any(ord(c) < 32 and c not in "\n\t" for c in v)
        if isinstance(v, list):
            return all(value_ok(x) for x in v)
        if isinstance(v, dict):
            return all(value_ok(k) and value_ok(x) for k, x in v.items())
        return v is not None

    folders = sorted({w[0] for w in (map_file_of(s, map_roots) for s, _ in entries) if isinstance(w, tuple)})
    skip, problems, count = set(), [], 0
    for folder in folders:
        names = [n for n in os.listdir(folder) if n.lower() == STOCK_BUILDS] if os.path.isdir(folder) else []
        if not names:
            continue
        m = os.path.basename(os.path.dirname(folder)) + "/" + os.path.basename(folder)
        try:
            with open(os.path.join(folder, names[0]), encoding="utf-8-sig") as f:  # (as strict as the game's reader)
                files = json.load(f, parse_constant=no_constant, object_pairs_hook=no_twice)["files"]
            if not isinstance(files, dict):
                raise ValueError("\"files\" is not an object")
        except (OSError, ValueError, KeyError, TypeError) as e:
            problems.append(f"{m}/{STOCK_BUILDS.upper()}: unreadable or not {{\"files\": {{...}}}} ({e})")
            continue
        for rel, e in files.items():
            rel_ = str(rel).replace("\\", "/")
            field_ok = lambda k: isinstance(k, str) and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*", k)
            inside = os.path.normcase(os.path.normpath(os.path.join(folder, rel_))).startswith(
                os.path.normcase(os.path.normpath(folder)) + os.sep)
            if not rel_.lower().endswith(".bp") or ".." in rel_.split("/") or rel_.startswith("/") \
                    or os.path.isabs(rel_) or ":" in rel_ or not inside:
                problems.append(f"{m}/{rel_}: a build target must be a .bp below the map's folder")
            elif not os.path.isfile(os.path.join(folder, rel_)):
                problems.append(f"{m}/{rel_}: no such file in the map's folder (a build target names the lab's copy)")
            elif not isinstance(e, dict) or not isinstance(e.get("base"), str) or not e["base"].startswith("/") \
                    or not e["base"].lower().endswith(".bp"):
                problems.append(f"{m}/{rel_}: no \"base\" (the /path.bp inside env.nx2 / env.scd)")
            elif not isinstance(e.get("set"), dict) or not all(field_ok(k) for k in e["set"]):
                problems.append(f"{m}/{rel_}: \"set\" is not an object of dotted field names")
            elif not value_ok(e["set"]):
                problems.append(f"{m}/{rel_}: \"set\" holds a null or a control character")
            elif not isinstance(e.get("unset", []), list) or not all(field_ok(k) for k in e.get("unset", [])):
                problems.append(f"{m}/{rel_}: \"unset\" is not a list of dotted field names")
            else:
                skip.add(os.path.normcase(os.path.normpath(os.path.join(folder, rel_))))
                count += 1
        here = {os.path.normcase(os.path.normpath(os.path.join(*w))): w[1].replace("\\", "/").lower()
                for w in (map_file_of(s, map_roots) for s, _ in entries) if isinstance(w, tuple) and w[0] == folder}
        if skip & set(here) and STOCK_BUILDS not in here.values():  # (--files / --except-files took the file away, not its blueprints)
            problems.append(f"{m}/{STOCK_BUILDS.upper()}: not among the files to pack, so nothing would build its blueprints")
    if problems:
        fail(f"{len(problems)} problem(s) in STOCK_BUILDS.JSON:\n  " + "\n  ".join(problems[:12])
             + (f"\n  ... and {len(problems) - 12} more" if len(problems) > 12 else ""))
    if not count:
        return entries
    kept = []
    for s, a in entries:
        w = map_file_of(s, map_roots)
        if isinstance(w, tuple) and os.path.normcase(os.path.normpath(os.path.join(w[0], w[1]))) in skip:
            continue
        kept.append((s, a))
    extra["stock_builds"] = count
    say(f"maps: {count} blueprint(s) left out, to be built on the player's PC from their own game files (STOCK_BUILDS.json)")
    return kept


def maps_licences(entries, unverified, extra, map_roots=()):
    """Stops when a file taken from a _maps folder has no licence record (see MAPS_LICENCES), unless --maps-unverified:
    then the pack is marked lab_only, which publish refuses. Keyed on where each file comes FROM (any folder named _maps
    on its path: the units' _maps, a mod's own, a _maps given as --from), not on its name in the pack; a pack whose
    _maps files all passed is marked maps_licence_checked, which publish requires of any pack holding _maps files.
    The path as written AND as resolved are both looked at (a junction or link into a _maps folder is checked too). And
    the engine, 12-16: every pack carrying map files is under the same record, so map_roots (the maps kind's --from)
    names folders whose every subfolder is a map's, checked the same way."""
    maps, loose = {}, []
    for src, arc in entries:
        where = map_file_of(src, map_roots)
        if where is None:
            continue
        if where == "loose":
            loose.append(arc)
            continue
        maps.setdefault(where[0], []).append(where[1])
    if not maps and not loose:
        return
    if unverified:
        extra["lab_only"] = True
        say(f"--maps-unverified: _maps ({', '.join(sorted(os.path.basename(f) for f in maps) + loose)}) packed WITHOUT its "
            "licence check: this pack is for the lab only (pack.json lab_only; publish refuses it)")
        return
    problems = [f"{arc}: directly in _maps, in no map's folder (no licence record can name it)" for arc in loose]
    stock = {}
    for folder, files in sorted(maps.items()):
        m = os.path.basename(os.path.dirname(folder)) + "/" + os.path.basename(folder)  # (_maps/<map> or maps/<map>)
        record = [n for n in (os.listdir(folder) if os.path.isdir(folder) else []) if n.lower() == MAPS_LICENCES]
        if not record:
            problems.append(f"{m}: no {MAPS_LICENCES.upper()} (a licence for each of its {len(files)} files)")
            continue
        try:
            with open(os.path.join(folder, record[0]), encoding="utf-8-sig") as f:
                listed = {str(k).replace("\\", "/").lower(): v for k, v in (json.load(f).get("files") or {}).items()}
        except (OSError, ValueError, AttributeError) as e:
            problems.append(f"{m}/{MAPS_LICENCES.upper()}: unreadable or not {{\"files\": {{...}}}} ({e})")
            continue
        for rel in files:
            if rel.lower() == MAPS_LICENCES:
                continue
            e = listed.get(rel.lower())
            if not isinstance(e, dict):
                problems.append(f"{m}/{rel}: not in its {MAPS_LICENCES.upper()}")
            elif not isinstance(e.get("licence"), str) or e["licence"] not in MAPS_LICENCE_KINDS:
                problems.append(f"{m}/{rel}: licence {e.get('licence')!r}, not one of {', '.join(sorted(MAPS_LICENCE_KINDS))}")
            elif not isinstance(e.get("source"), str) or not e["source"].strip():
                problems.append(f"{m}/{rel}: no source")
            elif isinstance(e.get("original_derived"), str) and e["original_derived"] in MAPS_STOCK_CLASSES:
                kind_ = e["original_derived"]
                types = MAPS_STOCK_CLASSES[kind_]
                if not isinstance(e.get("basis"), str) or not e["basis"].strip():
                    problems.append(f"{m}/{rel}: original_derived {kind_} without a basis (whose word it ships on)")
                elif types and os.path.splitext(rel.lower())[1] not in types:
                    problems.append(f"{m}/{rel}: {kind_} is only for {', '.join(sorted(types))} files; the game's own "
                                    "textures, models and sounds never ship")
                else:
                    stock[kind_] = stock.get(kind_, 0) + 1
            elif e.get("original_derived") is not False:
                problems.append(f"{m}/{rel}: original_derived is not false nor one of {', '.join(sorted(MAPS_STOCK_CLASSES))} "
                                "(nothing else made from the original game ships)")
    if problems:
        fail(f"{len(problems)} file(s) of maps / recorded folders without a licence fit to ship (or --maps-unverified, for the lab only):\n  "
             + "\n  ".join(problems[:12]) + (f"\n  ... and {len(problems) - 12} more" if len(problems) > 12 else ""))
    extra["maps_licence_checked"] = True
    for kind_, n in sorted(stock.items()):
        extra["maps_" + kind_] = n
        say(f"maps: {n} file(s) marked {kind_}, shipped by the basis their records name")


def has_maps_files(listing):
    """Whether a pack's pack-files.json names any file below a folder called _maps (any depth, any case)."""
    files = listing.get("files", []) if isinstance(listing, dict) else []
    return any(any(f"/{d}/" in "/" + str(f.get("path", "")).replace("\\", "/").lower() for d in ("_maps",) + RECORDED_FOLDERS)
               for f in files if isinstance(f, dict))


def refuse_bought(entries):
    """Stops when a chosen file is one of the bought ones, or one of our texts (a map's or an overlay's materials.json, the
    ground's remap.json, a rock.json) names one: shipped without it, that ground would be missing."""
    for src, arc in entries:
        if BOUGHT.search(arc):
            fail(f"{arc}: made from a bought Fab file: never in any package")
        if arc.lower().endswith((".json", ".lua", ".bp")):
            if isinstance(src, bytes):
                text = src.decode("utf-8", "replace")
            else:
                with open(src, encoding="utf-8", errors="replace") as f:
                    text = f.read()
            m = re.search(r"[\w/.]*(?:" + BOUGHT.pattern + r")\w*", text, re.I)
            if m:
                fail(f"{arc} names {m.group(0)}, made from a bought Fab file, which is in no package: give it another material")


def select_files(a):
    """What one pack holds, by the kind's rules (nothing refused today slips in: --except, --files, --except-files and
    --faction only narrow what those rules let through). Returns (kind, arc_root, entries [(source path or bytes,
    name in the pack)], extra pack.json fields)."""
    kind = a.kind
    src = os.path.abspath(getattr(a, "from"))
    if not os.path.isdir(src):
        fail(f"--from {src}: no such folder")
    if PRIVATE in src.lower().replace("\\", "/"):
        fail(f"--from {src}: the private faction's folder never goes into any package")
    only = name_list(a.only)
    if any(PRIVATE in o.lower() for o in only):
        fail("--only names the private faction: never in any package")
    excepted = name_list(getattr(a, "except_", None))
    files_in_ = name_list(getattr(a, "files", None))
    files_out = name_list(getattr(a, "except_files", None))
    faction = getattr(a, "faction", None)
    if faction and kind not in ("units", "units-faf"):
        fail(f"--faction is for kind units and units-faf (unit ids), not {kind}")
    if (excepted or files_in_ or files_out) and kind == "units-mods":
        fail("--except, --files and --except-files are for kinds maps, units and units-faf")
    arc_root = KINDS[kind]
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
        missing = [e for e in excepted if e not in names and not os.path.isdir(os.path.join(src, e))]
        if missing:
            fail(f"--except names map folders that are not in {src}: {', '.join(missing)}")
        names = [n for n in names if n not in excepted]
        for name in names:
            if PRIVATE in name.lower():
                fail(f"maps/{name}: the private faction's: never in any package")
            folder = os.path.join(src, name)
            own = name.lower() + ".scmap"
            if name.upper() in STOCK_MAPS and any(f.lower().endswith(".scmap") for f in walk_files(folder)):
                fail(f"maps/{name}: a stock map's name with a .scmap in it: a stock map ships only as side files, never "
                     "as a map of ours (its own map stays the player's)")
            if not any(f.lower() == own for f in os.listdir(folder)):
                # (the engine, 12-16: a folder without its .scmap is "side files for a map the player has", Astra's
                # campaign look being the default: render-only, under the licence record like any map folder)
                if name.upper() not in STOCK_MAPS:
                    fail(f"maps/{name}: no {name}.scmap in it, and no stock map is called {name}: neither a map nor side "
                         "files for one the player has")
                files = [r for r in walk_files(folder) if os.path.basename(r).lower() not in MAPS_LAB_NOTES]
                bad = [r for r in files if os.path.splitext(r.lower())[1] not in SIDE_FILE_TYPES]
                if bad:
                    fail(f"maps/{name}: side files for the stock map hold {', '.join(bad[:6])}: a side folder is render-only, "
                         f"only {', '.join(sorted(SIDE_FILE_TYPES))} (the mission's map, scripts and props stay the player's own)")
                entries.extend((os.path.join(folder, r), f"{arc_root}/{name}/{r}") for r in files)
                extra.setdefault("side_maps", []).append(name)
                say(f"maps/{name}: side files for the stock map the player has ({len(files)} files, render-only)")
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
        # (the narrowing, AFTER the refusals: a folder the rules left out never comes back by these)
        have = {n.lower() for n in ids + shared}
        missing = [e for e in excepted if e.lower() not in have and not os.path.isdir(os.path.join(src, e))]
        if missing:
            fail(f"--except names what is not in {src}: {', '.join(missing)}")
        drop = {e.lower() for e in excepted}
        if faction:
            if faction not in FACTIONS:
                fail(f"--faction {faction}: one of {', '.join(FACTIONS)}")
            for n in ids:
                if faction_of(n) == faction:
                    doubt = faction_doubt(os.path.join(src, n), faction)
                    if doubt:
                        say(f"WARNING: {n}: {doubt}")
            drop |= {n.lower() for n in ids if faction_of(n) != faction}
            drop |= {n.lower() for n in shared}  # (the shared folders belong to no faction)
            extra["faction"] = faction
        ids = [n for n in ids if n.lower() not in drop]
        shared = [n for n in shared if n.lower() not in drop]
        entries = [e for e in entries if e[1].split("/")[1].lower() not in drop]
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
        mods_doc = {"made": a.made or now_text(), "why": "the mods' remasters of this pack (package.py)", "mods": packed_mods}
        entries.insert(0, (json.dumps(mods_doc, indent=1).encode("utf-8"), f"{arc_root}/MODS.json"))
    else:
        fail(f"unknown kind {kind}")
    for n in notes:
        say(n)
    if files_in_ or files_out:
        before = len(entries)
        entries = [e for e in entries if (not files_in_ or files_match(e[1], files_in_)) and not files_match(e[1], files_out)]
        say(f"--files {files_in_ or '(all)'} --except-files {files_out or '(none)'}: {len(entries)} of {before} files")
        extra["files"] = files_in_
        extra["except_files"] = files_out
    refuse_bought(entries)
    entries = stock_builds(entries, extra, [src] if kind == "maps" else ())
    maps_licences(entries, getattr(a, "maps_unverified", False), extra, [src] if kind == "maps" else ())
    if not entries:
        fail("no files to pack")
    return kind, arc_root, entries, extra


def cmd_pack(a):
    fmt = a.format
    if fmt not in (1, 2):
        fail(f"--format {fmt}: 1 or 2")
    if fmt == 1 and (a.split_top or a.group or a.requires_pack):
        fail("--split-top, --group and --requires-pack need --format 2")
    kind, arc_root, entries, extra = select_files(a)
    if fmt == 2:
        make_pack2(a, kind, arc_root, entries, extra)
    else:
        write_pack1(a, kind, arc_root, entries, extra)


def write_pack1(a, kind, arc_root, entries, extra):
    """Today's form ("fapack 1"): every entry stored (or --deflate: deflated by zipfile), no filter, no copies."""
    commit, date = commit_info()
    inline = [(s, arc) for s, arc in entries if isinstance(s, bytes)]
    entries = [(s, arc) for s, arc in entries if not isinstance(s, bytes)]
    total = 0
    for p, _ in entries:
        total += os.path.getsize(p)
    name = a.name or os.path.splitext(os.path.basename(a.out))[0]
    info = {"format": FORMAT1, "name": name, "kind": kind, "root": arc_root, "made": a.made or now_text(), "commit": commit,
            "commit_date": date, "file_count": len(entries) + len(inline), "bytes": total,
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
        for text, arc in inline:
            z.writestr(arc, text)
            listed.append({"path": arc, "bytes": len(text), "sha256": hashlib.sha256(text).hexdigest()})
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


# ---- fapack 2: deflate, the block filters, identical files once, the standard / hd split -------------------------
# docs/ui-answers.md (the entry "fapack 2") has the format field by field and the filters byte by byte, for the
# installer's C++ reader. Packing may use numpy (if it is importable) for the bc7m filter; everything that READS a pack
# (unpack, fetch, verify) uses the standard library alone.

FORMAT1, FORMAT2 = "fapack 1", "fapack 2"
FORMATS = (FORMAT1, FORMAT2)
DEFLATE_LEVEL = 6       # (measured against 9 on 2026-11-28: docs/ui-answers.md, "fapack 2")
MIN_GAIN = 0.01         # (an entry that deflate makes less than 1 % smaller is stored as it is)
FILTERS = ("t16", "t8", "bc7m")
DDS_HEADERS = (128, 148)  # (a DDS header: 128 bytes, or 148 with the DX10 extension)
HD_SUFFIX = ".fatop"    # (an hd pack's entry: <the file's path>.fatop = the file's header and its top level)
GROUPS = ("", "hd", "ultra")
SPLIT_MIN_SIDE = 2048   # (the positive list: textures whose larger side is at least this)
WINDOW_PER_WORKER = 2   # (files handed out ahead of the writer, per worker: bounds the memory)

# DXGI formats of the block-compressed kinds -> (name, bytes per 4x4 block); the legacy four-letter codes likewise.
DXGI_BLOCK = {}
for _k, _v in (((70, 71, 72), ("BC1", 8)), ((73, 74, 75), ("BC2", 16)), ((76, 77, 78), ("BC3", 16)), ((79, 80, 81), ("BC4", 8)),
               ((82, 83, 84), ("BC5", 16)), ((94, 95, 96), ("BC6H", 16)), ((97, 98, 99), ("BC7", 16))):
    for _d in _k:
        DXGI_BLOCK[_d] = _v
FOURCC_BLOCK = {b"DXT1": ("BC1", 8), b"DXT2": ("BC2", 16), b"DXT3": ("BC2", 16), b"DXT4": ("BC3", 16), b"DXT5": ("BC3", 16),
                b"ATI1": ("BC4", 8), b"BC4U": ("BC4", 8), b"BC4S": ("BC4", 8), b"ATI2": ("BC5", 16), b"BC5U": ("BC5", 16),
                b"BC5S": ("BC5", 16)}
FORMAT_FILTERS = {"BC1": ("t8",), "BC4": ("t8",), "BC2": ("t16",), "BC3": ("t16",), "BC5": ("t16",), "BC6H": ("t16",),
                  "BC7": ("t16", "bc7m")}


def dds_info(head, size):
    """What a DDS file's header says (its first 148 bytes are enough), or None for what is not a DDS: format, block
    size (None: not block-compressed), width, height, levels, header length, cube / array / volume, the size of every
    level, and `fills`: the header and the levels are exactly the file."""
    if len(head) < 128 or head[:4] != b"DDS " or struct.unpack_from("<I", head, 4)[0] != 124:
        return None
    flags, h, w, pitch, depth, mips = struct.unpack_from("<6I", head, 8)
    pf_flags, = struct.unpack_from("<I", head, 80)
    fourcc = bytes(head[84:88])
    caps2, = struct.unpack_from("<I", head, 112)
    hdr, arr, dim, cube = 128, 1, 3, bool(caps2 & 0x200)
    if pf_flags & 0x4 and fourcc == b"DX10":
        if len(head) < 148:
            return None
        dxgi, dim, misc, arr, _ = struct.unpack_from("<5I", head, 128)
        hdr = 148
        fmt, blk = DXGI_BLOCK.get(dxgi, (f"DXGI {dxgi}", None))
        cube = cube or bool(misc & 0x4)
    elif pf_flags & 0x4:
        fmt, blk = FOURCC_BLOCK.get(fourcc, ("four-letter " + fourcc.decode("latin1"), None))
    else:
        fmt, blk = "uncompressed", None
    mips = mips if (flags & 0x20000 and mips) else 1
    volume = bool(flags & 0x800000 and depth > 1) or bool(caps2 & 0x200000) or dim == 4
    levels = []
    if blk and w >= 1 and h >= 1:
        ww, hh = w, h
        for _ in range(mips):
            levels.append(max(1, (ww + 3) // 4) * max(1, (hh + 3) // 4) * blk)
            ww, hh = max(1, ww // 2), max(1, hh // 2)
    return {"format": fmt, "block": blk, "width": w, "height": h, "mips": mips, "header": hdr, "cube": cube, "array": arr,
            "volume": volume, "levels": levels, "flags": flags,
            "fills": bool(levels) and not cube and arr == 1 and not volume and hdr + sum(levels) == size}


def reduced_header(head, info):
    """The header of the same texture at half the size with one level fewer (the DX10 extension unchanged)."""
    hb = bytearray(head[:info["header"]])
    w2, h2 = max(1, info["width"] // 2), max(1, info["height"] // 2)
    struct.pack_into("<II", hb, 12, h2, w2)
    struct.pack_into("<I", hb, 28, info["mips"] - 1)
    if info["flags"] & 0x80000:     # (DDSD_LINEARSIZE: the top level's size in bytes)
        struct.pack_into("<I", hb, 20, info["levels"][1])
    elif info["flags"] & 0x8:       # (DDSD_PITCH: one row of blocks)
        struct.pack_into("<I", hb, 20, max(1, (w2 + 3) // 4) * info["block"])
    return bytes(hb)


GROUND_MATERIAL = re.compile(r"^env/remaster/[^/]+/[a-z0-9_]+_(albedo|normal|arh)_4k\.dds$")
GROUND_IN_NORMAL_SET = re.compile(r"^env/remaster/masks/[a-z0-9_]+_snow_thin_cover\.dds$")
UNIT_ROLE = re.compile(r"^textures/[a-z0-9_]+?_(wreck_lab|lab_damage|lab)_(albedo|normal|spec|ao|masks)\.dds$")


def split_verdict(arc, kind, info):
    """(True, the list's name for it) for a texture on the POSITIVE LIST (its top level goes to the hd pack), else
    (False, why it stays whole). The renderer's rule: never "every DDS"."""
    if kind == "maps":
        return False, "the map's own files"
    if not arc.lower().endswith(".dds"):
        return False, "not a texture"
    if info is None:
        return False, "not a DDS"
    if not info["block"]:
        return False, f"not block-compressed ({info['format']})"
    if info["cube"]:
        return False, "a cube map"
    if info["array"] != 1 or info["volume"]:
        return False, "an array or a volume"
    if not info["fills"]:
        return False, "its levels do not fill the file"
    side = max(info["width"], info["height"])
    if info["mips"] != side.bit_length():
        return False, "no full level chain"
    if side < SPLIT_MIN_SIDE:
        return False, f"smaller than {SPLIT_MIN_SIDE}"
    folder = arc.split("/")[1]
    rel = inner_path(arc).lower()
    if folder == "_terrain":
        if "_8k" in rel:
            return False, "the ground's 8k tier (ground-ultra: whole, never split)"
        if GROUND_MATERIAL.match(rel):
            return True, "ground material map (" + GROUND_MATERIAL.match(rel).group(1) + ", 4k)"
        if GROUND_IN_NORMAL_SET.match(rel):
            # (the thin snow's cover is laid into the set of the wet and snow normals: render/textures.cpp
            # TextureCache::Layers takes a BC4 there only at the normals' size, so it halves with them)
            return True, "ground: the thin snow cover (in the normals' set)"
        return False, "ground: not a material map (masks, cover cards, models)"
    if folder == "_effects":
        return False, "effects (particles, decals, volumes, ramps)"
    if folder.startswith("_"):
        return False, "a shared folder that is not the ground"
    m = UNIT_ROLE.match(rel)
    if m and rel.split("/", 1)[1].startswith(folder.lower()):
        return True, f"unit {m.group(1).replace('_', ' ')} {m.group(2)}"
    return False, "not a unit texture role (albedo, normal, spec, ao, masks)"


# -- the filters (reversible; the bytes of a DDS after its header) ---------------------------------------------------
# t16 / t8: the bytes of each block (16 or 8 bytes) regrouped by their position: byte 0 of every block, then byte 1
# of every block, ... A tail shorter than one block stays as it is at the end. bc7m: byte 0 of every 16-byte block
# (in block order), then for each BC7 mode 0, 1, ..., 7 and last the blocks whose byte 0 is 0 (no mode, "8"), the
# other 15 bytes of that mode's blocks regrouped by position (byte 1 of each such block, then byte 2, ...); a group
# without blocks takes no bytes; the mode of a block is the position of the lowest set bit of its byte 0.

BC7_MODE = bytes((8 if v == 0 else (v & -v).bit_length() - 1) for v in range(256))
RUNS = re.compile(rb"(.)\1*", re.S)
_NUMPY = []


def numpy_or_none():
    """numpy for the packing side's bc7m, if it is importable and PACKAGE_NO_NUMPY is not 1 (a test hook)."""
    if not _NUMPY:
        np = None
        if os.environ.get("PACKAGE_NO_NUMPY") != "1":
            try:
                import numpy as np
            except ImportError:
                np = None
        _NUMPY.append(np)
    return _NUMPY[0]


def transpose(data, bs):
    return b"".join(data[i::bs] for i in range(bs))


def untranspose(data, bs):
    n = len(data) // bs
    out = bytearray(len(data))
    for i in range(bs):
        out[i::bs] = data[i * n:(i + 1) * n]
    return out


def bc7m_forward(whole, n):
    np = numpy_or_none()
    if np is not None:
        a = np.frombuffer(whole, np.uint8).reshape(n, 16)
        b0 = a[:, 0]
        modes = np.frombuffer(BC7_MODE, np.uint8)[b0]
        parts = [b0.tobytes()]
        for m in range(9):
            sel = a[modes == m, 1:]
            if len(sel):
                parts.append(sel.T.tobytes())
        return b"".join(parts)
    b0 = whole[0::16]
    modes = b0.translate(BC7_MODE)
    rest = bytearray(n * 15)
    for j in range(15):
        rest[j::15] = whole[j + 1::16]
    mv = memoryview(rest)
    groups = [[] for _ in range(9)]
    for r in RUNS.finditer(modes):
        s, e = r.span()
        groups[modes[s]].append(mv[s * 15:e * 15])
    return b"".join([b0] + [transpose(b"".join(g), 15) for g in groups if g])


def bc7m_inverse(t, n):
    b0 = t[:n]
    modes = b0.translate(BC7_MODE)
    pos, groups = n, [None] * 9
    for m in range(9):
        k = modes.count(m)
        if k:
            groups[m] = memoryview(untranspose(t[pos:pos + 15 * k], 15))
            pos += 15 * k
    if pos != len(t):
        raise ValueError("bc7m: the groups do not add up to the data")
    at, pieces = [0] * 9, []
    for r in RUNS.finditer(modes):
        s, e = r.span()
        m, ln = modes[s], (e - s) * 15
        pieces.append(groups[m][at[m]:at[m] + ln])
        at[m] += ln
    rest = b"".join(pieces)
    out = bytearray(n * 16)
    out[0::16] = b0
    for j in range(15):
        out[j + 1::16] = rest[j::15]
    return out


def filter_body(name, body):
    bs = 8 if name == "t8" else 16
    n = len(body) // bs
    whole, tail = body[:n * bs], body[n * bs:]
    if name == "bc7m":
        return bc7m_forward(whole, n) + tail
    return transpose(whole, bs) + tail


def unfilter_body(name, body):
    """The inverse of filter_body: the standard library alone (unpack, fetch, verify and the installer's reference)."""
    if name not in FILTERS:
        raise ValueError(f"unknown filter {name!r}")
    bs = 8 if name == "t8" else 16
    n = len(body) // bs
    whole, tail = body[:n * bs], body[n * bs:]
    out = bc7m_inverse(whole, n) if name == "bc7m" else untranspose(whole, bs)
    out += tail
    return out


def unfilter_entry(entry, name, header):
    """A filtered entry's bytes back to the file: the header as it is, the rest unfiltered."""
    return bytes(entry[:header]) + bytes(unfilter_body(name, entry[header:]))


def deflate(data, level):
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def encode(data, filters, header, level):
    """The smallest of: deflate of the bytes, deflate of the bytes through each filter (the header as it is); stored
    when deflate saves less than MIN_GAIN. Returns (zip method, filter or None, CRC of the entry's bytes, the
    entry's zip data)."""
    best = None
    for f in (None,) + tuple(filters):
        e = data if f is None else data[:header] + filter_body(f, data[header:])
        c = deflate(e, level)
        if best is None or len(c) < len(best[2]):
            best = (f, zlib.crc32(e), c)
        del e
    if len(best[2]) > len(data) * (1 - MIN_GAIN):
        return 0, None, zlib.crc32(data), data
    return 8, best[0], best[1], best[2]


def dos_time(t):
    y, mo, d, hh, mi, ss = t[:6]
    return (hh << 11) | (mi << 5) | (ss // 2), ((y - 1980) << 9) | (mo << 5) | d


class ZipOut:
    """A zip written entry by entry from data already compressed (a worker's), ZIP64 where a size or offset needs it.
    One writer, in the order the entries are given: the same entries give the same bytes."""

    def __init__(self, path):
        self.f = open(path, "wb")
        self.pos = 0
        self.cd = []

    def add(self, name, method, crc, size, data, date_time):
        try:
            nb, flag = name.encode("ascii"), 0
        except UnicodeEncodeError:
            nb, flag = name.encode("utf-8"), 0x800
        csize = len(data)
        z64 = size >= 0xFFFFFFFF or csize >= 0xFFFFFFFF
        extra = struct.pack("<HHQQ", 1, 16, size, csize) if z64 else b""
        need = 45 if z64 else 20
        t, d = dos_time(date_time)
        head = struct.pack("<IHHHHHIIIHH", 0x04034B50, need, flag, method, t, d, crc & 0xFFFFFFFF,
                           0xFFFFFFFF if z64 else csize, 0xFFFFFFFF if z64 else size, len(nb), len(extra))
        self.cd.append((nb, need, flag, method, t, d, crc & 0xFFFFFFFF, csize, size, self.pos))
        self.f.write(head)
        self.f.write(nb)
        self.f.write(extra)
        self.f.write(data)
        self.pos += len(head) + len(nb) + len(extra) + csize

    def close(self):
        start = self.pos
        for nb, need, flag, method, t, d, crc, csize, size, off in self.cd:
            ex, fields = b"", []
            for v in (size, csize, off):
                if v >= 0xFFFFFFFF:
                    fields.append(v)
            if fields:
                ex = struct.pack("<HH", 1, 8 * len(fields)) + b"".join(struct.pack("<Q", v) for v in fields)
            need = max(need, 45 if fields else 20)
            rec = struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 45, need, flag, method, t, d, crc,
                              min(csize, 0xFFFFFFFF), min(size, 0xFFFFFFFF), len(nb), len(ex), 0, 0, 0, 0,
                              min(off, 0xFFFFFFFF))
            self.f.write(rec + nb + ex)
            self.pos += len(rec) + len(nb) + len(ex)
        cd_size, n = self.pos - start, len(self.cd)
        if n >= 0xFFFF or start >= 0xFFFFFFFF or cd_size >= 0xFFFFFFFF:
            z64_at = self.pos
            self.f.write(struct.pack("<IQHHIIQQQQ", 0x06064B50, 44, 45, 45, 0, 0, n, n, cd_size, start))
            self.f.write(struct.pack("<IIQI", 0x07064B50, 0, z64_at, 1))
            self.pos += 56 + 20
        self.f.write(struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, min(n, 0xFFFF), min(n, 0xFFFF),
                                 min(cd_size, 0xFFFFFFFF), min(start, 0xFFFFFFFF), 0))
        self.f.close()


def file_time(path):
    # (the zip's time of a file: its modification time, not before 1980-01-02 (the zip's first day))
    return time.localtime(max(os.stat(path).st_mtime, 315532800 + 86400))[:6]


def made_time(made):
    m = re.match(r"(\d{4})-(\d\d)-(\d\d)[ T](\d\d):(\d\d)", made or "")
    if m and int(m.group(1)) >= 1980:
        return tuple(int(x) for x in m.groups()) + (0,)
    return (1980, 1, 2, 0, 0, 0)


def pack_job(job):
    """One file (a worker's job): read, hashed, and encoded; with `split`, made into its reduced file (for the base
    pack) and its blob (header + level 0, for the hd pack), each encoded. Returns the pieces for the writer."""
    idx, src, arc, split, level, when = job
    if isinstance(src, bytes):
        data = src
    else:
        with open(src, "rb") as f:
            data = f.read()
    sha = hashlib.sha256(data).hexdigest()
    info = dds_info(data[:148], len(data)) if arc.lower().endswith(".dds") else None
    filters = FORMAT_FILTERS.get(info["format"], ()) if info and info["block"] else ()
    header = info["header"] if filters else 0
    out = {"idx": idx, "arc": arc, "bytes": len(data), "sha256": sha, "when": when, "pieces": []}

    def piece(where, name, body, more):
        method, filt, crc, zdata = encode(body, filters, header, level)
        p = {"pack": where, "path": name, "bytes": len(body), "sha256": hashlib.sha256(body).hexdigest(), "method": method,
             "crc": crc, "data": zdata, **more}
        if filt:
            p["filter"], p["filter_header"] = filt, header
        out["pieces"].append(p)

    if split:
        if not (info and info["fills"] and info["mips"] >= 2):
            raise ValueError(f"{arc}: on the list but not a whole texture with levels")
        top = info["header"] + info["levels"][0]
        reduced = reduced_header(data, info) + data[top:]
        check = dds_info(reduced[:148], len(reduced))
        if not (check and check["fills"] and check["width"] == max(1, info["width"] // 2)
                and check["levels"] == info["levels"][1:] and reduced[info["header"]:] == data[top:]):
            raise ValueError(f"{arc}: its reduced file is not a valid DDS of half the size")
        rsha = hashlib.sha256(reduced).hexdigest()
        piece("base", arc, reduced, {"reduced": {"full_bytes": len(data), "full_sha256": sha}})
        piece("hd", arc + HD_SUFFIX, data[:top], {"top_of": arc, "header_bytes": info["header"], "full_bytes": len(data),
                                                 "full_sha256": sha, "reduced_bytes": len(reduced), "reduced_sha256": rsha})
    else:
        piece("base", arc, data, {})
    return out


class PackOut:
    """One pack being written: the zip, its listing, identical files once (by size and sha256: the first in the
    pack's order holds the bytes, the later ones name it in copy_of), and its counts."""

    def __init__(self, path, info, made_dt):
        self.path, self.info, self.made_dt = path, info, made_dt
        self.tmp = path + ".part"
        self.z = ZipOut(self.tmp)
        self.z.add("pack.json", 0, zlib.crc32(self.info_bytes()), len(self.info_bytes()), self.info_bytes(), made_dt)
        self.listed, self.held = [], {}
        self.stats = {"files": 0, "bytes": 0, "entries": 0, "stored": 0, "deflated": 0, "copies": 0, "copy_bytes": 0,
                      "zip_bytes_of_entries": 0, "filters": {}}

    def info_bytes(self):
        return json.dumps(self.info, indent=1).encode("utf-8")

    def put(self, p, when):
        entry = {"path": p["path"], "bytes": p["bytes"], "sha256": p["sha256"]}
        for k in ("filter", "filter_header", "reduced", "top_of", "header_bytes", "full_bytes", "full_sha256",
                  "reduced_bytes", "reduced_sha256"):
            if k in p:
                entry[k] = p[k]
        if "reduced" in entry:
            entry["reduced"] = dict(entry["reduced"], hd_pack=self.info.get("hd_pack", ""))
        key = (p["bytes"], p["sha256"])
        self.stats["files"] += 1
        self.stats["bytes"] += p["bytes"]
        if key in self.held:
            entry.pop("filter", None)
            entry.pop("filter_header", None)
            entry["copy_of"] = self.held[key]
            self.stats["copies"] += 1
            self.stats["copy_bytes"] += p["bytes"]
        else:
            self.held[key] = p["path"]
            self.z.add(p["path"], p["method"], p["crc"], p["bytes"], p["data"], when)
            self.stats["entries"] += 1
            self.stats["zip_bytes_of_entries"] += len(p["data"])
            self.stats["deflated" if p["method"] == 8 else "stored"] += 1
            f = p.get("filter", "none" if p["method"] == 8 else "stored")
            self.stats["filters"][f] = self.stats["filters"].get(f, 0) + 1
        self.listed.append(entry)

    def finish(self):
        text = json.dumps({"name": self.info["name"], "files": self.listed}, indent=0).encode("utf-8")
        z = deflate(text, 9)
        if len(z) < len(text) * (1 - MIN_GAIN):
            self.z.add("pack-files.json", 8, zlib.crc32(text), len(text), z, self.made_dt)
        else:
            self.z.add("pack-files.json", 0, zlib.crc32(text), len(text), text, self.made_dt)
        self.z.close()
        os.replace(self.tmp, self.path)
        return os.path.getsize(self.path)


def run_jobs(jobs, workers, sink):
    """The jobs through `workers` processes (1: in this process), each result handed to sink(result) in the jobs'
    order: the writer sees the same order whatever the count. At most WINDOW_PER_WORKER files per worker ahead."""
    if workers <= 1:
        for j in jobs:
            sink(pack_job(j))
        return
    import multiprocessing
    with multiprocessing.get_context("spawn").Pool(workers) as pool:
        pending = []
        it = iter(jobs)
        ahead = max(2, workers * WINDOW_PER_WORKER)
        while True:
            while len(pending) < ahead:
                j = next(it, None)
                if j is None:
                    break
                pending.append(pool.apply_async(pack_job, (j,)))
            if not pending:
                break
            sink(pending.pop(0).get())


def make_pack2(a, kind, arc_root, entries, extra):
    """A "fapack 2" pack (and with --split-top its hd pack): docs/ui-answers.md, "fapack 2"."""
    commit, date = commit_info()
    made = a.made or now_text()
    made_dt = made_time(made)
    level = a.level
    if not 1 <= level <= 9:
        fail(f"--level {level}: 1 to 9")
    workers = max(1, min(8, a.workers))
    out = os.path.abspath(a.out)
    name = a.name or os.path.splitext(os.path.basename(out))[0]
    if not pack_name_ok(name):
        fail(f"the pack's name {name!r} cannot be a file name")
    hd_out = os.path.abspath(a.split_top) if a.split_top else None
    hd_name = (a.hd_name or os.path.splitext(os.path.basename(hd_out))[0]) if hd_out else None
    if hd_out and (hd_out == out or not pack_name_ok(hd_name) or hd_name == name):
        fail(f"--split-top {a.split_top}: another file and another name than the base pack's")
    group = a.group or ""
    if group not in GROUPS:
        fail(f"--group {group}: one of {', '.join(g or '(none)' for g in GROUPS)}")
    if hd_out and group:
        fail("--split-top makes a base pack (group none) and its hd pack: no --group with it")
    requires = sorted(set(name_list(a.requires_pack)))
    t0 = time.time()
    # The positive list (with --split-top): every DDS's header read here, the verdict per file, printed with bytes.
    split_of, verdicts = {}, {}
    sizes = {}
    for src, arc in entries:
        sizes[arc] = len(src) if isinstance(src, bytes) else os.path.getsize(src)
    if hd_out:
        for src, arc in entries:
            info = None
            if arc.lower().endswith(".dds") and not isinstance(src, bytes):
                with open(src, "rb") as f:
                    info = dds_info(f.read(148), sizes[arc])
            on, why = split_verdict(arc, kind, info)
            v = verdicts.setdefault((on, why), [0, 0, 0])
            v[0] += 1
            v[1] += sizes[arc]
            if on:
                split_of[arc] = info["levels"][0]
                v[2] += info["levels"][0]
        say(f"the positive list (top level to {hd_name}): {sum(1 for _ in split_of)} files")
        for (on, why), (n, b, top) in sorted(verdicts.items(), key=lambda kv: (not kv[0][0], -kv[1][1])):
            if on:
                say(f"  ON   {why}: {n} files, {b / 1e6:.1f} MB, of it level 0 {top / 1e6:.1f} MB")
        for (on, why), (n, b, top) in sorted(verdicts.items(), key=lambda kv: (not kv[0][0], -kv[1][1])):
            if not on:
                say(f"  whole  {why}: {n} files, {b / 1e6:.1f} MB")
        if not split_of:
            say(f"no file is on the positive list: no hd pack ({hd_name}) written")
            hd_out = None
    total = sum(sizes.values())
    base_bytes = total - sum(split_of.values())
    info = {"format": FORMAT2, "name": name, "kind": kind, "root": arc_root, "made": made, "commit": commit, "commit_date": date,
            "file_count": len(entries), "bytes": base_bytes, "compression": "deflate", "deflate_level": level,
            "filters": list(FILTERS), "group": group, "requires": requires}
    if hd_out:
        info["textures"] = "standard"
        info["hd_pack"] = hd_name
        info["full_bytes"] = total
    # (what the installer shows: a title for the player, and a label for the kind when the kind's word would mislead)
    if getattr(a, "title", None):
        info["title"] = a.title
    if getattr(a, "label", None):
        info["label"] = a.label
    info.update(extra)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    base = PackOut(out, info, made_dt)
    hd = None
    if hd_out:
        hinfo = {"format": FORMAT2, "name": hd_name, "kind": kind, "root": arc_root, "made": made, "commit": commit,
                 "commit_date": date, "file_count": len(split_of),
                 "bytes": 0, "compression": "deflate", "deflate_level": level,
                 "filters": list(FILTERS), "group": "hd", "requires": [name], "base": name, "textures": "full"}
        if extra.get("lab_only"):  # (the base's lab-only mark on its hd pack too: publish refuses both)
            hinfo["lab_only"] = True
        if extra.get("maps_licence_checked"):  # (its _terrain textures passed the same check as the base's)
            hinfo["maps_licence_checked"] = True
        if getattr(a, "title", None):
            hinfo["title"] = "Full textures: " + a.title
        # (the blobs' own bytes: header + level 0 of every file on the list)
        hd_blob_bytes = 0
        for src, arc in entries:
            if arc in split_of:
                with open(src, "rb") as f:
                    hd_blob_bytes += dds_info(f.read(148), sizes[arc])["header"] + split_of[arc]
        hinfo["bytes"] = hd_blob_bytes
        os.makedirs(os.path.dirname(hd_out), exist_ok=True)
        hd = PackOut(hd_out, hinfo, made_dt)
    jobs = []
    for i, (src, arc) in enumerate(entries):
        when = made_dt if isinstance(src, bytes) else file_time(src)
        jobs.append((i, src, arc, arc in split_of, level, when))
    say(f"packing {len(entries)} files, {total / 1e6:.1f} MB, kind {kind}, format 2 (deflate {level}, filters), "
        f"{workers} worker{'s' if workers > 1 else ''} -> {out}" + (f" + {hd_out}" if hd_out else ""))
    prog = {"done": 0, "n": 0, "last": time.time(), "zip": 0}

    def sink(r):
        for p in r["pieces"]:
            (hd if p["pack"] == "hd" else base).put(p, r["when"])
            prog["zip"] += len(p["data"])
        prog["done"] += r["bytes"]
        prog["n"] += 1
        if time.time() - prog["last"] >= 10:
            prog["last"] = time.time()
            dt = prog["last"] - t0
            say(f"  {prog['n']} of {len(entries)} files, {prog['done'] / 1e6:.0f} of {total / 1e6:.0f} MB, "
                f"{prog['done'] / 1e6 / dt:.0f} MB/s, to {prog['zip'] / max(prog['done'], 1) * 100:.1f} %")

    run_jobs(jobs, workers, sink)
    size = base.finish()
    hd_size = hd.finish() if hd else 0
    dt = time.time() - t0
    s = base.stats
    say(f"packed {out}: {s['files']} files, {s['bytes'] / 1e6:.1f} MB of files, {size / 1e6:.1f} MB on disk "
        f"({size / max(s['bytes'], 1) * 100:.1f} %); {s['entries']} entries ({s['deflated']} deflated, {s['stored']} stored; "
        f"filters {s['filters']}), {s['copies']} copies of identical files ({s['copy_bytes'] / 1e6:.1f} MB)")
    if hd:
        h = hd.stats
        say(f"packed {hd_out}: {h['files']} tops, {h['bytes'] / 1e6:.1f} MB, {hd_size / 1e6:.1f} MB on disk "
            f"({hd_size / max(h['bytes'], 1) * 100:.1f} %); filters {h['filters']}, {h['copies']} copies")
    say(f"in {dt:.1f} s, {total / 1e6 / max(dt, 1e-3):.0f} MB/s of original files, {workers} worker{'s' if workers > 1 else ''}")
    return {"name": name, "path": out, "files": s["files"], "original_bytes": total if not hd else total - sum(split_of.values()),
            "selection_bytes": total, "bytes": s["bytes"], "pack_bytes": size, "seconds": dt, "hd": (
                {"name": hd_name, "path": hd_out, "files": hd.stats["files"], "bytes": hd.stats["bytes"], "pack_bytes": hd_size}
                if hd else None), "stats": s, "verdicts": {f"{'ON' if k[0] else 'whole'}: {k[1]}": v for k, v in verdicts.items()}}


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
    """One pack or several, in the order given (a base pack and then its hd pack: the originals)."""
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    for pack in a.pack:
        t0 = time.time()
        try:
            z = zipfile.ZipFile(pack)
        except (OSError, zipfile.BadZipFile) as e:
            fail(f"{pack} is not a pack: {e}")
        try:
            with z:
                n, nbytes, rec = install_zip(z, into, pack, None, None, None)
        except FetchError as e:
            fail(str(e))
        dt = time.time() - t0
        size = os.path.getsize(pack)
        say(f"unpacked {pack} into {into}: {n} files, {nbytes / 1e6:.1f} MB written, {dt:.1f} s, {nbytes / 1e6 / max(dt, 1e-3):.0f} "
            f"MB/s written ({size / 1e6 / max(dt, 1e-3):.0f} MB/s of pack); packs/{rec['name']}.json"
            + (f", textures {rec['textures']}" if rec.get("textures") else ""))


# ---- verify -------------------------------------------------------------------------------------------------------

def cmd_verify(a):
    """The folder against manifest.json (when there is one) and every packs/*.json: missing, changed, not listed; and
    the textures' state: a base pack's reduced files "standard" or "full", agreeing with the hd pack's record."""
    top = os.path.abspath(a.folder)
    man_path = os.path.join(top, "manifest.json")
    packs = os.path.join(top, "packs")
    lists = []
    if os.path.isfile(man_path):
        with open(man_path, encoding="utf-8") as f:
            lists.append(("manifest.json", json.load(f)["files"]))
    elif not os.path.isdir(packs):
        fail(f"no manifest.json and no packs/ in {top}")
    else:
        say(f"no manifest.json in {top}: the packs' records only")
    records = {}
    if os.path.isdir(packs):
        for n in sorted(os.listdir(packs)):
            if n.lower().endswith(".json") and os.path.isfile(os.path.join(packs, n)):
                with open(os.path.join(packs, n), encoding="utf-8") as f:
                    r = json.load(f)
                records[n[:-5]] = r
                lists.append(("packs/" + n, r.get("files", [])))  # (an hd pack's rebuilt files: in its base's record)
    # (install.cfg, setup.json, uninstall.exe: the installer's own files; choices.cfg: packaging/linux/install.sh's)
    known = {"manifest.json", "install.cfg", "setup.json", "uninstall.exe", "choices.cfg", "units-mods/MODS.json"} | {"packs/" + n for n in (os.listdir(packs) if os.path.isdir(packs) else [])}
    listed = {}
    missing, changed, states = [], [], []
    for source, files in lists:
        for e in files:
            listed[e["path"].lower()] = source
            p = os.path.join(top, *e["path"].split("/"))
            if not os.path.isfile(p):
                missing.append((e["path"], source))
            elif os.path.getsize(p) != e["bytes"] or sha256_of(p) != e["sha256"]:
                changed.append((e["path"], source))
    problems = []
    for name, r in records.items():
        reduced = [e for e in r.get("files", []) if "reduced" in e]
        if reduced:
            full = sum(1 for e in reduced if e.get("state") == "full")
            state = r.get("textures")
            want = "full" if full == len(reduced) else "standard" if full == 0 else "mixed"
            states.append(f"{name}: textures {state} ({len(reduced) - full} standard, {full} full)")
            if state != want:
                problems.append(f"{name}: its record says textures {state}, its files are {want}")
            hd = r.get("hd_pack", "")
            if state == "full" and hd not in records:
                problems.append(f"{name}: textures full, but no record of its hd pack {hd}")
        if r.get("group") == "hd":
            b = records.get(r.get("base", ""))
            if not b or b.get("textures") != "full" or b.get("hd_installed") != name:
                problems.append(f"{name}: the hd pack's record is there, but its base {r.get('base')} is not full by it "
                                "(the base installed again since: install the hd pack again)")
    extra = [rel for rel in walk_all(top) if rel.lower() not in listed and rel not in known]
    count = sum(len(f) for _, f in lists)
    say(f"verify {top}: {count} files listed ({', '.join(f'{s} {len(f)}' for s, f in lists)}); "
        f"missing {len(missing)}, changed {len(changed)}, not listed {len(extra)}, records disagreeing {len(problems)}")
    for t in states:
        say("  " + t)
    for p, s in missing[:20]:
        say(f"  missing  {p} ({s})")
    for p, s in changed[:20]:
        say(f"  changed  {p} ({s})")
    for p in extra[:20]:
        say(f"  not listed  {p}")
    for t in problems:
        say(f"  record  {t}")
    sys.exit(1 if missing or changed or extra or problems else 0)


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
    except (OSError, zipfile.BadZipFile, ValueError, KeyError, zlib.error) as e:
        fail(f"{path} is not a pack: {e}")
    if info.get("format") not in FORMATS or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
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
        if info.get("lab_only"):
            fail(f"--packs {path}: made with --maps-unverified (pack.json lab_only): its _maps files have no licence check; "
                 "never published")
        if info.get("stock_builds") and not any(
                str(f.get("path", "")).replace("\\", "/").lower().endswith("/" + STOCK_BUILDS) for f in listing.get("files", [])):
            fail(f"--packs {path}: {info['stock_builds']} blueprint(s) were left out of it to be built on the player's PC, but it "
                 "holds no STOCK_BUILDS.json to build them from; never published")
        if (has_maps_files(listing) or info.get("kind") == "maps") and info.get("maps_licence_checked") is not True:
            fail(f"--packs {path}: it holds map files but its pack.json does not say maps_licence_checked (a pack made "
                 "before the licence gate of 2026-12-16, or not by package.py pack): make it again; never published")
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
    groups = name_pairs(a.group, "--group")
    for what, names in (("--title", titles), ("--requires", requires), ("--optional", optional), ("--group", groups)):
        for n in names:
            if n not in packs:
                fail(f"{what} names {n}, which is not one of the packs given ({', '.join(sorted(packs))})")
    # (each pack's own group, base and requires from its pack.json (format 2), with --group / --requires added: an hd
    # or ultra pack is optional, so that the installer shows one switch for all hd packs and one for the ultra ground)
    for n, p in packs.items():
        info = p["info"]
        own = info.get("requires", []) if isinstance(info.get("requires", []), list) else []
        if any(not isinstance(r, str) for r in own):
            fail(f"{p['path']}: pack.json's requires is not a list of names")
        requires[n] = sorted(set(requires.get(n, [])) | set(own))
        g = groups.get(n, info.get("group", "") or "")
        if g not in GROUPS:
            fail(f"{n}: group {g!r} is not one of {', '.join(repr(x) for x in GROUPS)}")
        p["group"] = g
        p["base"] = str(info.get("base", "") or "")
        if g == "hd" and not p["base"]:
            fail(f"{n}: an hd pack whose pack.json names no base")
        if p["base"] and p["base"] not in requires[n]:
            requires[n] = sorted(set(requires[n]) | {p["base"]})
        if g in ("hd", "ultra"):
            optional.add(n)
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
        # (installed_bytes: what the install writes; for an hd pack the originals it rebuilds, each written whole
        # beside its reduced file before the renames: the space it needs)
        entries.append({
            # (the title: --title, else the pack's own pack.json title, else its name; the label: pack.json's, the
            # installer's word for the pack's kind when the kind's own word would mislead, e.g. "Shared")
            "name": name, "kind": p["info"]["kind"], "title": titles.get(name, p["info"].get("title") or name),
            **({"label": p["info"]["label"]} if p["info"].get("label") else {}), "bytes": p["size"], "sha256": whole,
            "installed_bytes": sum(int(f["full_bytes"] if "top_of" in f else f["bytes"]) for f in files), "file_count": len(files),
            "pack_made": p["info"].get("made", ""), "pack_commit": p["info"].get("commit", ""),
            "requires": requires.get(name, []), "optional": name in optional, "group": p["group"], "base": p["base"],
            "parts": parts})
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
        if p.get("group", "") not in GROUPS:
            bad(f"{n}: group {p.get('group')!r} is not one this script knows")
        if not isinstance(p.get("base", ""), str) or (p.get("group") == "hd" and not p.get("base")):
            bad(f"{n}: base is not a pack's name (an hd pack names its base)")
        if p.get("base") and p["base"] not in p.get("requires", []):
            bad(f"{n}: its base {p['base']} is not among its requires")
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
    """Installs a pack read across its parts (fetch): install_zip over PartsReader. Returns (files, bytes)."""
    reader = PartsReader(part_paths)
    try:
        try:
            z = zipfile.ZipFile(reader)
        except (zipfile.BadZipFile, OSError) as e:
            raise FetchError(EXIT_PACK, f"{name}: not a zip across its parts ({e}): nothing installed")
        with z:
            n, nbytes, _ = install_zip(z, into, name, name, kind, pack_sha256)
    finally:
        reader.close()
    return n, nbytes


def int_ok(v):
    return isinstance(v, int) and not isinstance(v, bool) and v >= 0


def make_dirs(folder, made):
    """os.makedirs that remembers the folders it made (deepest last), so that a failed install removes them again."""
    todo = []
    while folder and not os.path.isdir(folder):
        todo.append(folder)
        parent = os.path.dirname(folder)
        if parent == folder:
            break
        folder = parent
    for d in reversed(todo):
        os.mkdir(d)
        made.append(d)


def undo(temps, made):
    """A failed install: this run's own .fapart files removed, then the folders it made, if empty."""
    for t in temps:
        if os.path.isfile(t):
            os.remove(t)
    for d in reversed(made):
        try:
            os.rmdir(d)
        except OSError:
            pass


def write_record(into, name, record):
    os.makedirs(os.path.join(into, "packs"), exist_ok=True)
    p = os.path.join(into, "packs", name + ".json")
    with open(p + ".new", "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    os.replace(p + ".new", p)


def install_zip(z, into, label, name_want, kind_want, pack_sha256):
    """Installs one pack ("fapack 1" or "fapack 2") from an open zip: the installer's reference (unpack and fetch).

    First every check that needs no file's bytes: pack.json (format, kind, root, name; for fetch the list's name and
    kind), every listed path below the kind's folder and inside `into`, no path twice (also not by case), the zip's
    entries exactly the listed files that are not copies, each entry's size, the fields of format 2 (a filter known
    and its header 128 or 148 bytes and no longer than the file, a copy_of naming a file of the pack that has bytes of
    its own and the same size and sha256). Then each file is written to <file>.fapart: inflated (zipfile checks the
    CRC), unfiltered, its size and sha256 checked; copies are copied from their file's .fapart. Any failure removes
    this run's .fapart files and raises FetchError: nothing installed. When all are written they are renamed into
    place, and the record packs/<name>.json is written last. An hd pack (group "hd") goes to install_hd.
    Returns (files, bytes written, the record)."""
    def bad(text):
        raise FetchError(EXIT_PACK, f"{label}: {text}: nothing installed")
    try:
        info = json.loads(z.read("pack.json"))
        listing = json.loads(z.read("pack-files.json"))
    except (KeyError, ValueError, zipfile.BadZipFile, OSError, zlib.error, EOFError) as e:
        bad(f"not a pack ({e})")
    if not isinstance(info, dict) or not isinstance(listing, dict):
        bad("pack.json or pack-files.json is not an object")
    fmt = info.get("format")
    if fmt not in FORMATS or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
        bad(f"pack.json is not one this script knows ({fmt}, {info.get('kind')}, {info.get('root')})")
    name = str(info.get("name", ""))
    if not pack_name_ok(name):
        bad(f"its name {name!r} cannot be a file name")
    if name_want is not None and (name != name_want or info["kind"] != kind_want):
        bad(f"pack.json names {name} ({info['kind']}), the list {name_want} ({kind_want})")
    group = info.get("group", "") if fmt == FORMAT2 else ""
    if group not in GROUPS:
        bad(f"group {group!r} is not one this script knows")
    root = info["root"]
    files = listing.get("files")
    if not isinstance(files, list):
        bad("pack-files.json has no list of files")
    by, seen = {}, set()
    for f in files:
        if not isinstance(f, dict) or not isinstance(f.get("path"), str):
            bad("a file of pack-files.json has no path")
        p = f["path"]
        if not safe_name(p, root) or p.endswith("/"):
            bad(f"{p!r} would leave {root}/")
        if p.lower() in seen:
            bad(f"{p} is listed twice (perhaps only by upper and lower case)")
        seen.add(p.lower())
        by[p] = f
        if not int_ok(f.get("bytes")) or not SHA256_TEXT.fullmatch(str(f.get("sha256", ""))):
            bad(f"{p}: its bytes or sha256 is not right in pack-files.json")
        if fmt == FORMAT1 and any(k in f for k in ("filter", "copy_of", "top_of", "reduced")):
            bad(f"{p}: fields of format 2 in a pack of format 1")
        if "filter" in f:
            h = f.get("filter_header")
            if f["filter"] not in FILTERS:
                bad(f"{p}: filter {f['filter']!r} is not one this script knows")
            if not int_ok(h) or h not in DDS_HEADERS or h > f["bytes"]:
                bad(f"{p}: filter_header {h!r} is not a DDS header's length (128 or 148) within the file")
            if "copy_of" in f:
                bad(f"{p}: a copy with a filter")
    holders = [f for f in files if "copy_of" not in f]
    for f in files:
        if "copy_of" in f:
            c = f["copy_of"]
            src = by.get(c) if isinstance(c, str) else None
            if src is None or "copy_of" in src or c == f["path"]:
                bad(f"{f['path']}: copy_of {c!r} names no file of this pack with bytes of its own")
            if src["bytes"] != f["bytes"] or src["sha256"] != f["sha256"]:
                bad(f"{f['path']}: copy_of {c} has another size or sha256")
    members = [m for m in z.infolist() if m.filename not in ("pack.json", "pack-files.json")]
    escapes = [m.filename for m in members if not safe_name(m.filename, root)]
    if escapes:
        bad(f"{len(escapes)} entries would leave {root}/ (first: {escapes[0]!r})")
    mfiles = [m for m in members if not m.filename.endswith("/")]
    if len({m.filename.lower() for m in mfiles}) != len(mfiles):
        bad("an entry's name is there twice (perhaps only by upper and lower case)")
    if {m.filename for m in mfiles} != {f["path"] for f in holders}:
        bad("its entries are not the ones pack-files.json lists")
    mem = {m.filename: m for m in mfiles}
    for f in holders:
        if mem[f["path"]].file_size != f["bytes"]:
            bad(f"{f['path']}: {mem[f['path']].file_size} bytes, pack-files.json says {f['bytes']}")
    real_into = os.path.realpath(into)

    def dst_of(path):
        d = os.path.realpath(os.path.join(into, *path.split("/")))
        if os.path.commonpath([real_into, d]) != real_into:
            bad(f"{path} would leave {into}")
        return d
    if group == "hd":
        return install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad)
    for f in files:
        if "top_of" in f:
            bad(f"{f['path']}: top_of in a pack that is not an hd pack")
        r = f.get("reduced")
        if r is not None and not (isinstance(r, dict) and int_ok(r.get("full_bytes")) and SHA256_TEXT.fullmatch(str(r.get("full_sha256", "")))
                                  and pack_name_ok(str(r.get("hd_pack", "")))):
            bad(f"{f['path']}: its reduced field is not right")
    dsts = {f["path"]: dst_of(f["path"]) for f in files}
    temps, made, merge_mods, done = [], [], None, 0
    t0 = last = time.time()
    mods_path = "units-mods/MODS.json"
    try:
        for f in holders:
            m, dst = mem[f["path"]], dsts[f["path"]]
            if root == "units-mods" and f["path"] == mods_path:
                body = z.read(m)
                if hashlib.sha256(body).hexdigest() != f["sha256"]:
                    bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
                merge_mods = json.loads(body)  # (merged with what other packs put there, below)
                continue
            make_dirs(os.path.dirname(dst), made)
            tmp = dst + ".fapart"
            temps.append(tmp)
            h, n = hashlib.sha256(), 0
            if "filter" in f:
                data = unfilter_entry(z.read(m), f["filter"], f["filter_header"])
                h.update(data)
                n = len(data)
                with open(tmp, "wb") as w:
                    w.write(data)
                del data
            else:
                with z.open(m) as r, open(tmp, "wb") as w:
                    while True:
                        b = r.read(CHUNK)
                        if not b:
                            break
                        h.update(b)
                        w.write(b)
                        n += len(b)
            if n != f["bytes"] or h.hexdigest() != f["sha256"]:
                bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
            done += n
            if time.time() - last >= 10:
                last = time.time()
                say(f"  {label}: {done / 1e6:.0f} MB written, {done / 1e6 / (last - t0):.0f} MB/s")
        for f in files:
            if "copy_of" in f:
                dst = dsts[f["path"]]
                make_dirs(os.path.dirname(dst), made)
                temps.append(dst + ".fapart")
                shutil.copyfile(dsts[f["copy_of"]] + ".fapart", dst + ".fapart")
                done += f["bytes"]
    except Exception as e:  # (anything: this run's own .fapart files and folders removed, nothing installed)
        undo(temps, made)
        if isinstance(e, FetchError):
            raise
        raise FetchError(EXIT_PACK, f"{label}: {type(e).__name__}: {e}: nothing installed (this run's .fapart files removed)")
    for t in temps:
        os.replace(t, t[:-len(".fapart")])
    if merge_mods is not None:  # (units-mods/MODS.json: one file for every mods pack, each pack's mods merged into it)
        p = os.path.join(into, "units-mods", "MODS.json")
        have = read_mods_json(p) or {"mods": {}}
        have.setdefault("mods", {}).update(merge_mods.get("mods", {}))
        have["made"] = now_text()
        have["why"] = "the mods' remasters installed from packs (package.py)"
        with open(p, "w", encoding="utf-8", newline="\n") as fo:
            json.dump(have, fo, indent=1)
    record = dict(info)
    record["installed"] = now_text()
    if pack_sha256:
        record["pack_sha256"] = pack_sha256
    rec_files, reduced = [], 0
    for f in files:
        if root == "units-mods" and f["path"] == mods_path:
            continue
        e = {"path": f["path"], "bytes": f["bytes"], "sha256": f["sha256"]}
        if "reduced" in f:
            e["state"] = "standard"
            e["reduced"] = f["reduced"]
            reduced += 1
        rec_files.append(e)
    record["files"] = rec_files
    if reduced:
        record["textures"] = "standard"
    write_record(into, name, record)
    return len(rec_files), done, record


def install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad):
    """An hd pack ON TOP of its installed base: each reduced file rebuilt to the original = the blob (the original's
    header and level 0) + the reduced file without its own header, written to <file>.fapart with its sha256 checked
    against the original's, and when all are written renamed over the reduced files. Refused when the base's record is
    not there (an hd pack without its base), names another hd pack, or a file is neither the base's reduced file nor
    already the original (then it is left as it is: "already full"). The base's record then names each file's full
    size and sha256 (state "full") and says textures "full"; the hd pack's own record lists what it rebuilt."""
    name = info["name"]
    base = info.get("base")
    if not isinstance(base, str) or not pack_name_ok(base):
        bad("an hd pack that names no base pack")
    rec_path = os.path.join(into, "packs", base + ".json")
    if not os.path.isfile(rec_path):
        bad(f"the hd pack of {base}, which is not installed here (no packs/{base}.json): install {base} first")
    try:
        with open(rec_path, encoding="utf-8") as fi:
            brec = json.load(fi)
    except (OSError, ValueError) as e:
        bad(f"packs/{base}.json is unreadable ({e})")
    if brec.get("hd_pack") != name:
        bad(f"packs/{base}.json names the hd pack {brec.get('hd_pack')!r}, not {name}")
    bfiles = {e.get("path"): e for e in brec.get("files", []) if isinstance(e, dict)}
    for f in files:
        t = f.get("top_of")
        if not isinstance(t, str) or f["path"] != t + HD_SUFFIX:
            bad(f"{f['path']}: an hd entry is named <its file>{HD_SUFFIX} and names that file in top_of")
        e = bfiles.get(t)
        r = e.get("reduced") if e else None
        hb, rb, rs = f.get("header_bytes"), f.get("reduced_bytes"), f.get("reduced_sha256")
        if not (isinstance(r, dict) and r.get("hd_pack") == name and r.get("full_sha256") == f.get("full_sha256")
                and r.get("full_bytes") == f.get("full_bytes")):
            bad(f"{t}: not a reduced file of {base} that this hd pack completes")
        if not (int_ok(hb) and hb in DDS_HEADERS and int_ok(rb) and SHA256_TEXT.fullmatch(str(rs or "")) and int_ok(f.get("full_bytes"))
                and f["bytes"] >= hb and f["full_bytes"] == f["bytes"] + rb - hb):
            bad(f"{t}: its blob ({f['bytes']} bytes) and its reduced file do not make the original's size")
        dst_of(t)
    temps, done, rebuilt, already = [], 0, [], 0
    t0 = last = time.time()
    try:
        for f in files:
            t = f["top_of"]
            dst = dst_of(t)
            holder = by[f["copy_of"]] if "copy_of" in f else f
            raw = z.read(mem[holder["path"]])
            blob = unfilter_entry(raw, holder["filter"], holder["filter_header"]) if "filter" in holder else raw
            del raw
            if len(blob) != f["bytes"] or hashlib.sha256(blob).hexdigest() != f["sha256"]:
                bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
            if not os.path.isfile(dst):
                bad(f"{t} is not installed (install {base} again)")
            size = os.path.getsize(dst)
            rebuilt.append({"path": t, "bytes": f["full_bytes"], "sha256": f["full_sha256"]})
            if size == f["full_bytes"] and sha256_of(dst) == f["full_sha256"]:
                already += 1
                continue
            if size != f["reduced_bytes"]:
                bad(f"{t} is neither {base}'s reduced file nor the original ({size} bytes)")
            tmp = dst + ".fapart"
            temps.append(tmp)
            hr, hf = hashlib.sha256(), hashlib.sha256()
            hf.update(blob)
            with open(dst, "rb") as r, open(tmp, "wb") as w:
                w.write(blob)
                head = r.read(f["header_bytes"])
                hr.update(head)
                while True:
                    b = r.read(CHUNK)
                    if not b:
                        break
                    hr.update(b)
                    hf.update(b)
                    w.write(b)
            del blob
            if hr.hexdigest() != f["reduced_sha256"]:
                bad(f"{t} is neither {base}'s reduced file nor the original (its sha256)")
            if hf.hexdigest() != f["full_sha256"]:
                bad(f"{t}: the rebuild is not the original (sha256)")
            done += f["full_bytes"]
            if time.time() - last >= 10:
                last = time.time()
                say(f"  {label}: {done / 1e6:.0f} MB rebuilt, {done / 1e6 / (last - t0):.0f} MB/s")
    except Exception as e:  # (anything: this run's own .fapart files removed, nothing installed)
        undo(temps, [])
        if isinstance(e, FetchError):
            raise
        raise FetchError(EXIT_PACK, f"{label}: {type(e).__name__}: {e}: nothing installed (this run's .fapart files removed)")
    for tmp in temps:
        os.replace(tmp, tmp[:-len(".fapart")])
    for f in files:
        e = bfiles[f["top_of"]]
        e["bytes"], e["sha256"], e["state"] = f["full_bytes"], f["full_sha256"], "full"
    reduced = [e for e in brec.get("files", []) if isinstance(e, dict) and "reduced" in e]
    brec["textures"] = "full" if all(e.get("state") == "full" for e in reduced) else "standard"
    brec["hd_installed"] = name
    write_record(into, base, brec)
    record = dict(info)
    record["installed"] = now_text()
    if pack_sha256:
        record["pack_sha256"] = pack_sha256
    record["files"] = []
    record["rebuilt"] = rebuilt
    record["already_full"] = already
    write_record(into, name, record)
    return len(rebuilt), done, record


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
                rec = json.load(f)
            fresh = rec.get("pack_sha256") == p["sha256"]
            if fresh and p.get("group") == "hd":
                # (an hd pack is up to date only while its base still holds its files full: a base installed again
                # since, a newer version of it, made them standard again)
                with open(os.path.join(into, "packs", p.get("base", "") + ".json"), encoding="utf-8") as f:
                    b = json.load(f)
                fresh = b.get("textures") == "full" and b.get("hd_installed") == name
            if fresh:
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


# ---- packset ------------------------------------------------------------------------------------------------------

def pack_args(**kw):
    d = {"kind": "units", "from": None, "out": None, "name": None, "only": None, "except_": None, "files": None,
         "except_files": None, "faction": None, "mods_json": None, "format": 2, "workers": 1, "level": DEFLATE_LEVEL,
         "split_top": None, "hd_name": None, "group": None, "requires_pack": None, "made": None, "deflate": False,
         "title": None, "label": None, "maps_unverified": False}
    d.update(kw)
    return argparse.Namespace(**d)


# The set's titles (pack.json "title", carried into packs.json by publish) and the one label ("label": the installer's
# word for a pack's kind where "Units" would mislead). Chris's first real install, 2026-12-04: the rows showed the
# packs' file names.
SET_TITLES = {"maps-setons_r": "Seton's Clutch, remastered", "shared": "Ground and effects", "units-uef": "UEF units",
              "units-cybran": "Cybran units", "units-aeon": "Aeon units", "units-seraphim": "Seraphim units", "units-faf": "FAF's own units",
              "units-other": "Other units", "ground-ultra": "Ultra ground (8k)"}
SET_LABELS = {"shared": "Shared"}


def cmd_packset(a):
    """Today's whole set under fixed names (docs/ui-answers.md, "fapack 2"): the map, the shared art and its hd pack,
    the ground's 8k tier as the optional ultra pack, the units by faction each with its hd pack, FAF's units."""
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    made = a.made or now_text()
    common = {"made": made, "workers": a.workers, "level": a.level, "mods_json": a.mods_json, "maps_unverified": a.maps_unverified}
    units = os.path.abspath(a.units)
    t_all = time.time()
    say(f"packset {made}: units {units}, units-faf {a.units_faf}, maps {a.maps} -> {out}, {a.workers} workers")
    _, _, _, extra = select_files(pack_args(kind="units", **{"from": units}, mods_json=a.mods_json, maps_unverified=a.maps_unverified))
    by_faction = {}
    for u in extra["units"]:
        by_faction.setdefault(faction_of(u), []).append(u)
    for f in FACTIONS:
        if f in by_faction:
            say(f"faction {f}: {len(by_faction[f])} units: {' '.join(by_faction[f])}")
    plan = []
    if a.maps:
        plan.append(("maps-setons_r", pack_args(kind="maps", **{"from": os.path.abspath(a.maps)}, only="SETONS_R", **common), None))
    # (the shared art: the effects, the ground and, once the visuals track has made it, the interface's own pictures,
    # _ui: the factions' loading screens, 2026-12-04, which the program mounts from units/_ui/export/moho64 at
    # /remaster_ui: ui/app/main.cpp. One level each, so whole in the base pack, nothing of them in shared-hd.)
    # (and _maps, the maps' drawn-only files: Astra's SETONS_R look, Mission 1's props; render/remasters.cpp mounts
    # <root>/_maps of each remasters root, an installed copy's units/ too; the renderer, 12-16: "package.py must carry
    # that folder". Kept whole, as every shared folder but the ground: split_verdict)
    shared_folders = ["_effects", "_terrain"] + [f for f in ("_ui", "_maps") if os.path.isdir(os.path.join(units, f))]
    plan.append(("shared", pack_args(kind="units", **{"from": units}, only=",".join(shared_folders), except_files="*8k*.dds", **common),
                 "shared-hd"))
    plan.append(("ground-ultra", pack_args(kind="units", **{"from": units}, only="_terrain", files="*8k*.dds", group="ultra",
                                           requires_pack="shared", **common), None))
    for f in FACTIONS:
        if by_faction.get(f):
            plan.append((f"units-{f}", pack_args(kind="units", **{"from": units}, faction=f, **common), f"units-{f}-hd"))
    if a.units_faf:
        plan.append(("units-faf", pack_args(kind="units-faf", **{"from": os.path.abspath(a.units_faf)},
                                            mods_json=a.mods_json_faf, **{k: v for k, v in common.items() if k != "mods_json"}),
                     "units-faf-hd"))
    rows = []
    for name, args, hd in plan:
        args.out = os.path.join(out, name + ".fapack")
        args.name = name
        # (the player's words for each pack; an hd pack: "Full textures: " + its base's title)
        args.title = SET_TITLES.get(name)
        args.label = SET_LABELS.get(name)
        if hd:
            args.split_top = os.path.join(out, hd + ".fapack")
            args.hd_name = hd
        say(f"---- {name}" + (f" + {hd}" if hd else ""))
        kind, arc_root, entries, extra = select_files(args)
        r = make_pack2(args, kind, arc_root, entries, extra)
        group = args.group or ""
        rows.append({"name": name, "group": group, "files": r["files"], "original_bytes": r["selection_bytes"],
                     "installed_bytes": r["bytes"], "pack_bytes": r["pack_bytes"], "seconds": r["seconds"],
                     "pair_original_bytes": r["selection_bytes"], "stats": r["stats"], "verdicts": r["verdicts"]})
        if r["hd"]:
            h = r["hd"]
            rows.append({"name": h["name"], "group": "hd", "files": h["files"], "original_bytes": h["bytes"],
                         "installed_bytes": h["bytes"], "pack_bytes": h["pack_bytes"], "seconds": None, "base": name})
    say("---- the set")
    say(f"{'pack':22} {'group':6} {'files':>6} {'originals MB':>13} {'installs MB':>12} {'pack MB':>10} {'pack %':>7} {'s':>7} {'MB/s':>6}")
    for r in rows:
        s = r["seconds"]
        say(f"{r['name']:22} {r['group'] or '-':6} {r['files']:6d} {r['original_bytes'] / 1e6:13.1f} {r['installed_bytes'] / 1e6:12.1f} "
            f"{r['pack_bytes'] / 1e6:10.1f} {r['pack_bytes'] / max(r['installed_bytes'], 1) * 100:6.1f}% "
            + (f"{s:7.1f} {r['pair_original_bytes'] / 1e6 / max(s, 1e-3):6.0f}" if s is not None else f"{'(with base)':>14}"))
    default = [r for r in rows if r["group"] == ""]
    hd_rows = [r for r in rows if r["group"] == "hd"]
    ultra = [r for r in rows if r["group"] == "ultra"]
    for what, sel in (("default install (maps + shared + the unit packs, standard textures)", default),
                      ("+ the hd packs (full textures)", default + hd_rows),
                      ("+ ground-ultra (everything)", default + hd_rows + ultra)):
        pb = sum(r["pack_bytes"] for r in sel)
        say(f"{what}: download {pb / 1e9:.2f} GB")
    say(f"the set in {time.time() - t_all:.0f} s; {sum(r['pack_bytes'] for r in rows) / 1e9:.2f} GB in {out}")
    with open(os.path.join(out, "packset.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump({"made": made, "rows": rows}, f, indent=1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("program", help="stage the program's folder (before any art)")
    p.add_argument("--out", required=True, help="the stage folder (new or empty)")
    p.add_argument("--exe", help="the built moho64ui.exe (the packaged build is build_ui.py --lto --gui)")
    p.add_argument("--build", action="store_true", help="build it first: build_ui.py --lto --gui --out <stage>/../build")
    p.add_argument("--profile", help="the release's profile (.profdata, its record .json beside it: ui/tools/pgo_record.py); "
                   "refused when missing, empty or made from other sources (docs/ui-pgo.md)")
    p.add_argument("--plain", action="store_true", help="the fallback: the plain --lto build, no profile")
    p.add_argument("--shaders", help="the folder of compiled shaders (shaders_shipped)")
    p.add_argument("--films", help="the main menu's film: a folder holding menu_<2160|1440|1080>.mp4 and .jpg (films/)")
    p.add_argument("--dxc", help="dxcompiler.dll (default: beside the program)")
    p.add_argument("--faf", help="a test stage: write install.cfg naming this FAF folder")
    p = sub.add_parser("pack", help="make one art pack")
    p.add_argument("--kind", required=True, choices=sorted(KINDS))
    p.add_argument("--from", required=True, help="maps: visuals/maps; units: visuals/work; units-faf: visuals/work_mods/faf_base; units-mods: visuals/work_mods")
    p.add_argument("--out", required=True, help="the pack file (<name>.fapack)")
    p.add_argument("--name", help="the pack's name (default: the file's name)")
    p.add_argument("--title", help="the pack's title for the installer (pack.json \"title\"; its hd pack: \"Full textures: \" + it)")
    p.add_argument("--label", help="the installer's word for the pack's kind, when the kind's own word would mislead (pack.json \"label\")")
    p.add_argument("--only", help="only these map folders / unit ids / mod folders, comma-separated")
    p.add_argument("--except", dest="except_", help="not these map folders / unit folders, comma-separated (after the rules)")
    p.add_argument("--files", help="only files matching these patterns (fnmatch, case ignored, comma-separated): against the "
                                   "path inside the unit's export/moho64 or the map's folder, and against the file name")
    p.add_argument("--except-files", help="not files matching these patterns (as --files)")
    p.add_argument("--faction", choices=FACTIONS, help="units / units-faf: only the units of this faction by their id's letters "
                                                       "(second letter E uef, R cybran, A aeon, S seraphim; first U X D Z or S); "
                                                       "the shared folders _* belong to none")
    p.add_argument("--format", type=int, default=2, help="2 (default): deflate with the block filters, identical files once; "
                                                       "1: today's stored form")
    p.add_argument("--workers", type=int, default=1, help="format 2: worker processes (1 to 8); the pack's bytes do not depend on it")
    p.add_argument("--level", type=int, default=DEFLATE_LEVEL, help=f"format 2: zlib level (default {DEFLATE_LEVEL})")
    p.add_argument("--split-top", help="format 2: ALSO write this hd pack (<file>.fapack): the textures of the positive list "
                                       "go into the base pack reduced (half size, one level fewer) and their top levels here")
    p.add_argument("--hd-name", help="the hd pack's name (default: its file's name)")
    p.add_argument("--group", choices=["hd", "ultra"], help="format 2: the pack's group (ultra: an optional pack of its own)")
    p.add_argument("--requires-pack", help="format 2: names of packs this one requires, comma-separated (into pack.json)")
    p.add_argument("--made", help="the time written as pack.json's made (default: the PC's clock now; the same --made gives the same bytes)")
    p.add_argument("--deflate", action="store_true", help="format 1 only: compress the entries with zipfile (no filters)")
    p.add_argument("--mods-json", help="MODS.json (default: units: <from>/../work_mods/MODS.json; units-faf: <from>/../MODS.json; units-mods: <from>/MODS.json)")
    p.add_argument("--maps-unverified", action="store_true", help="units: pack _maps without its LICENCES.json check, for the lab "
                   "only (pack.json lab_only: publish refuses it)")
    p = sub.add_parser("packset", help="build today's whole set of packs under fixed names")
    p.add_argument("--units", required=True, help="visuals/work")
    p.add_argument("--units-faf", help="visuals/work_mods/faf_base (kind units-faf)")
    p.add_argument("--maps", help="visuals/maps (the pack maps-setons_r: the map SETONS_R)")
    p.add_argument("--out", required=True, help="the folder for the packs (and packset.json)")
    p.add_argument("--workers", type=int, default=8)
    p.add_argument("--level", type=int, default=DEFLATE_LEVEL)
    p.add_argument("--made", help="as pack's --made, for every pack of the set")
    p.add_argument("--mods-json", help="MODS.json for --units (default <units>/../work_mods/MODS.json)")
    p.add_argument("--mods-json-faf", help="MODS.json for --units-faf (default <units-faf>/../MODS.json)")
    p.add_argument("--maps-unverified", action="store_true", help="as pack's: _maps without its licence check, for the lab only")
    p = sub.add_parser("unpack", help="install art packs into an installed folder, in the order given (a base, then its hd pack)")
    p.add_argument("--pack", required=True, nargs="+")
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
    p.add_argument("--group", action="append", help="name=hd|ultra: a pack's group (default: its pack.json's); hd and ultra "
                                                    "packs are optional")
    p = sub.add_parser("fetch", help="download packs from a list and install them (the installer's reference client)")
    p.add_argument("--list", required=True, help="the list packs.json: an http(s) address or a file")
    p.add_argument("--into", required=True, help="the installed folder")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--packs", help="these packs, comma-separated (and what they require); default: every pack not optional")
    g.add_argument("--all", action="store_true", help="every pack of the list, the optional ones too")
    p.add_argument("--work", help="the download folder (default <into>/packs/download)")
    p.add_argument("--keep-parts", action="store_true", help="keep the downloaded parts after the install")
    a = ap.parse_args()
    {"program": cmd_program, "pack": cmd_pack, "packset": cmd_packset, "unpack": cmd_unpack, "verify": cmd_verify,
     "publish": cmd_publish, "fetch": cmd_fetch}[a.cmd](a)


if __name__ == "__main__":
    main()
