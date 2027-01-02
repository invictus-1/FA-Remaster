#!/usr/bin/env python3
"""build_ui.py - build the interface host (moho64ui) with zig's bundled clang.

    py -m pip install ziglang             (once)
    py ui/build_ui.py                     -> build-ui/moho64ui.exe (Windows) or build-ui/moho64ui (Linux)
    py ui/build_ui.py --jobs 32
    py ui/build_ui.py --target x86_64-windows-gnu   (cross-build from Linux)
    py ui/build_ui.py --define MOHO64UI_STB_FONTS --out <folder>   (a test build: the font files
                                          drawn as on Linux and Mac, to compare with GDI's)

Linux and Mac: the window, the keys, the mouse, the sound and the clipboard come from the system's
SDL3 (`apt install libsdl3-dev`, `brew install sdl3`; its headers are in ui/third_party/SDL3), the
text from the game's font files (stb_truetype). Built on that system it links to SDL3 (pkg-config
sdl3, else -lSDL3; --sdl-lib <folder> names another). Cross-built from Windows (--target
x86_64-linux-gnu, aarch64-macos) it is only compiled, as there is no SDL3 of that system to link
to; --headless leaves SDL out and links (no window, no sound).
    py ui/build_ui.py --sdl --sdl-lib <SDL3-devel-mingw>/x86_64-w64-mingw32/lib --out <folder>
                                          (a Windows test build through SDL, as Linux and Mac run;
                                          SDL3.dll is copied beside the program)

The interface is built on its own: the engine's libraries (src/core, src/script, src/sim, the Lua
dialect) are compiled from the same sources with the same flags as tools/build_zig.py, plus
everything under ui/. The simulation is linked in so that a game launched from the lobby runs
inside this host; the interface changes nothing in it. On Windows the renderer track's code
(render/, without its own main program) is linked in too, for the world's picture.
Incremental: an object is rebuilt when its source or a header it included last time is newer (its .d file, as in
render/build.py and tools/build_zig.py), or when the options it would be compiled with are not the ones it was compiled
with (kept beside the objects, obj/flags.json: see Flags below).
    py ui/build_ui.py --dry-run [options]   says how many objects those options would compile, and compiles nothing
    py ui/build_ui.py --lto                 link-time optimisation, as tools/build_zig.py --lto: every file but mimalloc
                                          compiled to bitcode (-flto), lld optimises across them at the link. Its
                                          objects go to <out>/obj-lto, so a plain and an LTO build into the same --out
                                          do not rebuild each other; every link optimises the whole program again.
    py ui/build_ui.py --lto --pgo-use F     profile-guided optimisation from a merged profile, as tools/build_zig.py --pgo-use
                                          (docs/engine-pgo.md: how a profile is made, and what it does not change). Made
                                          by a training build (--pgo-generate DIR --pgo-runtime LIB), its runs and
                                          llvm-profdata merge. Objects in <out>/obj-pgo or obj-lto-pgo (obj-pgogen for
                                          the training build).
    py ui/build_ui.py --gui                 Windows: the program is linked for the GUI subsystem, so a start from a
                                          shortcut or Explorer opens no console window (the packaged build is
                                          --lto --gui: ui/tools/package.py). Only the link differs: the objects are
                                          the plain build's (or --lto's), and the program has the same name, so a
                                          --gui build into the same --out replaces the console one there. Started
                                          from a shell it runs the same, but what it prints to the console (the
                                          usage, an unknown option, the log's echo) is not seen: read its --log.
"""
import argparse, concurrent.futures as cf, glob, hashlib, json, os, platform, struct, subprocess, sys, time, zlib

UI = os.path.abspath(os.path.dirname(__file__))
ROOT = os.path.dirname(UI)
ROOT_TOOLS = os.path.join(ROOT, "tools")


def zig(*args):
    return [sys.executable, "-m", "ziglang", *args]


