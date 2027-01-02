"""The game's own words in what we ship (package.py). Two things:

1. recipes(): the visuals track's effect blueprints are mostly the game's own with a few fields of ours. Those files are not ours to
   give away (Chris, 2026-12-16, on the maps' props; FAF's have no licence at all, so not one number of theirs ships). So the pack
   leaves them out and brings STOCK_BUILDS.json with our fields alone, inside a curve our numbers alone; the program makes the files in memory at each start from the
   game the player has (ui/app/stock_builds.cpp).
2. check(): refuses any text of a pack that is mostly one of the game's files: a blueprint, a script, any kind.
3. picture_recipes(): the effects' pictures that begin with one of the game's own (<effects>/FROM_GAME.txt names each) stay out too;
   the pack brings how they are made (<effects>/stock_pictures.json), and the program draws them on the player's PC
   (ui/app/stock_pictures.cpp).

Reads Steam's archives (<game>/gamedata/*.scd, <game>/maps) and FAF's (*.nx2). Nothing of them is written anywhere."""
import collections
import json
import os
import re
import sys
import zipfile

STEAM = "C:/Program Files (x86)/Steam/steamapps/common/Supreme Commander Forged Alliance"
FAF = os.environ.get("PACKAGE_FAF_GAMEDATA") or "C:/ProgramData/FAForever/gamedata"
TEXTS = {".bp", ".lua", ".txt", ".json", ".xml", ".csv", ".fx", ".hlsl", ".md", ".cfg", ".ini", ".scd"}
PICTURES = {".dds", ".png", ".scm", ".sca", ".scmap", ".jpg", ".tga", ".wav", ".ogg", ".mpg", ".sfd"}  # (no text: not read for it)
# Files of the game that were allowed by name (2026-10-18 and 2026-12-16, "stock_data": the remaster of the game's own Seton's;
# 2027-01-01: the same three of its first version, setons_r1).
ALLOWED = {f"maps/{m}/{m}_{k}.lua" for m in ("setons_r", "setons_r1") for k in ("save", "script", "scenario")}
# Maps wholly ours: their save and scenario files hold the format's own words, as any two maps of the game do (0.8 of the lines).
FORMAT = re.compile(r"maps/(tx_\w+)/\1_(save|scenario)\.lua")

_WORD = re.compile(r"--\[\[.*?\]\]|--[^\n]*|#[^\n]*|\[\[(.*?)\]\]|'((?:\\.|[^'\\\n])*)'|\"((?:\\.|[^\"\\\n])*)\"|((?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)"
                   r"|([A-Za-z_]\w*)|(\S)", re.S)


class NotPlain(ValueError):
    pass


def read_blueprint(data):
    """(kind, {field: value}) of a text that is one plain blueprint; tables without names are lists. NotPlain otherwise."""
    words = []
    for m in _WORD.finditer(data.decode("utf-8-sig", "strict")):
        for kind, group in (("text", 1), ("text", 2), ("text", 3), ("number", 4), ("name", 5), ("sign", 6)):
            if m[group] is not None:
                if group in (2, 3) and "\\" in m[group]:
                    raise NotPlain("an escaped letter")
                words.append((kind, float(m[group]) if kind == "number" else m[group]))
                break
    words.append(("end", ""))
    at = 0

    def value():
        nonlocal at
        kind, v = words[at]
        at += 1
        if kind in ("text", "number"):
            return v
        if kind == "sign" and v == "-" and words[at][0] == "number":
            at += 1
            return -words[at - 1][1]
        if kind == "name" and v in ("true", "false"):
            return v == "true"
        if (kind, v) != ("sign", "{"):
            raise NotPlain(f"{v!r} as a value")
        fields, items = {}, []
        while words[at] != ("sign", "}"):
            if words[at][0] == "name" and words[at + 1] == ("sign", "="):
                key = words[at][1]
                at += 2
                fields[key] = value()  # (a name given twice: the last counts, as in Lua)
            else:
                items.append(value())
            if words[at] in (("sign", ","), ("sign", ";")):
                at += 1
            elif words[at] != ("sign", "}"):
                raise NotPlain(f"{words[at][1]!r} after a value")
        at += 1
        if fields and items:
            raise NotPlain("a table that is a list too")
        return items if items else fields

    if words[0][0] != "name" or not words[0][1].endswith("Blueprint"):
        raise NotPlain(f"it begins with {words[0][1]!r}")
    at = 1
    fields = value()
    if words[at][0] != "end" or not isinstance(fields, dict):
        raise NotPlain("more than one blueprint")
    return words[0][1], fields


