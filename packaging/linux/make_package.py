#!/usr/bin/env python3
"""make_package.py - the download for Linux players: one folder, packed as fa-remastered-linux-<commit>.tar.gz
(-without-films.tar.gz when made without --films).

    python3 packaging/linux/make_package.py --build <folder of moho64ui> --out <new or empty folder>
            [--shaders <folder>] [--films <folder>] [--sdl <libSDL3.so.0>] [--dxc <libdxcompiler.so>] [--no-tar]

Standard library only; works on Linux and on Windows. What goes in is chosen by ui/tools/package.py (the Windows
installer's staging): the files git tracks of ui/data, data/fixes, data/ai and mods/, M28AI's licence checked, the
private faction refused. Here are only the names and libraries that differ. The art packs are a download of their own, the same
ones as on Windows: get-art.sh gets them (tools/fapack.py, a copy of ui/tools/fapack.py), from their list wherever it lies.
Of the menu's film (--films) only the stills go in: the program has no film decoder on Linux.

The program goes in without debug information (strip; where there is no strip, as on Windows, as --no-debug links it), and is refused when it
was built from a changed checkout or from other sources. So is anything that names a home folder or the private faction, and any file of the
game's kinds: build with --no-debug in a folder that names nobody. Nothing is uploaded.
"""
import argparse, gzip, os, re, shutil, struct, subprocess, sys, tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path[:0] = [os.path.join(ROOT, "ui", "tools")]
import package as p  # noqa: E402


def icon_picture(ico, size):
    """The PNG of `size` pixels inside an .ico of ui/installer (make_icon.py stores every size as one)."""
    with open(ico, "rb") as f:
        b = f.read()
    for i in range(struct.unpack_from("<H", b, 4)[0]):
        width, length, at = b[6 + 16 * i] or 256, *struct.unpack_from("<II", b, 6 + 16 * i + 8)
        if width == size and b[at:at + 8] == b"\x89PNG\r\n\x1a\n":
            return b[at:at + length]
    p.fail(f"{ico} holds no PNG of {size} pixels")


CONFIG = """# FA Remastered: which game files are played (./install.sh writes this file; it can be edited by hand).
#   files = faf | plain   with FAF, or the plain game without it; no line: with FAF where it is there
#   game  = <folder>      Forged Alliance's folder, when it is not found by itself
#   faf   = <folder>      FAF's folder, when it is not ~/.faforever
"""
# (M28AI brings pictures and models of its own, under its licence)
GAME_KINDS = re.compile(r"\.(scd|nx2|exe|dll|scm|sca|scmap|dds|xwb|xsb|xgs|sfd|sav|scfareplay|fafreplay)$", re.I)
HOMES = re.compile(rb"/home/(?!you\b|<)[a-z0-9_.-]+/|[A-Z]:[\\/]Users[\\/](?!<|you\b|Player\b)[A-Za-z0-9_.-]+[\\/]")
PROGRAMS = ("fa-remastered", "install.sh", "get-art.sh")
STILLS = [n for n in p.FILM_FILES if n.endswith(".jpg")]  # (ui/draw/film.cpp: a still alone is shown where no film can be played)


def elf64(path):
    with open(path, "rb") as f:
        head = f.read(20)
    return head[:5] == b"\x7fELF\x02" and struct.unpack_from("<H", head, 18)[0] == 62  # (62: x86-64)


def elf_sections(path):
    """The names of an ELF file's sections (64 bits, little end first)."""
    with open(path, "rb") as f:
        head = f.read(64)
        at, (size, count, names) = struct.unpack_from("<Q", head, 40)[0], struct.unpack_from("<3H", head, 58)
        f.seek(at)
        table = f.read(size * count)
        f.seek(struct.unpack_from("<Q", table, size * names + 24)[0])
        text = f.read(struct.unpack_from("<Q", table, size * names + 32)[0])
    return {text[n:text.index(b"\0", n)].decode() for n in (struct.unpack_from("<I", table, size * i)[0] for i in range(count))}


