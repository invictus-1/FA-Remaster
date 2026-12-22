#!/usr/bin/env python3
"""render/build.py - build the renderer's program with zig's bundled clang.

    py -m pip install ziglang          (once; the same compiler tools/build_zig.py uses)
    py render/build.py                 -> build-render/moho64view.exe
    py render/build.py --jobs 32
    py render/build.py --no-debug      (leave out -g)
    py render/build.py --map-tool      also build-render/moho64map.exe, the map tool (render/maptool)
    py render/build.py --tracy         the profiler build (docs/profiling.md): Tracy's client and the marks
                                       (src/core/trace.h, render/render_trace.h) in every file; out
                                       build-render-tracy/ unless --out. Without it no line of Tracy is built.
                                       (with --target the folder's name gets the target behind it)

Linux: the same command there builds build-render/moho64view, its window through SDL3 (render/window_sdl.cpp), linked to the
system's SDL3 (pkg-config sdl3, else -lSDL3) or to the libSDL3.so in --sdl-lib <folder>. From Windows:
    py render/build.py --target x86_64-linux-gnu.2.39 --sdl-lib <folder with a Linux libSDL3.so> --out <folder>
(without --sdl-lib only compiled). libSDL3.so.0 and libdxcompiler.so are found beside the program, or where the system looks.
No map tool there.

Compiles every .cpp in render/ and links it with the engine as a library: src/core, src/script and
src/sim with Lua, mimalloc and zlib, built here with the flags tools/build_zig.py uses (the viewer
runs the simulation itself; nothing in src/ is changed). Incremental: an object is rebuilt when its
source or a header it included last time is newer.
"""
import argparse, concurrent.futures as cf, glob, os, platform, subprocess, sys, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
ZLIB = ["adler32", "crc32", "inffast", "inflate", "inftrees", "zutil"]
LIBS = ["-ld3d12", "-ldxgi", "-ld3dcompiler_47", "-luser32", "-lgdi32", "-lshell32"]
# The profiler build's settings (--tracy): tools/build_zig.py's TRACY_DEFINES, for every file (docs/profiling.md 1)
TRACY_DEFINES = ["-DTRACY_ENABLE", "-DTRACY_ON_DEMAND", "-DTRACY_ONLY_LOCALHOST", "-DTRACY_NO_CRASH_HANDLER"]
# The map tool's own: its command channel (sockets) and its pictures (Windows' JPEG encoder), its panels (ImGui's Windows part)
MAP_TOOL_LIBS = ["-lws2_32", "-lole32", "-loleaut32", "-lwindowscodecs", "-ldwmapi", "-limm32", "-lwinmm", "-Wl,--subsystem,windows"]
TRACY_LIBS = ["-ldbghelp", "-ladvapi32", "-lsecur32", "-lws2_32"]
LINUX_LIBS = ["-lm", "-lpthread", "-ldl", "-Wl,-rpath,$ORIGIN"]  # ($ORIGIN: the program's own folder, for dlopen too)


def zig(*args):
    return [sys.executable, "-m", "ziglang", *args]


def build_stamp():
    """The commit ("+changes" with uncommitted changes), the build's time and the processor level, for the exe
    (src/core/build_stamp.h; as tools/build_zig.py's)."""
    def git(*args):
        try:
            r = subprocess.run(["git", "-C", ROOT, *args], capture_output=True, text=True, timeout=30)
            return r.stdout.strip() if r.returncode == 0 else ""
        except (OSError, subprocess.SubprocessError):
            return ""
    commit = git("rev-parse", "--short=8", "HEAD") or "no commit"
    if commit != "no commit" and git("status", "--porcelain", "--untracked-files=no"):
        commit += "+changes"
    return commit + ", built " + time.strftime("%Y-%m-%d %H:%M") + ", x86-64-v2"