def as_json(v):
    """A number as it is written: 15.0 as 15; the program gives JSON's text to Lua as it stands."""
    if isinstance(v, float) and v == int(v) and abs(v) < 1e15:
        return int(v)
    if isinstance(v, dict):
        return {k: as_json(x) for k, x in v.items()}
    if isinstance(v, list):
        return [as_json(x) for x in v]
    return v


class Game:
    """The texts of the game's archives, read once."""

    def __init__(self, folder, faf=FAF):
        self.sources = []  # (tag, path)
        for tag, d in (("game", os.path.join(folder, "gamedata")), ("faf", faf)):
            found = [os.path.join(d, n) for n in sorted(os.listdir(d))] if os.path.isdir(d) else []
            found = [p for p in found if zipfile.is_zipfile(p)]
            if not found:
                raise OSError(f"{d}: no archives of the game there")
            self.sources += [(tag, p) for p in found]
        self.maps = os.path.join(folder, "maps")
        self._lines = None
        self.effects = {"game": {}, "faf": {}}
        for tag, p in self.sources:
            if os.path.basename(p).lower().split(".")[0] in ("effects", "projectiles"):
                with zipfile.ZipFile(p) as z:
                    for n in z.namelist():
                        if n.lower().endswith(".bp"):
                            self.effects[tag]["/" + n.lower()] = z.read(n)

    def index(self):
        if self._lines is None:
            files = {}
            for tag, p in self.sources:
                with zipfile.ZipFile(p) as z:
                    for i in z.infolist():
                        if os.path.splitext(i.filename)[1].lower() in TEXTS and 32 <= i.file_size < 1500000:
                            files[f"{tag}:{os.path.basename(p)}:{i.filename}"] = lines_of(z.read(i))
            for r, _, fs in os.walk(self.maps):
                for f in fs:
                    if os.path.splitext(f)[1].lower() in TEXTS:
                        with open(os.path.join(r, f), "rb") as h:
                            files["game:maps:" + os.path.relpath(os.path.join(r, f), self.maps).replace("\\", "/")] = lines_of(h.read())
            names = list(files)
            where = collections.defaultdict(list)
            for k, n in enumerate(names):
                for line in set(files[n]):
                    where[line].append(k)
            self._lines = names, [collections.Counter(files[n]) for n in names], where
        return self._lines

    def nearest(self, data):
        """(share, telling share, name): the game's file that holds the most of this text's lines; the telling ones are those
        that do not stand in many of the game's files (a format's own words do)."""
        mine = collections.Counter(lines_of(data))
        total = sum(mine.values())
        if total < 6:
            return 0.0, 0.0, ""
        names, counts, where = self.index()
        telling = {line: n for line, n in mine.items() if len(where.get(line, ())) < 60}
        votes = collections.Counter(k for line in (telling or mine) for k in where.get(line, ()))
        best = (0.0, 0.0, "")
        for k, _ in votes.most_common(8):
            share = sum(min(n, counts[k][line]) for line, n in mine.items()) / total
            tell = sum(min(n, counts[k][line]) for line, n in telling.items()) / max(1, sum(telling.values()))
            best = max(best, (share, tell, names[k]))
        return best


