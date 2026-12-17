#!/usr/bin/env python3
"""package_macos.py - build a self-contained FA Remastered.app bundle for Apple Silicon macOS.

    python3 tools/package_macos.py [--build build-ui] [--out ~/Applications/FA Remastered.app] [--no-icon]

Bundles moho64ui, SDL3, vulkan-loader, MoltenVK (+ ICD JSON), libdxcompiler.dylib, data/ (ui/data,
data/fixes, data/ai), and the app icon generated from ui/installer/make_icon.py. Leaves the
multi-GB Forged Alliance and FAF data outside the bundle (read from install.cfg beside the
binary or in ~/Library/Application Support/FA Remastered/install.cfg).

Ad-hoc signs without hardened runtime so EnsureFixedBase's _POSIX_SPAWN_DISABLE_ASLR re-exec keeps
working for cross-restart saved games.
"""
import argparse, importlib.util, json, os, plistlib, shutil, subprocess, sys, tempfile

TOOLS = os.path.abspath(os.path.dirname(__file__))
ROOT = os.path.dirname(TOOLS)


def find_lib(names, extra_dirs=()):
    home = os.path.expanduser("~")
    search = list(extra_dirs) + [
        os.path.join(home, "Library", "Application Support", "FA Remastered", "deps"),
        "/opt/homebrew/opt/sdl3/lib",
        "/opt/homebrew/opt/vulkan-loader/lib",
        "/opt/homebrew/opt/molten-vk/lib",
        "/opt/homebrew/lib",
        "/usr/local/lib",
    ]
    for name in names:
        for d in search:
            p = os.path.join(d, name)
            if os.path.exists(p):
                return os.path.realpath(p), name
    return None, names[0]


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        sys.exit(f"package_macos: command failed: {' '.join(cmd)}\n{r.stderr}")
    return r.stdout


def build_icns(dest_icns):
    spec = importlib.util.spec_from_file_location(
        "make_icon", os.path.join(ROOT, "ui", "installer", "make_icon.py")
    )
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    # Render 16..512 (1024 via sips from 512 keeps icon generation fast in pure Python).
    base_sizes = {16, 32, 64, 128, 256, 512}
    with tempfile.TemporaryDirectory() as td:
        iconset = os.path.join(td, "AppIcon.iconset")
        os.makedirs(iconset)
        cache = {}
        for s in sorted(base_sizes):
            p = os.path.join(td, f"{s}.png")
            with open(p, "wb") as f:
                f.write(mod.draw(s))
            cache[s] = p
        p1024 = os.path.join(td, "1024.png")
        run(["sips", "-z", "1024", "1024", cache[512], "--out", p1024])
        cache[1024] = p1024
        mapping = {
            "icon_16x16.png": 16,
            "icon_16x16@2x.png": 32,
            "icon_32x32.png": 32,
            "icon_32x32@2x.png": 64,
            "icon_128x128.png": 128,
            "icon_128x128@2x.png": 256,
            "icon_256x256.png": 256,
            "icon_256x256@2x.png": 512,
            "icon_512x512.png": 512,
            "icon_512x512@2x.png": 1024,
        }
        for fname, sz in mapping.items():
            shutil.copy2(cache[sz], os.path.join(iconset, fname))
        run(["iconutil", "-c", "icns", iconset, "-o", dest_icns])


def otool_deps(path):
    out = run(["otool", "-L", path])
    deps = []
    for line in out.splitlines()[1:]:
        line = line.strip()
        if line:
            deps.append(line.split(" (compatibility")[0])
    return deps


def otool_rpaths(path):
    out = run(["otool", "-l", path])
    rpaths = []
    lines = out.splitlines()
    for i, line in enumerate(lines):
        if line.strip() == "cmd LC_RPATH":
            for j in range(i + 1, min(i + 5, len(lines))):
                s = lines[j].strip()
                if s.startswith("path "):
                    rpaths.append(s[5:].split(" (offset")[0])
                    break
    return rpaths


