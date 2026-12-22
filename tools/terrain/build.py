#!/usr/bin/env python3
"""py build.py: builds terrain.exe with zig's clang into build/ (only what changed). --jobs n (6). --tests: builds build/test_steps.exe too and runs it."""
import argparse, concurrent.futures as cf, glob, os, re, shutil, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = next(r for r in (os.path.join(HERE, "..", ".."), os.path.join(HERE, "..", "fa-remaster")) if os.path.isfile(os.path.join(r, "tools", "build_zig.py")))    # the repository: two folders up, or beside us
REPO = os.path.abspath(REPO)
ZLIB = os.path.join(REPO, "third_party", "zlib")
p = argparse.ArgumentParser(); p.add_argument("--jobs", type=int, default=6); p.add_argument("--tests", action="store_true"); A = p.parse_args()
DXC = os.path.join(REPO, "render", "third_party", "dxc")    # Microsoft's dxcapi.h
OBJ = os.path.join(HERE, "build", "obj"); os.makedirs(OBJ, exist_ok=True)
LOW = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)

# Every word the source asks the settings for, so that a mistyped one is refused at the start and not found at the end (main.cpp).
names = sorted({w for f in glob.glob(os.path.join(HERE, "src", "*.*")) for w in re.findall(r'"([a-z][a-z0-9_]*)"', open(f, encoding="utf-8").read())})
text = "static const char* const kWords[] = {" + ", ".join('"%s"' % w for w in names) + "};\n"; KNOWN = os.path.join(HERE, "build", "known_words.h")
if not os.path.exists(KNOWN) or open(KNOWN, encoding="utf-8").read() != text: open(KNOWN, "w", encoding="utf-8", newline="\n").write(text)

def zig(args):
    for n in range(3):    # zig 0.16 on Windows cannot open one of its own files now and then: the same again, three tries at most
        r = subprocess.run([sys.executable, "-m", "ziglang", *args], capture_output=True, text=True, creationflags=LOW)
        if r.returncode == 0 or not ("file_open Unexpected" in r.stderr or "CacheCheckFailed" in r.stderr): break
    return r

def one(src):
    o = os.path.join(OBJ, os.path.basename(src) + ".o"); c = src.endswith(".c")
    deps = [src] + ([] if c else glob.glob(os.path.join(HERE, "src", "*.h")) + glob.glob(os.path.join(HERE, "mapio", "*.h")) + ([KNOWN] if src.endswith("main.cpp") else []))
    if os.path.exists(o) and all(os.path.getmtime(d) <= os.path.getmtime(o) for d in deps): return o, None
    flags = ["cc", "-w"] if c else ["c++", "-std=c++20", "-Wall", "-Wextra"]
    r = zig([*flags, "-target", "x86_64-windows-gnu", "-O3", "-mcpu=x86_64_v3", "-ffp-contract=off", "-fno-fast-math", "-I", ZLIB, "-I", DXC, "-I", os.path.join(HERE, "build"), "-c", src, "-o", o])
    return o, (r.stderr if r.returncode else None) or (print(r.stderr) if r.stderr.strip() else None)

r = subprocess.run([sys.executable, os.path.join(HERE, "mapio", "build_mapio.py"), "--jobs", str(A.jobs)], creationflags=LOW)    # the engine's map files
if r.returncode: sys.exit(1)
RC = [os.path.join(REPO, "src", "app", "utf8.rc")] if os.path.isfile(os.path.join(REPO, "src", "app", "utf8.rc")) else []    # file names in UTF-8 whatever the PC's code page, as in the engine's programs
ENGINE = [l for l in open(os.path.join(HERE, "build", "mapio", "objects.txt"), encoding="utf-8").read().split("\n") if l and not l.endswith("mapio_test.o")]
srcs = glob.glob(os.path.join(HERE, "src", "*.cpp")) + [os.path.join(ZLIB, n + ".c") for n in ("adler32", "crc32", "deflate", "trees", "zutil", "inflate", "inftrees", "inffast")]
with cf.ThreadPoolExecutor(A.jobs) as ex: res = list(ex.map(one, srcs))
bad = [e for _, e in res if e]
if bad: print("\n".join(bad)); sys.exit(1)
exe = os.path.join(HERE, "build", "terrain.exe")
r = zig(["c++", "-target", "x86_64-windows-gnu", "-O3", "-static", *[o for o, _ in res], *ENGINE, *RC, "-lshell32", "-lws2_32", "-ld3d12", "-ldxgi", "-o", exe])
DLL = os.path.join(REPO, "build-render", "dxcompiler.dll"); beside = os.path.join(HERE, "build", "dxcompiler.dll")
if os.path.exists(DLL) and not os.path.exists(beside): shutil.copyfile(DLL, beside)    # (the shader compiler, found beside the program)
print(r.stderr); sys.exit(r.returncode) if r.returncode else print("built", exe)
if A.tests:
    t, err = one(os.path.join(HERE, "tests", "test_steps.cpp"))
    if err: print(err); sys.exit(1)
    exe = os.path.join(HERE, "build", "test_steps.exe")
    r = zig(["c++", "-target", "x86_64-windows-gnu", "-O3", "-static", t, *[o for o, _ in res if not o.endswith("main.cpp.o")], *ENGINE, "-lshell32", "-lws2_32", "-ld3d12", "-ldxgi", "-o", exe])
    if r.returncode: print(r.stderr); sys.exit(1)
    bad = subprocess.run([exe], creationflags=LOW).returncode
    maps = os.path.join(HERE, "out", "test_maps"); os.makedirs(maps, exist_ok=True)
    bad |= subprocess.run([os.path.join(HERE, "build", "mapio", "mapio_test.exe"), maps], creationflags=LOW).returncode    # (the map files' own)
    sys.exit(bad != 0)
