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
        a profile that is missing, empty or made from other sources REFUSES the stage (but for a small mend whose
        files are all named: --pgo-changed <file,...>, docs/ui-pgo.md rule 2). --plain is the one-switch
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
                                   [--new-maps <terrain/ship>] [--core-maps <folder> ...] --out <folder> [--workers 8] [--made <text>]
        Today's whole set under fixed names: maps-setons_r, maps-campaign and maps-game (side files for the campaign's and the game's own maps), shared (_effects, _terrain, _ui, _maps) + shared-hd, ground-ultra (the ground's 8k tier,
        optional, group "ultra"), units-<faction> + units-<faction>-hd for each faction that holds a unit, units-faf +
        units-faf-hd; with --new-maps the terrain tool's maps: maps-setons_new, ground-setons_new + ground-setons_new-hd;
        with --core-maps (folders with maps/, one of them with _terrain/) the game's own maps in new ground: those side files with the scenery they
        share take the place of --maps' own in maps-game, their ground goes into ground-setons_new + ground-setons_new-hd (a pack players have
        already keeps the textures they chose, which a new one would not); a table of files, bytes, pack bytes, times; packset.json.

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
                   ultra-shields-fix/mod_info.lua, blackops-unleashed-fix/mod_info.lua)
    shaders_shipped/  the compiled shaders (main.cpp: <program>/shaders_shipped)
    films/         the main menu's film, menu_<2160|1440|1080>.mp4 and .jpg (--films; game_session.cpp FilmFolder:
                   <program>/films; docs/ui-menuflight.md section 13)
    maps/ units/ units-faf/ units-mods/   the art packs' folders (--maps, --remasters, --remasters-faf, --remasters-mods;
                   units-mods/MODS.json names each mod's folder and mod_uid: GameSession::MountModRemasters)

What never goes into a package: anything of the original game's or of FAF's files; the private faction (a folder or a
unit named "mitsurugi", or listed under it in MODS.json); the remasters of other people's mods that MODS.json marks
"NEVER ships"; tests, object files and debug files.
"""
import argparse, datetime, fnmatch, hashlib, io, json, os, re, shutil, struct, subprocess, sys, tempfile, time
import urllib.parse, zipfile, zlib

sys.path.insert(0, os.path.abspath(os.path.dirname(__file__)))
from fapack import (  # noqa: E402,F401  (the player's half, one file on its own; the tests take some of these from here)
    BC7_MODE, CHUNK, DDS_HEADERS, FILTERS, FORMAT1, FORMAT2, FORMAT3, FORMATS, GROUPS, HD_SUFFIX, KINDS, LIST_FORMAT, LIST_NAME, PACK_NAME,
    RELEASE_MAX_BYTES, RELEASE_MAX_FILES, RUNS, SHA256_TEXT, FetchError, cmd_fetch, cmd_unpack, cmd_verify, fail, install_from_parts,
    now_text, pack_name_ok, read_mods_json, safe_name, say, sha256_of, unfilter_body, unfilter_entry, walk_all)

TOOLS = os.path.abspath(os.path.dirname(__file__))
UI = os.path.dirname(TOOLS)
ROOT = os.path.dirname(UI)

PRODUCT_EXE = "FA Remastered.exe"
SETUP_NAME = "FARemasteredSetup.exe"  # (the release's setup beside its packs: the list's "core")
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


# Files and folders that are never packed or staged: notes, scripts and their caches, editors' backups, object files.
SKIP_NAMES = {"__pycache__", "Thumbs.db", "desktop.ini", ".DS_Store"}
MAPS_LAB_NOTES = {"readme.txt", "sha256.txt"}  # (the visuals track's notes in a map's folder of _maps: lab-only, never shipped)
SKIP_PATTERNS = ["*.pyc", "*.py", "*.md", "*.blend", "*.blend1", "*.pdb", "*.o", "*.obj", "*.ilk", "*.tmp",
                 "*.bak", "*.bak_*", "*.before_*"]  # (the art pipeline's backups: 96 files, 175 MB in the units of 2026-11-28)


def skipped(name):
    return name in SKIP_NAMES or any(fnmatch.fnmatch(name.lower(), p) for p in SKIP_PATTERNS)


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
        "  it once, so that it has fetched its game files. FAF's mods need FAF.",
        "  Without FAF: the original game, its own AIs and M28AI, nothing else to install.",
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
        "  The bushes, trees and grasses of our own large maps (maps\\TX_SCENERY) and of the game's own maps",
        "  (maps\\TX_CORE) were grown with TreeGen Studio by SamG-Coder and contributors, which is under the MIT",
        "  licence: its text comes with them, in those folders.",
        "",
        "  mods\\ultra-shields-fix is our fix for FreyaGroup's Ultra Shields mod; it holds none of that mod's",
        "  files and does nothing unless that mod is installed and enabled.",
        "",
        "  mods\\blackops-unleashed-fix is our fix for the BlackOps FAF: Unleashed mod, in the same way: none of that",
        "  mod's files, and nothing done unless that mod is installed and enabled.",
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


# The number of the program a release brings (1.2: 12, 1.3: 13), on both systems: a pack says with "needs_program" which it needs at
# least. The setup knows its own from ui/installer/install.h (kProgram: the same number, test_packs2.py looks).
PROGRAM = 13


def release_list():
    """The address of packs.json in the release this checkout makes: its version is build_setup.py's VERSION, and the program's
    number (PROGRAM above, install.h's kProgram) says the same one: 13 is 1.3 (and 1.3.1). One of them forgotten would send players to another release."""
    with open(os.path.join(ROOT, "ui", "installer", "build_setup.py"), encoding="utf-8") as f:
        m = re.search(r'^VERSION = "(\d+)\.(\d+)\.(\d+)\.', f.read(), re.M)
    if not m or m.group(1) + m.group(2) != str(PROGRAM):
        fail(f"build_setup.py's VERSION ({m.group(1) + '.' + m.group(2) if m else 'none'}) is not the program's number {PROGRAM}")
    return f"https://github.com/invictus-1/FA-Remaster/releases/download/v{m.group(1)}.{m.group(2)}{'.' + m.group(3) if m.group(3) != '0' else ''}/{LIST_NAME}"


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
    man = {"product": "FA Remastered", "program": PROGRAM, "commit": commit, "commit_date": date, "made": made, **extra,
           "file_count": len(files), "bytes": total, "files": files}
    with open(os.path.join(stage, "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(man, f, indent=1)
    return len(files), total


# What the program is compiled from (build_ui.py): a profile is for these as they were. Not the rest of ui/ (tests, Lua,
# tools, notes) and not the setup program (ui/installer, a build of its own: build_ui.py leaves it out): a change there
# leaves the program's code as it was.
PGO_SOURCES = ("src", "render", "third_party", ":(glob)ui/**/*.cpp", ":(glob)ui/**/*.h", ":(glob)ui/**/*.inc", ":(glob)ui/**/*.c",
               "ui/build_ui.py", ":(exclude)ui/installer")
# How many files --pgo-changed may name: a mend after the training, not a new version.
PGO_CHANGED_MAX = 4


def profile_key(path):
    """The profile's key as build_ui.py --pgo-use puts it in the program's stamp (", PGO <name> <key>")."""
    with open(path, "rb") as f:
        return hashlib.sha1(f.read()).hexdigest()[:16]


def check_profile(path, named=()):
    """The release's profile (docs/ui-pgo.md): there, not empty, every training run in its record with counts, and
    made from the same sources as this checkout's (its record's commit, git diff over PGO_SOURCES, and no uncommitted
    change there). Its record (the dict) or a REFUSED stop: an older profile would build silently slower.
    `named` (--pgo-changed, by hand): the few source files that may differ from the record's commit, exactly those that
    do, no more and no fewer; they go into the record returned ("changed_since") and the manifest."""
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
        changed = [n for n in git("diff", "--name-only", "--no-renames", "-z", made_from, "HEAD", "--", *PGO_SOURCES).split("\0") if n]  # (a renamed file: both names)
    except (OSError, subprocess.CalledProcessError):
        fail(f"the profile was made from commit {made_from!r}, which this checkout does not have: record it again")
    # (untracked files too: the build compiles a new source file that git does not know yet)
    dirty = git("status", "--porcelain", "--untracked-files=normal", "--", *PGO_SOURCES).split("\n")
    dirty = [l for l in dirty if l.strip()]
    named = sorted({n.strip().replace("\\", "/") for n in named if n.strip()})
    if named and not dirty:
        unnamed, idle = sorted(set(changed) - set(named)), sorted(set(named) - set(changed))
        if len(named) > PGO_CHANGED_MAX:
            fail(f"--pgo-changed names {len(named)} files, {PGO_CHANGED_MAX} at most: record the profile again (docs/ui-pgo.md)")
        if unnamed or idle:
            fail("--pgo-changed must name exactly the source files changed since the profile's commit " + made_from[:12] + ": " + "; ".join(
                [f"changed, not named: {', '.join(unnamed[:6])}{' ...' if len(unnamed) > 6 else ''}"] * bool(unnamed) + [f"named, not changed: {', '.join(idle)}"] * bool(idle)))
        say(f"the profile {os.path.basename(path)}: {len(runs)} training runs, made {rec.get('made', '?')} from {made_from[:12]}; "
            f"CHANGED SINCE, by hand: {', '.join(named)}")
        return {**rec, "changed_since": named}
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
    if a.pgo_changed and not a.profile:
        fail("--pgo-changed goes with --profile")
    profile = check_profile(a.profile, a.pgo_changed.split(",") if a.pgo_changed else ()) if a.profile else None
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
        # "<hash>-xxxxxxxx.dxil" / ".spv": compiled by a library the program does not know as the shipped one
        # (kShippedDxc in render/gfx_vulkan_dxc.cpp); a player's program would never find it.
        marked = [rel for rel in walk_files(src) if "-" in os.path.basename(rel) and rel.lower().endswith((".dxil", ".spv"))]
        if marked:
            fail(f"--shaders {src}: {len(marked)} files are marked as made by another shader compiler ({marked[0]}): "
                 "give kShippedDxc (render/gfx_vulkan_dxc.cpp) that library first, then make the set anew")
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
                     "recipe": profile.get("recipe"), "runs": len(profile["runs"]), **({"changed_since": profile["changed_since"]} if "changed_since" in profile else {})}
                    if profile else "plain (--plain)")})
    say(f"staged {stage}: {n} files, {total / 1e6:.1f} MB, in {time.time() - t0:.1f} s (manifest.json)")