def copy_tree_contents(src, dst, skip_tests=False):
    for root, dirs, files in os.walk(src):
        if skip_tests:
            dirs[:] = [d for d in dirs if d != "tests"]
        rel = os.path.relpath(root, src)
        out_dir = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(out_dir, exist_ok=True)
        for f in files:
            if skip_tests and os.path.splitext(f)[1].lower() in (".pdb", ".o", ".obj"):
                continue
            shutil.copy2(os.path.join(root, f), os.path.join(out_dir, f))


def detect_minos(paths):
    """Return the highest LC_BUILD_VERSION minos (or LC_VERSION_MIN_MACOSX) across Mach-O binaries."""
    best = (14, 0)
    for p in paths:
        r = subprocess.run(["vtool", "-show-build", p], capture_output=True, text=True)
        if r.returncode != 0:
            continue
        for line in r.stdout.splitlines():
            s = line.strip()
            if s.startswith("minos "):
                ver_str = s.split()[1]
                try:
                    parts = tuple(int(x) for x in ver_str.split("."))
                    if parts > best:
                        best = parts
                except ValueError:
                    pass
    return ".".join(str(x) for x in best)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=os.path.join(ROOT, "build-ui"), help="folder containing moho64ui")
    ap.add_argument("--out", default=os.path.expanduser("~/Applications/FA Remastered.app"), help="destination .app path")
    ap.add_argument("--dxc", help="explicit path to libdxcompiler.dylib")
    ap.add_argument("--no-icon", action="store_true", help="skip generating AppIcon.icns")
    a = ap.parse_args()

    exe_src = os.path.join(os.path.abspath(a.build), "moho64ui")
    if not os.path.isfile(exe_src):
        sys.exit(f"package_macos: missing {exe_src} (run python3 ui/build_ui.py first)")

    extra_dirs = [os.path.dirname(os.path.abspath(a.dxc))] if a.dxc else []
    libs = [
        find_lib(["libSDL3.0.dylib", "libSDL3.dylib"], extra_dirs),
        find_lib(["libvulkan.1.dylib"], extra_dirs),
        find_lib(["libMoltenVK.dylib"], extra_dirs),
        (os.path.realpath(a.dxc), "libdxcompiler.dylib") if a.dxc else find_lib(["libdxcompiler.dylib"], extra_dirs),
    ]
    missing = [name for path, name in libs if not path or not os.path.isfile(path)]
    if missing:
        sys.exit("package_macos: missing required dylib(s): " + ", ".join(missing))

    bundle_id = "net.artems.fa-remastered"
    app = os.path.abspath(a.out)
    if not app.endswith(".app"):
        sys.exit(f"package_macos: --out must end with .app (refusing to touch {app})")
    os.makedirs(os.path.dirname(app), exist_ok=True)
    if os.path.exists(app):
        plist_path = os.path.join(app, "Contents", "Info.plist")
        ok_to_replace = False
        if os.path.isdir(app) and os.path.isfile(plist_path):
            try:
                with open(plist_path, "rb") as pf:
                    existing = plistlib.load(pf)
                ok_to_replace = existing.get("CFBundleIdentifier") == bundle_id
            except Exception:
                ok_to_replace = False
        if not ok_to_replace:
            sys.exit(f"package_macos: refusing to delete existing {app} (not an existing {bundle_id} bundle)")
        shutil.rmtree(app)

    contents = os.path.join(app, "Contents")
    macos_dir = os.path.join(contents, "MacOS")
    fw_dir = os.path.join(contents, "Frameworks")
    res_dir = os.path.join(contents, "Resources")
    icd_dir = os.path.join(res_dir, "vulkan", "icd.d")
    data_dir = os.path.join(res_dir, "data")
    for d in (macos_dir, fw_dir, res_dir, icd_dir, data_dir):
        os.makedirs(d, exist_ok=True)

    exe_dst = os.path.join(macos_dir, "moho64ui")
    shutil.copy2(exe_src, exe_dst)
    os.chmod(exe_dst, 0o755)

    bundled_names = set()
    for src, name in libs:
        dst = os.path.join(fw_dir, name)
        shutil.copy2(src, dst)
        os.chmod(dst, 0o755)
        run(["install_name_tool", "-id", f"@rpath/{name}", dst])
        bundled_names.add(name)

    # Create convenience symlink libSDL3.dylib -> libSDL3.0.dylib if needed.
    if "libSDL3.0.dylib" in bundled_names and not os.path.exists(os.path.join(fw_dir, "libSDL3.dylib")):
        os.symlink("libSDL3.0.dylib", os.path.join(fw_dir, "libSDL3.dylib"))

    # Rewrite non-system dylib references on the main binary to @rpath/<name>.
    for dep in otool_deps(exe_dst):
        base = os.path.basename(dep)
        if base in bundled_names and not dep.startswith("@rpath/"):
            run(["install_name_tool", "-change", dep, f"@rpath/{base}", exe_dst])

    # Keep only bundle-local rpaths so the app is self-contained.
    existing_rpaths = set(otool_rpaths(exe_dst))
    for rp in ("/opt/homebrew/lib", "/usr/local/lib"):
        if rp in existing_rpaths:
            run(["install_name_tool", "-delete_rpath", rp, exe_dst])
            existing_rpaths.remove(rp)
    for rp in ("@executable_path/../Frameworks", "@executable_path"):
        if rp not in existing_rpaths:
            run(["install_name_tool", "-add_rpath", rp, exe_dst])

    # Bundled MoltenVK ICD manifest pointing to Contents/Frameworks/libMoltenVK.dylib.
    icd = {
        "file_format_version": "1.0.0",
        "ICD": {
            "library_path": "../../../Frameworks/libMoltenVK.dylib",
            "api_version": "1.4.0",
            "is_portability_driver": True,
        },
    }
    with open(os.path.join(icd_dir, "MoltenVK_icd.json"), "w", encoding="utf-8") as f:
        json.dump(icd, f, indent=4)

    # Copy engine/UI runtime data and bundled mods (same layout as ui/tools/package.py).
    copy_tree_contents(os.path.join(ROOT, "ui", "data"), data_dir)
    copy_tree_contents(os.path.join(ROOT, "data", "fixes"), os.path.join(data_dir, "fixes"))
    copy_tree_contents(os.path.join(ROOT, "data", "ai"), os.path.join(data_dir, "ai"))
    for mod_name in ("m28-variant", "ultra-shields-fix"):
        mod_src = os.path.join(ROOT, "mods", mod_name)
        if os.path.isdir(mod_src):
            copy_tree_contents(mod_src, os.path.join(res_dir, "mods", mod_name), skip_tests=True)
    lic = os.path.join(ROOT, "LICENSE")
    if os.path.isfile(lic):
        shutil.copy2(lic, os.path.join(res_dir, "LICENSE.txt"))

    icon_file = None
    if not a.no_icon:
        icns_dst = os.path.join(res_dir, "AppIcon.icns")
        build_icns(icns_dst)
        icon_file = "AppIcon.icns"

    commit = "dev"
    try:
        commit = run(["git", "-C", ROOT, "rev-parse", "--short=8", "HEAD"]).strip()
    except SystemExit:
        pass

    minos = detect_minos([exe_dst] + [os.path.join(fw_dir, n) for n in sorted(bundled_names)])
    plist = {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": "FA Remastered",
        "CFBundleExecutable": "moho64ui",
        "CFBundleIdentifier": bundle_id,
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": "FA Remastered",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": "0.1.0",
        "CFBundleVersion": commit,
        "CFBundleAlternateNames": ["Supreme Commander", "Forged Alliance", "FA Remastered"],
        "LSApplicationCategoryType": "public.app-category.strategy-games",
        "LSMinimumSystemVersion": minos,
        "NSHighResolutionCapable": True,
        "NSSupportsAutomaticGraphicsSwitching": False,
    }
    if icon_file:
        plist["CFBundleIconFile"] = icon_file
    with open(os.path.join(contents, "Info.plist"), "wb") as f:
        plistlib.dump(plist, f)

    # Ad-hoc sign frameworks then the app bundle (no hardened runtime, so _POSIX_SPAWN_DISABLE_ASLR works).
    for name in sorted(bundled_names):
        run(["codesign", "--force", "--sign", "-", os.path.join(fw_dir, name)])
    run(["codesign", "--force", "--sign", "-", exe_dst])
    run(["codesign", "--force", "--sign", "-", app])

    print(f"package_macos: built {app}")


if __name__ == "__main__":
    main()
