"""build_flags.py <worktree> <a built output folder>

The build script's rule "an object compiled with other options is compiled again" (ui/build_ui.py, class Flags;
the review of 2026-11-09, row F). Nothing is compiled and the output folder is not changed:
  1. the record itself, on made-up jobs in a temporary folder: what is kept is found again; a line taken out
     before a compile is not known after; a cut file and another compiler's file count as nothing known;
  2. the real script with --dry-run on the built folder: 0 objects with the options it was built with (the default
     ones), exactly 1 with --mi-debug (mimalloc's one file), all with --no-debug, some but not all with --define.
The folder must be up to date with the worktree (build first): a source changed since counts as one more object.
Exit code: 0 all green, 1 otherwise. About 5 s.
"""
import json, os, re, subprocess, sys, tempfile

wt, out = sys.argv[1], sys.argv[2]
sys.path.insert(0, os.path.join(wt, "ui"))
import build_ui

bad = 0


def check(what, got, want):
    global bad
    if got == want:
        print("TEST ok   " + what)
    else:
        bad += 1
        print(f"TEST FAIL {what}: got {got!r}, want {want!r}")


# 1. the record
with tempfile.TemporaryDirectory() as d:
    os.makedirs(os.path.join(d, "obj"))
    job = lambda name, *flags: (name + ".cpp", os.path.join(d, "obj", name + ".o"), ["python", "-m", "ziglang", "c++", *flags, "-c", name + ".cpp"])
    a, b = job("a", "-O2"), job("b", "-O2")
    f = build_ui.Flags(d)
    check("a folder without the file: nothing known", (f.known, f.differs(a)), (False, True))
    f.keep(a), f.keep(b), f.write()
    f = build_ui.Flags(d)
    check("what was kept is found again", (f.known, f.differs(a), f.differs(b)), (True, False, False))
    check("another option: differs", f.differs(job("a", "-O2", "-DX")), True)
    check("another Python running zig: the same", f.differs((a[0], a[1], ["py3", "-m", "ziglang"] + a[2][3:])), False)
    check("the same folder spelled another way: the same", f.differs((a[0], a[1].replace(os.sep, "/"), a[2] + ["-o", a[1].replace(os.sep, "/")])), False)
    f.forget([a])
    f = build_ui.Flags(d)
    check("a line taken out before its compile is not known after (a build stopped half-way)", (f.differs(a), f.differs(b)), (True, False))
    data = json.load(open(f.path, encoding="utf-8"))
    data["compiler"] = "another compiler"
    json.dump(data, open(f.path, "w", encoding="utf-8"))
    check("another compiler's record: nothing known of any object", build_ui.Flags(d).differs(b), True)
    open(f.path, "w").write('{"compiler": "zig')
    f = build_ui.Flags(d)
    check("a cut file: nothing known, and no error", f.differs(b), True)


# a file saved while its object is being compiled: the object keeps the time of the compile's start, so it is old after
with tempfile.TemporaryDirectory() as d:
    s, o = os.path.join(d, "s.cpp"), os.path.join(d, "s.o")
    open(s, "w").close()
    work = "import time; time.sleep(1); open(r'%s', 'w').write(' '); time.sleep(1); open(r'%s', 'w').close(); open(r'%s.d', 'w').write('s.o: ' + r'%s')" % (s, o, o, s)
    check("compiled", build_ui.compile_one((s, o, [sys.executable, "-c", work]), None).returncode, 0)
    check("a source saved during its compile: old", build_ui.reached_newer(s, o), True)
    os.utime(s, (1000, 1000))
    check("(saved before it: not old)", build_ui.reached_newer(s, o), False)


# zig's own "file_open Unexpected": the same command again, three times at most; any other failure once
with tempfile.TemporaryDirectory() as d:
    n = os.path.join(d, "n")
    work = "import sys; open(r'%s', 'a').write('x'); k = len(open(r'%s').read()); sys.exit(0 if k > %d else 'error: %s')"
    for text, good_after, code, runs in (("file_open Unexpected", 2, 0, 3), ("file_open Unexpected", 9, 1, 3), ("no such type", 9, 1, 1)):
        open(n, "w").close()
        r, _ = build_ui.run_zig([sys.executable, "-c", work % (n, n, good_after, text)], "x.cpp")
        check(f"{text}, good after {good_after}: ends with", r.returncode, code)
        check("   runs", len(open(n).read()), runs)


