"""macos_launcher_test.py: what macos_launcher.py writes, in temporary folders.

    py tools/macos_launcher_test.py

Makes a temporary game's folder with an empty init file (its name has a space and an apostrophe), a temporary "build"
whose moho64ui only prints its arguments, a fake `open` that does the same, a picture of 16 by 16 pixels and a
temporary HOME (so ~/Applications is not the player's). Runs macos_launcher.py on them and both programs it wrote:
the launcher must hand moho64ui the init file and the log, and its text must set DYLD_LIBRARY_PATH to Homebrew's
folder and the build's (a script cannot show the variable: macOS takes it from its own binaries, the stand-in among
them); the shortcut must open the launcher; each program's Info.plist must name an icon that is there, and the
shortcut's must carry the names Spotlight finds it by. Then three wrong inputs (the init file is gone, the build's
folder is wrong, the picture is no picture): each must say what is wrong and exit with code 1. Exit code 0 = passed.
macOS only: elsewhere there is nothing to do.
"""
import os, plistlib, struct, subprocess, sys, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
LAUNCHER = os.path.join(HERE, "macos_launcher.py")


def main():
    if sys.platform != "darwin":
        print("macos_launcher_test: macOS only; nothing to do")
        return 0
    failed = 0

    def check(ok, what):
        nonlocal failed
        if not ok:
            failed += 1
            print("macos_launcher_test: FAILED: " + what)

    def make(path, text="", program=False):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, 0o755 if program else 0o644)

    def chunk(kind, data):  # a part of a PNG picture
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    with tempfile.TemporaryDirectory(prefix="moho64_launcher_") as work:
        game = os.path.join(work, "Supreme Commander's Forged Alliance")
        init = os.path.join(game, "faf", "bin", "init_faf.lua")
        build = os.path.join(work, "build")
        picture = os.path.join(work, "picture.png")
        make(init)
        make(os.path.join(build, "libdxcompiler.dylib"))
        make(os.path.join(build, "moho64ui"), '#!/bin/sh\nprintf \'%s\\n\' "$@"\n', program=True)
        make(os.path.join(work, "bin", "open"), '#!/bin/sh\nprintf \'%s\\n\' "$@"\n', program=True)
        with open(picture, "wb") as f:  # 16 by 16 red pixels
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16, 16, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress((b"\0" + b"\xff\0\0" * 16) * 16)) + chunk(b"IEND", b""))
        env = dict(os.environ, HOME=work, PATH=os.path.join(work, "bin") + os.pathsep + os.environ.get("PATH", ""))

        def run(*args):
            return subprocess.run([sys.executable, LAUNCHER, game, *args], capture_output=True, text=True, env=env)

        r = run("--build", build, "--icon", picture)
        check(r.returncode == 0, "macos_launcher.py: " + r.stderr)
        launcher = os.path.join(game, "FA Remastered.app")
        shortcut = os.path.join(work, "Applications", "FA Remastered.app")
        r = subprocess.run([os.path.join(launcher, "Contents", "MacOS", "FA Remastered"), "--extra"],
                           capture_output=True, text=True, env=env)
        check(r.stdout.splitlines() == ["--init", init, "--window", "--log",
                                        os.path.join(work, "Library", "Logs", "FA Remastered", "ui.log"), "--extra"],
              "the launcher starts moho64ui: " + r.stdout + r.stderr)
        with open(os.path.join(launcher, "Contents", "MacOS", "FA Remastered")) as f:
            text = f.read()
        check("\nDYLD_LIBRARY_PATH='/opt/homebrew/lib:" + build + "'\n" in text, "the launcher's DYLD_LIBRARY_PATH: " + text)
        r = subprocess.run([os.path.join(shortcut, "Contents", "MacOS", "run.sh")], capture_output=True, text=True, env=env)
        check(r.stdout.splitlines() == [launcher], "the shortcut opens the launcher: " + r.stdout + r.stderr)
        for app in (launcher, shortcut):
            with open(os.path.join(app, "Contents", "Info.plist"), "rb") as f:
                info = plistlib.load(f)
            check(os.path.exists(os.path.join(app, "Contents", "Resources", info["CFBundleIconFile"] + ".icns")),
                  "the icon named in the Info.plist of " + app)
        with open(os.path.join(shortcut, "Contents", "Info.plist"), "rb") as f:
            info = plistlib.load(f)
        check(info.get("CFBundleAlternateNames") == ["Supreme Commander", "Supreme Commander Forged Alliance"]
              and info.get("CFBundleExecutable") == "run.sh", "the shortcut's Info.plist: " + repr(info))

        os.remove(init)
        r = run("--build", build, "--icon", picture)
        check(r.returncode == 1 and "the init file" in r.stderr, "a missing init file: " + r.stderr)
        make(init)
        r = run("--build", os.path.join(work, "nowhere"), "--icon", picture)
        check(r.returncode == 1 and "moho64ui" in r.stderr, "a wrong build: " + r.stderr)
        r = run("--build", build, "--icon", init)
        check(r.returncode == 1 and "no icon" in r.stderr, "a picture that is none: " + r.stderr)
    print("macos_launcher_test: ok" if not failed else "macos_launcher_test: {} failed".format(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