def stale(src, obj):
    """True when obj must be rebuilt: missing, older than src, or older than a header in its .d file."""
    if not os.path.exists(obj):
        return True
    t = os.path.getmtime(obj)
    if os.path.getmtime(src) > t:
        return True
    dep = obj + ".d"
    if not os.path.exists(dep):
        return True
    text = open(dep, encoding="utf-8", errors="replace").read().replace("\\\n", " ")
    # "object: header header ..."; a drive letter's colon ("C:\...") is not the separator
    names = text.split(": ", 1)[1] if ": " in text else ""
    for name in names.replace("\\ ", "\0").split():
        name = name.replace("\0", " ")
        if not os.path.exists(name) or os.path.getmtime(name) > t:
            return True
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--no-debug", action="store_true")
    ap.add_argument("--out", help="output folder (default build-render; build-render-tracy with --tracy)")
    ap.add_argument("--tracy", action="store_true", help="the profiler build (docs/profiling.md)")
    ap.add_argument("--map-tool", action="store_true", help="also the map tool, moho64map.exe (render/maptool)")
    ap.add_argument("--target", help="zig target triple (default: this machine's; Windows: x86_64-windows-gnu)")
    ap.add_argument("--sdl-lib", help="elsewhere than Windows: the folder of the SDL3 library to link to")
    a = ap.parse_args()
    target_name = a.target or ("x86_64-windows-gnu" if os.name == "nt" else "")
    windows = "windows" in target_name
    if a.map_tool and not windows:
        sys.exit("render/build: the map tool is for Windows only")
    if not a.out:  # (its own folder, and one for each --target: the objects do not track the flags)
        a.out = os.path.join(ROOT, ("build-render-tracy" if a.tracy else "build-render") + ("-" + a.target if a.target else ""))
    tracy = TRACY_DEFINES + ["-I", os.path.join(ROOT, "third_party", "tracy")] if a.tracy else []
    target = ["-target", target_name] if target_name else []
    x86 = (target_name or platform.machine().lower()).startswith(("x86_64", "amd64"))
    objdir = os.path.join(a.out, "obj")
    os.makedirs(objdir, exist_ok=True)
    # -mcpu=x86_64_v2, as the engine's build (tools/build_zig.py): SSE4.2 and POPCNT, every processor since about 2009
    common = ["-O2"] + (["-mcpu=x86_64_v2"] if x86 else []) + ([] if a.no_debug else ["-g"])
    # render/ itself is not on the include path: its files include each other by plain name, and a
    # header there must never stand in for a system header of the same name
    includes = ["-I", os.path.join(ROOT, "src"), "-I", os.path.join(ROOT, "third_party", "lua"),
                "-I", os.path.join(ROOT, "third_party", "zlib")]
    jobs = []  # (source, object, command)

    def add(src, flags, cxx):
        obj = os.path.join(objdir, os.path.relpath(src, ROOT).replace(os.sep, "_").replace("/", "_") + ".o")
        cmd = zig("c++" if cxx else "cc", *target, *common, *flags, *tracy, "-MMD", "-MF", obj + ".d", "-c", src, "-o", obj)
        jobs.append((src, obj, cmd))

    mi_inc = ["-I", os.path.join(ROOT, "third_party", "mimalloc", "include")]
    std_c = ["-std=c99", "-w"]
    add(os.path.join(ROOT, "third_party", "mimalloc", "src", "static.c"),
        std_c + mi_inc + ["-DMI_SECURE=0", "-DMI_STAT=0", "-DMI_DEBUG=0", "-DNDEBUG"], False)
    for f in sorted(glob.glob(os.path.join(ROOT, "third_party", "lua", "*.c"))):
        add(f, std_c + includes + mi_inc + ["-DMOHO64_MIMALLOC=1"], False)
    for n in ZLIB:
        add(os.path.join(ROOT, "third_party", "zlib", n + ".c"), std_c + includes, False)
    # The engine's files keep the engine's floating-point flags: the simulation must compute the same
    # here as in the engine's own program. Their warnings belong to the engine's build, not this one. (src/ai: the engine's
    # own AI, from its batch 25 on; none there before, and glob finds nothing)
    # (the build's identity, src/core/build_stamp.h: that one file gets the stamp and is compiled on every build)
    stamp_src = os.path.join(ROOT, "src", "core", "build_stamp.cpp")
    for d in ("core", "script", "sim", "ai"):
        for f in sorted(glob.glob(os.path.join(ROOT, "src", d, "*.cpp"))):
            add(f, ["-std=c++20", "-w", "-ffp-contract=off", "-fno-fast-math", *includes] +
                (['-DMOHO64_BUILD_STAMP="' + build_stamp() + '"'] if f == stamp_src else []), True)
    sdl = [] if windows else ["-DMOHO64_VIEWER_SDL=1", "-I", os.path.join(ROOT, "ui", "third_party", "SDL3", "include")]
    for f in sorted(glob.glob(os.path.join(ROOT, "render", "*.cpp"))):
        if windows or os.path.basename(f) != "window_win32.cpp":
            add(f, ["-std=c++20", "-Wall", "-Wextra", *sdl, *includes], True)
    # The map tool, with its panels (ui/takumi, drawn with Dear ImGui) where they are there
    map_tool = []  # (its folders: none of them in the viewer)
    if a.map_tool:
        imgui = os.path.join(ROOT, "ui", "third_party", "imgui")
        map_tool = [os.path.join(ROOT, "render", "maptool"), os.path.join(ROOT, "ui", "takumi"), imgui]
        for d in map_tool:
            for f in sorted(glob.glob(os.path.join(d, "*.cpp"))):
                add(f, ["-std=c++20"] + (["-w"] if d == imgui else ["-Wall", "-Wextra"]) + ["-I", imgui, "-I", os.path.join(ROOT, "ui"), *includes], True)
        # (the colours of a BC7 texture for the tool, by the interface's decoder: that one file)
        map_tool.append(os.path.join(ROOT, "ui", "draw"))
        add(os.path.join(map_tool[-1], "bc7.cpp"), ["-std=c++20", "-Wall", "-Wextra", "-I", os.path.join(ROOT, "ui"), *includes], True)
        # (the Sound page's: the interface's reader of the game's sound files, its mixer and its sound device)
        takumi_sound = os.path.join(ROOT, "ui", "sound")
        map_tool.append(takumi_sound)
        for f in sorted(glob.glob(os.path.join(takumi_sound, "*.cpp"))):
            if os.path.basename(f) not in ("device_sdl.cpp", "sound_system.cpp"):  # (the game's)
                add(f, ["-std=c++20", "-Wall", "-Wextra", "-I", os.path.join(ROOT, "ui"), *includes], True)
    if a.tracy:  # Tracy's client, unchanged (third_party/tracy), once
        add(os.path.join(ROOT, "third_party", "tracy", "TracyClient.cpp"), ["-std=c++20", "-w"], True)

    # (the map tool's main asks whether the interface's parts are there: compiled again when one has come, which its .d cannot say)
    parts = [n for n in ("panels.h", "sound_commands.h") if os.path.exists(os.path.join(ROOT, "ui", "takumi", n))]
    tool_main = os.path.join(ROOT, "render", "maptool", "maptool_main.cpp")
    todo = [j for j in jobs if j[0] == stamp_src or stale(j[0], j[1]) or
            (j[0] == tool_main and any(n not in open(j[1] + ".d", encoding="utf-8", errors="replace").read() for n in parts))]
    print(f"render/build: {len(todo)} of {len(jobs)} objects to compile, {a.jobs} jobs")
    failed = []
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        futs = {ex.submit(subprocess.run, j[2], capture_output=True, text=True): j for j in todo}
        for fu in cf.as_completed(futs):
            r, j = fu.result(), futs[fu]
            if r.returncode != 0:
                failed.append(j[0])
                if os.path.exists(j[1]):
                    os.remove(j[1])
            if r.stderr.strip():
                sys.stderr.write(f"--- {os.path.relpath(j[0], ROOT)}\n{r.stderr}\n")
    if failed:
        sys.exit(f"render/build: {len(failed)} file(s) failed")
    if not windows:
        if os.name == "nt" and not a.sdl_lib:
            print("render/build: compiled for " + target_name + "; not linked (no --sdl-lib)")
            return
        sdl_libs = ["-L", a.sdl_lib, "-lSDL3"] if a.sdl_lib else ["-lSDL3"]
        if not a.sdl_lib:
            try:
                sdl_libs = subprocess.run(["pkg-config", "--libs", "sdl3"], capture_output=True, text=True, check=True).stdout.split()
            except (OSError, subprocess.CalledProcessError):
                pass
        link(a, "moho64view", [j[1] for j in jobs], target + common, LINUX_LIBS + sdl_libs, False)
        return
    viewer = os.path.join(ROOT, "render", "main.cpp")  # (the viewer's own main; the map tool has its own)
    link(a, "moho64view", [j[1] for j in jobs if os.path.dirname(j[0]) not in map_tool], target + common, LIBS + (TRACY_LIBS if a.tracy else []))
    if a.map_tool:
        link(a, "moho64map", [j[1] for j in jobs if j[0] != viewer], target + common, LIBS + MAP_TOOL_LIBS + (TRACY_LIBS if a.tracy else []))  # (no console: -Wl,--subsystem,windows is in them)