# ---- pack ---------------------------------------------------------------------------------------------------------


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
# Another's licence text beside that record, for what our files were made with (LICENSE_<name>.txt at the top of a
# shared scenery's folder, and only there): it travels with the files and needs no record of its own.
LICENCE_TEXT = re.compile(r"licen[cs]e_[a-z0-9_.-]+\.txt")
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
STOCK_PICTURES = "stock_pictures.json"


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
            if rel.lower() == MAPS_LICENCES or (os.path.basename(folder).upper() in SCENERY and LICENCE_TEXT.fullmatch(rel.lower())):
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
        places = getattr(a, "places", None) or {}  # (packset --core-maps: {map folder: the folder it lies in, instead of --from})
        names = sorted({n for n in os.listdir(src) if os.path.isdir(os.path.join(src, n))} | set(places))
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
            folder = os.path.join(places.get(name, src), name)
            own = name.lower() + ".scmap"
            if name.upper() in STOCK_MAPS and any(f.lower().endswith(".scmap") for f in walk_files(folder)):
                fail(f"maps/{name}: a stock map's name with a .scmap in it: a stock map ships only as side files, never "
                     "as a map of ours (its own map stays the player's)")
            if name.upper() in SCENERY:
                files = [r for r in walk_files(folder) if os.path.basename(r).lower() not in MAPS_LAB_NOTES]
                bad = [r for r in files if os.path.splitext(r.lower())[1] not in SCENERY_TYPES and not LICENCE_TEXT.fullmatch(r.lower())]
                if bad:
                    fail(f"maps/{name}: the shared scenery holds {', '.join(bad[:6])}: only {', '.join(sorted(SCENERY_TYPES))} and LICENSE_<name>.txt at its top, never a map or a script")
                texts = [r for r in files if LICENCE_TEXT.fullmatch(r.lower())]
                if not texts and name.upper() in GROWN_SCENERY:
                    fail(f"maps/{name}: no LICENSE_<name>.txt at its top: the program's README says the licence of what its plants were made with comes along")
                say(f"maps/{name}: with the licence text(s) {', '.join(texts) or '(none: public domain by its records)'}")
                entries.extend((os.path.join(folder, r), f"{arc_root}/{name}/{r}") for r in files)
                extra.setdefault("scenery", []).append(name)
                say(f"maps/{name}: scenery that maps of ours share ({len(files)} files), not a map")
                continue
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
        here = only
        if only and kind == "units-faf" and getattr(a, "faf_from", None):  # (the others may lie in the second folder)
            here = [o for o in only if os.path.isdir(os.path.join(src, o))]
        entries, ids, shared = unit_entries(src, arc_root, here, refused, notes) if here or not only else ([], [], [])
        # (a unit that FAF alone has goes to FAF's players only, Chris 2026-10-21: out of the ordinary unit packs; the
        # pack units-faf takes it from the same folder, --faf-from, before an older state of it in its own)
        if kind == "units":
            theirs = {n for n in ids if the_game_models(a).only_faf(n)}
            if theirs:
                notes.append(f"left out {len(theirs)} unit(s) that only FAF has, which go into the pack units-faf: {', '.join(sorted(theirs))}")
                entries = [e for e in entries if e[1].split("/")[1] not in theirs]
                ids = [n for n in ids if n not in theirs]
        elif getattr(a, "faf_from", None):
            work = os.path.abspath(a.faf_from)
            work_json = read_mods_json(os.path.join(os.path.dirname(work), "work_mods", "MODS.json"))
            if work_json is None:
                fail(f"--faf-from {work}: no work_mods/MODS.json beside it")
            more, more_ids, _ = unit_entries(work, arc_root, None, mods_json_units(work_json), [])
            theirs = {n for n in more_ids if the_game_models(a).only_faf(n) and (not only or n.lower() in {o.lower() for o in only})}
            low = {n.lower() for n in theirs}
            notes.append(f"{len(theirs)} of FAF's units taken from {os.path.basename(work)}: {', '.join(sorted(theirs))}")
            entries = [e for e in entries if e[1].split("/")[1].lower() not in low] + [e for e in more if e[1].split("/")[1] in theirs]
            ids = sorted([n for n in ids if n.lower() not in low] + list(theirs))
            lost = [o for o in only if o.lower() not in {n.lower() for n in ids + shared}]
            if lost:
                fail(f"--only names what is neither in {src} nor among FAF's units in {work}: {', '.join(lost)}")
        named = {u.upper() for u in mj.get("faf_base", {}).get("units", [])} if kind == "units-faf" else None
        if named and getattr(a, "faf_from", None):
            named |= {n.upper() for n in theirs}
        if named:  # (what lies in FAF's folder beside the units that Chris named does not go along)
            strange = [n for n in ids + shared if n.upper() not in named]
            notes += [f"left out {n}: MODS.json does not name it among FAF's own units" for n in strange]
            entries = [e for e in entries if e[1].split("/")[1] not in strange]
            ids, shared = [n for n in ids if n not in strange], [n for n in shared if n not in strange]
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
    roots = [src, *sorted(set((getattr(a, "places", None) or {}).values()))] if kind == "maps" else []
    instead = getattr(a, "maps_instead", None)
    if instead:
        if kind != "maps":
            fail("--maps-instead is for kind maps")
        maps_instead(entries, instead, src)
        roots.append(os.path.abspath(instead))
    refuse_bought(entries)
    entries = stock_builds(entries, extra, roots)
    maps_licences(entries, getattr(a, "maps_unverified", False), extra, roots)
    game_ground_check(entries, extra, getattr(a, "game", None))
    if kind in ("units", "units-faf"):
        entries = game_points(entries, extra, a)
    entries = game_text_check(entries, extra, getattr(a, "game", None))
    if not entries:
        fail("no files to pack")
    return kind, arc_root, entries, extra


_GAME_TEXT = {}
_GAME_MODELS = {}
GAME_POINTS = "game_points.txt"  # (which of the game's models a unit's need: ui/app/game_points.cpp)


def the_game_models(a):
    """The game's and FAF's models as they lie in the player's archives (game_models.py), read once."""
    import game_models, game_text
    game = getattr(a, "game", None)
    game = game if game and os.path.isdir(os.path.join(game, "gamedata")) else game_text.STEAM
    if game not in _GAME_MODELS:
        try:
            _GAME_MODELS[game] = game_models.Models(game, game_text.FAF)
        except OSError as e:
            fail(f"the pack's models cannot be held against the game's own ({e}); --game <Forged Alliance's folder>")
    return _GAME_MODELS[game]


def game_points(entries, extra, a):
    """The entries with every unit's models (.scm) without the points, bones and triangles that are the game's own: the program
    adds them from the player's files (game_models.py); beside them a list of the game's models they need."""
    import concurrent.futures as cf
    import game_models
    at = re.compile(r"[^/]+/([^/_][^/]*)/export/moho64/(.+\.scm)", re.I)
    units = {}
    for i, (src, arc) in enumerate(entries):
        if m := at.fullmatch(arc):
            units.setdefault(m[1], []).append((i, src))
    if not units:
        return entries
    models = the_game_models(a)
    def model(src):
        with open(src, "rb") as f:
            return f.read(4) == b"MODL"
    strange = [u for u, files in units.items() if not models.known(u) and any(src[:4] == b"MODL" if isinstance(src, bytes) else model(src) for _, src in files)]
    if strange:  # (a mod's unit that MODS.json does not name: whose models it rests on nobody has looked at)
        fail(f"{len(strange)} folder(s) are no unit of the game's or of FAF's, and MODS.json does not name them: {', '.join(strange[:12])}")
    own = os.path.join(getattr(a, "faf_from", None) or getattr(a, "from") or "", "_faf_moves.json")
    path = getattr(a, "moves", None) or (own if os.path.isfile(own) else None)
    if not path and a.kind == "units" and not getattr(a, "no_moves", False) and any(models.known(u) and any(src[:4] == b"MODL" if isinstance(src, bytes) else model(src) for _, src in files) for u, files in units.items()):
        fail(f"no list of the game's parts that were moved: --moves FILE, or {own}; without it such parts would go out unseen (--no-moves: there are none)")
    if not path:
        say("models: no list of moved parts given: a part of the game's that was turned or made larger is not looked for")
    if getattr(a, "names_only", False):  # (packset's look ahead: what would stop it is said before the first pack)
        return entries
    moves = game_models.moves_of(path) if path else {}
    all_game = sorted(models.game[p] for p in models.game if p.startswith(("/units/", "/projectiles/")))
    all_faf = sorted(models.faf[p] for p in models.faf if p.startswith(("/units/", "/projectiles/")))
    jobs = []
    for u, files in units.items():
        mv = moves.get(u.lower(), [])
        faf = [(p, *models.faf[p]) for p in sorted(models.faf) if p.startswith(f"/units/{u.lower()}/") and p in models.game]
        jobs.append((u, files, models.of(u, [p for p, _ in mv]), mv, faf, all_game, all_faf))
    entries, n, left, idle, t0 = list(entries), 0, {}, {}, time.time()
    with cf.ProcessPoolExecutor(max(1, min(int(getattr(a, "workers", 1) or 1), 16))) as pool:
        try:
            for u, out, needs, faf_left, unused in pool.map(game_models.pack_unit, jobs):
                for i, made in out:
                    if made:
                        entries[i] = (made, entries[i][1])
                        n += 1
                if needs:
                    top = entries[out[0][0]][1].split("/export/moho64/")[0]
                    entries.append(("".join(f"{size} {crc} {path}\n" for path, size, crc in needs).encode("utf-8"), f"{top}/export/moho64/{GAME_POINTS}"))
                if faf_left:
                    left[u] = faf_left
                if unused:
                    idle[u] = unused
        except game_models.Bad as e:
            fail(f"a model cannot be taken apart: {e}")
    extra["game_models"] = n
    if path:
        with open(path, "rb") as f:
            extra["game_moves"] = {"units": len(moves), "crc32": zlib.crc32(f.read())}
    idle = {u: k for u, k in idle.items() if k * 10 >= 9 * len(moves[u.lower()])}  # (many levels find none of a small part: not said)
    if idle:  # (a list that fits next to nothing is an old one)
        say(f"models: moves of the list that no file of the unit used, {len(idle)} unit(s): " + ", ".join(f"{u} {k} of {len(moves[u.lower()])}" for u, k in idle.items()))
    say(f"models: {n} of {sum(map(len, units.values()))} without the game's own points, which the player's files give ({time.time() - t0:.0f} s)")
    if left:
        text = f"{len(left)} unit(s) hold points that only FAF's version of the model has: " + ", ".join(f"{u} {k}" for u, k in left.items())
        if not getattr(a, "faf_points", False):
            fail(text + " (--faf-points: pack them all the same)")
        say("WARNING: " + text)
    return entries



