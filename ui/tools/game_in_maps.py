"""game_in_maps.py FOLDER [FOLDER ...] [--game "<Forged Alliance folder>"] [--json OUT]     Does a map's surround carry the game's own ground?

FOLDER: a map's folder (with <map>_surround.json), or a folder of such folders. Every picture its surround.json names is held against the player's
installed original of that map (read only). Exit 0 clean, 1 something of the game found, 2 could not be checked (a file or the original is missing).

  masks    each channel against each of the game's eight painted masks (as painted, and as the shares they come to on screen), inside the map's
           square and mirrored outward 60 units past its edge. Likeness = correlation where either is painted. Found: over 0.50 AND 0.30 more than
           the best of the same picture shifted (chance); for a part of the map, in nine tiles, over 0.70. That is refused whatever LICENCES.json says.
  heights  share of points inside the square, and along its edge, that are exactly the game's. Found: over 5 % (chance is about 0.1 %). Refused
           unless LICENCES.json marks the file "original_derived": "stock_heights".
What it cannot see: the game's TEXTURES in ground colours, plants placed by the game's trees, heights changed at every point (raised, smoothed).
Needs numpy and Pillow, and scmap_io.py beside it (reads the .scmap). Made by the terrain track, 2026-12-23, and tested there with 13 planted
faults; package.py runs it on every surround that goes into a pack."""
import io, json, os, sys
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from scmap_io import ScMap
Image.MAX_IMAGE_PIXELS = None
GAME = r"C:\Program Files (x86)\Steam\steamapps\common\Supreme Commander Forged Alliance"
MADE_FROM = {"SETONS_R": "SCMP_009"}          # our remasters under another name: the map of the game they stand on
OWN = ("TX_",)                                # maps wholly ours (the terrain tool's): no original to hold them against
LIKE, PART, OVER_CHANCE, SAME, REACH = 0.50, 0.70, 0.30, 0.05, 60


def likeness(a, b):
    p = (a > 8) | (b > 8)
    if p.sum() < 200 or a[p].std() < 1 or b[p].std() < 1:
        return 0.0
    return float(np.corrcoef(a[p], b[p])[0, 1])


