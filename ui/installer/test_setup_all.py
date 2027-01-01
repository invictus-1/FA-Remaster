"""The setup's whole test, its parts side by side, each in a work folder (and a temporary folder) of its own:
  py test_setup_all.py --exe <FARemasteredSetup.exe> --work <%LOCALAPPDATA%\\Temp\\ui-op2\\setup...> [--logs <folder>] [part ...]
The work folders of green parts are taken away. No other heavy work beside it: some checks measure time. Ends with every FAIL line and the sum; the exit code is 1 when a part failed, ended early or was not green."""
import argparse, os, re, shutil, subprocess, sys, time

PARTS = ["rest", "downloads", "review2", "pack2", "round4", "launcher", "pieces"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--logs")
    ap.add_argument("parts", nargs="*", default=[])
    a = ap.parse_args()
    parts = a.parts or PARTS
    if set(parts) - set(PARTS):
        sys.exit("test_setup_all: parts are " + ", ".join(PARTS))
    here, logs, t0, runs = os.path.dirname(os.path.abspath(__file__)), os.path.abspath(a.logs or a.work + "_logs"), time.time(), []
    os.makedirs(logs, exist_ok=True)
    for p in parts:
        tmp = os.path.abspath(a.work) + "_" + p + "_temp"
        os.makedirs(tmp, exist_ok=True)
        f = open(os.path.join(logs, p + ".txt"), "w", encoding="utf-8")
        runs.append((p, f, subprocess.Popen([sys.executable, "-X", "utf8", os.path.join(here, "test_setup.py"), "--exe", a.exe, "--work", a.work + "_" + p, f"--{p}-only"],
                                            stdout=f, stderr=subprocess.STDOUT, env=dict(os.environ, TEMP=tmp, TMP=tmp))))
    good, ok, left = True, 0, list(runs)
    while left:
        time.sleep(0.5)
        for r in [r for r in left if r[2].poll() is not None]:
            left.remove(r)
            p, f, c = r
            f.close()
            text = open(f.name, encoding="utf-8", errors="replace").read()
            n, bad, done = len(re.findall(r"^ok ", text, re.M)), re.findall(r"^FAIL.*", text, re.M), "TEST done" in text
            ok += n
            green = c.returncode == 0 and not bad and done and n
            good = good and bool(green)
            if green:  # (about 2 GB a part: kept only where there is something to look at)
                for d in (a.work + "_" + p, a.work + "_" + p + "_temp"):
                    shutil.rmtree(d, ignore_errors=True)
            print(f"{p}: {n} ok, {len(bad)} failed{'' if done else ', ENDED EARLY'}, {time.time() - t0:.0f} s", *bad, *([] if green or bad else text.splitlines()[-4:]), sep="\n  ", flush=True)
    print(f"all parts: {ok} ok, {'green' if good else 'NOT GREEN'}, {time.time() - t0:.0f} s")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