def icon_pixels(path):
    """The picture of 256 pixels in an icon of ui/installer (make_icon.py: a PNG, red, green, blue, alpha of 8 bits, not
    interlaced), at half its size, as bytes. Read here by hand: a build has no more than Python's own library."""
    b = open(path, "rb").read()
    entry = next(e for e in struct.iter_unpack("<BBBBHHII", b[6:6 + 16 * struct.unpack_from("<H", b, 4)[0]]) if e[0] == 0)
    png, packed, at, n = b[entry[7]:entry[7] + entry[6]], b"", 8, 256
    if struct.unpack_from(">II5B", png, 16) != (n, n, 8, 6, 0, 0, 0):
        sys.exit(f"build_ui: {path}: its picture of {n} pixels is not one of make_icon.py's")
    while at < len(png):
        size, kind = struct.unpack_from(">I4s", png, at)
        packed += png[at + 8:at + 8 + size] if kind == b"IDAT" else b""
        at += size + 12
    raw, rows, above = zlib.decompress(packed), [], bytearray(n * 4)
    for y in range(n):
        how, row = raw[y * (n * 4 + 1)], bytearray(raw[y * (n * 4 + 1) + 1:(y + 1) * (n * 4 + 1)])
        for x in range(n * 4):  # (PNG's five filters: what was taken off a byte put back)
            left, up, corner = row[x - 4] if x >= 4 else 0, above[x], above[x - 4] if x >= 4 else 0
            p = left + up - corner
            near = left if abs(p - left) <= abs(p - up) and abs(p - left) <= abs(p - corner) else up if abs(p - up) <= abs(p - corner) else corner
            row[x] = (row[x] + (0, left, up, (left + up) // 2, near)[how]) & 255
        rows.append(row)
        above = row
    out = bytearray()
    for y in range(0, n, 2):
        for x in range(0, n * 4, 8):  # (four pixels into one, the colours by their cover)
            four = [rows[y + j][x + i:x + i + 4] for j in (0, 1) for i in (0, 4)]
            cover = sum(c[3] for c in four)
            out += bytes([sum(c[k] * c[3] for c in four) // cover if cover else 0 for k in range(3)] + [cover // 4])
    return out


def headers_by_name(root):
    """{file name: [(full name, its time)]} of every header in the tree's source folders"""
    out = {}
    for d in ("src", "ui", "render", "third_party"):
        for at, _, files in os.walk(os.path.join(root, d)):
            for n in files:
                if n.endswith((".h", ".hpp", ".inc", ".inl")):
                    p = os.path.join(at, n)
                    out.setdefault(n.lower(), []).append((os.path.normcase(os.path.abspath(p)), os.path.getmtime(p)))
    return out


def reached_newer(src, obj, headers=None):
    """True when obj is not there, or older than src or than a file it included when it was compiled (obj + ".d", written by
    the compiler: -MMD -MF); also when that list is not there or names a file that is gone. `headers` (headers_by_name): also
    when a header newer than obj has the name of an included one and is not on the list: the compiler may find it first now."""
    try:
        t = os.path.getmtime(obj)
        with open(obj + ".d", encoding="utf-8", errors="replace") as f:
            text = f.read().replace("\\\n", " ")
        # ("object: file file ...": a drive letter's colon has no blank after it; a blank in a name is "\\ ")
        names = text.split(": ", 1)[1].replace("\\ ", "\0").split()
        names = [os.path.join(ROOT, n.replace("\0", " ")) for n in [src, *names]]
        if any(os.path.getmtime(n) > t for n in names):
            return True
        have = {os.path.normcase(os.path.abspath(n)) for n in names}
        return any(at > t and p not in have for n in have for p, at in (headers or {}).get(os.path.basename(n).lower(), ()))
    except (OSError, IndexError):
        return True


class Flags:
    """The options each object was compiled with, kept beside the objects (<out>/obj/flags.json; <out>/obj-lto/ with --lto).

    Until 2026-11-10 an object was old by file time alone, so a change of options in the same output folder
    (--define, --no-debug, --lua-api-check, --sdl, --target, --tracy, --mi-debug) compiled nothing and linked objects
    made with the old options to whatever the new ones touched: a program that starts and is wrong (the review of
    2026-11-09, row F). Now each object's whole command line is kept (without the Python that runs zig), and an object
    whose command line is not the kept one is compiled again: only those the option reaches (--mi-debug: one file;
    --define: the interface's and the engine's own; --no-debug: all). The compiler's version is kept too: another
    one compiles everything again.
    An object's line is taken out of the file BEFORE it is compiled and put back when it compiled, so a build that is
    stopped half-way leaves no object that passes for one made with the kept options. An output folder from before
    this file (no flags.json) is compiled again whole, once: nothing says what its objects were made with.
    """

    def __init__(self, objdir):
        self.path = os.path.join(objdir, "flags.json")
        self.known = os.path.exists(self.path)
        self.lines = {}
        try:
            import importlib.metadata
            self.compiler = "ziglang " + importlib.metadata.version("ziglang")
        except Exception:  # (no package data: the version is then not part of the rule)
            self.compiler = "ziglang"
        if self.known:
            try:
                with open(self.path, encoding="utf-8") as f:
                    data = json.load(f)
                if data.get("compiler") == self.compiler:
                    self.lines = dict(data.get("objects", {}))
            except (OSError, ValueError, AttributeError):  # (a cut or foreign file: as if nothing were known)
                self.lines = {}

    @staticmethod
    def line(job):
        # (job: (source, object, command). The command from zig's own word on, "c++" or "cc"; without the object's own
        # place, and the source's by its full name, so that another spelling of the same --out is no other option.)
        words = list(job[2][3:])
        if "-o" in words:
            del words[words.index("-o"):words.index("-o") + 2]
        if "-MF" in words:  # (the list of included files, beside the object)
            del words[words.index("-MF"):words.index("-MF") + 2]
        if "-c" in words:
            words[words.index("-c") + 1] = os.path.normcase(os.path.abspath(job[0]))
        return " ".join(words)

    def differs(self, job):
        return self.lines.get(os.path.basename(job[1])) != self.line(job)

    def forget(self, jobs):
        for j in jobs:
            self.lines.pop(os.path.basename(j[1]), None)
        self.write()

    def keep(self, job):
        self.lines[os.path.basename(job[1])] = self.line(job)

    def write(self):
        tmp = self.path + ".tmp"
        with open(tmp, "w", encoding="utf-8", newline="\n") as f:
            json.dump({"compiler": self.compiler, "objects": self.lines}, f, indent=0, sort_keys=True)
        os.replace(tmp, self.path)


AGAIN = []  # what zig was started again for


def run_zig(cmd, what, cwd=None):
    """zig 0.16 on Windows cannot open one of its own files now and then ("file_open Unexpected", another file each time) and
    gives up. Nothing is wrong with the source then: the same command again, three times at most, and named at the end."""
    for _ in range(3):
        began = time.time()
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=cwd)
        if r.returncode == 0 or "file_open Unexpected" not in r.stderr:
            break
        AGAIN.append(what)
    return r, began


def compile_one(job, cwd):
    """One object, given the time at which its compile began: a file saved while it ran is newer than the object, so the next
    build compiles it again (the compiler may have read the file before or after)."""
    r, began = run_zig(job[2], os.path.basename(job[0]), cwd)
    if r.returncode == 0:
        os.utime(job[1], (began, began))
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--no-debug", action="store_true", help="leave out -g")
    ap.add_argument("--target", help="zig target triple (default: this machine; Windows -> x86_64-windows-gnu)")
    ap.add_argument("--out", help="output folder (default build-ui; build-ui-tracy with --tracy)")
    ap.add_argument("--tracy", action="store_true", help="the profiler build (docs/profiling.md 1): Tracy's client and the marks")
    ap.add_argument("--define", action="append", default=[], help="a preprocessor name for the interface's own files (test builds)")
    ap.add_argument("--mi-debug", action="store_true", help="mimalloc's own checks on (MI_DEBUG=3, MI_SECURE=4: freed and overrun blocks caught; a test build)")
    ap.add_argument("--lua-api-check", action="store_true", help="Lua's API checks on, a trap at the first (a C function pushing past its stack, a test build)")
    ap.add_argument("--sdl", action="store_true", help="the window and sound through SDL3 on Windows too (a test build)")
    ap.add_argument("--sdl-lib", help="the folder of the SDL3 library to link to")
    ap.add_argument("--headless", action="store_true", help="elsewhere than Windows: no SDL (no window, no sound)")
    ap.add_argument("--dry-run", action="store_true", help="say how many objects these options would compile; compile, link and write nothing")
    ap.add_argument("--lto", action="store_true", help="link-time optimisation (-flto on every compile but mimalloc; objects in <out>/obj-lto; "
                    "the link optimises the whole program each time, so a one-file change costs a full optimising link)")
    ap.add_argument("--gui", action="store_true", help="Windows: link for the GUI subsystem (no console window at a start from a shortcut; "
                    "the same objects, only the link differs)")
    ap.add_argument("--pgo-generate", metavar="DIR", help="the TRAINING build of a profile-guided build: every file counts its branches and the "
                    "program writes DIR/default_<n>.profraw at its normal end; needs --pgo-runtime. Never a build to play or to time (several times slower)")
    ap.add_argument("--pgo-runtime", metavar="LIB", help="with --pgo-generate: LLVM's profile runtime for x86_64-windows-gnu (docs/engine-pgo.md)")
    ap.add_argument("--pgo-use", metavar="PROFDATA", help="profile-guided optimisation from a merged profile (llvm-profdata merge of the training runs' "
                    ".profraw); with or without --lto; objects in <out>/obj-pgo or obj-lto-pgo, compiled again when the profile is newer")
    a = ap.parse_args()
    if a.pgo_generate and (a.pgo_use or a.lto):
        sys.exit("build_ui: --pgo-generate is a training build of its own (no --lto, no --pgo-use)")
    if a.pgo_generate and not (a.pgo_runtime and os.path.isfile(a.pgo_runtime)):
        sys.exit("build_ui: --pgo-generate needs --pgo-runtime LIB (zig ships no profile runtime)")
    if a.pgo_use and not os.path.isfile(a.pgo_use):
        sys.exit("build_ui: no profile " + a.pgo_use)
    if not a.out:  # (the profiler build in its own folder still: two whole sets of objects, no compiling again at each switch)
        a.out = os.path.join(ROOT, "build-ui-tracy" if a.tracy else "build-ui")
    a.out = os.path.abspath(a.out)  # (the profile-guided builds compile from ROOT)
    target = a.target or ("x86_64-windows-gnu" if os.name == "nt" else None)
    windows = (target or "").find("windows") >= 0 or (target is None and os.name == "nt")
    tflag = ["-target", target] if target else []
    sdl = (a.sdl or not windows) and not a.headless
    objdir = os.path.join(a.out, "obj" + ("-lto" if a.lto else "") + ("-pgogen" if a.pgo_generate else "") + ("-pgo" if a.pgo_use else ""))
    if not a.dry_run:
        os.makedirs(objdir, exist_ok=True)
    # -mcpu=x86_64_v2, as the engine's own build has it since 2026-11-09 (tools/build_zig.py; Chris's word, the README
    # names it): SSE4.2 and POPCNT, every processor since about 2009. The interface compiles its own copy of the
    # simulation (src/): with the same level it is the same code the engine's gate proves against the original.
    # Only where the target is x86-64 (a Mac on Apple Silicon builds for its own processor): elsewhere the name is not
    # one the compiler knows (2026-12-11: every file failed with "unknown CPU: 'x86_64_v2'").
    x86 = target.startswith("x86_64") if target else platform.machine().lower() in ("x86_64", "amd64")
    common = ["-O2"] + (["-mcpu=x86_64_v2"] if x86 else []) + ["-ffp-contract=off", "-fno-fast-math"] + ([] if a.no_debug else ["-g"])
    # The profiler build (--tracy): tools/build_zig.py's TRACY_DEFINES on EVERY file (C and C++, Lua's VM and the
    # shared src/ files included: the settings change Tracy's types' layout), Tracy's headers, its client once below.
    if a.tracy:
        common += ["-DTRACY_ENABLE", "-DTRACY_ON_DEMAND", "-DTRACY_ONLY_LOCALHOST", "-DTRACY_NO_CRASH_HANDLER",
                   "-I", os.path.join(ROOT, "third_party", "tracy")]
    lua_inc = ["-I", os.path.join(ROOT, "third_party", "lua")]
    zlib_inc = ["-I", os.path.join(ROOT, "third_party", "zlib")]
    mi_inc = ["-I", os.path.join(ROOT, "third_party", "mimalloc", "include")]
    jobs = []  # (source, object, command)

    # --lto: bitcode objects, which lld links with link-time optimisation, made as tools/build_zig.py makes them: -flto
    # on the link line makes zig 0.16 build its own libc with LTO, which fails (lld-link: undefined symbol __SNANL), so
    # the link line gets none (lld optimises the bitcode objects all the same); and mimalloc's static.c as bitcode
    # defines std::get_new_handler a second time beside libc++abi's, so mimalloc stays a plain object.
    # --pgo-generate / --pgo-use: the options of tools/build_zig.py, and for its reasons: the counts added atomically (the
    # worker pool), the names not compressed (the released llvm-profdata cannot read them), and the sources named from ROOT,
    # as the profile names a file-local function by the path its source was given with, so it serves any checkout. Only
    # inlining, the order of blocks and cold code follow the profile; no floating-point option changes.
    pgo = []
    if a.pgo_generate:
        pgo = ["-fprofile-generate=" + os.path.abspath(a.pgo_generate), "-fprofile-update=atomic", "-mllvm", "-enable-name-compression=false"]
    elif a.pgo_use:
        # (the profile's own hash as a define that nothing reads: it stands in each object's flags line, so another profile
        # at the same path, even one with an older file time, compiles every file again; and in the build stamp, so that
        # package.py can tell which profile a program was built with; the independent reads, 2026-12-17)
        with open(a.pgo_use, "rb") as f:
            key = hashlib.sha1(f.read()).hexdigest()[:16]
        pgo = ["-fprofile-use=" + os.path.abspath(a.pgo_use), "-Wno-profile-instr-unprofiled", "-Wno-profile-instr-out-of-date",
               "-Wno-profile-instr-missing", "-DMOHO64_PGO_PROFILE=" + key]

    def add(src, flags, cxx):
        obj = os.path.join(objdir, os.path.relpath(src, ROOT).replace(os.sep, "_").replace("/", "_") + ".o")
        lto = ["-flto"] if a.lto and os.path.join("third_party", "mimalloc") not in src else []
        cmd = zig("c++" if cxx else "cc", *tflag, *common, *lto, *pgo, *flags, "-MMD", "-MF", obj + ".d", "-c", os.path.relpath(src, ROOT) if pgo else src, "-o", obj)
        jobs.append((src, obj, cmd))

    std_c = ["-std=c99", "-w"]
    add(os.path.join(ROOT, "third_party", "mimalloc", "src", "static.c"),
        std_c + mi_inc + (["-DMI_SECURE=4", "-DMI_STAT=0", "-DMI_DEBUG=3"] if a.mi_debug else ["-DMI_SECURE=0", "-DMI_STAT=0", "-DMI_DEBUG=0", "-DNDEBUG"]), False)
    for f in sorted(glob.glob(os.path.join(ROOT, "third_party", "lua", "*.c"))):
        add(f, std_c + lua_inc + mi_inc + ["-DMOHO64_MIMALLOC=1"] + (["-Dapi_check(L,o)=do{if(!(o))__builtin_trap();}while(0)"] if a.lua_api_check else []), False)
    # zlib's deflate half (engine request 50, 2026-10-29) once it is in the tree: the UDP connector then deflates
    # its sends as the original does (ui/net/connector_udp.cpp, MOHO64_NET_DEFLATE).
    deflate = os.path.exists(os.path.join(ROOT, "third_party", "zlib", "deflate.c"))
    for n in ("adler32", "crc32", "inffast", "inflate", "inftrees", "zutil") + (("deflate", "trees") if deflate else ()):
        add(os.path.join(ROOT, "third_party", "zlib", n + ".c"), std_c + zlib_inc, False)
    # The movies' MPEG-1 pictures (ui/draw/movie.cpp): pl_mpeg, MIT, unchanged (ui/third_party/pl_mpeg).
    add(os.path.join(UI, "third_party", "pl_mpeg", "pl_mpeg.c"), std_c, False)
    cxxflags = ["-std=c++20", "-I", os.path.join(ROOT, "src"), "-I", UI, "-I", ROOT] + lua_inc + zlib_inc + (["-DMOHO64_NET_DEFLATE=1"] if deflate else [])
    cxxflags += ["-D" + d for d in a.define]
    if sdl:
        cxxflags += ["-DMOHO64UI_SDL=1", "-I", os.path.join(UI, "third_party", "SDL3", "include")]
    # The world's picture comes from the renderer track's code (render/world_picture.h): Direct3D 12
    # on Windows, Vulkan elsewhere (into the SDL window's surface; written, untried there). Without
    # SDL elsewhere (--headless) it is left out and the world view is empty. The renderer's own
    # viewer program and its Win32 window are not part of this one.
    if windows or sdl:
        cxxflags.append("-DMOHO64UI_WORLD_PICTURE=1")
        for f in sorted(glob.glob(os.path.join(ROOT, "render", "*.cpp"))):
            if os.path.basename(f) != "main.cpp" and (windows or os.path.basename(f) != "window_win32.cpp"):
                add(f, ["-std=c++20", "-w", "-I", os.path.join(ROOT, "src")] + lua_inc + zlib_inc, True)
    else:  # (its small JSON reader, for the book of sounds)
        add(os.path.join(ROOT, "render", "json.cpp"), ["-std=c++20", "-w"], True)
    # (src/ai: our own AI's native core, the engine's, from its batch 25; none of it before that, so nothing to compile)
    for d in ("core", "script", "sim", "ai"):
        for f in sorted(glob.glob(os.path.join(ROOT, "src", d, "*.cpp"))):
            if os.path.basename(f) != "build_stamp.cpp":  # (added below, with the commit as its stamp)
                add(f, cxxflags, True)
    # The engine's operator new and delete (mimalloc, and the game's own block of memory: a saved game needs every object
    # of the simulation in it, docs/save-load.md)
    add(os.path.join(ROOT, "src", "app", "new_delete.cpp"), cxxflags + mi_inc + ["-DMOHO64_MIMALLOC=1"], True)
    if sys.platform == "darwin":  # (on macOS: the operators are new_delete_macos.cpp's, with the C runtime's heap, and a program starts once more with its code at its linked addresses, as a saved game needs)
        for name in ("new_delete_macos", "start_macos"):
            add(os.path.join(ROOT, "src", "app", name + ".cpp"), cxxflags, True)
    if a.tracy:  # Tracy's client, unchanged (third_party/tracy), once
        add(os.path.join(ROOT, "third_party", "tracy", "TracyClient.cpp"), ["-std=c++20", "-w"], True)
    for f in sorted(glob.glob(os.path.join(UI, "**", "*.cpp"), recursive=True)):
        if os.sep + "tests" + os.sep in f:  # (test programs of their own: ui/net/tests/udp_test.cpp)
            continue
        if os.sep + "installer" + os.sep in f:  # (the setup program: its own build, ui/installer/build_setup.py)
            continue
        if f.startswith((os.path.join(UI, "takumi") + os.sep, os.path.join(UI, "third_party", "imgui") + os.sep)):  # (the map tool's panels: render/build.py --map-tool)
            continue
        add(f, cxxflags, True)
    # The build's commit (written into each game's .seed file, so that a game's record says which build played it:
    # the engine's playback of a game needs the same build): one small file in the output folder, written only
    # when the commit changes, so it alone compiles again. "-dirty" when tracked files differ from it; "unknown"
    # without git.
    try:
        rev = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short=12", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", ROOT, "status", "--porcelain", "--untracked-files=no"], capture_output=True, text=True, check=True).stdout.strip()
        commit = rev + ("-dirty" if dirty else "")
    except (OSError, subprocess.CalledProcessError):
        commit = "unknown"
    stamp = os.path.join(a.out, "build_commit.cpp")
    # (and that commit's date, for the main menu's line "build of ...": the commit's, not the clock's, so that the
    # stamp changes only when the commit does)
    try:
        date = subprocess.check_output(["git", "-C", ROOT, "log", "-1", "--format=%cs"], text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        date = ""
    text = ('namespace moho::ui {\nextern const char kBuildCommit[] = "' + commit + '";\nextern const char kBuildDate[] = "' + date + '";\n}\n')
    stamp_changes = not os.path.exists(stamp) or open(stamp, encoding="utf-8").read() != text
    if stamp_changes and not a.dry_run:
        with open(stamp, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    add(stamp, ["-std=c++20"], True)
    if sdl:  # (the window's icon as SDL takes it: window_sdl.cpp, Window::SetOwnIcon)
        icon = os.path.join(a.out, "game_icon.cpp")
        text = ("namespace moho::ui {\nextern const unsigned char kGameIcon[128 * 128 * 4] = {" +
                ",".join(map(str, icon_pixels(os.path.join(UI, "installer", "game.ico")))) + "};\n}\n")
        if not a.dry_run and (not os.path.exists(icon) or open(icon, encoding="utf-8").read() != text):
            with open(icon, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
        add(icon, ["-std=c++20"], True)
    # The engine's build stamp (src/core/build_stamp.h: the first line of a default log, core/log.h LogOpenDefault, and
    # a crash's "crash: build" line): this build's commit, "-dirty" with uncommitted changes. Without the build's
    # time, unlike tools/build_zig.py's: the option would then differ at every build and the object be compiled each
    # time (Flags); the exe's own time says when it was built.
    add(os.path.join(ROOT, "src", "core", "build_stamp.cpp"), cxxflags + ['-DMOHO64_BUILD_STAMP="' + commit + (', moho64ui, x86-64-v2' if x86 else ', moho64ui') + (", LTO" if a.lto else "") +
        (", PGO training" if a.pgo_generate else "") + ((", PGO " + os.path.basename(a.pgo_use) + " " + key) if a.pgo_use else "") + '"'], True)

    # What to compile: an object that is not there or older than its source or a file it includes (the commit's stamp: when
    # its text changes; with a new profile every file), and one compiled with other options than these (Flags).
    profile = os.path.getmtime(a.pgo_use) if a.pgo_use else 0
    flags = Flags(objdir)
    headers = headers_by_name(ROOT)
    by_time = [j for j in jobs if (j[0] == stamp and stamp_changes) or reached_newer(j[0], j[1], headers) or os.path.getmtime(j[1]) < profile]
    late = set(j[1] for j in by_time)
    by_flags = [j for j in jobs if j[1] not in late and flags.differs(j)]
    todo = by_time + by_flags
    if by_flags and not flags.known:
        print(f"build_ui: no record of the options the objects in {a.out} were compiled with (obj/flags.json): "
              f"{len(by_flags)} compiled again, once")
    elif by_flags:
        print(f"build_ui: {len(by_flags)} object(s) compiled with other options than these (obj/flags.json): compiled again")
    print(f"build_ui: {len(todo)} of {len(jobs)} objects to compile, {a.jobs} jobs, target {target or 'native'}")
    if a.dry_run:
        print("build_ui: --dry-run: nothing compiled, linked or written")
        return
    failed = []
    flags.forget(todo)
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        futs = {ex.submit(compile_one, j, ROOT if pgo else None): j for j in todo}
        for fu in cf.as_completed(futs):
            r, j = fu.result(), futs[fu]
            if r.returncode != 0:
                failed.append(j[0])
                sys.stderr.write(f"--- {os.path.relpath(j[0], ROOT)}\n{r.stderr}\n")
            else:
                flags.keep(j)
    flags.write()  # (also when a file failed: the ones that compiled are known)
    if AGAIN:
        print(f"build_ui: zig could not open one of its own files (file_open Unexpected), compiled again: {', '.join(AGAIN)}")
    if failed:
        sys.exit(f"build_ui: {len(failed)} file(s) failed")
    exe = os.path.join(a.out, "moho64ui.exe" if windows else "moho64ui")
    if sdl and not windows and os.name == "nt" and not a.sdl_lib:
        print("build_ui: compiled for " + str(target) + "; not linked (SDL3 is linked on that system itself)")
        return
    # The objects' names in a file (@): some 330 full paths together come near Windows's longest command line (32,767
    # characters) in a deep folder. Forward slashes, as such a file reads a backslash as an escape.
    names = os.path.join(a.out, "link_objects.txt")
    with open(names, "w", encoding="utf-8", newline="\n") as f:
        f.write("".join('"' + j[1].replace("\\", "/") + '"\n' for j in jobs))
    link = zig("c++", *tflag, *common, "-o", exe, "@" + names)
    if a.tracy:
        link += ["-ldbghelp", "-ladvapi32", "-lsecur32", "-lws2_32"] if windows else ["-ldl", "-lpthread"]
    link += (["-lshell32", "-lgdi32", "-luser32", "-lwinmm", "-lole32", "-ld3d12", "-ldxgi", "-ld3dcompiler_47", "-lws2_32"]
             if windows else ["-lm", "-lpthread", "-ldl"])
    if a.pgo_generate:
        link.append(os.path.abspath(a.pgo_runtime))
    if sdl:
        if a.sdl_lib and windows:  # (mingw's import library, by name: zig does not look for .dll.a)
            link.append(os.path.join(a.sdl_lib, "libSDL3.dll.a"))
        elif a.sdl_lib:
            link += ["-L", a.sdl_lib, "-lSDL3"]
        else:
            try:
                link += subprocess.run(["pkg-config", "--libs", "sdl3"], capture_output=True, text=True, check=True).stdout.split()
            except (OSError, subprocess.CalledProcessError):
                link += ["-lSDL3"]
        if not windows and "macos" not in str(target) and sys.platform != "darwin":
            # (Linux: libSDL3.so.0 and, by dlopen, libdxcompiler.so are found beside the program, without LD_LIBRARY_PATH)
            link.append("-Wl,-rpath,$ORIGIN")
            if a.no_debug:  # (the compiler's own libraries bring some all the same, with the folders they were built in)
                link.append("-Wl,--strip-debug")
    if windows and not sdl:
        link.append("-static")
    if windows:  # (the UTF-8 code page for the program: file names in any language; engine answer to request 57)
        link.append(os.path.join(ROOT, "src", "app", "utf8.rc"))
        link.append(os.path.join(UI, "app", "icon.rc"))  # (the program's icon)
    # --gui: the GUI subsystem (the PE header's Subsystem field 2 instead of 3), so Windows opens no console for the
    # program. The entry stays mingw's, which calls our main all the same; only the console is not made.
    if a.gui and windows:
        link.append("-Wl,--subsystem,windows")
    elif a.gui:
        print("build_ui: --gui is for Windows only: ignored for target " + str(target))
    r, _ = run_zig(link, "the link")
    if "the link" in AGAIN:
        print("build_ui: zig could not open one of its own files (file_open Unexpected): linked again")
    if r.returncode != 0:
        sys.exit("build_ui: link failed\n" + r.stderr)
    if windows:  # (a saved game loads after the PC was started again: tools/fixed_base.py)
        sys.path.insert(0, ROOT_TOOLS)
        from fixed_base import fix_base
        fix_base(exe)
    if windows and sdl and a.sdl_lib:  # (the test build's SDL3.dll beside it)
        dll = os.path.join(a.sdl_lib, "..", "bin", "SDL3.dll")
        if os.path.exists(dll):
            import shutil
            shutil.copy(dll, a.out)
    # Microsoft's shader compiler beside the program (it is not in the repository). Without it Direct3D 12 falls back
    # to the old compiler, which did not finish the horizon's pixel shader in ten minutes (2026-11-09: a side build's
    # first world frame hung there), and Vulkan does not start. A side build takes the default build's copy.
    if windows and not a.headless:
        import shutil
        dxc = os.path.join(a.out, "dxcompiler.dll")
        have = os.path.join(ROOT, "build-ui", "dxcompiler.dll")
        if not os.path.exists(dxc) and os.path.exists(have):
            shutil.copy(have, dxc)
        if not os.path.exists(dxc):
            print("build_ui: WARNING: no dxcompiler.dll beside " + exe + ": put one there before a map is opened")
    # M28's variant as the game runs it: a copy with its named constants written as their values (tools/lean_mod.py, the
    # same game, its scripts faster), in <out>/mods, where the program looks before the source tree (ui/app/main.cpp).
    if ROOT_TOOLS not in sys.path:
        sys.path.insert(0, ROOT_TOOLS)
    from lean_mod import LeanError, NOTE, refresh
    looked = time.time()  # (before the copy is made: a source file saved meanwhile is newer than it)
    try:
        if refresh(os.path.join(ROOT, "mods", "m28-variant"), os.path.join(a.out, "mods", "m28-variant")):
            print("build_ui: wrote the lean copy of mods/m28-variant")
        os.utime(os.path.join(a.out, "mods", "m28-variant", NOTE), (looked, looked))  # (main.cpp OlderThanItsSource goes by it)
    except LeanError as e:  # (an old copy would play the old AI without a word)
        sys.exit(f"build_ui: {exe} is built, but {e}")
    print("build_ui: built " + exe)


if __name__ == "__main__":
    main()