def game_text_check(entries, extra, game):
    """The entries without the effect blueprints that are the game's own with fields of ours, those fields in a
    STOCK_BUILDS.json in their place (the program makes the files on the player's PC); then no text of the pack may be
    mostly a file of the game's, of any kind (game_text.py)."""
    import game_text
    if all(os.path.splitext(arc)[1].lower() in game_text.PICTURES and "/_effects/" not in f"/{arc}".lower() for _, arc in entries):
        return entries
    game = game if game and os.path.isdir(os.path.join(game, "gamedata")) else game_text.STEAM  # (--game may be a folder of maps alone)
    if game not in _GAME_TEXT:
        try:
            _GAME_TEXT[game] = game_text.Game(game)
        except OSError as e:
            fail(f"the pack's texts cannot be held against the game's own ({e}); --game <Forged Alliance's folder>")
    text = _GAME_TEXT[game]
    below = re.compile(r"(.*/_effects/export/moho64/)(.+)", re.I)
    roots = {m[1] for _, arc in entries if (m := below.fullmatch(arc))}
    if len(roots) > 1:  # (mods with effects of their own: no such pack is made; the program looks for one list alone)
        fail(f"{len(roots)} folders of effects in one pack: {', '.join(sorted(roots))}")
    root = next(iter(roots), None)
    if root:
        pictures, credits = set(), None
        for src, arc in entries:
            m = below.fullmatch(arc)
            if m and os.path.splitext(arc)[1].lower() in (".dds", ".png") and isinstance(src, str):
                pictures.add(os.path.dirname(m[2]))
                credits = credits or os.path.join(re.split(r"[\\/]export[\\/]moho64[\\/]", src, flags=re.I)[0], "CREDITS.md")
        if pictures:
            if not os.path.isfile(credits):
                fail(f"no {credits}: it says where the effects' pictures come from, a line for each folder")
            with open(credits, encoding="utf-8-sig") as f:
                unknown = game_text.folders_without_source(f.read(), pictures)
            if unknown:
                fail(f"{len(unknown)} folder(s) of effect pictures without a line in {credits} on where they come from:\n  " + "\n  ".join(unknown[:12]))
            entries, drawn, problems = game_text.picture_recipes(os.path.dirname(credits), entries, lambda arc: m[2] if (m := below.fullmatch(arc)) else None)
            if problems:
                fail(f"{len(problems)} effect picture(s) that are the game's own reworked, which never ship:\n  " + "\n  ".join(problems[:12]))
            if drawn:
                entries.append((json.dumps({"pictures": drawn}, separators=(",", ":"), ensure_ascii=False).encode("utf-8"), root + STOCK_PICTURES))
                extra["effect_pictures"] = len(drawn)
                say(f"effects: {len(drawn)} picture(s) left out, to be drawn on the player's PC from their own game's ({STOCK_PICTURES})")
        entries, made, problems = game_text.recipes(text, entries, lambda arc: m[2] if (m := below.fullmatch(arc)) else None)
        if problems:
            fail(f"{len(problems)} effect blueprint(s) that cannot be read as the game's own with fields of ours:\n  " + "\n  ".join(problems[:12]))
        if made:
            entries.append((json.dumps({"files": made}, separators=(",", ":"), ensure_ascii=False).encode("utf-8"), root + STOCK_BUILDS))
            extra["effect_builds"] = len(made)
            say(f"effects: {len(made)} blueprint(s) left out, to be made on the player's PC from their own game files ({STOCK_BUILDS})")
    bad = game_text.check(text, entries)
    if bad:
        fail(f"{len(bad)} file(s) that are mostly the game's own, which never ship:\n  " + "\n  ".join(bad[:12]))
    return entries


def maps_instead(entries, folder, map_root):
    """--maps-instead FOLDER (FOLDER/<map>/<file>): those files go into the pack in place of the map's own of the same name,
    and the map's licence record gets their lines. For what lies in the working folder and may not ship: the surround masks
    with the game's own painted ground blended in, which the player's PC makes itself (2026-12-23)."""
    folder = os.path.abspath(folder)
    if not os.path.isdir(folder):
        fail(f"--maps-instead {folder}: no such folder")
    at = {arc.lower(): i for i, (_, arc) in enumerate(entries)}
    maps = {arc.split("/")[1].lower() for _, arc in entries if arc.startswith("maps/")}
    n = 0
    for name in sorted(d for d in os.listdir(folder) if os.path.isdir(os.path.join(folder, d))):
        if name.lower() not in maps:
            continue
        files = walk_files(os.path.join(folder, name))
        own = [r for r in files if r.lower() == MAPS_LICENCES]
        if not own:
            fail(f"--maps-instead {folder}: {name} has no {MAPS_LICENCES.upper()}")
        rec_at = at.get(f"maps/{name}/{MAPS_LICENCES}".lower())
        if rec_at is None:
            fail(f"--maps-instead: maps/{name} has no {MAPS_LICENCES.upper()} in {map_root}")
        with open(entries[rec_at][0], encoding="utf-8-sig") as f:
            record = json.load(f)
        with open(os.path.join(folder, name, own[0]), encoding="utf-8-sig") as f:
            theirs = {str(k).replace("\\", "/").lower(): (k, v) for k, v in (json.load(f).get("files") or {}).items()}
        for rel in files:
            if rel in own:
                continue
            i = at.get(f"maps/{name}/{rel}".lower())
            if i is None:
                fail(f"--maps-instead {name}/{rel}: maps/{name} has no such file to put it in place of")
            if rel.lower() not in theirs:
                fail(f"--maps-instead {name}/{rel}: not in its {MAPS_LICENCES.upper()}")
            entries[i] = (os.path.join(folder, name, rel), entries[i][1])
            record["files"] = {k: v for k, v in record["files"].items() if k.replace("\\", "/").lower() != rel.lower()}
            record["files"][rel] = theirs[rel.lower()][1]
            n += 1
        entries[rec_at] = (json.dumps(record, indent=1).encode("utf-8"), entries[rec_at][1])
    say(f"--maps-instead: {n} file(s) of {folder} in place of the maps' own")


# Maps that stand on none of the game's (upper case): only these are not held against an original. (The terrain tool's, 2026-12-23: its own
# ground, held by it against the game's Seton's with nothing found.)
OWN_MAPS = {"TX_SETONS40", "TX_SETONS20", "TX_SCENERY", "TX_CORE", "VX_CORE"}
# Folders under /maps that are no map: models and pictures which maps of ours share. No scenario and no .scmap, so the lobby does not list them.
SCENERY = {"TX_SCENERY", "TX_CORE", "VX_CORE"}
CORE_SCENERY = {"TX_CORE", "VX_CORE"}  # (of the game's own maps: in maps-game; TX_SCENERY: in maps-setons_new)
GROWN_SCENERY = {"TX_SCENERY", "TX_CORE"}  # (plants grown with a tool whose licence text comes along)
SCENERY_TYPES = SIDE_FILE_TYPES | {".bp"}
GROUND_PICTURES = {".png", ".jpg", ".dds"}


def map_of(arc):
    """The map whose folder a pack's file lies in (maps/<map>/..., or below a folder _maps at any depth), or None."""
    p = arc.replace("\\", "/").split("/")
    at = 0 if p[0].lower() == "maps" else next((i for i, x in enumerate(p[:-1]) if x.lower() == "_maps"), None)
    return p[at + 1] if at is not None and at + 2 < len(p) else None


def ground_pictures(names):
    """The files of a pack that could hold a map's painted ground or heights: every picture in a map's folder or below it but the
    textures of its env/ (those are the renderer's materials), every one named as a surround's, and the surrounds' descriptions."""
    out = []
    for n in names:
        p = n.replace("\\", "/").lower().split("/")
        mine = "_surround" in p[-1] or (map_of(n) and "env" not in p[:-1])
        if mine and (os.path.splitext(p[-1])[1] in GROUND_PICTURES or p[-1].endswith("_surround.json")):
            out.append(n)
    return out


def game_ground_check(entries, extra, game):
    """No picture of a map goes into a pack with the game's own painted ground or heights in it, whatever its licence record says
    (2026-12-23: three masks had held the painted ground for a day and a half while their records said "independent"). Looked at
    is what is PACKED: each file is read once, here, and those bytes go into the pack. game_in_maps.py holds them against the
    player's installed original. "Could not be checked" stops the pack too."""
    todo = set(ground_pictures([arc for _, arc in entries]))
    if not todo or extra.get("lab_only"):
        return
    try:
        import game_in_maps
    except ImportError as e:
        fail(f"{len(todo)} picture(s) of maps to look at for the game's own ground, and the check cannot run: {e} (pip: numpy, Pillow)")
    game = game or game_in_maps.GAME
    folders, problems = {}, []
    for i, (src, arc) in enumerate(entries):
        d, leaf = arc.rsplit("/", 1)
        if arc not in todo and leaf.lower() != MAPS_LICENCES:
            continue
        if not isinstance(src, bytes):
            with open(src, "rb") as f:
                src = f.read()
        if arc in todo:
            entries[i] = (src, arc)
        folders.setdefault(d, {})[leaf] = src
    with tempfile.TemporaryDirectory(prefix="fa-pack-") as tmp:
        for k, (d, files) in enumerate(sorted(folders.items())):
            pictures = {n for n in files if f"{d}/{n}" in todo}
            if not pictures:
                continue
            stage = os.path.join(tmp, str(k))
            os.makedirs(stage)
            for leaf, data in files.items():
                with open(os.path.join(stage, leaf), "wb") as f:
                    f.write(data)
            name = map_of(d + "/x") or d.rsplit("/", 1)[-1]
            found, missing, looked = [], [], set()
            try:
                if any(n.lower().endswith("_surround.json") for n in pictures):
                    found, missing = game_in_maps.check(stage, game, looked, OWN_MAPS)
                for n in sorted(pictures - looked):
                    if n.lower().endswith("_surround.json") or name.upper() in OWN_MAPS:
                        continue
                    f, m = game_in_maps.check_loose(os.path.join(stage, n), name, game)
                    found, missing = found + f, missing + m
            except Exception as e:  # (never "clean" because of a fault)
                missing = missing + [f"{type(e).__name__}: {e}"]
            problems += [f"{d}: the game's own: {x}" for x in found] + [f"{d}: could not be checked: {x}" for x in missing]
    if problems:
        fail("no pack with the game's own ground in it, nor one that could not be checked:\n  " + "\n  ".join(problems))
    say(f"the game's own ground: none in {len(todo)} picture(s) and descriptions of maps ({', '.join(sorted(folders))})")
    extra["game_ground_checked"] = len(todo)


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

