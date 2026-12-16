"""Campaign map check (engine): does a remastered operation map leave the mission's game exactly as the original's?

    py tools/campaign_check.py <stock map folder> <candidate map folder> [--overlay] [--out <folder>]

--overlay: the candidate is mounted OVER the stock folder (only its own files replace stock ones), so missing core files are
fine. Without it the candidate must be a whole map folder (scenario, save, script, .scmap).

A campaign remaster is a look remaster: the mission scripts, the _save.lua (markers, areas, chains, army groups) and what the
simulation reads from the .scmap (heights + scale, water flag + elevations, terrain types, props) must stay the original's,
and no blueprint may be added in a tree the game mounts (the loader reads every .bp under /maps: Mission 1's 18 decor props
made 5,339 sim blueprints into 5,393 on 2026-12-15). The picture (strata, normal / mask maps, decals, water colours, sky,
lighting, decor tables, render overlays) is free.

Prints PASS / FAIL with each finding, and writes <out>/reference_index.json: every marker, area, chain and army group the
_save.lua defines, which of them the mission's scripts name (string literals), and the script calls whose names are built at
run time (unresolved: their targets are all kept anyway, since the _save.lua must be unchanged). "Named by the scripts" is a
LOWER BOUND: many names are built at run time (difficulty / base suffixes) and AI code finds markers by type (mass, path nodes,
rally points), so a name not listed is NEVER "unused" or "free to move". The index is ORIGINAL-DERIVED:
it stays in the lab's scratch folders, never in a repository.

Needs numpy and the lab's visuals/tools/scmap_io.py (pass --scmap-io if it is elsewhere).
"""
import argparse, hashlib, json, os, re, sys

PLACE_CALLS = ("MarkerToPosition", "GetMarker", "ChainToPositions", "AreaToRect", "CreateArmyGroup", "CreateArmyGroupAsPlatoon",
               "CreateArmyGroupAsPlatoonVeteran", "CreateArmyUnit", "CreateArmySubGroup", "SpawnTableOfGroups")


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def files(root, exts):
    out = {}
    for d, _, fs in os.walk(root):
        for f in fs:
            if f.lower().endswith(exts):
                p = os.path.join(d, f)
                out[os.path.relpath(p, root).replace("\\", "/").lower()] = p
    return out


def scenario_paths(root):
    """The map and save the scenario names (map = '/maps/X/X.scmap', save = ...): the files the game actually reads."""
    sc = [p for r, p in files(root, ("_scenario.lua",)).items()]
    if len(sc) != 1:
        return None, None, f"{len(sc)} _scenario.lua files"
    t = open(sc[0], encoding="latin1").read()
    m, s = re.search(r"\bmap\s*=\s*'([^']+)'", t), re.search(r"\bsave\s*=\s*'([^']+)'", t)
    return (m.group(1) if m else None), (s.group(1) if s else None), None


def locate(root, game_path):
    """The file in this folder for a game path like /maps/X1CA_001/X1CA_001.scmap: by its name, anywhere in the folder."""
    name = game_path.replace("\\", "/").rsplit("/", 1)[-1].lower()
    hits = [p for r, p in files(root, (name,)).items() if r.rsplit("/", 1)[-1] == name]
    return hits


NUM = r"(-?[\d.]+(?:[eE][-+]?\d+)?)"


def save_index(text):
    idx = {"markers": {}, "areas": {}, "chains": {}, "groups": [], "units": {}}
    for m in re.finditer(r"\['([^']+)'\]\s*=\s*\{[^{}]*?\['type'\]\s*=\s*STRING\(\s*'([^']*)'\s*\)[^{}]*?\['position'\]\s*=\s*VECTOR3\(\s*"
                         + NUM + r",\s*" + NUM + r",\s*" + NUM, text, re.S):
        idx["markers"][m.group(1)] = {"type": m.group(2), "pos": [float(m.group(i)) for i in (3, 4, 5)]}
    for m in re.finditer(r"\['([^']+)'\]\s*=\s*\{\s*\['rectangle'\]\s*=\s*RECTANGLE\(([^)]*)\)", text):
        idx["areas"][m.group(1)] = [float(v) for v in m.group(2).split(",")]
    for m in re.finditer(r"\['([^']+)'\]\s*=\s*\{\s*Markers\s*=\s*\{([^}]*)\}", text):
        if m.group(1) != "_MASTERCHAIN_":
            idx["chains"][m.group(1)] = re.findall(r"'([^']+)'", m.group(2))
    # army groups, with their army: each army's block starts at "['ARMY_NAME'] = {" followed by "personality ="
    starts = [(m.start(), m.group(1)) for m in re.finditer(r"\['([^']+)'\]\s*=\s*\{\s*personality\s*=", text)]
    groups = set()
    for m in re.finditer(r"\['([^']+)'\]\s*=\s*GROUP\s*\{", text):
        army = next((n for p, n in reversed(starts) if p < m.start()), "?")
        groups.add((army, m.group(1)))
    idx["groups"] = sorted(groups)
    for m in re.finditer(r"\['([^']+)'\]\s*=\s*\{\s*type\s*=\s*'([^']+)'[^}]*?Position\s*=\s*\{\s*" + NUM + r",\s*" + NUM + r",\s*" + NUM,
                         text, re.S):
        idx["units"][m.group(1)] = {"type": m.group(2), "pos": [float(m.group(i)) for i in (3, 4, 5)]}
    return idx