def link(a, name, objects, flags, libs, windows=True):
    """Links <out>/<name>.exe (elsewhere than for Windows: <out>/<name>)."""
    # (the objects by a file of their names: all their paths on one command line are more than Windows takes, 32767 letters,
    # where the repository lies in a deep folder)
    names = os.path.join(a.out, name + ".objects.txt")
    with open(names, "w", encoding="utf-8", newline="\n") as f:
        f.writelines('"%s"\n' % o.replace("\\", "/") for o in objects)
    objects = ["@" + names]
    if not windows:
        exe = os.path.join(a.out, name)
        r = subprocess.run(zig("c++", *flags, "-o", exe + ".new", *objects, *libs), capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("render/build: link failed\n" + r.stderr)
        os.replace(exe + ".new", exe)
        print("render/build: built " + exe)
        return
    exe = os.path.join(a.out, name + ".exe")
    fresh = os.path.join(a.out, name + ".new.exe")
    # (src/app/utf8.rc: the program's code page is UTF-8, so file names in any language are found whatever the PC's)
    r = subprocess.run(zig("c++", *flags, "-o", fresh, *objects, os.path.join(ROOT, "src", "app", "utf8.rc"), *libs, "-static"),
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("render/build: link failed\n" + r.stderr)
    # Put it in place. While a copy of the program is running, Windows refuses to overwrite its file
    # but allows renaming it: the running copy is moved aside and cleared away by a later build.
    for old in glob.glob(os.path.join(a.out, name + ".old-*.exe")):
        try:
            os.remove(old)
        except OSError:
            pass  # still running
    try:
        os.replace(fresh, exe)
    except PermissionError:
        aside = os.path.join(a.out, name + ".old-%d.exe" % os.getpid())
        os.rename(exe, aside)
        os.rename(fresh, exe)
        print("render/build: a copy was running; it keeps running from " + os.path.basename(aside))
    for ext in (".pdb",):  # the debug symbols follow the program's name
        if os.path.exists(fresh[:-4] + ext):
            try:
                os.replace(fresh[:-4] + ext, exe[:-4] + ext)
            except OSError:
                pass
    print("render/build: built " + exe)


if __name__ == "__main__":
    main()