DEFLATE_LEVEL = 6       # (measured against 9 on 2026-11-28: docs/ui-answers.md, "fapack 2")
MIN_GAIN = 0.01         # (an entry that deflate makes less than 1 % smaller is stored as it is)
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


def filter_body(name, body):
    bs = 8 if name == "t8" else 16
    n = len(body) // bs
    whole, tail = body[:n * bs], body[n * bs:]
    if name == "bc7m":
        return bc7m_forward(whole, n) + tail
    return transpose(whole, bs) + tail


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
    if info.get("needs_program"):
        info["format"] = FORMAT3  # (1.1 reads no "needs_program" and would put the pack beside its own program; this form it refuses)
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


# ---- publish ------------------------------------------------------------------------------------------------------
# The art packs go out as the files of one GitHub release: at most 1000 files a release, each SMALLER than 2 GiB (no
# limit on the total or on the traffic). A pack of 1 to 12 GB and more is cut into parts, and one list, packs.json,
# names every pack and its parts. The installer (and `fetch`, its reference) reads the list, downloads the parts and
# reads the pack across them. docs/ui-answers.md has the list's format field by field.

PART_BYTES = 1024 ** 3               # (the default part: 1 GiB)
PART_MIN_BYTES = 1024
FILE_STEM = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}")     # (a pack FILE's name before .fapack: its parts' names, URLs)


def utc_text():
    # (the PC's clock, as UTC: the list is read on other people's PCs)
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def part_name(stem, i):
    """The name of a pack's part i (1, 2, ...): the pack FILE's name and .001 and on (<stem>.fapack.001; 999 parts at
    most fit a release). The stem is the pack file's name, not pack.json's name, which may hold spaces (a pack made
    with --name "Maps SETONS_R"): GitHub turns a space of a file it is given into a dot, and the list would be wrong."""
    return f"{stem}.fapack.{i:03d}"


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


def pack_pieces(path):
    """What an update needs to take a pack apart without all of it (download.h): its first entry (pack.json) and its last
    (pack-files.json) with the directory, each with its sha256. {} where those are too large for the setup."""
    with zipfile.ZipFile(path) as z:
        at = [m.header_offset for m in z.infolist()]
    size = os.path.getsize(path)
    if at != sorted(at) or at[0] != 0 or at[1] > 4 << 20 or size - at[-1] > 64 << 20:
        return {}
    with open(path, "rb") as f:
        head = f.read(at[1])
        f.seek(at[-1])
        tail = f.read()
    return {"head_bytes": at[1], "head_sha256": hashlib.sha256(head).hexdigest(), "tail_at": at[-1], "tail_sha256": hashlib.sha256(tail).hexdigest()}


def pack_changes(path, listing, before):
    """About what an install of the pack `before` lacks of this one: the bytes of the entries to fetch and of the files to
    write (the setup looks at the files themselves; this is what it says beforehand)."""
    what = lambda f: (f.get("full_sha256") or (f.get("reduced") or {}).get("full_sha256"), None if "top_of" in f else f["sha256"])
    _, old = pack_identity(before)
    there = {f["path"]: what(f) for f in old.get("files", [])}
    with zipfile.ZipFile(path) as z:
        size = {m.filename: m.compress_size + len(m.filename) + 30 for m in z.infolist()}
    fetch, writes = set(), 0
    for f in listing.get("files", []):
        if there.get(f["path"]) != what(f):
            fetch.add(f.get("copy_of") or f["path"])
            writes += int(f["full_bytes"] if "top_of" in f else f["bytes"])
    return {"bytes": sum(size[n] for n in fetch), "writes": writes}


def name_pairs(values, what):
    """--title name=Text / --requires name=a,b: {name: text}."""
    out = {}
    for v in values or []:
        if "=" not in v:
            fail(f"{what} {v!r}: give name=value")
        k, _, t = v.partition("=")
        out[k.strip()] = t.strip()
    return out


def news_entries(lua, most=12):
    """The newest entries of whatsnew.lua ("What's new" of the main menu): [{"date", "lines"}]. The file is plain: a list
    of { date = "2026-12-22", lines = { "...", } }, newest first."""
    at = lua.find("Entries = {")
    body = lua[at:lua.find("\n}", at)] if at >= 0 else ""
    out = []
    for m in re.finditer(r'--[^\n]*|"((?:[^"\\]|\\.)*)"', body):
        if m.group(1) is None:
            continue
        s = re.sub(r"\\(.)", r"\1", m.group(1))
        if re.fullmatch(r"\d{4}-\d\d-\d\d", s):
            out.append({"date": s, "lines": []})
        elif out:
            out[-1]["lines"].append(s)
    return [e for e in out if e["lines"]][:most]


def core_entry(path, name, base_url, needs=0):
    """The list's "core": the release's setup, so that the launcher fetches of it only what a player's install lacks
    (ui/installer/download.h): its beginning (the setup's own program and the payload's manifest.json, the payload's first
    entry) and its end (the payload's directory and the trailer) with their sha256, and each program file's size, sha256
    and bytes in the payload."""
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        f.seek(size - 16)
        tail = f.read(16)
        if tail[:8] != b"FARSETUP":
            fail(f"--setup {path}: holds no program (make it with ui/installer/build_setup.py --payload)")
        off = int.from_bytes(tail[8:], "little")
        f.seek(off)
        blob = f.read(size - 16 - off)
        with zipfile.ZipFile(io.BytesIO(blob)) as z:
            infos = sorted(z.infolist(), key=lambda i: i.header_offset)
            cd = z.start_dir
            if not infos or infos[0].filename != "manifest.json" or infos[0].header_offset != 0:
                fail(f"--setup {path}: manifest.json is not its payload's first entry")
            man = json.loads(z.read("manifest.json"))
            ends = {i.filename: n - i.header_offset for i, n in zip(infos, [i.header_offset for i in infos[1:]] + [cd])}
            head = infos[1].header_offset if len(infos) > 1 else cd
            lua = z.read("data/lua/whatsnew.lua").decode("utf-8") if "data/lua/whatsnew.lua" in ends else ""
        if "-dirty" in man.get("commit", ""):
            fail(f"--setup {path}: made from changed files ({man['commit']}); never published")
        if man.get("program", 0) < needs:
            fail(f"--setup {path}: its program is number {man.get('program', 0)}, and a pack of this list needs {needs}: nobody could take it")

        def sha(a_, b_):
            f.seek(a_)
            h = hashlib.sha256()
            left = b_ - a_
            while left:
                d = f.read(min(CHUNK, left))
                h.update(d)
                left -= len(d)
            return h.hexdigest()

        return {"date": man.get("commit_date", ""), "commit": man["commit"], "made": man["made"],
                "url": (base_url.rstrip("/") + "/" + urllib.parse.quote(name)) if base_url else name, "bytes": size, "sha256": sha(0, size),
                "head_bytes": off + head, "head_sha256": sha(0, off + head), "tail_at": off + cd, "tail_sha256": sha(off + cd, size),
                "files": [{"path": x["path"], "bytes": x["bytes"], "zipped": ends[x["path"]], "sha256": x["sha256"]} for x in man["files"]],
                "news": news_entries(lua)}


