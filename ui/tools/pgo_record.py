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
SOURCES = ("src", "ui", "render", "third_party")  # (the same as package.py's PGO_SOURCES)
RECIPE = "ui-pgo 1 (docs/ui-pgo.md, 2026-12-17)"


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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", required=True, help="the folder of the training runs' .profraw files")
    ap.add_argument("--llvm-profdata", required=True, help="llvm-profdata of zig's clang's version (docs/engine-pgo.md)")
    ap.add_argument("--training-exe", required=True, help="the training build (build_ui.py --pgo-generate) the runs were made with")
    ap.add_argument("--out", required=True, help="the merged profile (.profdata); its record is <out>.json")
    ap.add_argument("--expect", type=int, default=0, help="the recipe's number of runs: fewer is refused")
    a = ap.parse_args()

    commit = git("rev-parse", "HEAD").strip()
    if git("status", "--porcelain", "--untracked-files=no", "--", *SOURCES).strip():
        fail("uncommitted changes in " + ", ".join(SOURCES) + ": commit them first (the record names a commit)")
    with open(a.training_exe, "rb") as f:
        m = re.search(rb"([0-9a-f]{7,40}(?:-dirty)?|unknown), moho64ui[\x20-\x7e]*", f.read())
    stamp = m.group(0).decode("ascii") if m else ""
    if not commit.startswith(stamp.split(",")[0]) or ", PGO training" not in stamp or "-dirty" in stamp.split(",")[0]:
        fail(f"the training program's stamp ({stamp or 'none'}) is not this checkout's commit {commit[:12]} with ', PGO training'")

    files = sorted(glob.glob(os.path.join(a.runs, "*.profraw")))
    runs = [{"name": os.path.basename(p), "bytes": os.path.getsize(p)} for p in files]
    empty = [r["name"] for r in runs if r["bytes"] == 0]
    if empty:
        fail(f"{len(empty)} empty run(s) (killed or cut short): {', '.join(empty[:5])}: run them again")
    if len(runs) < max(a.expect, 1):
        fail(f"{len(runs)} run(s) in {a.runs}, the recipe has {a.expect}: the rest are missing")

    out = os.path.abspath(a.out)
    r = subprocess.run([a.llvm_profdata, "merge", "-o", out, *files], capture_output=True, text=True)
    if r.returncode != 0 or not os.path.isfile(out) or os.path.getsize(out) == 0:
        fail(f"llvm-profdata merge failed: {r.stderr.strip()[:400]}")
    record = {"commit": commit, "sha256": sha256_of(out), "made": datetime.datetime.now().astimezone().strftime("%Y-%m-%d %H:%M %z"),
              "recipe": RECIPE, "training_stamp": stamp, "runs": runs}
    with open(out + ".json", "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    print(f"pgo_record: {out}: {len(runs)} runs merged on {commit[:12]}, record {out}.json")


if __name__ == "__main__":
    main()