def write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def left_out(a):
    """The last thing said: what a package for players must have and this one has not."""
    if a.films:
        return
    for line in ("*" * 100, "WARNING: MADE WITHOUT --films: NOT A PACKAGE FOR PLAYERS (the archive's name says so too).",
                 "The main menu has no picture of its own then: on a card of its own the program draws a live flight behind it,",
                 "which was a slide show on a weak one (222 ms a picture on a GTX 1050 Ti).",
                 "Make it again with --films <the menu film's folder>.", "*" * 100):
        p.say(line)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", required=True, help="the build's folder: moho64ui, and the two libraries unless named")
    ap.add_argument("--out", required=True, help="a new or empty folder")
    ap.add_argument("--shaders")
    ap.add_argument("--films")
    ap.add_argument("--sdl")
    ap.add_argument("--dxc")
    ap.add_argument("--no-tar", action="store_true", help="the folder only")
    a = ap.parse_args()
    exe = os.path.join(a.build, "moho64ui")
    sdl = a.sdl or os.path.join(a.build, "libSDL3.so.0")
    dxc = a.dxc or os.path.join(a.build, "libdxcompiler.so")
    for f in (exe, sdl, dxc):
        if not os.path.isfile(f):
            p.fail(f"{f} is missing")
        if not elf64(f):
            p.fail(f"{f} is not a 64-bit x86 Linux file")
    commit, date = p.commit_info()
    stamp = p.exe_stamp(exe)
    if not stamp:
        p.fail(f"{exe} carries no build stamp")
    packs = p.release_list()  # (where this release's packs are: tools/fapack.py reads it in the manifest as "list")
    built = stamp.split(",")[0]
    if "-dirty" in stamp or "-dirty" in commit or p.git("diff", "--name-only", built, "HEAD", "--", *p.PGO_SOURCES).strip():
        p.fail(f"the program is from {built}, and this checkout ({commit}) has other sources: build it from a clean checkout of one commit")
    if a.films:
        gone = [n for n in STILLS if not os.path.isfile(os.path.join(a.films, n))]
        if gone:
            p.fail(f"--films: {', '.join(gone)} missing")
    out = os.path.abspath(a.out)
    if os.path.isdir(out) and os.listdir(out):
        p.fail(f"{out} is not empty")
    name = "fa-remastered-linux-" + commit + ("" if a.films else "-without-films")
    stage = os.path.join(out, "fa-remastered")
    os.makedirs(stage)

    program = os.path.join(stage, "fa-remastered")
    if shutil.which("strip"):
        subprocess.run(["strip", "--strip-debug", "-o", program, exe], check=True)
    else:
        p.copy_file(exe, program)  # (zig's objcopy cannot do it)
    if ".debug_info" in elf_sections(program):
        p.fail("the program has its debug information in it: build it with --no-debug, or make the package where there is strip")
    if p.exe_stamp(program) != stamp:
        p.fail("the stripped program lost its build stamp")
    p.copy_file(sdl, os.path.join(stage, "libSDL3.so.0"))
    p.copy_file(dxc, os.path.join(stage, "libdxcompiler.so"))
    p.copy_file(os.path.join(ROOT, "ui", "third_party", "SDL3", "LICENSE.txt"), os.path.join(stage, "SDL3-LICENSE.txt"))
    p.copy_file(os.path.join(ROOT, "render", "third_party", "dxc", "LICENSE-LLVM.txt"), os.path.join(stage, "dxcompiler-LICENSE.txt"))
    p.copy_file(os.path.join(ROOT, "LICENSE"), os.path.join(stage, "LICENSE.txt"))
    with open(os.path.join(stage, "fa-remastered.png"), "wb") as f:
        f.write(icon_picture(os.path.join(ROOT, "ui", "installer", "game.ico"), 256))

    for src, at in ((os.path.join(ROOT, "ui", "data"), "data"), (os.path.join(ROOT, "data", "fixes"), "data/fixes"),
                    (os.path.join(ROOT, "data", "ai"), "data/ai")):
        for rel in p.tracked_files(src):
            if p.skipped(os.path.basename(rel)) or "/tests/" in "/" + rel:
                continue
            dst = os.path.join(stage, at, rel)
            if os.path.exists(dst):
                p.fail(f"{at}/{rel} comes from two places")
            p.copy_file(os.path.join(src, rel), dst)
    mods = os.path.join(ROOT, "mods")
    for mod in sorted(os.listdir(mods)):
        src = os.path.join(mods, mod)
        if not os.path.isdir(src):
            continue
        if p.PRIVATE in mod.lower():
            p.fail(f"mods/{mod}: the private faction never goes into a package")
        if mod == "m28-variant":
            p.check_m28(src)
            p.stage_m28(src, stage)
            continue
        for rel in p.tracked_files(src):
            if "/tests/" not in "/" + rel and not re.search(r"\.(pdb|o|obj)$", rel, re.I):
                p.copy_file(os.path.join(src, rel), os.path.join(stage, "mods", mod, rel))
    for folder, at in ((a.shaders, "shaders_shipped"), (a.films, "films")):
        if not folder:
            p.say(f"WARNING: {at} is left out")
            continue
        for rel in (STILLS if at == "films" else p.walk_files(folder)):
            p.copy_file(os.path.join(folder, rel), os.path.join(stage, at, rel))

    # (line ends as Linux wants them, whatever the checkout has)
    for src, at in ((os.path.join(HERE, "install.sh"), "install.sh"), (os.path.join(HERE, "get-art.sh"), "get-art.sh"),
                    (os.path.join(ROOT, "ui", "tools", "fapack.py"), "tools/fapack.py")):
        os.makedirs(os.path.dirname(os.path.join(stage, at)), exist_ok=True)
        with open(src, encoding="utf-8") as f:
            write_text(os.path.join(stage, at), f.read())
    made = p.now_text()
    with open(os.path.join(HERE, "README.txt"), encoding="utf-8") as f:
        text = f.read()
    for key, value in (("@COMMIT@", f"{commit} ({date})"), ("@STAMP@", stamp), ("@MADE@", made), ("@LIST@", packs)):
        text = text.replace(key, value)
    write_text(os.path.join(stage, "README.txt"), text)
    write_text(os.path.join(stage, "install.cfg"), CONFIG)  # (the program takes itself for an installed copy where this file is)
    bad = []
    for rel in p.walk_all(stage):
        with open(os.path.join(stage, rel), "rb") as f:
            data = f.read()
        home = HOMES.search(data)
        why = ("a file of the game's kind" if GAME_KINDS.search(rel) and not rel.startswith("mods/m28-variant/") else "the private faction" if p.PRIVATE.encode() in data.lower() or p.PRIVATE in rel.lower()
               else "names " + home.group().decode() if home else "")
        if why:
            bad.append(f"{rel}: {why}")
    if bad:
        p.fail("may not be in the package:\n  " + "\n  ".join(bad[:40]))
    n, total = p.write_manifest(stage, commit, date, made, {"program_stamp": stamp, "system": "linux-x86_64", "list": packs})
    for f in PROGRAMS:
        os.chmod(os.path.join(stage, f), 0o755)
    p.say(f"staged {stage}: {n} files, {total / 1e6:.1f} MB")
    if a.no_tar:
        return left_out(a)

    def entry(info):
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mode = 0o755 if info.isdir() or info.name.split("/", 1)[-1] in PROGRAMS else 0o644
        return info
    at = os.path.join(out, name + ".tar.gz")
    with open(at, "wb") as raw, gzip.GzipFile("", "wb", 6, raw) as gz, tarfile.open(fileobj=gz, mode="w", format=tarfile.PAX_FORMAT) as tar:
        tar.add(stage, "fa-remastered", filter=entry)
    p.say(f"{at}: {os.path.getsize(at) / 1e6:.1f} MB, sha256 {p.sha256_of(at)}")
    left_out(a)


if __name__ == "__main__":
    main()
