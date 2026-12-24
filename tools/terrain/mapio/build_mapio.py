"""build_mapio.py [--jobs 6]: builds build/mapio/mapio_test.exe from mapio.cpp, mapio_test.cpp and the engine's own map files
(ENGINE below, compiled unchanged from the repository's src) with zig (pip install ziglang), the flags of tools/build_zig.py. An object is made
again when its source or a header it was made of is newer, or the command changed. Prints the engine files and the repository's commit.
A program of ours that writes maps: link its objects with those listed in build/mapio/objects.txt (all but mapio_test's)."""
import argparse, concurrent.futures as cf, glob, os, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
UP = os.path.join(HERE, "..", "..")
FA = next(os.path.abspath(r) for r in (os.path.join(UP, ".."), os.path.join(UP, "fa-remaster")) if os.path.isfile(os.path.join(r, "tools", "build_zig.py")))  # the repository: around us, or beside us
OUT = os.path.join(HERE, "..", "build", "mapio")
OUT = os.path.abspath(OUT)
ENGINE = ["sim/scmap_file", "sim/new_map", "sim/map_overlay", "sim/map_check", "sim/terrain", "sim/navigation",
          "core/hostfs", "core/pack",
          "core/log", "core/profile", "core/workers", "core/placement", "core/build_stamp", "core/crash"]  # (what the first eight name)
LUA = [f for f in sorted(glob.glob(os.path.join(FA, "third_party", "lua", "*.c"))) if not f.endswith("lib.c") or f.endswith(("lbaselib.c", "lauxlib.c", "liolib.c"))]  # (its core, which core/profile names, and what that names; nothing here runs Lua)
OURS = ["mapio", "mapio_test"]
COMMON = ["-target", "x86_64-windows-gnu", "-O2", "-mcpu=x86_64_v2", "-ffp-contract=off", "-fno-fast-math"]
FLAGS = ["-std=c++20", "-I", os.path.join(FA, "src"), "-I", os.path.join(FA, "third_party", "lua"), "-I", HERE]  # (Lua: its headers only)


def zig(args):  # zig 0.16 cannot open one of its own files now and then: the same command again, three tries at most
    for n in range(3):
        r = subprocess.run([sys.executable, "-m", "ziglang", *args], capture_output=True, text=True, encoding="utf-8", errors="replace", creationflags=0x4000)
        if r.returncode == 0 or "file_open Unexpected" not in r.stderr:
            break
        print("zig could not open one of its own files, again:", args[-1])
    return r


def stale(src, obj, cmd):
    try:
        t = os.path.getmtime(obj)
        if open(obj + ".cmd", encoding="utf-8").read() != cmd:
            return True
        names = open(obj + ".d", encoding="utf-8").read().replace("\\\n", " ").split(": ", 1)[1].replace("\\ ", "\0").split()
        return any(os.path.getmtime(n.replace("\0", " ")) > t for n in [src] + names)
    except (OSError, IndexError):
        return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=6)
    a = ap.parse_args()
    began = time.time()
    os.makedirs(OUT, exist_ok=True)
    def git(*g):    # (only to say which engine this is; a copy without git builds too)
        try: return subprocess.run(["git", "-C", FA, *g], capture_output=True, text=True).stdout.strip()
        except OSError: return ""
    changed = git("status", "--porcelain", "--untracked-files=no", "--", "src")
    print("engine: commit", git("rev-parse", "HEAD") or "unknown", "+changes in src" if changed else "(src as committed)")
    print("engine files, unchanged:", " ".join(f"src/{e}.cpp" for e in ENGINE), f"and third_party/lua ({len(LUA)} files)")
    jobs = []
    for s in LUA + [os.path.join(FA, "src", e + ".cpp") for e in ENGINE] + [os.path.join(HERE, o + ".cpp") for o in OURS]:
        c = s.endswith(".c")
        obj = os.path.join(OUT, ("lua_" if c else "") + os.path.splitext(os.path.basename(s))[0] + ".o")
        jobs.append((s, obj, ["cc" if c else "c++"] + COMMON + (["-std=c99", "-I", os.path.dirname(s)] if c else FLAGS) + (["-Wall", "-Wextra"] if s.startswith(HERE) else ["-w"]) + ["-MMD", "-MF", obj + ".d", "-c", s, "-o", obj]))
    todo = [j for j in jobs if stale(j[0], j[1], "\n".join(j[2]))]

    def one(j):
        start = time.time()
        r = zig(j[2])
        if r.returncode == 0:
            os.utime(j[1], (start, start))
            open(j[1] + ".cmd", "w", encoding="utf-8").write("\n".join(j[2]))
        return j, r
    failed = 0
    with cf.ThreadPoolExecutor(min(a.jobs, 6)) as ex:
        for j, r in ex.map(one, todo):
            if r.stderr.strip():
                print(f"--- {os.path.basename(j[0])}\n{r.stderr}")
            failed += r.returncode != 0
    if failed:
        sys.exit(f"build_mapio: {failed} file(s) failed")
    exe = os.path.join(OUT, "mapio_test.exe")
    r = zig(["c++", *COMMON, "-static", "-s", *[j[1] for j in jobs], "-lshell32", "-lws2_32", "-o", exe])
    if r.returncode:
        sys.exit("build_mapio: link failed\n" + "\n".join(l for l in r.stderr.splitlines() if "error" in l or l.startswith(">>>"))[:6000])
    open(os.path.join(OUT, "objects.txt"), "w", encoding="utf-8").write("\n".join(j[1] for j in jobs) + "\n")
    print(f"build_mapio: {len(todo)} of {len(jobs)} objects compiled, built {exe} in {time.time() - began:.1f} s")


main()
