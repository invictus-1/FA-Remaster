#!/usr/bin/env python3
"""pgo_record.py - the release's profile and its record (docs/ui-pgo.md; Chris, 2026-12-17: the release is profile-guided).

    py ui/tools/pgo_record.py --runs <dir of .profraw> --llvm-profdata <llvm-profdata.exe> --training-exe <moho64ui.exe>
                              --out <file.profdata> [--expect N]

Merges the training runs' profiles into <file.profdata> and writes its record <file.profdata>.json beside it: the
checkout's commit, the profile's sha256, when, the recipe's name, and every run with its size. package.py program
--profile reads that record and REFUSES a profile made from other sources than its checkout's, so a profile is
recorded anew on the release's own commit.

Refused here, so that a profile is never silently thin:
  - a run's .profraw that is empty (a run killed or cut short writes nothing or an empty file; 2026-12-16 one did);
  - fewer runs than --expect (the recipe's count: docs/ui-pgo.md);
  - a training program whose stamp is not this checkout's commit with ", PGO training", or a checkout with uncommitted
    changes in the program's sources (the profile would describe other code).
Python's standard library only.
"""
import argparse, datetime, glob, hashlib, json, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCES = ("src", "render", "third_party", ":(glob)ui/**/*.cpp", ":(glob)ui/**/*.h", ":(glob)ui/**/*.inc", ":(glob)ui/**/*.c",
               "ui/build_ui.py", ":(exclude)ui/installer")  # (package.py's PGO_SOURCES)
RECIPE = "ui-pgo 2 (docs/ui-pgo.md, 2026-12-28)"


def fail(text):
    sys.exit("pgo_record: REFUSED: " + text)


def git(*args):
    return subprocess.run(["git", "-C", ROOT, *args], capture_output=True, text=True, check=True).stdout


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def idle_m28_logs(folder):
    """(every *.log below folder, those of them without our M28 variant: the program's start line "M28AI is our variant"
    (ui/app/main.cpp). Every run of the recipe has it (--our-mods); the log cannot tell whether a game had an M28 AI,
    so every run must.)"""
    logs = sorted(glob.glob(os.path.join(folder, "**", "*.log"), recursive=True))
    idle = []
    for p in logs:
        with open(p, "rb") as f:
            if b"moho64ui: M28AI is our variant: " not in f.read():
                idle.append(os.path.relpath(p, folder).replace(os.sep, "/"))
    return logs, idle


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", required=True, help="the folder of the training runs' .profraw files")
    ap.add_argument("--llvm-profdata", required=True, help="llvm-profdata of zig's clang's version (docs/engine-pgo.md)")
    ap.add_argument("--training-exe", required=True, help="the training build (build_ui.py --pgo-generate) the runs were made with")
    ap.add_argument("--out", required=True, help="the merged profile (.profdata); its record is <out>.json")
    ap.add_argument("--expect", type=int, required=True, help="the recipe's number of runs (docs/ui-pgo.md): fewer is refused")
    ap.add_argument("--logs", required=True, help="the folder of the training runs' logs (*.log, also in its subfolders): a "
                    "run without our M28 variant is refused")
    a = ap.parse_args()

    commit = git("rev-parse", "HEAD").strip()
    if git("status", "--porcelain", "--untracked-files=normal", "--", *SOURCES).strip():
        fail("uncommitted or untracked changes in the program's sources: commit them first (the record names a commit)")
    with open(a.training_exe, "rb") as f:
        m = re.search(rb"([0-9a-f]{7,40}(?:-dirty)?|unknown), moho64ui[\x20-\x7e]*", f.read())
    stamp = m.group(0).decode("ascii") if m else ""
    if not commit.startswith(stamp.split(",")[0]) or ", PGO training" not in stamp or "-dirty" in stamp.split(",")[0]:
        fail(f"the training program's stamp ({stamp or 'none'}) is not this checkout's commit {commit[:12]} with ', PGO training'")

    files = sorted(glob.glob(os.path.join(a.runs, "*.profraw")))
    built = os.path.getmtime(a.training_exe)
    older = [os.path.basename(p) for p in files if os.path.getmtime(p) < built]
    if older:
        fail(f"{len(older)} run(s) older than the training program ({', '.join(older[:3])}): a fresh folder for each recording")
    runs = [{"name": os.path.basename(p), "bytes": os.path.getsize(p)} for p in files]
    empty = [r["name"] for r in runs if r["bytes"] == 0]
    if empty:
        fail(f"{len(empty)} empty run(s) (killed or cut short): {', '.join(empty[:5])}: run them again")
    if len(runs) < max(a.expect, 1):  # (one file a run: LLVM_PROFILE_FILE=<dir>/<name>_%p.profraw, docs/ui-pgo.md)
        fail(f"{len(runs)} run(s) in {a.runs}, the recipe has {a.expect}: the rest are missing")

    # (an M28 game without our variant: a program outside the source tree without --our-mods finds none, the M28 AIs
    # stand idle and the profile never sees them; the profile of 2026-12-17 was made so. The engine's ask, 2026-12-18)
    logs, idle = idle_m28_logs(a.logs)
    if not logs:
        fail(f"no run's log (*.log) in {a.logs}")
    if idle:
        fail(f"{len(idle)} run(s) without our M28 variant (an M28 AI stands idle; every run with --our-mods <checkout>/mods): "
             + ", ".join(idle[:4]))

    out = os.path.abspath(a.out)
    r = subprocess.run([a.llvm_profdata, "merge", "-o", out, *files], capture_output=True, text=True)
    if r.returncode != 0 or not os.path.isfile(out) or os.path.getsize(out) == 0:
        fail(f"llvm-profdata merge failed: {r.stderr.strip()[:400]}")
    record = {"commit": commit, "sha256": sha256_of(out), "made": datetime.datetime.now().astimezone().strftime("%Y-%m-%d %H:%M %z"),
              "recipe": RECIPE, "expected_runs": a.expect, "training_stamp": stamp, "runs": runs}
    with open(out + ".json", "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    print(f"pgo_record: {out}: {len(runs)} runs merged on {commit[:12]}, record {out}.json")


if __name__ == "__main__":
    main()