def cmd_publish(a):
    pb = a.part_bytes
    if pb >= RELEASE_MAX_BYTES:
        fail(f"--part-bytes {pb}: GitHub takes only files smaller than 2 GiB ({RELEASE_MAX_BYTES} bytes is already too large; "
             f"{RELEASE_MAX_BYTES - 1} at most)")
    if pb < PART_MIN_BYTES:
        fail(f"--part-bytes {pb}: {PART_MIN_BYTES} at least")
    out = os.path.abspath(a.out)
    at = release_list()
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
        if info.get("kind") == "units-mods" and not getattr(a, "mods_packs", False):
            fail(f"--packs {path}: remasters of other people's mods (kind units-mods): never published")
        if info.get("stock_builds") and not any(
                str(f.get("path", "")).replace("\\", "/").lower().endswith("/" + STOCK_BUILDS) for f in listing.get("files", [])):
            fail(f"--packs {path}: {info['stock_builds']} blueprint(s) were left out of it to be built on the player's PC, but it "
                 "holds no STOCK_BUILDS.json to build them from; never published")
        if (has_maps_files(listing) or info.get("kind") == "maps") and info.get("maps_licence_checked") is not True:
            fail(f"--packs {path}: it holds map files but its pack.json does not say maps_licence_checked (a pack made "
                 "before the licence gate of 2026-12-16, or not by package.py pack): make it again; never published")
        pictures = len(ground_pictures([str(f.get("path", "")) for f in listing.get("files", [])]))
        if pictures and info.get("game_ground_checked") != pictures:
            fail(f"--packs {path}: {pictures} picture(s) of maps in it, and its pack.json does not say that all were looked at for the "
                 "game's own ground (game_ground_checked, since 2026-12-23): make it again; never published")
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
    known = {m for p in packs.values() for m in p["info"].get("ground_materials") or []}
    for n, p in packs.items():
        lost = [m for m in p["info"].get("ground_materials_needed") or [] if m not in known]
        if lost:
            fail(f"{n} brings the ground of maps whose materials ({', '.join(lost[:4])}) no pack given names: the shared pack must be made in the same "
                 "packset run with --new-maps / --core-maps, or those maps would show plain ground")
    for n, p in packs.items():  # (the full textures of a day before: a player who has them would keep the new pictures in the small form)
        if p["group"] != "hd" or p["base"] not in packs:
            continue
        small = {f["path"]: f["reduced"].get("full_sha256") for f in packs[p["base"]]["listing"].get("files", []) if f.get("reduced")}
        tops = {f["top_of"]: f.get("full_sha256") for f in p["listing"].get("files", []) if "top_of" in f}
        if small != tops:
            odd = sorted(k for k in set(small) | set(tops) if small.get(k) != tops.get(k))
            fail(f"{n} does not hold the full textures of this {p['base']}: {len(odd)} file(s) differ ({', '.join(odd[:3])}): the two must be made in one run")
    for key in ("ground_table", "ground_table_core"):
        tables = {p["info"][key]: n for n, p in packs.items() if p["info"].get(key)}
        if len(tables) > 1:
            fail(f"{' and '.join(sorted(tables.values()))} were made from different tables of the new maps' ground: make them in one packset run")
        for n, p in packs.items():  # (and maps beside the ground pack, or the shared one, of a day before theirs was in it)
            for r in requires.get(n, []) if p["info"].get(key) and p["info"].get("kind") == "maps" else []:
                if packs[r]["info"].get("kind") != "maps" and not packs[r]["info"].get(key):
                    fail(f"{r} was made without the ground of the maps in {n}: those maps would show the game's own ground. Make them in one packset run")
    setup = os.path.abspath(a.setup) if a.setup else None
    if setup and not os.path.isfile(setup):
        fail(f"--setup {setup}: no such file")
    # An earlier release's packs: named under "packs" at that release's own address, for the launchers that came with it
    # (they take whole packs only: they find theirs up to date, fetch the program, and the new launcher offers the rest).
    earlier = None
    if bool(a.before) != bool(a.before_url):
        fail("--before and --before-url go together")
    if a.before:
        with open(a.before, encoding="utf-8") as f:
            earlier = json.load(f)
        if earlier.get("format") != LIST_FORMAT or "packs_all" in earlier or not earlier.get("packs"):
            fail(f"--before {a.before}: not a list of 1.0 or 1.1 (from 1.2 on the packs say the program they need: keep its packs and packs_now)")
        for q in (q for key in ("packs", "packs_now") for p in earlier.get(key, []) for q in p["parts"]):
            if "packs_now" not in earlier or "://" not in q["url"]:  # (else the address of the release that carries it)
                q["url"] = a.before_url.rstrip("/") + "/" + urllib.parse.quote(q["name"])
    nfiles = sum(p["nparts"] for p in packs.values()) + 1 + bool(setup)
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
                doc = json.load(f)
                old = {p["name"]: p for p in doc.get("packs_all", doc.get("packs_now", doc.get("packs", [])))}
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
            **({"needs_program": p["info"]["needs_program"]} if p["info"].get("needs_program") else {}),
            "parts": parts, **pack_pieces(p["path"])})
        come = {}
        for olds in (os.path.join(d, os.path.basename(p["path"])) for d in a.before_packs or []):
            if os.path.isfile(olds) and "head_bytes" in entries[-1] and not os.path.samefile(olds, p["path"]):
                was = cut_pack(olds, 1 << 50, ["-"], write=False)[0]
                if was != whole:
                    come[was] = pack_changes(p["path"], p["listing"], olds)
                    say(f"{name}: an update from {olds}: about {come[was]['bytes'] / 1e6:.1f} MB")
        if come:
            entries[-1]["from"] = [{"sha256": k, **v} for k, v in come.items()]
        was = next((x["sha256"] for x in earlier.get("packs_now", earlier["packs"]) if x["name"] == name), whole) if earlier else whole
        if was != whole and was not in come:
            say(f"WARNING: {name}: the list cannot say how much an update from the earlier release's brings (its pack is not in --before-packs)")
        states.append((name, state, parts))
        say(f"{name}: {state} ({len(parts)} parts, {p['size'] / 1e6:.1f} MB, sha256 {whole[:16]}...)")
    # (at: this list's own place on the net: a copy of it on a player's PC tells by it where the parts beside it are)
    doc = {"format": LIST_FORMAT, "product": "FA Remastered", "made": utc_text(), "commit": commit, "at": at, "packs": entries}
    if earlier:
        doc.update({"packs": earlier["packs"], "packs_now": earlier["packs_now"], "packs_all": entries} if "packs_now" in earlier
                   else {"packs": earlier["packs"], "packs_now": entries})
    if setup:
        doc["core"] = core_entry(setup, SETUP_NAME, a.base_url, max([p["info"].get("needs_program", 0) for p in packs.values()], default=0))
        there = os.path.join(out, SETUP_NAME)
        if not os.path.samefile(setup, there) if os.path.isfile(there) else True:
            shutil.copyfile(setup, there + ".new")
            os.replace(there + ".new", there)
        say(f"{SETUP_NAME}: the program of {doc['core']['date']} ({doc['core']['commit']}), {doc['core']['bytes'] / 1e6:.1f} MB, "
            f"{len(doc['core']['files'])} files, news of {len(doc['core']['news'])} days")
    with open(list_path + ".new", "w", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps(doc, indent=1, ensure_ascii=False) + "\n")
    os.replace(list_path + ".new", list_path)
    listed = {LIST_NAME} | {q["name"] for e in entries for q in e["parts"]} | ({SETUP_NAME} if setup else set())
    for n in sorted(os.listdir(out)):
        if n not in listed and os.path.isfile(os.path.join(out, n)):
            say(f"not in the list any more (left in place, nothing deleted): {n} ({os.path.getsize(os.path.join(out, n))} bytes)")
    upload = [q["name"] for _, s, parts in states if s != "unchanged" for q in parts]
    total = sum(e["bytes"] for e in entries)
    say(f"published {out}: {len(entries)} packs, {sum(len(p) for _, _, p in states)} parts and {LIST_NAME}, {total / 1e6:.1f} MB, "
        f"{time.time() - t0:.1f} s. Nothing was uploaded: the upload is a separate, manual step ({LIST_NAME}{' and ' + SETUP_NAME + ', both together,' if setup else ''} and the "
        f"{len(upload)} new or changed parts{': ' + ', '.join(upload) if 0 < len(upload) <= 12 else ''})")


# ---- files ---------------------------------------------------------------------------------------------------------

def cmd_files(a):
    """The files of a release as a plain text, for a player who fetches them by hand or with a download program (GitHub
    issue 38): an address a line, its name, size and sha256 in the comment line over it. Put into one folder, the setup
    installs from them without a connection."""
    with open(a.list, encoding="utf-8") as f:
        doc = json.load(f)
    packs = doc.get("packs_all", doc.get("packs_now", doc.get("packs", [])))
    core = doc.get("core") or fail(f"{a.list} names no program")
    groups = [("1. Needed by everyone (the setup, its list, standard textures)", [p for p in packs if not p.get("group")]),
              ("2. Full textures, in addition", [p for p in packs if p.get("group") == "hd"]),
              ("3. Ultra ground (8k), in addition, for very strong graphics cards", [p for p in packs if p.get("group") == "ultra"])]
    data = open(a.list, "rb").read()
    first = [{"name": SETUP_NAME, "url": core["url"], "bytes": core["bytes"], "sha256": core["sha256"]},
             {"name": LIST_NAME, "url": a.url, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}]
    seen, lines = {}, ["# FA Remastered: every file of this release, for an install without a connection.",
                       "# Put the files into one folder and start FARemasteredSetup.exe there.",
                       "# Lines with a # are notes: name, size, SHA-256. The other lines are the addresses."]
    for n, (title, ps) in enumerate(groups):
        parts = (first if n == 0 else []) + [q for p in ps for q in p["parts"]]
        if not parts:
            continue
        lines += ["", f"# {title}: {len(parts)} files, {sum(q['bytes'] for q in parts) / 1e9:.1f} GB"]
        for q in parts:
            address = urllib.parse.urljoin(a.url, q["url"])  # (a bare name lies beside the list)
            if not address.startswith("https://"):
                fail(f"{q['name']}: {address} is no address a player can fetch")
            if q["name"].lower() in seen:
                fail(f"two files of the name {q['name']}: they cannot lie in one folder")
            seen[q["name"].lower()] = True
            lines += [f"# {q['name']}  {q['bytes']} bytes  {q['sha256']}", address]
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    say(f"{a.out}: {len(seen)} files")


# ---- packset ------------------------------------------------------------------------------------------------------

def pack_args(**kw):
    d = {"kind": "units", "from": None, "out": None, "name": None, "only": None, "except_": None, "files": None,
         "except_files": None, "faction": None, "mods_json": None, "format": 2, "workers": 1, "level": DEFLATE_LEVEL,
         "split_top": None, "hd_name": None, "group": None, "requires_pack": None, "made": None, "deflate": False,
         "title": None, "label": None, "maps_unverified": False, "maps_instead": None, "game": None, "moves": None, "no_moves": False, "faf_points": False, "names_only": False, "faf_from": None, "places": None}
    d.update(kw)
    return argparse.Namespace(**d)


# The set's titles (pack.json "title", carried into packs.json by publish) and the one label ("label": the installer's
# word for a pack's kind where "Units" would mislead). Chris's first real install, 2026-12-04: the rows showed the
# packs' file names.
SET_TITLES = {"maps-setons_r": "Seton's Clutch, remastered", "maps-setons_r1": "Seton's Clutch, the first version", "maps-setons_new": "New Seton's, 20 and 40 km", "ground-setons_new": "Ground of the New Seton's", "maps-campaign": "Campaign maps, remastered", "maps-game": "Light for the game's own maps", "shared": "Ground and effects", "units-uef": "UEF units",
              "units-cybran": "Cybran units", "units-aeon": "Aeon units", "units-seraphim": "Seraphim units", "units-faf": "FAF's own units",
              "units-other": "Other units", "ground-ultra": "Ultra ground (8k)"}
