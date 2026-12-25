#!/usr/bin/env python3
"""check_anchors.py [<git ref> [<a second ref, in place of the files here>]]: the shader edits' anchors still find their place (default: against origin/main).

Some looks are put into a shader's source as text, before or in place of an anchor: a line of that source, often with a
comment's words (map_look.cpp, terrain.cpp, cinematic.cpp, setons_astra_*.cpp, clear_*.cpp). Whoever rewords such a line,
comment or code, throws the edit, and the program only says so in its log ("not as expected"): on 2026-12-24 a reworded
comment left three missions without their prop finishes. This finds it without starting anything: every text these files
have at <git ref> that is also found elsewhere in render/'s texts there must still be found, no more and no fewer times
than one is one. Exit code 1 and the lines where one is lost. (An anchor changed together with its line is fine. One
changed alone cannot be told from an edit taken out: where the old line still stands, it is said, with no exit code.)
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
EDITS = re.compile(r"^(map_look|terrain|cinematic|setons_astra_\w+|clear_\w+|decals|water|world|factory_flow)\.cpp$")
ESC = {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|R"(?P<d>[^()\\\s]{0,16})\((?P<raw>.*?)\)(?P=d)"|"(?P<s>(?:[^"\\\n]|\\.)*)"|\'(?:[^\'\\\n]|\\.)+\'|(?P<ws>\s+)|(?P<other>.)', re.S)


def texts(source):
    """The C++ file's string literals, neighbours joined: (line, text)."""
    out, now, start, line = [], None, 0, 1
    for m in TOKEN.finditer(source):
        t = m.group("raw")
        if t is None and m.group("s") is not None:
            t = re.sub(r"\\(.)", lambda e: ESC.get(e.group(1), e.group(1)), m.group("s"), flags=re.S)
        if t is not None:
            now, start = (t, line) if now is None else (now + t, start)
        elif m.group("other") is not None or m.group(0)[0] == "'":
            if now is not None:
                out.append((start, now))
            now = None
        line += m.group(0).count("\n")
    if now is not None:
        out.append((start, now))
    return out


def read_all(ref):
    if ref is None:
        return {p.name: p.read_bytes().decode("utf8", "replace").replace("\r\n", "\n") for p in sorted([*HERE.glob("*.cpp"), *HERE.glob("*.h")])}
    git = lambda *a: subprocess.run(["git", "-C", str(HERE), *a], check=True, capture_output=True).stdout.decode("utf8", "replace")
    names = [n for n in git("ls-tree", "--name-only", ref, "./").splitlines() if n.endswith((".cpp", ".h"))]
    return {Path(n).name: git("show", f"{ref}:./{Path(n).name}").replace("\r\n", "\n") for n in names}


def anchors(files):
    """{(file, text): (line, how often it is in the other texts)} of the edit files' texts of some length."""
    all_texts = {f: texts(s) for f, s in files.items()}
    whole = "\0".join(t for list_ in all_texts.values() for _, t in list_)
    found = {}
    for f, list_ in all_texts.items():
        if not EDITS.match(f):
            continue
        own = {}
        for _, t in list_:
            own[t] = own.get(t, 0) + 1
        for line, t in list_:
            if 12 <= len(t.strip()) <= 1500 and (" " in t.strip()):
                found[(f, t)] = (line, whole.count(t) - own[t])
    return found, whole


def main():
    ref = sys.argv[1] if len(sys.argv) > 1 else "origin/main"
    (before, _), (now, whole) = anchors(read_all(ref)), anchors(read_all(sys.argv[2] if len(sys.argv) > 2 else None))
    known = {k: n for k, (_, n) in before.items() if n > 0}
    bad = 0
    for (f, t), n in known.items():
        if (f, t) not in now:
            if t in whole:
                print(f"render/{f}: look: this text is no longer in this file, while the line it was found in still stands: {t.strip()[:110]!r}")
            continue
        line, today = now[(f, t)]
        if today == 0 or (n == 1 and today > 1):
            bad += 1
            print(f"render/{f}:{line}: this text was found {n} time(s) in the other shaders' texts at {ref}, now {today}: {t.strip()[:110]!r}")
    print(f"check_anchors: {len(known)} texts of the shader edits that stand in another text at {ref}; {bad} lost" + ("" if bad else ": good"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
