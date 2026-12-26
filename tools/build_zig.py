#!/usr/bin/env python3
"""build_zig.py - build moho64 with zig's bundled clang, no CMake or Visual Studio needed.

    py -m pip install ziglang                 (once)
    py tools/build_zig.py                     -> build-zig/moho64.exe (Windows) or build-zig/moho64 (Linux)
    py tools/build_zig.py --jobs 32           (built with -g: tools/recdiff.py names our callers from it;
                                               --no-debug leaves it out; delete build-zig/obj when switching)
    py tools/build_zig.py --target x86_64-windows-gnu   (cross-build from Linux)
    py tools/build_zig.py --lua-api-check --out build-check   (test build: Lua's api_check as a trap, so the first
                                               C function pushing past its guaranteed stack (ci->top) stops there;
                                               --mi-debug: mimalloc's MI_DEBUG=3 / MI_SECURE=4. Use their own --out:
                                               the incremental check does not see changed flags)
    py tools/build_zig.py --tracy             the profiler build (docs/profiling.md): Tracy's client
                                               (third_party/tracy) and the marks of src/core/trace.h compiled in;
                                               out build-tracy/ unless --out. Without it no line of Tracy is built.
    py tools/build_zig.py --lto               link-time optimisation: every file but mimalloc compiled to bitcode
                                               (-flto), lld optimises across them at the link (Lua's table reads
                                               inlined into the VM and the bindings). Same results as the plain build
                                               (strict floating point holds at the link too: proof in the gate). Its
                                               objects go to <out>/obj-lto, so a plain and an LTO build into the same
                                               --out do not rebuild each other; every link optimises the whole program
                                               again (slow, see --help).
    py tools/build_zig.py --pgo-use moho64.profdata [--lto]   profile-guided optimisation from a merged profile:
                                               inlining, block layout and hot/cold splitting follow what real games ran.
                                               Same results as the plain build (proof as for --lto). The profile is made
                                               by a training build (--pgo-generate DIR --pgo-runtime LIB), its runs and
                                               llvm-profdata merge: docs/engine-pgo.md. Objects in <out>/obj-pgo or
                                               obj-lto-pgo (obj-pgogen for the training build).

Same sources and flags as CMakeLists.txt (C++20, -ffp-contract=off -fno-fast-math, mimalloc for the Lua heap,
static link on Windows). Incremental: an object is rebuilt when its source or a header it included last time is newer
(its .d file, as render/build.py), and when it was compiled with other options than these (its .cmd file).
"""
import argparse, concurrent.futures as cf, glob, hashlib, importlib.metadata, os, platform, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fixed_base import fix_base
from lean_mod import LeanError, refresh

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
# The profiler build's settings (--tracy; docs/profiling.md), the same for every file of the program: Tracy's client
# compiled in, collecting only while a viewer is connected, listening on this machine only (no firewall prompt, nothing
# on the network), and leaving crashes to the engine's own handler (core/crash.h). CMakeLists.txt MOHO64_TRACY and
# ui/build_ui.py use the same list.
TRACY_DEFINES = ["-DTRACY_ENABLE", "-DTRACY_ON_DEMAND", "-DTRACY_ONLY_LOCALHOST", "-DTRACY_NO_CRASH_HANDLER"]


def zig(*args):
    return [sys.executable, "-m", "ziglang", *args]


def build_stamp(x86):
    """The commit ("+changes" with uncommitted changes), the build's time and the processor level where there is one, for the exe."""
    def git(*args):
        try:
            r = subprocess.run(["git", "-C", ROOT, *args], capture_output=True, text=True, timeout=30)
            return r.stdout.strip() if r.returncode == 0 else ""
        except (OSError, subprocess.SubprocessError):
            return ""
    commit = git("rev-parse", "--short=8", "HEAD") or "no commit"
    if commit != "no commit" and git("status", "--porcelain", "--untracked-files=no"):
        commit += "+changes"
    return commit + ", built " + time.strftime("%Y-%m-%d %H:%M") + (", x86-64-v2" if x86 else "")


def headers():
    """Every header of the tree that a compile may find, relative to ROOT"""
    out = set()
    for top in ("src", "ui", os.path.join("third_party", "lua"), os.path.join("third_party", "zlib"),
                os.path.join("third_party", "mimalloc"), os.path.join("third_party", "tracy")):
        for d, _, files in os.walk(os.path.join(ROOT, top)):
            out.update(os.path.relpath(os.path.join(d, f), ROOT).replace(os.sep, "/") for f in files if f.endswith((".h", ".hpp", ".inc")))
    return out