SET_LABELS = {"shared": "Shared", "ground-setons_new": "Shared"}
CORE_TITLES = {"maps-game": "The game's own maps, remastered", "ground-setons_new": "Ground of the New Seton's and the game's own maps"}  # (with --core-maps)


MAP_NAMES = re.compile(rb"/maps/[a-z0-9_]+/[a-z0-9_./-]+?\.(?:bp|dds|scm|sca|json|bin|png|jpg|scmap|lua)(?![a-z0-9_])", re.I)
# (in a .bin the next name's length follows at once, and that byte may look like a letter: no look at what comes after)
MAP_NAMES_BIN = re.compile(rb"/maps/[a-z0-9_]+/[a-z0-9_./-]+?\.(?:bp|dds|scmap|scm|sca|json|bin|png|jpg|lua)", re.I)
MAP_NAMES_IN = {".json", ".bin", ".bp", ".lua", ".scmap"}  # (what names other files)


def needs_of(plan):
    """{pack: itself and every pack it needs, followed through}, from the plan's --requires-pack."""
    direct = {name: set(name_list(args.requires_pack)) for name, args, _ in plan}

    def all_of(n, seen):
        if n not in seen:
            seen.add(n)
            for r in direct.get(n, ()):
                all_of(r, seen)
        return seen
    return {n: all_of(n, set()) for n in direct}


def check_map_names(selected, needs=None):
    """Every file under /maps/ that a map's files name (props of the surround, materials, a prop's textures) must lie in one of
    the set's packs: under maps/<map>/ or, drawn only, units/_maps/<map>/. (The Linux port, 12-22: a pack of Mission 1's look
    without the shared one showed its edge nearly bare, and only the game's log said so.) `selected`: [(pack, entries)]. With `needs`
    (needs_of) a maps pack must also need the pack that holds the file: else a player has the one without the other."""
    have, texts = {}, []
    for pack, entries in selected:
        for source, arc in entries:
            low = arc.lower()
            at = low.find("/_maps/")
            name = "/maps/" + low[at + 7:] if at >= 0 else "/" + low if low.startswith("maps/") else None
            if name is None:
                continue
            have.setdefault(name, set()).add(pack)
            if os.path.basename(low) == STOCK_BUILDS:  # (the blueprints built on the player's PC: checked by stock_builds)
                with open(source, encoding="utf-8-sig") as f:
                    for rel in json.load(f)["files"]:
                        have.setdefault(name[:-len(STOCK_BUILDS)] + str(rel).replace("\\", "/").lower(), set()).add(pack)
            if os.path.splitext(low)[1] in MAP_NAMES_IN:
                texts.append((pack, arc, source))
    missing = {}
    for pack, arc, source in texts:
        if isinstance(source, bytes):
            data = source
        else:
            with open(source, "rb") as f:
                data = f.read()
        for name in {m.group(0).decode("ascii").lower() for m in (MAP_NAMES_BIN if arc.lower().endswith(".bin") else MAP_NAMES).finditer(data)}:
            stem = name.split("/")[2]
            if stem.upper() in STOCK_MAPS and re.fullmatch(re.escape(stem) + r"(\.scmap|_\w+\.lua)", name[len(stem) + 7:]):  # (the player's own map, scenario, script, save)
                continue
            if name in have:
                if needs and pack.startswith("maps-") and not have[name] & needs[pack]:
                    missing.setdefault(f"{name}, which lies in {' and '.join(sorted(have[name]))}, a pack {pack} does not need", f"{pack}: {arc}")
                continue
            missing.setdefault(name, f"{pack}: {arc}")
    if missing:
        fail(f"{len(missing)} file(s) that the maps name are in no pack of this set, so players would see them missing: "
             + "; ".join(f"{n} (named by {by})" for n, by in sorted(missing.items())[:8]))
    say(f"the maps' names: every file they name under /maps/ is in the set ({len(texts)} files read)")


REMAP = "units/_terrain/export/moho64/remap.json"
GROUND_ROLES = ("albedo", "normal", "arh")


def file_data(source):
    """An entry's bytes: its own, or its file's."""
    if isinstance(source, bytes):
        return source
    with open(source, "rb") as f:
        return f.read()


def add_materials(shared, ground, maps, folder, key="ground_table", asked="--new-maps", files=None):
    """The new maps' ground materials (FOLDER/_terrain/remap_materials.json: {name: entry}) go into the packed remap.json, the one file
    that names every material. Their pictures lie in a pack of their own; an entry whose pictures are not installed is never read, as only
    those maps name it. A name that is there already with other words is refused. `shared`, `ground`, `maps`: what select_files gave
    for the three packs; the pack.json of the first two say the names, those of all three a sum over the table, so that publish never
    lets the ground out beside a shared pack without them, nor the maps beside the ground of another day's table. `key`: that sum's
    name in pack.json, one for each family of maps (the New Seton's: ground_table; the game's own maps: ground_table_core). `files`: the
    entries of their ground, each counted into the sum (not done for the New Seton's: 1.1's packs carry the sum of the list alone)."""
    path = os.path.join(folder, "_terrain", "remap_materials.json")
    if not os.path.isfile(path):
        fail(f"{asked}: no {path}")
    with open(path, encoding="utf-8-sig") as f:
        more = json.load(f)
    entries = shared[2]
    i = next((i for i, (_, arc) in enumerate(entries) if arc == REMAP), None)
    if i is None:
        fail(f"{asked}: the shared pack has no {REMAP} to add its materials to")
    if isinstance(entries[i][0], bytes):  # (with another family's materials in it already)
        remap = json.loads(entries[i][0].decode("utf-8"))
    else:
        with open(entries[i][0], encoding="utf-8-sig") as f:
            remap = json.load(f)
    for name, entry in more.items():
        if remap["materials"].setdefault(name, entry) != entry:
            fail(f"{asked}: the ground material {name} is in remap.json already, and says something else there")
    entries[i] = (json.dumps(remap, indent=1).encode("utf-8"), REMAP)
    refuse_bought([entries[i]])  # (select_files looked at the file before these were in it)
    shared[3]["ground_materials"] = sorted({*shared[3].get("ground_materials", []), *more})
    ground[3]["ground_materials_needed"] = sorted({*ground[3].get("ground_materials_needed", []), *more})
    table = hashlib.sha256(json.dumps(more, sort_keys=True).encode("utf-8")).hexdigest()
    if files is not None:  # (and every file of that ground: maps of another day may name one that this ground has not, or has in another form)
        sums = {arc: hashlib.sha256(file_data(s)).hexdigest() for s, arc in files}
        table = hashlib.sha256(json.dumps([table, sums], sort_keys=True).encode("utf-8")).hexdigest()
    for part in (shared, ground, maps):  # (publish: the three belong together, made in one run or not)
        part[3][key] = table
    say(f"remap.json: {len(more)} ground materials of the new maps in it ({asked})")


def stock_game():
    import game_text
    return game_text.STEAM