def script_refs(lua_files):
    lits, dynamic = set(), []
    for p in lua_files:
        t = open(p, encoding="latin1").read()
        t_nc = re.sub(r"--\[\[.*?\]\]|--[^\n]*", "", t, flags=re.S)
        lits |= set(re.findall(r"'([^'\n]+)'", t_nc)) | set(re.findall(r'"([^"\n]+)"', t_nc))
        for m in re.finditer(r"ScenarioUtils\.(\w+)\(([^\n]*)", t_nc):
            if m.group(1) in PLACE_CALLS and ".." in m.group(2).split(")")[0]:
                line = t_nc[:m.start()].count("\n") + 1
                dynamic.append(f"{os.path.basename(p)}:{line}: {m.group(0).strip()[:120]}")
    return lits, dynamic


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stock"); ap.add_argument("candidate")
    ap.add_argument("--out", default=None)
    ap.add_argument("--overlay", action="store_true")
    ap.add_argument("--scmap-io", default=os.path.join(os.path.dirname(__file__), "..", "..", "visuals", "tools"))
    a = ap.parse_args()
    sys.path.insert(0, os.path.abspath(a.scmap_io))
    from scmap_io import ScMap
    import numpy as np

    fails, notes = [], []
    if not os.path.isdir(a.candidate) or not files(a.candidate, ("",)):
        print("campaign check:", a.candidate); print("  FAIL the candidate folder is missing or empty"); print("RESULT: FAIL")
        return 1
    map_path, save_path, err = scenario_paths(a.stock)
    if err or not map_path or not save_path:
        print("campaign check:", a.candidate); print(f"  FAIL the stock folder's scenario: {err or 'no map = / save = line'}")
        print("RESULT: FAIL"); return 1
    c_map_path, c_save_path, _ = scenario_paths(a.candidate)
    if c_map_path and (c_map_path.lower(), (c_save_path or "").lower()) != (map_path.lower(), save_path.lower()):
        fails.append(f"the candidate's scenario names another map / save: {c_map_path}, {c_save_path}")
    # 1. what the game reads as files: scripts and blueprints, anywhere in the folder
    s_sim, c_sim = files(a.stock, (".lua", ".bp")), files(a.candidate, (".lua", ".bp"))
    for r in sorted(c_sim):
        if r not in s_sim:
            fails.append(f"new sim-read file: {r} (the game loads every .bp / reads .lua in the mounted tree)")
        elif sha(c_sim[r]) != sha(s_sim[r]):
            fails.append(f"changed sim-read file: {r}")
    missing = sorted(set(s_sim) - set(c_sim))
    if missing and not a.overlay:
        fails.append(f"{len(missing)} stock script / blueprint files missing from the candidate (e.g. {missing[0]}); "
                     "pass --overlay if it is mounted over the stock folder")

    # 2. what the game reads from the .scmap
    s_maps, c_maps = locate(a.stock, map_path), locate(a.candidate, map_path)
    s, c = None, None
    if len(s_maps) != 1:
        fails.append(f"the stock folder holds {len(s_maps)} copies of {map_path}")
    elif len(c_maps) > 1:
        fails.append(f"the candidate folder holds {len(c_maps)} files named like {map_path}: which one is mounted is unclear")
    elif not c_maps:
        (notes if a.overlay else fails).append(f"no {map_path} in the candidate folder" + (": the stock one is used" if a.overlay else ""))
    else:
        try:
            s = ScMap(s_maps[0])
        except Exception as e:
            fails.append(f"the stock .scmap cannot be read: {e!r}")
        try:
            c = ScMap(c_maps[0])
        except Exception as e:
            fails.append(f"the candidate .scmap cannot be read (damaged or another format): {e!r}")
    for r, p in files(a.candidate, (".scmap",)).items():
        if p not in c_maps:
            notes.append(f"another .scmap in the candidate folder, not the scenario's (not read by the game): {r}")
    if s and c:
        if s.version != c.version:
            fails.append(f".scmap version {c.version} instead of the stock's {s.version} (the game reads 56 and 60 only)")
        elif s.version != 60:
            notes.append(f".scmap version {s.version}: 'picture sections free' is proven for version 60 only (engine reader, 12-16)")
        if (s.W, s.H, s.height_scale) != (c.W, c.H, c.height_scale):
            fails.append(f"map size / height scale differ: {(s.W, s.H, s.height_scale)} vs {(c.W, c.H, c.height_scale)}")
        else:
            dh = np.abs(s.heights - c.heights)
            n = int((dh > 0).sum())
            if n:
                ys, xs = np.nonzero(dh)
                fails.append(f"heights differ in {n} cells (max {dh.max():.3f}; x {xs.min()}..{xs.max()}, z {ys.min()}..{ys.max()}): "
                             "a height change is a gameplay change (paths, shots, build spots)")
            if not np.array_equal(s.terrain_types, c.terrain_types):
                fails.append(f"terrain types differ in {int((s.terrain_types != c.terrain_types).sum())} cells")
        if (s.has_water, tuple(s.water_levels)) != (c.has_water, tuple(c.water_levels)):
            fails.append(f"water flag / elevations differ: {(s.has_water, s.water_levels)} vs {(c.has_water, c.water_levels)}")
        if s.props != c.props:
            fails.append(f"the .scmap's props differ: {len(s.props)} stock vs {len(c.props)} candidate")
        pic = [k for k in ("layers", "decals") if getattr(s, k) != getattr(c, k)]
        def blob(m, b):
            try:
                return m.blob(b)
            except KeyError:
                return None
        pic += [b for b in ("normalmap", "maskLow", "maskHigh", "watermap") if blob(s, b) != blob(c, b)]
        if s.water != c.water:
            pic.append("water colours")
        notes.append("picture sections changed (free): " + (", ".join(pic) if pic else "none"))

    # 3. the reference index
    saves = locate(a.stock, save_path)
    save = saves[0] if len(saves) == 1 else None
    if not locate(a.candidate, save_path) and not a.overlay:
        fails.append(f"no {save_path} in the candidate folder")
    index = {}
    if save:
        idx = save_index(open(save, encoding="latin1").read())
        lua = [p for r, p in s_sim.items() if r.endswith(".lua") and not r.endswith("_save.lua")]
        lits, dynamic = script_refs(lua)
        named = {k: sorted(n for n in idx[k] if n in lits) for k in ("markers", "areas", "chains")}
        named["groups"] = sorted(f"{a_}/{g}" for a_, g in idx["groups"] if g in lits)
        named["units"] = sorted(u for u in idx["units"] if u in lits)
        index = {"defined": {k: len(v) for k, v in idx.items()}, "named_by_scripts": {k: len(v) for k, v in named.items()},
                 "dynamic_calls": len(dynamic), "markers": {n: idx["markers"][n] for n in named["markers"]},
                 "areas": {n: idx["areas"][n] for n in named["areas"]}, "chains": {n: idx["chains"][n] for n in named["chains"]},
                 "groups": named["groups"], "units": {n: idx["units"][n] for n in named["units"]}, "dynamic": dynamic,
                 "note": "named_by_scripts is a lower bound: names built at run time and markers found by type are not listed"}
        notes.append(f"reference index: defined {index['defined']}; named by the scripts {index['named_by_scripts']}; "
                     f"names built at run time in {len(dynamic)} calls (all kept: the _save.lua is unchanged)")
    else:
        fails.append(f"the stock folder holds {len(saves)} copies of {save_path}")

    if a.out:
        os.makedirs(a.out, exist_ok=True)
        json.dump(index, open(os.path.join(a.out, "reference_index.json"), "w"), indent=1)
    print("campaign check:", a.candidate)
    for f in fails:
        print("  FAIL", f)
    for n in notes:
        print("  note", n)
    print("RESULT:", "FAIL" if fails else "PASS (the mission's game is the original's; prove it in play with the campaign walk too)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