AGAIN = []  # what zig was started again for (run_zig)


def run_zig(cmd, what, cwd=None):
    """zig 0.16 on Windows cannot open one of its own files now and then ("file_open Unexpected", another file each time; so
    far seen at the link, where it checks its own libraries) and gives up. Nothing is wrong with the source: the same command
    again, three tries at most, and named in the output. Returns the last try and the time it began."""
    for n in range(3):
        began = time.time()
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=cwd)
        if r.returncode == 0 or "file_open Unexpected" not in r.stderr or n == 2:
            return r, began
        AGAIN.append(what)


def made_of(src, obj):
    """The files obj was made of: src and the headers of its .d file ("object: header header ..."; a drive letter's colon,
    "C:\\...", is not the separator)"""
    with open(obj + ".d", encoding="utf-8", errors="replace") as f:
        text = f.read().replace("\\\n", " ")
    return [src] + [os.path.join(ROOT, n.replace("\0", " ")) for n in text.split(": ", 1)[1].replace("\\ ", "\0").split()]


def signature(files):
    """Their names, times and sizes in one word: another file put in a place shows, an older one too (cp -p, a backup)"""
    h = hashlib.sha256()
    for f in files:
        st = os.stat(f)
        h.update(f"{f}|{st.st_mtime_ns}|{st.st_size}\n".encode("utf-8"))
    return "files " + h.hexdigest()