def check_ground_names(selected, needs=None, game=None, must_hold=()):
    """What the ground of the set's maps names must be in the set, as the renderer looks for it (render/terrain.cpp, seasons.cpp,
    layer_looks.cpp): a map's entry in the packed remap.json ("maps") or its own ground.json, and the materials of its overlay. Each
    material is in remap.json under exactly that name, with its 4k pictures (<dir>/<name>_<role>_4k.dds; the 8k ones are ground-ultra's);
    every file under /env/remaster/ is there (the grass, the snow's cover), with what a .json among them names in turn. A ground.json's
    layers must be the map's own (the .scmap names them), as the renderer looks them up. The masks and the cover's own pictures are read
    under the ground's folder whatever they begin with, so they must be there just so; and a file the renderer reads begins with no byte
    order mark: it reads none of such a one. `selected`: [(pack, entries)]. With `needs` (needs_of) the map's pack must need the pack
    that holds each of them. A side folder's layers are held against the player's own map in `game`, where it is there; for the
    maps in `must_hold` (upper case) it must be."""
    at, twice = {}, {}
    for pack, entries in selected:
        for source, arc in entries:
            if arc.lower().startswith("maps/") and arc.lower() in at:
                twice[arc] = pack
            at[arc.lower()] = source
    if twice:
        fail(f"{len(twice)} file(s) of maps are in two packs: {', '.join(sorted(twice)[:4])}")
    owner = {arc.lower(): pack for pack, entries in selected for _, arc in entries}
    allowed = None  # (the packs the map looked at may lean on)

    def has(arc):
        return arc in at and (allowed is None or owner[arc] in allowed)
    root = REMAP[:-len("/remap.json")].lower()

    def data(source):
        if isinstance(source, bytes):
            return source
        with open(source, "rb") as f:
            return f.read()

    def read(arc):
        raw = data(at[arc])
        if raw.startswith(b"\xef\xbb\xbf"):
            fail(f"{arc} begins with a byte order mark (UTF-8 with BOM): the game cannot read it so; save it as plain UTF-8")
        return json.loads(raw.decode("utf-8"))

    def under(v, by, keys):  # (the values of these keys, at any depth: files under the ground's folder)
        for k, x in v.items() if isinstance(v, dict) else enumerate(v) if isinstance(v, list) else ():
            if k in keys and isinstance(x, str) and re.search(r"\.(dds|json)$", x, re.I) and not has(root + x.lower()):  # (else a note's words)
                missing.setdefault(f"{x} (as {k})", by)
            under(x, by, keys)

    def strings(v):
        for x in v.values() if isinstance(v, dict) else v if isinstance(v, list) else ():
            yield from ([x] if isinstance(x, str) else strings(x))

    def texts(v):
        return [x for x in (v.values() if isinstance(v, dict) else ()) if isinstance(x, str) and x]

    if REMAP.lower() not in at:
        return
    remap = read(REMAP.lower())
    materials, missing = remap["materials"], {}

    def picture(name, by, albedo_only=False):
        entry = materials.get(name)
        if entry is None or not isinstance(entry.get("dir"), str):
            missing.setdefault(f"the ground material {name}", by)
            return
        if isinstance(entry.get("tiers"), list) and "4k" not in entry["tiers"]:
            missing.setdefault(f"the ground material {name}'s 4k set (its tiers: {', '.join(map(str, entry['tiers']))})", by)
        base = f"{root}{entry['dir']}/{name}_".lower()
        there = [r for r in GROUND_ROLES if has(f"{base}{r}_4k.dds")]
        if albedo_only and there == ["albedo"]:
            return
        for role in GROUND_ROLES:
            if role not in there:
                missing.setdefault(f"{entry['dir']}/{name}_{role}_4k.dds", by)

    def files(doc, by):
        todo, seen = [(x, by) for x in strings(doc) if x.lower().startswith("/env/remaster/")], set()
        while todo:
            f, by = todo.pop()
            if f.lower() in seen:
                continue
            seen.add(f.lower())
            if not has(root + f.lower()):
                missing.setdefault(f, by)
            elif f.lower().endswith(".json"):
                doc = read(root + f.lower())
                under(doc, f, ("albedo", "normal", "lods", "spec", "ao"))
                todo += [(x, f) for x in strings(doc) if x.lower().startswith("/env/remaster/")]

    maps = sorted({arc.split("/")[1] for arc in at if arc.startswith("maps/")})
    looked, unheld = 0, []
    for name in maps:
        pack = next(owner[arc] for arc in at if arc.startswith(f"maps/{name}/"))
        allowed = needs.get(pack) if needs else None
        listed = (remap.get("maps") or {}).get(f"/maps/{name}/{name}.scmap")
        own = f"maps/{name}/ground.json"
        doc, by = (listed, f"remap.json, {name}") if isinstance(listed, dict) else (read(own), own) if own in at else (None, "")
        if isinstance(listed, dict) and own in at:
            fail(f"{own}: the map is in remap.json's \"maps\" too, and the game reads that one: take one of them away")
        if doc is not None:
            looked += 1
            layers = None
            if by == own:
                theirs = os.path.join(game or stock_game(), "maps", name, name + ".scmap")
                source = at.get(f"maps/{name}/{name}.scmap") or (theirs if name.upper() in STOCK_MAPS and os.path.isfile(theirs) else None)
                if source is not None:
                    layers = set(re.findall(rb"/[ -~]+(?=\0)", data(source).lower()))
                elif name.upper() in must_hold:
                    fail(f"{own}: the game's own {theirs} is not there, so nobody can say whether its layers are the map's (--game names the game's folder)")
                else:
                    unheld.append(name)
            for key, v in doc.items():
                if key.lower().startswith(("/env/", "/maps/")) and not (isinstance(v, dict) and isinstance(v.get("material"), str)):
                    missing.setdefault(f"a material for the layer {key}", by)
                if isinstance(v, dict) and isinstance(v.get("material"), str):
                    # (the upper layer, a tint over the whole map, is read by its albedo alone)
                    picture(v["material"], by, albedo_only="macro" in key.lower())
                    if layers is not None and (key != key.lower() or key.encode("utf-8") not in layers):
                        missing.setdefault(f"the layer {key} (not one of the map's own, in small letters)", by)
            under(doc, by, ("cover", "cover_mask", "mud_mask", "snow_drift_mask"))
            snow = doc.get("snow") if isinstance(doc.get("snow"), dict) else {}
            for n in texts({"mud": doc.get("mud"), **{k: snow.get(k) for k in ("fresh", "drift", "packed")}}):
                picture(n, by)
            if not doc.get("mud"):  # (else "<first word>_mud", where there is one)
                for n in {v["material"].split("_")[0] + "_mud" for v in doc.values() if isinstance(v, dict) and isinstance(v.get("material"), str)}:
                    if n in materials:
                        picture(n, by)
            for season in (doc.get("seasons") or {}).values():
                for n in texts(season.get("materials")) + texts({"mud": season.get("mud")}):
                    picture(n, by)
            for n in texts(((doc.get("weather") or {}).get("rain") or {}).get("materials")):
                picture(n, by)
            files(doc, by)
        overlay = f"maps/{name}/overlay/materials.json"
        if overlay in at:
            for v in (read(overlay).get("layers") or {}).values():
                for n in texts({k: v.get(k) for k in ("material", "mix")}):
                    picture(n, overlay)
    if missing:
        fail(f"{len(missing)} thing(s) that the maps' ground names are in no pack of this set: "
             + "; ".join(f"{n} (named by {by})" for n, by in sorted(missing.items())[:8]))
    say(f"the maps' ground: every material and file it names is in the set ({looked} maps"
        + (f"; the layers of {', '.join(unheld)} not held against the game's map, which is not here" if unheld else "") + ")")


GAME_MAPS = r"(scmp|x1mp)_\d+"  # (the campaign's, X1CA_, have a pack of their own)


def core_maps(folders):
    """packset --core-maps: each folder holds maps/ (side files for the game's own maps, and the scenery they share), one of them their
    ground in _terrain/. ({map folder: the maps/ it lies in}, the folder with _terrain/)."""
    places, ground = {}, []
    for top in map(os.path.abspath, folders):
        m = os.path.join(top, "maps")
        if not os.path.isdir(m):
            fail(f"--core-maps {top}: no folder maps in it")
        for d in sorted(d for d in os.listdir(m) if os.path.isdir(os.path.join(m, d))):
            if d.upper() not in CORE_SCENERY and not (d.upper() in STOCK_MAPS and re.fullmatch(GAME_MAPS, d, re.I)):
                fail(f"--core-maps {top}: maps/{d} is neither one of the game's own maps (SCMP_, X1MP_) nor scenery they share ({', '.join(sorted(CORE_SCENERY))})")
            if d.upper() in {n.upper() for n in places}:
                fail(f"--core-maps: two folders hold maps/{d}")
            places[d] = m
        if os.path.isdir(os.path.join(top, "_terrain")):
            ground.append(top)
    if folders and not {d.upper() for d in places} - CORE_SCENERY:
        fail("--core-maps: no map in the folders given")
    if places and len(ground) != 1:
        fail(f"--core-maps: {len(ground)} of the folders hold the maps' ground (_terrain/): exactly one must, or the maps would show the game's own")
    return places, ground[0] if ground else None


def core_ground_in(chosen, core):
    """The ground of the game's own maps (`core`: what select_files gave) into the New Seton's ground pack. A file that is in both is
    taken once, when its bytes are the same; other bytes under one name, or a file of the shared ground, stop the set."""
    ground, entries = chosen["ground-setons_new"], core[2]
    if any("_8k" in e[1].lower() for e in entries):
        fail("--core-maps: an 8k ground picture: that tier has a pack of its own, which these maps are not in")
    both = sorted({e[1].lower() for e in chosen["shared"][2]} & {e[1].lower() for e in entries})
    if both:
        fail(f"--core-maps: {len(both)} file(s) are in the shared ground too, so two packs would hold them: {', '.join(both[:4])}")
    new = {e[1].lower(): e[0] for e in ground[2]}
    twice = [e for e in entries if e[1].lower() in new]
    other = [e[1] for e in twice if file_data(e[0]) != file_data(new[e[1].lower()])]
    if other:
        fail(f"--core-maps: {len(other)} file(s) are in the New Seton's ground with other bytes: {', '.join(other[:4])}: give one of them another name")
    add = [e for e in entries if e[1].lower() not in new]
    ground[2].extend(add)
    pictures = len(ground_pictures([e[1] for e in ground[2]]))  # (each was looked at by the select_files that gave it)
    if pictures:
        ground[3]["game_ground_checked"] = pictures
    for k, v in core[3].items():  # (the counts of what the licence check marked, a file of both grounds in both; the rest says the same of both)
        if k.startswith("maps_stock_") and isinstance(v, int):
            ground[3][k] = ground[3].get(k, 0) + v
    say(f"ground-setons_new: {len(add)} file(s) of the game's own maps' ground in it too; {len(twice)} were there already")