def shifted(a, b):
    h, w = a.shape
    # (a quarter, a half and three quarters round, never all the way: that would be the picture itself again)
    return max(likeness(np.roll(a, (y * h // 4, x * w // 4), (0, 1)), b) for y in range(4) for x in range(4) if x or y)


def game_masks(m):
    out = {}
    laid = []
    for k in ("maskLow", "maskHigh"):
        b = m.blob(k)
        i = b.find(b"DDS ")
        g = np.asarray(Image.open(io.BytesIO(b[i:])).convert("RGBA")).astype(np.float32) if i >= 0 else np.zeros((8, 8, 4), np.float32)
        for c in range(4):
            out[f"{k}.{'rgba'[c]}"] = g[..., c]
            laid.append(np.clip(g[..., c] / 255 * 2 - 1, 0, 1))
    if len({x.shape for x in laid}) == 1:     # (what of each layer is left to be seen under those above it)
        left = np.ones_like(laid[0])
        for k in range(7, -1, -1):
            out[f"layer {k + 1} as seen"] = laid[k] * left * 255
            left = left * (1 - laid[k])
    return out


def check(folder, game=GAME):
    """-> (list of findings, list of what could not be checked)"""
    found, missing = [], []
    js = [f for f in os.listdir(folder) if f.lower().endswith("_surround.json")]
    if not js:
        return found, [f"{folder}: no _surround.json"]
    J = json.load(open(os.path.join(folder, js[0]), encoding="utf-8-sig"))
    name = js[0][:-len("_surround.json")]
    if name.upper().startswith(OWN):
        print(f"   {name}: a map of our own, no original to hold it against")
        return found, missing
    stock = MADE_FROM.get(name.upper(), name)
    path = os.path.join(game, "maps", stock, stock + ".scmap")
    if not os.path.isfile(path):
        return found, [f"{name}: the original {path} is not there"]
    record = {}
    for f in os.listdir(folder):
        if f.lower() == "licences.json":
            record = {k.replace("\\", "/").lower(): v for k, v in (json.load(open(os.path.join(folder, f), encoding="utf-8-sig")).get("files") or {}).items()}
    m, near = ScMap(path), J["near"]
    u, n = near["size"] / (near["samples"] - 1), near["samples"]
    x0, z0 = (int(round(-o / u)) for o in near["origin"])
    x1, z1 = x0 + int(round(m.W / u)), z0 + int(round(m.H / u))
    ax, az = (np.arange(n) - x0) * u, (np.arange(n) - z0) * u

    def load(f):
        p = os.path.join(folder, f)
        if not os.path.isfile(p):
            missing.append(f"{name}: {f} is named by its surround.json and is not there")
            return None
        return Image.open(p)
    im = load(near["heights"])
    if im is not None:
        S = np.asarray(im).astype(np.float64)
        if S.shape != (n, n):
            missing.append(f"{name}: {near['heights']} is {S.shape}, not {n} square")
        else:
            S = S * near["height_scale"]
            G = np.asarray(m.heights, np.float64).reshape(m.H + 1, m.W + 1)
            G = G * (m.height_scale if G.max() > 1000 else 1)
            st = max(1, int(round(u)))
            G = G[::st, ::st]
            I = S[z0:z1 + 1, x0:x1 + 1]
            same = np.abs(I - G) < 0.6 * near["height_scale"]
            edge = np.concatenate([same[0], same[-1], same[:, 0], same[:, -1]]).mean()
            mark = (record.get(near["heights"].lower()) or {}).get("original_derived")
            if max(same.mean(), edge) > SAME and mark != "stock_heights":
                found.append(f"{name}: {near['heights']}: {100 * same.mean():.1f} % of the points inside the map and {100 * edge:.1f} % on its edge are exactly the game's; "
                             f"LICENCES.json says original_derived {mark!r}, not \"stock_heights\"")
    masks = game_masks(m)
    mx = np.where(ax < 0, -ax, np.where(ax > m.W, 2 * m.W - ax, ax))
    mz = np.where(az < 0, -az, np.where(az > m.H, 2 * m.H - az, az))
    r = int(round(REACH / u))
    X, Z = slice(max(0, x0 - r), min(n, x1 + r + 1)), slice(max(0, z0 - r), min(n, z1 + r + 1))
    for key in ("masks", "masks2"):
        if not (J.get(key) or {}).get("file"):
            continue
        im = load(J[key]["file"])
        if im is None:
            continue
        S = np.asarray(im.convert("RGBA") if im.mode == "RGBA" else im.convert("RGB")).astype(np.float32)
        if S.shape[0] != n:
            missing.append(f"{name}: {J[key]['file']} is {S.shape[0]} wide, not {n}")
            continue
        S = S[Z, X]
        inside = np.zeros(S.shape[:2], bool)
        inside[z0 - Z.start:z1 - Z.start + 1, x0 - X.start:x1 - X.start + 1] = True
        for c in range(S.shape[2]):
            best = (0.0, "", "", 0.0)
            for g_name, g in masks.items():
                iz = np.clip((mz[Z] * g.shape[0] / m.H).astype(int), 0, g.shape[0] - 1)
                ix = np.clip((mx[X] * g.shape[1] / m.W).astype(int), 0, g.shape[1] - 1)
                g = g[np.ix_(iz, ix)]
                for where, sel in (("inside the map", inside), ("mirrored past its edge", ~inside)):
                    a, b = np.where(sel, S[..., c], 0), np.where(sel, g, 0)
                    v = likeness(a, b)
                    if where == "inside the map" and v <= LIKE:      # (a copy of a part only: nine tiles, each by itself)
                        w, h = (x1 - x0) // 3, (z1 - z0) // 3
                        for t in range(9):
                            ty, tx = z0 - Z.start + t // 3 * h, x0 - X.start + t % 3 * w
                            pa, pb = S[ty:ty + h, tx:tx + w, c], g[ty:ty + h, tx:tx + w]
                            if (pb > 8).sum() < 1000:
                                continue
                            tv = likeness(pa, pb)
                            if tv > PART and tv > best[0] and tv - shifted(pa, pb) > OVER_CHANCE:
                                best = (tv, g_name, f"in tile {t % 3 + 1},{t // 3 + 1} of 3 x 3", shifted(pa, pb))
                    if v > LIKE and v > best[0]:
                        by_chance = shifted(S[..., c], g)
                        if v - by_chance > OVER_CHANCE:
                            best = (v, g_name, where, by_chance)
            if best[0]:
                found.append(f"{name}: {J[key]['file']} channel {'rgba'[c]} is the game's {best[1]}, {best[2]}: likeness {best[0]:.2f} (by chance {best[3]:.2f})")
    return found, missing


if __name__ == "__main__":
    a = sys.argv[1:]
    game = a.pop(a.index("--game") + 1) if "--game" in a else GAME
    out = a.pop(a.index("--json") + 1) if "--json" in a else None
    a = [x for x in a if x not in ("--game", "--json")]
    folders = []
    for f in a:
        has = os.path.isdir(f) and any(x.lower().endswith("_surround.json") for x in os.listdir(f))
        folders += [f] if has or not os.path.isdir(f) else [os.path.join(f, x) for x in sorted(os.listdir(f)) if os.path.isdir(os.path.join(f, x))
                                                            and any(y.lower().endswith("_surround.json") for y in os.listdir(os.path.join(f, x)))]
    F, M = [], [] if folders else ["no map folder given"]
    for f in folders:
        try:
            found, missing = check(f, game)
        except Exception as e:      # (never "clean" because of a fault)
            found, missing = [], [f"{f}: {type(e).__name__}: {e}"]
        F += found
        M += missing
        print(f"{os.path.basename(os.path.normpath(f))}: {'the game found' if found else 'not checked' if missing else 'clean'}")
        for x in found + missing:
            print("   " + x)
    if out:
        json.dump({"found": F, "not_checked": M}, open(out, "w", encoding="utf-8"), indent=1)
    sys.exit(1 if F else 2 if M else 0)
