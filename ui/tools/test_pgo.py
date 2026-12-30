#!/usr/bin/env python3
"""test_pgo.py - the release's profile check (ui/tools/package.py check_profile; docs/ui-pgo.md, rule 2).

    py -X utf8 ui/tools/test_pgo.py <scratch folder>

Fake profiles with their records in the scratch folder, checked against this checkout: a right one passes (only when
the checkout's sources have no uncommitted change, else that case is skipped and said); a missing, empty or changed
file, an empty or missing run, a commit the checkout does not have, and a commit whose sources differ are REFUSED.
Lines "TEST ok ..." / "TEST FAIL ..."; the last "TEST done: <n> failed". Python's standard library; builds nothing.
"""
import hashlib, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import package  # noqa: E402
import pgo_record  # noqa: E402

failed = 0


def check(what, got, want):
    global failed
    if got == want:
        print("TEST ok   " + what)
    else:
        failed += 1
        print(f"TEST FAIL {what}: got {got!r}, want {want!r}")


def refused(path, named=()):
    """The check's answer: "ok", or the start of its REFUSED text."""
    try:
        rec = package.check_profile(path, named)
        return "ok" + (" " + ",".join(rec["changed_since"]) if "changed_since" in rec else "")
    except SystemExit as e:
        return str(e)


def make(folder, name, data, commit, runs=None, sha=None):
    path = os.path.join(folder, name)
    with open(path, "wb") as f:
        f.write(data)
    rec = {"commit": commit, "sha256": sha or hashlib.sha256(data).hexdigest(), "made": "test", "recipe": "test",
           "runs": [{"name": "a.profraw", "bytes": 10}] if runs is None else runs}
    with open(path + ".json", "w", encoding="utf-8") as f:
        json.dump(rec, f)
    return path


def main():
    folder = os.path.abspath(sys.argv[1])
    os.makedirs(folder, exist_ok=True)
    head = package.git("rev-parse", "HEAD").strip()
    dirty = package.git("status", "--porcelain", "--untracked-files=normal", "--", *package.PGO_SOURCES).strip()
    # (a commit whose sources differ from HEAD's: the newest one that changed one of them, then its parent)
    last = package.git("log", "-1", "--format=%H", "--", *package.PGO_SOURCES).strip()
    older = package.git("rev-parse", last + "^").strip()

    right = make(folder, "right.profdata", b"profile", head)
    if dirty:
        print("TEST note: the checkout has uncommitted changes in its sources: the right profile's case is skipped")
        check("uncommitted changes: refused as stale", "stale" in refused(right), True)
    else:
        check("a profile of this checkout's sources passes", refused(right), "ok")
    check("no profile: refused", "no profile" in refused(os.path.join(folder, "none.profdata")), True)
    empty = make(folder, "empty.profdata", b"", head)
    check("an empty profile: refused", "no profile" in refused(empty), True)
    changed = make(folder, "changed.profdata", b"profile", head, sha="0" * 64)
    check("not the file of its record: refused", "not the file its record describes" in refused(changed), True)
    norun = make(folder, "norun.profdata", b"profile", head, runs=[])
    check("a record without runs: refused", "no training runs" in refused(norun), True)
    emptyrun = make(folder, "emptyrun.profdata", b"profile", head, runs=[{"name": "a", "bytes": 10}, {"name": "b", "bytes": 0}])
    check("an empty run: refused", "empty runs: b" in refused(emptyrun), True)
    stranger = make(folder, "stranger.profdata", b"profile", "f" * 40)
    check("a commit the checkout does not have: refused", "does not have" in refused(stranger), True)
    stale = make(folder, "stale.profdata", b"profile", older)
    if dirty:
        print("TEST note: the checkout has uncommitted changes in its sources: the stale-by-commit case is skipped")
    else:
        check("made from other sources: refused as stale, its files counted", "stale: " in refused(stale) and "source file(s) changed" in refused(stale)
              and not refused(stale).split("stale: ")[1].startswith("0 "), True)
    # --pgo-changed: only exactly the files that changed, a few at most (git's answers given here, the rest as it is)
    real = package.git
    state = {"changed": [], "dirty": ""}
    package.git = lambda *w: {"diff": "\n".join(state["changed"]), "status": state["dirty"], "cat-file": ""}[w[0]]
    try:
        two = ["render/a.cpp", "ui/app/b.cpp"]
        state["changed"] = two
        check("named by hand: exactly the changed files pass and are in the record", refused(stale, ["ui\\app\\b.cpp", " render/a.cpp"]), "ok render/a.cpp,ui/app/b.cpp")
        check("named by hand: not named at all is stale as before", "stale: 2 source file(s)" in refused(stale), True)
        check("named by hand: one changed file not named: refused", "changed, not named: ui/app/b.cpp" in refused(stale, two[:1]), True)
        check("named by hand: one named that did not change: refused", "named, not changed: render/c.cpp" in refused(stale, two + ["render/c.cpp"]), True)
        state["dirty"] = " M render/a.cpp"
        check("named by hand: an uncommitted change is refused all the same", "uncommitted changes" in refused(stale, two), True)
        state.update(dirty="", changed=[f"render/{i}.cpp" for i in range(package.PGO_CHANGED_MAX + 1)])
        check("named by hand: more than a few files: refused", "at most" in refused(stale, state["changed"]), True)
    finally:
        package.git = real
    seen = package.git("ls-files", "--", *package.PGO_SOURCES).split("\n")
    check("the program's sources: the interface's C++ is among them, the setup program's is not", (any(f.startswith("ui/app/") for f in seen), any(f.startswith("ui/installer/") for f in seen)), (True, False))
    loose = make(folder, "loose.profdata", b"profile", "HEAD")
    check("a commit that is no full hash (HEAD): refused", "no full commit" in refused(loose), True)
    short = make(folder, "short.profdata", b"profile", head[:12])
    check("a short hash: refused", "no full commit" in refused(short), True)
    os.remove(right + ".json")
    check("no record beside the profile: refused", "missing or unreadable" in refused(right), True)
    check("the program's sources: the build script and C++ below ui/, not its tests or notes",
          ("ui/build_ui.py" in package.PGO_SOURCES, any(s.startswith(":(glob)ui/**/*.cpp") for s in package.PGO_SOURCES),
           "ui" in package.PGO_SOURCES), (True, True, False))
    # a training run's log: one without our variant (no "M28AI is our variant" line) is told (pgo_record --logs)
    lg = os.path.join(folder, "logs")
    os.makedirs(os.path.join(lg, "b"), exist_ok=True)
    m28 = "info: DISK: AddSearchPath: 'c:\\x\\vault\\mods\\m28ai', mounted as '/mods/m28ai/'\n"
    var = "info: moho64ui: M28AI is our variant: c:\\x\\mods\\m28-variant\n"
    for name, text in (("idle.log", m28), ("b/played.log", m28 + var), ("b/plain.log", var + "info: a game without M28\n")):
        with open(os.path.join(lg, name), "w", encoding="utf-8") as f:
            f.write(text)
    logs, idle = pgo_record.idle_m28_logs(lg)
    check("logs: an M28 game without the variant is found, the others not", (len(logs), idle), (3, ["idle.log"]))
    print(f"TEST done: {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