def stale(src, obj, made, new_names=frozenset()):
    """True when obj must be compiled again: missing, made otherwise (`made`: its command, the compiler's version, the
    profile), older than src or than a header it was made of (its time is that of its compile's start), one of these files
    is another than then (signature), or one of its headers has a namesake that is new in the tree (`new_names`: a compile
    may now find that one first)"""
    if not os.path.exists(obj):
        return True
    try:
        t = os.path.getmtime(obj)
        with open(obj + ".cmd", encoding="utf-8") as f:
            kept = f.read()
        files = made_of(src, obj)
        if kept != made + "\n" + signature(files):
            return True
        if new_names and any(os.path.basename(n.replace("\\", "/")) in new_names for n in files[1:]):
            return True
        return any(os.path.getmtime(n) > t for n in files)
    except (OSError, IndexError):  # (no .d or .cmd, a header that is gone)
        return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--debug", action="store_true", help="add -g (the default; kept for old command lines)")
    ap.add_argument("--no-debug", action="store_true", help="leave out -g (recdiff/regress then cannot name our callers)")
    ap.add_argument("--target", help="zig target triple (default: this machine; Windows -> x86_64-windows-gnu)")
    ap.add_argument("--out", help="output folder (default build-zig; build-tracy with --tracy)")
    ap.add_argument("--lua-api-check", action="store_true", help="Lua's API checks on, a trap at the first (a C function pushing past its stack; a test build, as ui/build_ui.py)")
    ap.add_argument("--mi-debug", action="store_true", help="mimalloc's own checks on (MI_DEBUG=3, MI_SECURE=4: freed and overrun blocks caught; a test build)")
    ap.add_argument("--tracy", action="store_true", help="the profiler build: Tracy's client and the marks of src/core/trace.h (docs/profiling.md)")
    ap.add_argument("--lto", action="store_true", help="link-time optimisation (-flto on every compile but mimalloc; objects in <out>/obj-lto; "
                    "the link optimises the whole program each time, so a one-file change costs a full optimising link)")
    ap.add_argument("--pgo-generate", metavar="DIR", help="the TRAINING build of a profile-guided build: every file instrumented "
                    "(-fprofile-generate=DIR), each run writes DIR/default_<n>.profraw at its end (LLVM_PROFILE_FILE overrides); needs "
                    "--pgo-runtime; objects in <out>/obj-pgogen. Never a build to play or to time (several times slower)")
    ap.add_argument("--pgo-runtime", metavar="LIB", help="with --pgo-generate: LLVM's profile runtime for x86_64-windows-gnu (zig 0.16 ships "
                    "none): compiler-rt 21.1.0's lib/profile sources compiled by zig cc and archived by zig ar (docs/engine-pgo.md)")
    ap.add_argument("--pgo-use", metavar="PROFDATA", help="profile-guided optimisation from a merged profile (llvm-profdata merge of the "
                    "training runs' .profraw); with or without --lto; objects in <out>/obj-pgo or obj-lto-pgo, rebuilt when the profile is newer")
    a = ap.parse_args()
    if a.pgo_generate and (a.pgo_use or a.lto):
        sys.exit("build_zig: --pgo-generate is a training build of its own (no --lto, no --pgo-use)")
    if a.pgo_generate and not (a.pgo_runtime and os.path.isfile(a.pgo_runtime)):
        sys.exit("build_zig: --pgo-generate needs --pgo-runtime LIB (zig ships no profile runtime)")
    if a.pgo_use and not os.path.isfile(a.pgo_use):
        sys.exit("build_zig: no profile " + a.pgo_use)
    if not a.out:
        a.out = os.path.join(ROOT, "build-tracy" if a.tracy else "build-zig")
    tracy = TRACY_DEFINES if a.tracy else []
    target = a.target or ("x86_64-windows-gnu" if os.name == "nt" else None)
    windows = (target or "").find("windows") >= 0 or (target is None and os.name == "nt")
    tflag = ["-target", target] if target else []
    objdir = os.path.join(a.out, "obj" + ("-lto" if a.lto else "") + ("-pgogen" if a.pgo_generate else "") + ("-pgo" if a.pgo_use else ""))
    os.makedirs(objdir, exist_ok=True)
    # -mcpu=x86_64_v2: SSE4.2 and POPCNT, every processor since about 2009 (Chris, 2026-11-09; the README names it).
    # The results are the same as the plain x86-64 build's (the gate), the sim's beat about 2.7% shorter.
    # Only where the target is x86-64 (a Mac on Apple Silicon builds for its own processor): elsewhere the name is not
    # one the compiler knows (2026-12-11: every file failed with "unknown CPU: 'x86_64_v2'").
    x86 = target.startswith("x86_64") if target else platform.machine().lower() in ("x86_64", "amd64")
    common = ["-O2"] + (["-mcpu=x86_64_v2"] if x86 else []) + ["-ffp-contract=off", "-fno-fast-math"] + ([] if a.no_debug else ["-g"])
    lua_inc = ["-I", os.path.join(ROOT, "third_party", "lua")]
    zlib_inc = ["-I", os.path.join(ROOT, "third_party", "zlib")]
    mi_inc = ["-I", os.path.join(ROOT, "third_party", "mimalloc", "include")]
    jobs = []  # (source, object, command)

    # --lto: bitcode objects, which lld links with link-time optimisation. Two things of zig 0.16 shape it: -flto on
    # the LINK line makes zig build its own libc with LTO, which fails (lld-link: undefined symbol __SNANL), so the link
    # line gets none (lld optimises the bitcode objects all the same); and mimalloc's static.c as bitcode defines
    # std::get_new_handler a second time beside libc++abi's, so mimalloc stays a plain object.
    # --pgo-generate / --pgo-use: profile-guided optimisation (LLVM's IR instrumentation). The training build counts
    # every branch with atomic adds (the sim's thread pool runs the same code at once) and writes the counts at the
    # program's end (the runtime's atexit). -enable-name-compression=false: zig's clang compresses the profile's
    # function names with zlib, which the release's llvm-profdata (built without zlib on Windows) cannot read ("profile
    # uses zlib compression but the profile reader was built without zlib support"). The use build only steers
    # inlining, block layout and hot/cold splitting: no floating-point flag changes (strict FP holds; proof as for --lto).
    # -Wno-profile-instr-*: files changed since the profile was made, or never run in training, compile without it.
    pgo = []
    if a.pgo_generate:
        pgo = ["-fprofile-generate=" + os.path.abspath(a.pgo_generate), "-fprofile-update=atomic", "-mllvm", "-enable-name-compression=false"]
    elif a.pgo_use:
        pgo = ["-fprofile-use=" + os.path.abspath(a.pgo_use), "-Wno-profile-instr-unprofiled", "-Wno-profile-instr-out-of-date",
               "-Wno-profile-instr-missing"]

    def add(src, flags, cxx):
        obj = os.path.join(objdir, os.path.relpath(src, ROOT).replace(os.sep, "_").replace("/", "_") + ".o")
        lto = ["-flto"] if a.lto and os.path.join("third_party", "mimalloc") not in src else []
        # (PGO: the profile names a file-local function - static, anonymous namespace, lambda - by its source path as the
        # compiler was given it, "C:\...\src\sim\steering.cpp;Name": with absolute paths a profile made in one checkout
        # misses every such function in another (16.6 % of the counts). So the PGO builds compile from ROOT with paths
        # relative to it, and the profile serves any checkout.)
        arg = os.path.relpath(src, ROOT) if pgo else src
        cmd = zig("c++" if cxx else "cc", *tflag, *common, *lto, *pgo, *flags, "-MMD", "-MF", obj + ".d", "-c", arg, "-o", obj)
        jobs.append((src, obj, cmd))

    std_c = ["-std=c99", "-w"]
    add(os.path.join(ROOT, "third_party", "mimalloc", "src", "static.c"),
        std_c + mi_inc + (["-DMI_SECURE=4", "-DMI_STAT=0", "-DMI_DEBUG=3"] if a.mi_debug else ["-DMI_SECURE=0", "-DMI_STAT=0", "-DMI_DEBUG=0", "-DNDEBUG"]), False)
    for f in sorted(glob.glob(os.path.join(ROOT, "third_party", "lua", "*.c"))):
        add(f, std_c + lua_inc + mi_inc + tracy + ["-DMOHO64_MIMALLOC=1"] + (["-Dapi_check(L,o)=do{if(!(o))__builtin_trap();}while(0)"] if a.lua_api_check else []), False)
    for n in ("adler32", "crc32", "deflate", "inffast", "inflate", "inftrees", "trees", "zutil"):
        add(os.path.join(ROOT, "third_party", "zlib", n + ".c"), std_c + zlib_inc, False)
    cxxflags = ["-std=c++20", "-I", os.path.join(ROOT, "src")] + lua_inc + zlib_inc + tracy
    if a.tracy:  # Tracy's client, unchanged (third_party/tracy: the release's public/ folder)
        cxxflags += ["-I", os.path.join(ROOT, "third_party", "tracy")]
        add(os.path.join(ROOT, "third_party", "tracy", "TracyClient.cpp"),
            ["-std=c++20", "-w", "-I", os.path.join(ROOT, "third_party", "tracy")] + tracy, True)
    stamp_src = os.path.join(ROOT, "src", "core", "build_stamp.cpp")
    for d in ("core", "script", "sim", "ai"):
        for f in sorted(glob.glob(os.path.join(ROOT, "src", d, "*.cpp"))):
            # the build's identity (core/build_stamp.h): that one file is compiled on every build
            add(f, cxxflags + (['-DMOHO64_BUILD_STAMP="' + build_stamp(x86) + (", LTO" if a.lto else "") + (", PGO training" if a.pgo_generate else "")
                                + ((", PGO " + os.path.basename(a.pgo_use)) if a.pgo_use else "") + '"'] if f == stamp_src else []), True)
    # the interface's network transport (ui/net/: no interface dependencies), for --net's two-copy lockstep tests
    netflags = cxxflags + ["-I", os.path.join(ROOT, "ui")]
    for n in ("socket", "message", "connector_tcp", "connector_udp", "beat_exchange_net"):
        add(os.path.join(ROOT, "ui", "net", n + ".cpp"), netflags, True)
    add(os.path.join(ROOT, "src", "app", "main.cpp"), netflags, True)
    # the program's own new and delete on mimalloc (src/app/new_delete.cpp; this program only)
    add(os.path.join(ROOT, "src", "app", "new_delete.cpp"), cxxflags + mi_inc + ["-DMOHO64_MIMALLOC=1"], True)
    if sys.platform == "darwin":  # (on macOS: the operators are new_delete_macos.cpp's, with the C runtime's heap, and a program starts once more with its code at its linked addresses, as a saved game needs)
        for name in ("new_delete_macos", "start_macos"):
            add(os.path.join(ROOT, "src", "app", name + ".cpp"), cxxflags, True)

    # what an object was made of beside its files: the command, the compiler's version, the profile's content
    try:
        key = "ziglang " + importlib.metadata.version("ziglang")
    except importlib.metadata.PackageNotFoundError:
        key = "ziglang ?"
    if a.pgo_use:
        with open(a.pgo_use, "rb") as f:
            key += ", profile " + hashlib.sha256(f.read()).hexdigest()
    made = {j[1]: "\n".join(j[2]) + "\n" + key for j in jobs}
    seen_file, now = os.path.join(objdir, "headers.txt"), headers()
    try:
        with open(seen_file, encoding="utf-8") as f:
            before = set(f.read().splitlines())
    except OSError:
        before = set()
    new_names = frozenset(n.rsplit("/", 1)[-1] for n in now - before)
    todo = [j for j in jobs if j[0] == stamp_src or stale(j[0], j[1], made[j[1]], new_names)]  # (the build's identity: always)
    for j in todo:  # (until it has compiled, nothing says what an object there was made of)
        open(j[1] + ".cmd", "w").close()
    print(f"build_zig: {len(todo)} of {len(jobs)} objects to compile, {a.jobs} jobs, target {target or 'native'}")
    failed = []
    warned = []  # (file, the compiler's text) of the objects that compiled with something to say: <out>/warnings.txt
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        def compile_one(j):
            r, began = run_zig(j[2], os.path.relpath(j[0], ROOT), ROOT)
            if r.returncode == 0:  # (a file saved while it compiled is newer than its object then)
                os.utime(j[1], (began, began))
            return r
        futs = {ex.submit(compile_one, j): j for j in todo}
        for fu in cf.as_completed(futs):
            r, j = fu.result(), futs[fu]
            if r.returncode != 0:
                failed.append(j[0])
                sys.stderr.write(f"--- {os.path.relpath(j[0], ROOT)}\n{r.stderr}\n")
                continue
            with open(j[1] + ".cmd", "w", encoding="utf-8", newline="\n") as f:
                f.write(made[j[1]] + "\n" + signature(made_of(j[0], j[1])))
            if r.stderr.strip():
                warned.append((os.path.relpath(j[0], ROOT), r.stderr))
    with open(os.path.join(a.out, "warnings.txt"), "w", encoding="utf-8") as wf:
        for name, text in sorted(warned):
            wf.write(f"--- {name}\n{text}\n")
    if AGAIN:
        print(f"build_zig: zig could not open one of its own files (file_open Unexpected), started again: {', '.join(AGAIN)}")
    if warned:
        print(f"build_zig: {len(warned)} file(s) with warnings (this build's compiled files): {os.path.join(a.out, 'warnings.txt')}")
    if failed:
        sys.exit(f"build_zig: {len(failed)} file(s) failed")
    with open(seen_file, "w", encoding="utf-8", newline="\n") as f:  # (only now: a failed build asks again)
        f.write("\n".join(sorted(now)))
    exe = os.path.join(a.out, "moho64.exe" if windows else "moho64")
    link = zig("c++", *tflag, *common, "-o", exe, *[j[1] for j in jobs])
    link += ["-lshell32", "-lws2_32", "-static"] if windows else ["-lm", "-lpthread"]
    if windows:  # file names in UTF-8 whatever the PC's code page (src/app/utf8.manifest)
        link.append(os.path.join(ROOT, "src", "app", "utf8.rc"))
    if a.tracy:
        link += ["-ldbghelp", "-ladvapi32", "-luser32", "-lsecur32"] if windows else ["-ldl"]
    if a.pgo_generate:
        link.append(os.path.abspath(a.pgo_runtime))
    r, _ = run_zig(link, "the link")
    if "the link" in AGAIN:
        print("build_zig: zig could not open one of its own files (file_open Unexpected), linked again")
    if r.returncode != 0:
        sys.exit("build_zig: link failed\n" + r.stderr)
    if windows:
        fix_base(exe)  # (a saved game loads after the PC was started again: tools/fixed_base.py)
    # M28's variant as the game runs it: the same mod with its constants folded (tools/lean_mod.py); the program finds
    # <out>/mods before the source tree's mods folder
    try:
        if refresh(os.path.join(ROOT, "mods", "m28-variant"), os.path.join(a.out, "mods", "m28-variant")):
            print("build_zig: wrote the lean copy of mods/m28-variant")
    except LeanError as e:  # (an old copy would play the old AI without a word)
        sys.exit(f"build_zig: {exe} is built, but {e}")
    print("build_zig: built " + exe)


if __name__ == "__main__":
    main()