# 2. the real script, dry
# the files an object included when it was compiled (its .d file): only those make it old
with tempfile.TemporaryDirectory() as d:
    f = lambda n: os.path.join(d, n)
    for i, n in enumerate(("s.cpp", "a.h", "b c.hpp", "other.h", "s.o")):
        open(f(n), "w").close(); os.utime(f(n), (1000 + i, 1000 + i))
    old = lambda: build_ui.reached_newer(f("s.cpp"), f("s.o"))
    check("an object without its list: old", old(), True)
    with open(f("s.o.d"), "w", encoding="utf-8", newline="\n") as g:
        g.write(f("s.o") + ": " + f("s.cpp") + " \\\n  " + f("a.h") + " \\\n  " + f("b c.hpp").replace(" ", "\\ ") + "\n")
    check("nothing newer: not old", old(), False)
    for n, want in (("other.h", False), ("a.h", True), ("b c.hpp", True), ("s.cpp", True)):
        was = os.path.getmtime(f(n)); os.utime(f(n), (2000, 2000))
        check(n + " newer: " + ("old" if want else "not old, it is not included"), old(), want)
        os.utime(f(n), (was, was))
    os.makedirs(f("first")); open(f("first/a.h"), "w").close()  # (a header added with an included one's name)
    byname = {"a.h": [(os.path.normcase(f("a.h")), 1001), (os.path.normcase(os.path.abspath(f("first/a.h"))), 2000)]}
    check("a header added that has an included one's name: old", build_ui.reached_newer(f("s.cpp"), f("s.o"), byname), True)
    byname["a.h"][1] = (byname["a.h"][1][0], 500)
    check("one of that name that was there before: not old", build_ui.reached_newer(f("s.cpp"), f("s.o"), byname), False)
    os.replace(f("a.h"), f("gone.h"))
    check("an included file that is gone: old", old(), True)


def dry(*options):
    r = subprocess.run([sys.executable, os.path.join(wt, "ui", "build_ui.py"), "--out", out, "--dry-run", *options], capture_output=True, text=True)
    m = re.search(r"build_ui: (\d+) of (\d+) objects to compile", r.stdout)
    if not m or "nothing compiled" not in r.stdout:
        print("TEST note: the script said: " + r.stdout[-400:] + r.stderr[-400:])
        return (-1, -1)
    return (int(m.group(1)), int(m.group(2)))


before = sorted((n, os.path.getmtime(os.path.join(out, "obj", n))) for n in os.listdir(os.path.join(out, "obj")))
todo, total = dry()
check("the options the folder was built with: no object to compile (it must be built from this worktree as it is: build first)", todo, 0)
check("--mi-debug: one object (mimalloc's)", dry("--mi-debug")[0], 1)
check("--no-debug: every object", dry("--no-debug")[0], total)
n = dry("--define", "MOHO64UI_FLAGS_TEST")[0]
check("--define: the files it reaches, not all and not none (%d of %d)" % (n, total), 0 < n < total, True)
# a header of the real tree made newer (its time put back after): the objects that include it and no others
for h in ("src/script/lua.hpp", "src/sim/combat.h", "render/world_picture.h"):
    p = os.path.join(wt, *h.split("/")); name = os.path.basename(h)
    lists = [os.path.join(out, "obj", n) for n in os.listdir(os.path.join(out, "obj")) if n.endswith(".d")]
    reach = sum(any(w.replace("\\", "/").endswith("/" + name) for w in open(n, encoding="utf-8", errors="replace").read().split()) for n in lists)
    st = os.stat(p)
    try:
        os.utime(p)
        n = dry()[0]
    finally:
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
    check("%s newer: the %d objects that include it, not all %d" % (h, reach, total), (n, 0 < n < total), (reach, True))
check("the dry runs changed nothing in the folder", sorted((n, os.path.getmtime(os.path.join(out, "obj", n))) for n in os.listdir(os.path.join(out, "obj"))), before)
print(f"TEST done: {bad} failed")
sys.exit(1 if bad else 0)