def text_of(data):
    """The words of a file, or None when it holds no text: what tells it is its bytes, not its name."""
    if data[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return data.decode("utf-16", "replace")
    head = data[:4096]
    return None if b"\0" in head or sum(b < 9 or 13 < b < 32 for b in head) > len(head) // 50 else data.decode("utf-8", "replace")


def lines_of(data):
    """The text's lines without blanks, letter case and the ways to write a number or a text; short ones left out."""
    text = re.sub(r"(-?\d+)\.(\d*?)0+(?=\D)", lambda m: m[1] + ("." + m[2] if m[2] else ""), text_of(data) or "")
    text = re.sub(r"\[\s*(['\"])([A-Za-z_]\w*)\1\s*\](?=\s*=)", r"\2", text)
    if len(text) > 200 * (text.count("\n") + 1):  # (written on few long lines: a line for each field)
        text = re.sub(r"([,;{}])", r"\1\n", text)
    out = []
    for line in text.split("\n"):
        line = re.sub(r"\s+", "", line).lower().rstrip(",").replace("[[", "'").replace("]]", "'").replace('"', "'")
        if len(re.sub(r"[{}()\[\],=]|end|then", "", line)) > 2:
            out.append(line)
    return out


def bytes_of(src):
    if isinstance(src, bytes):
        return src
    with open(src, "rb") as f:
        return f.read()


# What a picture of ours cannot do without: where only FAF's file says it, the effect is not made for a game without FAF.
LOOK = ("Blendmode", "BlendMode", "Texture", "TextureName", "RampTexture", "TextureFramecount", "TextureStripcount")


def differences(ours, theirs, at=""):
    """{path: value} that turns theirs into ours; None: not to be said so (another shape), the whole value is ours to give."""
    if isinstance(ours, dict) and isinstance(theirs, dict) and ours.keys() == theirs.keys():
        pairs = [(k, v, theirs[k]) for k, v in ours.items()]
    elif isinstance(ours, list) and isinstance(theirs, list) and len(ours) == len(theirs):
        pairs = [(str(n), v, w) for n, (v, w) in enumerate(zip(ours, theirs), 1)]
    else:
        return None
    out = {}
    for k, v, w in pairs:
        if v != w:
            inner = differences(v, w, f"{at}{k}.") if isinstance(v, (dict, list)) else {at + k: as_json(v)}
            if inner is None and isinstance(ours, list):  # (a list's item is not given whole by its place: the list is)
                return None
            out.update({at + k: as_json(v)} if inner is None else inner)
    return out


def recipes(game, entries, inner):
    """(entries kept, {path: recipe}, problems) for the effect blueprints among `entries`; `inner(arc)` gives a file's path below
    the effects' folder, None for any other file."""
    kept, made, problems = [], {}, []
    for src, arc in entries:
        rel = inner(arc)
        if rel is None or not rel.lower().endswith(".bp"):
            kept.append((src, arc))
            continue
        base = "/effects/emitters/" + os.path.basename(rel).lower()
        text = game.effects["faf"].get(base) or game.effects["game"].get(base)
        if text is None:  # (no file of the game has this name: ours, and the check looks at it)
            kept.append((src, arc))
            continue
        try:
            kind, ours = read_blueprint(bytes_of(src))
            kind_, theirs = read_blueprint(text)
        except (NotPlain, UnicodeDecodeError, IndexError) as e:
            problems.append(f"{arc}: {e}")
            continue
        if kind != kind_:
            problems.append(f"{arc}: a {kind}, the game's {base} is a {kind_}")
            continue
        change = {}
        for k, v in ours.items():
            if k not in theirs or theirs[k] != v:
                inside = differences(v, theirs[k], k + ".") if k in theirs else None
                change.update({k: as_json(v)} if inside is None else inside)
        gone = sorted(k for k in theirs if k not in ours)
        if not change and not gone:  # (the game's own, word for word: the program takes that by itself)
            continue
        made[rel.replace("\\", "/")] = r = {"base": base, "set": change}
        if gone:
            r["unset"] = gone
        stock = game.effects["game"].get(base)
        if stock is not None and base in game.effects["faf"]:
            old = read_blueprint(stock)[1]
            if any(k in ours and k not in change and old.get(k) != ours[k] for k in LOOK):
                r["faf"] = True
    return kept, made, problems


def folders_without_source(credits, folders):
    """The picture folders no line of the effects' CREDITS.md names. A table stands below a heading that ends with the folder it is
    about ("## export/moho64/textures/particles/"); its first column holds a folder below that, or several with commas between
    (one without a "/" lies beside the one before it), in brackets what is in it. A folder named covers those below it; one with
    brackets only itself and what they name."""
    whole, itself, top = set(), set(), ""
    for line in credits.split("\n"):
        if line.startswith("#"):
            m = re.search(r"export/moho64/(\S*)", line)
            top = m[1].strip("/").lower() if m else ""
        cells = line.split("|")
        if len(cells) < 4 or not cells[2].strip().strip("-:"):
            continue
        above = top
        for m in re.finditer(r"([^,()]+)(?:\(([^)]*)\))?", cells[1]):
            name = m[1].strip(" *`/").lower()
            if not name or name == "folder":
                continue
            path = "/".join(p for p in ((top if "/" in name else above), name) if p)
            above = path.rpartition("/")[0]
            if m[2] is None:
                whole.add(path)
            else:
                itself.add(path)
                whole |= {f"{path}/{n.strip(' *`/').lower()}" for n in m[2].split(",") if n.strip()}
    return sorted(f for f in folders if f.lower() not in itself and not any(f"{f.lower()}/".startswith(n + "/") for n in whole))


def picture_recipes(folder, entries, inner):
    """(entries kept, the recipes for those left out, problems): the effects' pictures that <folder>/FROM_GAME.txt lists (a path
    below the export folder on each line, more behind a "|" or a blank) or <folder>/stock_pictures.json makes."""
    problems, listed = [], set()
    try:
        with open(os.path.join(folder, "FROM_GAME.txt"), encoding="utf-8-sig") as f:
            for line in f:
                words = line.split("|")[0].split()
                if words and not words[0].startswith("#"):
                    path = re.sub(r"^(.*export/moho64/|(\./|/)+)", "", words[0].replace("\\", "/").lower())
                    listed.add(path)
                    if not path.endswith(".dds"):
                        problems.append(f"FROM_GAME.txt: {words[0]}: not the path of a picture (.dds)")
    except OSError:
        return entries, {}, [f"no {folder}/FROM_GAME.txt: it names the pictures that begin with one of the game's own (an empty file: none)"]
    made = {}
    if os.path.isfile(os.path.join(folder, "stock_pictures.json")):
        with open(os.path.join(folder, "stock_pictures.json"), encoding="utf-8") as f:
            made = {k.lower(): v for k, v in json.load(f)["pictures"].items()}
    kept = []
    for src, arc in entries:
        rel = (inner(arc) or "").lower()
        if rel in listed and rel not in made:
            problems.append(f"{arc}: begins with a picture of the game's own, and stock_pictures.json does not say how to make it")
        elif rel not in made:
            kept.append((src, arc))
    every = {(inner(arc) or "").lower() for _, arc in entries}
    problems += [f"FROM_GAME.txt: {p}: no such picture in {folder}, and no recipe for it" for p in sorted(listed) if p not in every and p not in made]
    there = {(inner(arc) or "").lower() for _, arc in kept}
    for name, recipe in made.items():  # (pictures of our own that go into others: they must be in the pack)
        for ours in {v for step in recipe.get("steps", []) for v in step if isinstance(v, str) and v.lower().endswith(".dds")}:
            if ours.lower() not in there:
                problems.append(f"{name}: is made with our {ours}, which is not in the pack")
    return kept, made, problems


def check(game, entries):
    """What of `entries` is mostly the game's own: "path: 96 % of <the game's file>"."""
    bad = []
    for src, arc in entries:
        if os.path.splitext(arc)[1].lower() in PICTURES or arc.lower() in ALLOWED or FORMAT.fullmatch(arc.lower()):
            continue
        data = bytes_of(src)
        if data[:4] in (b"PK\x03\x04", b"PK\x05\x06") or data[:4] == b"Rar!" or data[:6] == b"7z\xbc\xaf\x27\x1c" or data[:2] == b"\x1f\x8b":
            bad.append(f"{arc}: an archive, which this check does not look into")
            continue
        if text_of(data[:4096]) is None:
            continue
        share, tell, name = game.nearest(data)
        if share > 0.7 or (share > 0.5 and tell > 0.5):
            bad.append(f"{arc}: {share:.0%} of its lines stand in {name}")
    return bad
