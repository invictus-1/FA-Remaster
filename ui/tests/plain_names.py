"""plain_names.py <Forged Alliance's folder>: every name our scripts take from the game's files exists without FAF.

Our hooks and windows (ui/data/hook, ui/data/lua) import the game's Lua files and use their functions. FAF's files have
more of them than the plain Steam ones; what is missing there is given by ui/data/plain. This reads our scripts, the
game's packed files and that folder, and names every file and function that none of them has. Exit 1 when there is one.
With FAF's folder as a second word also the names a hook takes from inside the file it is joined to (that file's own locals
and functions): those FAF's file has and the plain one has not.
A name may be left out on purpose: ALLOWED, each with its reason.
"""
import glob
import os
import re
import sys
import zipfile

ALLOWED_FILES = {
    "lua/ui/game/chat/chatcontroller.lua": "FAF's chat (savedgame.lua asks for it in a Part of its own)",
    "lua/ui/game/chat/chatmodel.lua": "the same",
    "lua/ui/game/reclaim.lua": "FAF's reclaim labels (the same)",
    "lua/version.lua": "FAF's version, asked for only where the file is there (gamemain.lua, a replay made with another one)",
}
ALLOWED_INSIDE = {
    ("lua/usermusic.lua", "currentMusic"): "asked for with FAF only; ui/data/plain tells the plain one's",
    ("lua/ui/dialogs/keybindings.lua", "CloseUI"): "the hook's own question whether this is FAF's dialog",
    ("lua/ui/lobby/lobby.lua", "GetPlayerDisplayName"): "only for a slot with our own AI, which needs FAF",
}
# hooks of files that only FAF has are never read without it
data = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data")


def scripts(root):
    for path in glob.glob(os.path.join(root, "**", "*.lua"), recursive=True):
        with open(path, encoding="utf-8") as f:
            yield os.path.relpath(path, root).replace("\\", "/"), f.read()


def bare(text):
    return re.sub(r"--[^\n]*", "", text)


def made(text):
    return set(re.findall(r"^\s*function\s+([A-Za-z_]\w*)", text, re.M)) | set(re.findall(r"^([A-Za-z_]\w*)\s*=", text, re.M))


def inside(text):
    """The names a file makes at its top: locals, functions, globals."""
    text = bare(re.sub(r"--\[\[.*?\]\]", "", text, flags=re.S))
    names = made(text) | set(re.findall(r"^local\s+function\s+(\w+)", text, re.M))
    for m in re.finditer(r"^local\s+(?!function)([\w ,]+?)\s*(?:=|$)", text, re.M):
        names |= {n.strip() for n in m[1].split(",")}
    return names


def taken_from_inside(game, faf):
    """Our hooks' uses of names that only FAF's file has at its top."""
    theirs, wrong = {}, 0
    for pack in glob.glob(os.path.join(faf, "gamedata", "*.nx2")):
        with zipfile.ZipFile(pack) as z:
            for name in z.namelist():
                if name.lower().endswith(".lua"):
                    theirs[name.lower()] = z.read(name).decode("latin-1").replace("\r", "")
    if "lua/version.lua" not in theirs:
        print("FAIL no FAF files in", faf)
        return 1
    for name, text in scripts(os.path.join(data, "hook")):
        key = name.lower()
        if key not in game or key not in theirs:
            continue
        code = re.sub(r"\"[^\"\n]*\"|'[^'\n]*'", "", bare(text))
        for n in sorted(inside(theirs[key]) - inside(game[key])):
            if re.search(r"(?<![\w.:])" + n + r"\b(?!\s*=[^=])", code) and not re.search(r"\blocal\s+" + n + r"\b|\(" + n + r"\)", code) \
                    and (key, n) not in ALLOWED_INSIDE:
                print("FAIL hook/" + name + " uses", n + ", which only FAF's file has")
                wrong += 1
    return wrong


def main():
    game = {}
    for pack in glob.glob(os.path.join(sys.argv[1], "gamedata", "*.scd")):
        with zipfile.ZipFile(pack) as z:
            for name in z.namelist():
                if name.lower().endswith(".lua"):
                    key = name.lower()
                    key = key[7:] if key.startswith("schook/") else key
                    game[key] = game.get(key, "") + "\n" + z.read(name).decode("latin-1").replace("\r", "")
    if not game:
        print("FAIL no packed files in", sys.argv[1])
        return 1
    for folder in ("plain/files", "plain/hook", "hook"):
        for name, text in scripts(os.path.join(data, folder)):
            key = name.lower()
            if key in game or folder == "plain/files":
                game[key] = game.get(key, "") + "\n" + text
            elif folder == "plain/hook":
                print("FAIL ui/data/plain/hook/" + name + ": the game has no such file, so this is never read")
                return 1
    missing, looked = {}, 0
    for folder in ("lua", "hook", "plain/hook", "plain/files"):
        for name, text in scripts(os.path.join(data, folder)):
            if folder == "hook" and name.lower() not in game:
                continue
            text, where = bare(text), folder + "/" + name
            uses = [(m[1], m[2]) for m in re.finditer(r"import\(\s*[\"'](/lua/[^\"']+)[\"']\s*\)\.([A-Za-z_]\w*)", text)]
            for m in re.finditer(r"\blocal\s+(\w+)\s*=\s*import\(\s*[\"'](/lua/[^\"']+)[\"']\s*\)(?!\s*\.)", text):
                uses.append((m[2], None))
                uses += [(m[2], n) for n in re.findall(r"(?<![\w.])" + m[1] + r"\.([A-Za-z_]\w*)", text)]
            for path, used in uses:
                if used == "lua":  # (a file's name in a text, "tabs.lua")
                    continue
                looked += 1
                key = path[1:].lower()
                if key in ALLOWED_FILES:
                    continue
                if key not in game:
                    missing.setdefault(path, set()).add(where)
                elif used and used not in made(game[key]):
                    missing.setdefault(path + " " + used, set()).add(where)
    for name, where in sorted(missing.items()):
        print("FAIL", name, "<-", ", ".join(sorted(where)))
    wrong = taken_from_inside(game, sys.argv[2]) if len(sys.argv) > 2 else 0
    print("plain_names: %d uses looked up, %d missing, %d taken from inside FAF's files" % (looked, len(missing), wrong))
    return 1 if missing or wrong else 0


if __name__ == "__main__":
    sys.exit(main())
