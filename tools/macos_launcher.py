#!/usr/bin/env python3
"""macos_launcher.py - on a Mac, the game as a program for Finder, Spotlight and Steam.

    py tools/macos_launcher.py "<the game's folder>" [--init <init .lua>] [--build <folder of moho64ui>] [--icon <picture>]

Writes two programs, as Steam makes them for a game it installed:
  <the game's folder>/FA Remastered.app  opens the game's window: moho64ui of this repository's build with the init
                                        file (faf/bin/init_faf.lua in that folder, unless --init names another).
                                        Nothing is copied, so the newest build always runs. From Finder or Steam
                                        there is no terminal to read: the log goes to ~/Library/Logs/FA Remastered.
  ~/Applications/FA Remastered.app       a shortcut that opens the one above. Spotlight and Steam's "Add a non-Steam
                                        game" look into ~/Applications; Spotlight finds the shortcut by
                                        "FA Remastered" and by "Supreme Commander" (CFBundleAlternateNames).
The program opens the Vulkan loader and the shader compiler by their names, and a Mac does not look into Homebrew's
folders by itself, so the launcher sets DYLD_LIBRARY_PATH to Homebrew's (/opt/homebrew/lib) and to the build's folder,
where libdxcompiler.dylib must lie (README, Linux and macOS). --icon is one picture, for both programs; Steam keeps a
small one of this game in its cache (appcache/librarycache/9420). Run it again to rewrite both. Exit code 0 = written.
"""
import argparse, os, plistlib, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = "FA Remastered"
HOMEBREW = "/opt/homebrew/lib"  # Apple Silicon's: the build is for Apple Silicon (README, Linux and macOS)
ALTERNATE_NAMES = ["Supreme Commander", "Supreme Commander Forged Alliance"]


def quoted(path):
    """A path as a shell script takes it, whatever is in it."""
    return "'" + path.replace("'", "'\\''") + "'"


def write(path, text, program=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, 0o755 if program else 0o644)


def bundle(app, program, **extra):
    """Contents/Info.plist and PkgInfo of a program named NAME whose executable is `program`."""
    info = {"CFBundleDevelopmentRegion": "English", "CFBundleDisplayName": NAME, "CFBundleExecutable": program,
            "CFBundleInfoDictionaryVersion": "6.0", "CFBundleName": NAME, "CFBundlePackageType": "APPL",
            "CFBundleShortVersionString": "1.0", "CFBundleVersion": "1"}
    write(os.path.join(app, "Contents", "Info.plist"), plistlib.dumps(dict(info, **extra)).decode())
    write(os.path.join(app, "Contents", "PkgInfo"), "APPL????")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", help="the game's folder: the game's files and faf/ with the init file")
    ap.add_argument("--init", help="the init .lua (default: <the game's folder>/faf/bin/init_faf.lua)")
    ap.add_argument("--build", default=os.path.join(ROOT, "build-ui"), help="the folder of moho64ui (default: build-ui)")
    ap.add_argument("--icon", help="one picture for both programs (PNG or JPEG)")
    a = ap.parse_args()
    if sys.platform != "darwin":
        sys.exit("macos_launcher.py: for a Mac")
    game = os.path.abspath(a.game)
    init = os.path.abspath(a.init or os.path.join(game, "faf", "bin", "init_faf.lua"))
    build = os.path.abspath(a.build)
    exe = os.path.join(build, "moho64ui")
    missing = next(((what, path) for path, what in (
        (game, "the game's folder"), (init, "the init file"), (exe, "moho64ui, built by ui/build_ui.py"),
        (os.path.join(build, "libdxcompiler.dylib"), "libdxcompiler.dylib beside moho64ui (README, Linux and macOS)"))
        if not os.path.exists(path)), None)
    if missing:
        sys.exit("macos_launcher.py: not found, {}: {}".format(*missing))
    launcher = os.path.join(game, NAME + ".app")
    shortcut = os.path.join(os.path.expanduser("~"), "Applications", NAME + ".app")

    extra = {}
    if a.icon:
        icon = os.path.join(launcher, "Contents", "Resources", "icon.icns")
        os.makedirs(os.path.dirname(icon), exist_ok=True)
        if os.path.exists(icon):  # an earlier run's must not pass for what sips makes of this picture
            os.remove(icon)
        r = subprocess.run(["sips", "-s", "format", "icns", a.icon, "--out", icon], capture_output=True, text=True)
        if r.returncode or not os.path.exists(icon):  # sips only warns of a file that is no picture
            sys.exit("macos_launcher.py: no icon came of {}: {}".format(a.icon, (r.stderr or r.stdout).strip()))
        os.makedirs(os.path.join(shortcut, "Contents", "Resources"), exist_ok=True)
        shutil.copyfile(icon, os.path.join(shortcut, "Contents", "Resources", "icon.icns"))
        extra = {"CFBundleIconFile": "icon"}

    write(os.path.join(launcher, "Contents", "MacOS", NAME), f"""#!/bin/sh
# {NAME}: opens the game's window with moho64ui of the FA-Remaster repository. Written by tools/macos_launcher.py.
# The Vulkan loader and the shader compiler are opened by their names, and a Mac does not look into Homebrew's folders
# by itself: they are pointed at here (libdxcompiler.dylib lies beside the program). From Finder or Steam there is no
# terminal to read, so the game's log goes to ~/Library/Logs/FA Remastered.
DYLD_LIBRARY_PATH={quoted(HOMEBREW + ":" + build)}
export DYLD_LIBRARY_PATH
mkdir -p "$HOME/Library/Logs/FA Remastered"
exec {quoted(exe)} --init {quoted(init)} --window --log "$HOME/Library/Logs/FA Remastered/ui.log" "$@"
""", program=True)
    bundle(launcher, NAME, CFBundleIdentifier="local.fa-remastered.launcher", NSHighResolutionCapable=True, **extra)
    write(os.path.join(shortcut, "Contents", "MacOS", "run.sh"), f"#!/bin/sh\nexec open {quoted(launcher)}\n", program=True)
    bundle(shortcut, "run.sh", CFBundleAlternateNames=ALTERNATE_NAMES, **extra)
    print(launcher)
    print(shortcut)


if __name__ == "__main__":
    main()