def cmd_packset(a):
    """Today's whole set under fixed names (docs/ui-answers.md, "fapack 2"): the map, the campaign maps' looks, the shared art and its hd pack,
    the ground's 8k tier as the optional ultra pack, the units by faction each with its hd pack, FAF's units."""
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    made = a.made or now_text()
    common = {"made": made, "workers": a.workers, "level": a.level, "mods_json": a.mods_json, "maps_unverified": a.maps_unverified, "game": a.game, "moves": a.moves, "no_moves": a.no_moves, "faf_points": a.faf_points}
    units = os.path.abspath(a.units)
    t_all = time.time()
    say(f"packset {made}: units {units}, units-faf {a.units_faf}, maps {a.maps} -> {out}, {a.workers} workers")
    _, _, _, extra = select_files(pack_args(kind="units", **{"from": units}, mods_json=a.mods_json, maps_unverified=a.maps_unverified, game=a.game, moves=a.moves, no_moves=a.no_moves, names_only=True))
    by_faction = {}
    for u in extra["units"]:
        by_faction.setdefault(faction_of(u), []).append(u)
    for f in FACTIONS:
        if f in by_faction:
            say(f"faction {f}: {len(by_faction[f])} units: {' '.join(by_faction[f])}")
    plan = []
    if a.maps:
        plan.append(("maps-setons_r", pack_args(kind="maps", **{"from": os.path.abspath(a.maps)}, only="SETONS_R", requires_pack="shared", **common), None))
        # (the first SETONS_R, a map of its own beside the new one since 1.3: small, as its ground, rocks and trees are the other pack's)
        if os.path.isdir(os.path.join(a.maps, "SETONS_R1")):
            plan.append(("maps-setons_r1", pack_args(kind="maps", **{"from": os.path.abspath(a.maps)}, only="SETONS_R1", requires_pack="shared,maps-setons_r", **common), None))
        # (the looks of the campaign's maps, Chris 12-22: side files for the maps the player has, never a map: select_files)
        campaign = sorted((d for d in os.listdir(a.maps) if re.fullmatch(r"x1ca_\d+", d, re.I) and os.path.isdir(os.path.join(a.maps, d))), key=str.lower)
        if campaign:
            plan.append(("maps-campaign", pack_args(kind="maps", **{"from": os.path.abspath(a.maps)}, only=",".join(campaign), requires_pack="shared", maps_instead=a.maps_instead, **common), None))
        # (the light of the game's own maps, 2026-12-24: side files of a few KB each, a small pack of their own)
        stock = sorted((d for d in os.listdir(a.maps) if re.fullmatch(GAME_MAPS, d, re.I) and os.path.isdir(os.path.join(a.maps, d))), key=str.lower)
        places, core_ground = core_maps(a.core_maps or [])
        stock = sorted([d for d in stock if d.upper() not in {n.upper() for n in places}] + list(places), key=str.lower)
        if stock:
            plan.append(("maps-game", pack_args(kind="maps", **{"from": os.path.abspath(a.maps)}, only=",".join(stock), places=places,
                                                requires_pack="shared,ground-setons_new" if places else "shared", **common), None))
    if a.core_maps and not (a.maps and a.new_maps):
        fail("--core-maps needs --maps and --new-maps: their ground goes into the New Seton's ground pack")
    new = os.path.abspath(a.new_maps) if a.new_maps else None
    if new:
        # (the terrain tool's maps, 2026-12-23: FOLDER/maps and FOLDER/_terrain, their ground in a pack of its own, as only they use it: two packs
        # may both hold files below units/_terrain, as shared and ground-ultra do)
        if not a.maps:
            fail("--new-maps needs --maps: the new maps use SETONS_R's rocks, bushes and trees")
        if not os.path.isdir(os.path.join(new, "maps")):
            fail(f"--new-maps {new}: no folder maps in it")
        have = sorted(d for d in os.listdir(os.path.join(new, "maps")) if os.path.isdir(os.path.join(new, "maps", d)))
        if not have or any(d.upper() not in OWN_MAPS - CORE_SCENERY for d in have):
            fail(f"--new-maps {new}: maps/ holds {', '.join(have) or 'nothing'}: only {', '.join(sorted(OWN_MAPS - CORE_SCENERY))} are known as wholly ours")
        plan.append(("maps-setons_new", pack_args(kind="maps", **{"from": os.path.join(new, "maps")},
                                                  requires_pack="shared,maps-setons_r,ground-setons_new", **common), None))
        plan.append(("ground-setons_new", pack_args(kind="units", **{"from": new}, only="_terrain", requires_pack="shared",
                                                    **{**common, "mods_json": a.mods_json or os.path.join(os.path.dirname(units), "work_mods", "MODS.json")}),
                     "ground-setons_new-hd"))
    # (the shared art: the effects, the ground and, once the visuals track has made it, the interface's own pictures,
    # _ui: the factions' loading screens, 2026-12-04, which the program mounts from units/_ui/export/moho64 at
    # /remaster_ui: ui/app/main.cpp. One level each, so whole in the base pack, nothing of them in shared-hd.)
    # (and _maps, the maps' drawn-only files: Astra's SETONS_R look, Mission 1's props; render/remasters.cpp mounts
    # <root>/_maps of each remasters root, an installed copy's units/ too; the renderer, 12-16: "package.py must carry
    # that folder". Kept whole, as every shared folder but the ground: split_verdict)
    shared_folders = ["_effects", "_terrain"] + [f for f in ("_ui", "_maps", "_plain") if os.path.isdir(os.path.join(units, f))]
    plan.append(("shared", pack_args(kind="units", **{"from": units}, only=",".join(shared_folders), except_files="*8k*.dds", **common),
                 "shared-hd"))
    plan.append(("ground-ultra", pack_args(kind="units", **{"from": units}, only="_terrain", files="*8k*.dds", group="ultra",
                                           requires_pack="shared", **common), None))
    for f in FACTIONS:
        if by_faction.get(f):
            plan.append((f"units-{f}", pack_args(kind="units", **{"from": units}, faction=f, **common), f"units-{f}-hd"))
    if a.units_faf:
        plan.append(("units-faf", pack_args(kind="units-faf", **{"from": os.path.abspath(a.units_faf)},
                                            mods_json=a.mods_json_faf, faf_from=units, **{k: v for k, v in common.items() if k != "mods_json"}),
                     "units-faf-hd"))
    newer = name_pairs(a.needs_program, "--needs-program")
    for n, v in newer.items():
        if n not in {x[0] for x in plan} or not v.isdigit() or not int(v):
            fail(f"--needs-program {n}={v}: a pack of this set and a whole number ({', '.join(x[0] for x in plan)})")
    chosen = {name: select_files(args) for name, args, _ in plan if name.startswith(("shared", "maps-", "ground-setons")) or name in newer}
    for n, v in newer.items():
        chosen[n][3]["needs_program"] = int(v)
    if new:
        add_materials(chosen["shared"], chosen["ground-setons_new"], chosen["maps-setons_new"], new)
        both = {e[1].lower() for e in chosen["shared"][2]} & {e[1].lower() for e in chosen["ground-setons_new"][2]}
        if any("_8k" in e[1].lower() for e in chosen["ground-setons_new"][2]):
            fail("--new-maps: an 8k ground picture: that tier has a pack of its own, which these maps are not in")
        if both:
            fail(f"--new-maps: {len(both)} file(s) are in the shared ground too, so two packs would hold them: {', '.join(sorted(both)[:4])}")
    if a.core_maps and places:
        core = select_files(pack_args(kind="units", **{"from": core_ground}, only="_terrain",
                                      **{**common, "mods_json": a.mods_json or os.path.join(os.path.dirname(units), "work_mods", "MODS.json")}))
        core_ground_in(chosen, core)
        add_materials(chosen["shared"], chosen["ground-setons_new"], chosen["maps-game"], core_ground, "ground_table_core", "--core-maps", core[2])
    if a.maps:  # (without the maps' packs nobody can say what they bring)
        needs = needs_of(plan)
        check_map_names([(name, c[2]) for name, c in chosen.items()], needs)
        check_ground_names([(name, c[2]) for name, c in chosen.items()], needs, a.game, {n.upper() for n in places} - CORE_SCENERY)
    rows = []
    for name, args, hd in plan:
        args.out = os.path.join(out, name + ".fapack")
        args.name = name
        # (the player's words for each pack; an hd pack: "Full textures: " + its base's title)
        args.title = (CORE_TITLES if a.core_maps else {}).get(name) or SET_TITLES.get(name)
        args.label = SET_LABELS.get(name)
        if hd:
            args.split_top = os.path.join(out, hd + ".fapack")
            args.hd_name = hd
        say(f"---- {name}" + (f" + {hd}" if hd else ""))
        kind, arc_root, entries, extra = chosen.get(name) or select_files(args)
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
    p.add_argument("--pgo-changed", metavar="FILES", help=f"with --profile: the source files changed since the profile's commit, comma-separated, {PGO_CHANGED_MAX} at "
                   "most and exactly those (a small mend after the training; docs/ui-pgo.md, rule 2)")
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
    p.add_argument("--maps-instead", help="maps: a folder of <map>/<file>: these go into the pack in place of the map's own of the "
                   "same name (visuals/maps_pack_masks)")
    p.add_argument("--game", help="the installed Forged Alliance whose maps the surrounds are held against (game_in_maps.py; default: Steam's own place)")
    p.add_argument("--moves", help="units: the list of parts of the game's models that were moved as a whole (default: <from>/_faf_moves.json, if it is there)")
    p.add_argument("--faf-from", help="units-faf: visuals/work too: its units that only FAF has (kind units leaves them out)")
    p.add_argument("--no-moves", action="store_true", help="units: there is no such list, and none of the models holds such a part")
    p.add_argument("--faf-points", action="store_true", help="units: pack a unit too whose model holds points that only FAF's version of the game's model has")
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
    p.add_argument("--maps-instead", help="as pack's, for the campaign's maps (visuals/maps_pack_masks)")
    p.add_argument("--new-maps", help="the terrain tool's maps: a folder with maps/ and _terrain/ (packs maps-setons_new and ground-setons_new)")
    p.add_argument("--needs-program", nargs="+", metavar="PACK=NUMBER", help="packs an older program than this must not take (1.2: 12)")
    p.add_argument("--core-maps", action="append", help="the game's own maps in new ground: a folder with maps/ (side files and their scenery), one of them with "
                   "_terrain/ too (packs maps-game and ground-setons_new); more than once for more folders")
    p.add_argument("--game", help="as pack's")
    p.add_argument("--moves", help="as pack's")
    p.add_argument("--no-moves", action="store_true", help="as pack's")
    p.add_argument("--faf-points", action="store_true", help="as pack's")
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
    p.add_argument("--mods-packs", action="store_true", help="for the tests alone: list packs of kind units-mods too")
    p.add_argument("--out", required=True, help="the folder of the release's files")
    p.add_argument("--setup", help="the release's setup (build_setup.py --payload): copied into --out as " + SETUP_NAME +
                                   " and named in the list, so that the launcher can update the program from it")
    p.add_argument("--before", help="an earlier release's packs.json, whose launcher knows whole packs only: its packs stay listed under "
                                    "\"packs\", this release's go under \"packs_now\" (with a list that has \"packs_now\" already: both stay, this release's go under \"packs_all\")")
    p.add_argument("--before-url", help="that release's download address (its parts stay there)")
    p.add_argument("--before-packs", nargs="+", help="the folders of earlier releases' pack files (same file names): the list then says about how "
                                                     "much of each pack has changed since")
    p.add_argument("--part-bytes", type=int, default=PART_BYTES,
                   help=f"the size of a part (default {PART_BYTES} = 1 GiB; under {RELEASE_MAX_BYTES} = 2 GiB, GitHub's limit)")
    p.add_argument("--base-url", help="the release's download address; each part's url is <base>/<part> (without: the bare "
                                      "part name, read against the list's own address)")
    p.add_argument("--title", action="append", help="name=Text: a pack's title for the installer (default: its name)")
    p.add_argument("--requires", action="append", help="name=other,other: packs installed with (before) this one")
    p.add_argument("--optional", action="append", help="a pack not chosen by default")
    p.add_argument("--group", action="append", help="name=hd|ultra: a pack's group (default: its pack.json's); hd and ultra "
                                                    "packs are optional")
    p = sub.add_parser("files", help="the files of a release as a plain text of addresses, for a download by hand")
    p.add_argument("list", help="the release's packs.json")
    p.add_argument("--url", required=True, help="the address of that packs.json")
    p.add_argument("--out", required=True)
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
     "publish": cmd_publish, "files": cmd_files, "fetch": cmd_fetch}[a.cmd](a)


if __name__ == "__main__":
    main()
