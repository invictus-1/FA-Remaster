#!/usr/bin/env python3
"""loc_texts.py - our own texts for translators (GitHub issue 26; the format: ui/user/translation.h).

    py ui/tools/loc_texts.py --list                 every text found in ui/data's scripts, with its place
    py ui/tools/loc_texts.py --loose                strings that look like texts but do not go through LOC as they are
    py ui/tools/loc_texts.py --template OUT.txt     a file to translate: each text with an empty `tr:`
    py ui/tools/loc_texts.py --update ui/data/loc/cn.txt   the texts of today, keeping the translations that still fit;
                                                    those whose English is gone go to the end, as notes

Only reads the scripts; a translation file is read as text, never run.
"""
import argparse, glob, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA = os.path.join(ROOT, "ui", "data")

TOKEN = re.compile(r'''
    (?P<comment>--\[\[.*?\]\]|--[^\n]*)
  | (?P<long>\[\[.*?\]\])
  | (?P<string>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
  | (?P<concat>\.\.\.?)
  | (?P<name>[A-Za-z_][A-Za-z_0-9]*)
  | (?P<number>\d[\w.]*)
  | (?P<space>\s+)
  | (?P<other>.)
''', re.S | re.X)

# Calls whose texts nobody but us reads, or that are no texts at all.
SILENT = {"LOG", "WARN", "SPEW", "error", "import", "ConExecute", "ConExecuteSave", "rawget", "GetPreference", "SetPreference",
          "doscript", "exists", "find", "gfind", "gsub", "SetFont", "PlaySound", "GetCommandLineArg", "UIFile", "SkinnableFile"}


def unquote(s):
    if s.startswith("[["):
        return s[2:-2]
    return re.sub(r'\\(\d{1,3}|.)', lambda m: {"n": "\n", "t": "\t"}.get(m[1], chr(int(m[1])) if m[1].isdigit() else m[1]), s[1:-1], flags=re.S)


def texts_of(source):
    """(line, text, the call it stands in or '', the field it is given to or '') for each string, literals joined by .. as one."""
    toks, line, tables = [], 1, set()
    for m in TOKEN.finditer(source):
        kind, s = m.lastgroup, m[0]
        if kind not in ("comment", "space"):
            toks.append((kind, s, line))
        elif "[texts]" in s:  # a table whose texts go through LOC where they are shown: the comment stands at its brace
            tables.add(len(toks) - 1 if toks and toks[-1][1] == "{" else len(toks))
        line += s.count("\n")
    out, calls, i, braces, table_at = [], [], 0, 0, None
    while i < len(toks):
        kind, s, at = toks[i]
        if s == "(":
            calls.append(toks[i - 1][1] if i and toks[i - 1][0] == "name" else "")
        elif s == ")" and calls:
            calls.pop()
        elif s == "{":
            braces += 1
            if i in tables:
                table_at = braces
        elif s == "}":
            if table_at == braces:
                table_at = None
            braces -= 1
        elif kind in ("string", "long"):
            field = toks[i - 2][1] if i > 1 and toks[i - 1][1] == "=" and toks[i - 2][0] == "name" else ""
            before = toks[i - 1][1] if i else ""
            after_name = toks[i - 1][0] == "name" and before not in ("return", "and", "or", "not", "then", "else", "in", "do")
            text = unquote(s)
            while i + 2 < len(toks) and toks[i + 1][1] == ".." and toks[i + 2][0] in ("string", "long"):
                text += unquote(toks[i + 2][1])
                i += 2
            joined = before == ".." or (i + 1 < len(toks) and toks[i + 1][1] == "..")
            compared = before in ("==", "~=") or (i > 1 and before == "=" and toks[i - 2][1] in ("=", "~")) or (
                i + 2 < len(toks) and toks[i + 1][1] in ("=", "~") and toks[i + 2][1] == "=")
            named = i > 2 and before == "=" and toks[i - 2][1] == "]"  # keyDescriptions['...'] = '...'
            call = before if after_name else (calls[-1] if calls else "")
            if (table_at or named and "keyDescriptions" in source) and looks_like_text(text):
                call = "LOC"
            out.append((at, text, call, field, joined, compared))
        i += 1
    return out


def looks_like_text(t):
    if t.startswith("<LOC ") or not re.search(r"[A-Za-z]{2}", t):
        return False
    if re.match(r"^[/@#]|^[\w\-]+[/\\.][\w\-/\\.]+$", t):  # a path, a colour, a file
        return False
    return " " in t.strip() or t != t.strip() or re.match(r"^[A-Z][a-z]+", t.strip()) is not None


# Where a text goes through LOC on its way to the screen: LOC itself, the game's helpers that call it, and the fields that
# such a helper is given. A text of ours anywhere else is written LOC("..."), or stands in a
# table marked with the comment [texts] whose reader calls LOC; --loose names those that are not.
LOC_CALLS = {"LOC", "LOCF", "CreateText", "CreateButton", "CreateButtonStd", "CreateButtonWithDropshadow", "QuickDialog", "ShowInfoDialog",
             "AddControlTooltipManual", "CreateInputDialog", "CreateMouseoverDisplay", "Header", "Section"}
LOC_FIELDS = {"title", "tip", "text", "label", "help", "description", "value_text", "value_help", "body"}
# Not for translators: the menu's battle, the lab's own tools; and of the news only what is written LOC (the list changes every day).
NOT_THEIRS = ("menuflight/", "lua/retest.lua", "lua/inspector.lua")
ONLY_LOC = ("lua/whatsnew.lua",)
NO_TEXT_FIELDS = {"key", "action", "sortby", "why", "Func", "prefKey", "remasterSeenKey"}


def program_texts():
    """Texts the renderer hands to our scripts, which show them through LOC: the parts of the graphics memory, the weathers."""
    rel = "render/world_picture.cpp"
    with open(os.path.join(ROOT, rel), encoding="utf-8") as h:
        parts = re.findall(r'\bpart\("\w+", "([^"]+)"', h.read())
    sky = "render/weather.cpp"
    with open(os.path.join(ROOT, sky), encoding="utf-8") as h:
        kinds = re.findall(r'"(\w+)"', re.search(r"WeatherKindName\(int kind\) \{.*?\};", h.read(), re.S)[0])
    assert kinds, sky + " no longer names the weathers as this tool reads them"
    assert parts, rel + " no longer names the memory's parts as this tool reads them"
    return [(rel, 0, t, True, "") for t in dict.fromkeys(parts)] + [(sky, 0, t.capitalize(), True, "") for t in kinds]


def collect():
    """[(file, line, text, reaches LOC as it is, what it stands in)]"""
    found = program_texts()
    for f in sorted(glob.glob(os.path.join(DATA, "**", "*.lua"), recursive=True)):
        rel = os.path.relpath(f, DATA).replace("\\", "/")
        if rel.startswith(NOT_THEIRS):
            continue
        with open(f, encoding="utf-8") as h:
            for at, text, call, field, joined, compared in texts_of(h.read()):
                marked = call == "LOC" or (field in LOC_FIELDS or call in LOC_CALLS and not field)
                if rel in ONLY_LOC and call != "LOC":
                    continue
                if re.fullmatch(r"/[\w/\-]+|[A-Za-z]+(_[A-Za-z]+)+", text):  # a picture's path, a sound's name
                    continue
                if call in SILENT or compared or field in NO_TEXT_FIELDS or text.startswith("<LOC ") or not re.search(r"[A-Za-z]{2}", text):
                    continue
                if not (marked and not joined) and (not looks_like_text(text) or re.fullmatch(r"([A-Z][a-z0-9]+){2,}", text)):
                    continue
                found.append((rel, at, text, marked and not joined, (field + "=" if field else "") + (call + "()" if call else "") + (" joined" if joined else "")))
    return found


def escape(t):
    return t.replace("\\", "\\\\").replace("\n", "\\n")


def read_translation(path):
    """{English, as the file writes it: translation} (those of the notes at its end too), the lines at the file's top that are
    notes, {English: the translator's own notes that stand before it}"""
    have, en, top, in_top, notes, waiting = {}, None, [], True, {}, []
    with open(path, encoding="utf-8-sig") as h:
        for line in h.read().split("\n"):
            line = line.rstrip("\r")
            if in_top and line.startswith("#"):
                top.append(line)
                continue
            in_top = False
            if line.startswith("# was "):  # a text that was gone: kept until its English comes back or the translator drops it
                line = line[len("# was "):]
            elif line.startswith("#"):
                if not line.startswith("# ----"):
                    waiting.append(line)
                continue
            if line.startswith("en:"):
                en = line[3:].removeprefix(" ")
                if waiting:
                    notes[en], waiting = waiting, []
            elif line.startswith("tr:") and en is not None:
                if line[3:].strip():
                    have.setdefault(en, line[3:].removeprefix(" "))
                en = None
    return have, top, notes


TOP = """# FA Remastered: our own texts, to translate. Text only; save the file as UTF-8.
# Each text has two lines: en: is the English as the game has it (leave it as it is), tr: is yours. An empty tr: shows the English.
# \\n is a line break. A per cent sign is the word for it or the wide \uff05. Keep %d, %s and %.1f as they are and in the same order; {words} stay as they are too, but may change places.
# The names of options should read the same wherever they come up.""".split("\n")


def write(path, have, top, notes):
    texts, gone = [], dict(have)
    for rel, at, text, marked, _ in collect():
        if marked:
            texts.append((rel, escape(text)))
    out, seen, part = list(top), set(), None
    for rel, en in texts:
        if en in seen:
            continue
        seen.add(en)
        if rel != part:
            part = rel
            out += ["", "# ---- " + rel]
        out += ["", *notes.pop(en, []), "en: " + en, ("tr: " + have[en]) if en in have else "tr:"]
        gone.pop(en, None)
    if gone:
        out += ["", "# ---- no longer in the game (notes only; the English may have changed: look above for its new form)"]
        for en, tr in gone.items():
            out += [*notes.pop(en, []), "# was en: " + en, "# was tr: " + tr]
    left = [line for lines in notes.values() for line in lines]
    if left:
        out += ["", "# ---- notes that stood before texts no longer in the game", *left]
    with open(path, "w", encoding="utf-8", newline="\n") as h:
        h.write("\n".join(out) + "\n")
    done = sum(1 for en in seen if en in have)
    print(f"{path}: {len(seen)} texts, {done} translated, {len(gone)} no longer in the game")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--loose", action="store_true", help="the strings that look like texts and do not reach LOC as they are")
    ap.add_argument("--template", metavar="FILE")
    ap.add_argument("--update", metavar="FILE")
    a = ap.parse_args()
    if a.list or a.loose:
        for rel, at, text, marked, where in collect():
            if marked != a.loose:
                print(f"{rel}:{at}\t{where}\t{text!r}")
    if a.template:
        if os.path.exists(a.template):
            sys.exit(f"{a.template} is there already: --update keeps what is in it")
        write(a.template, {}, TOP, {})
    if a.update:
        write(a.update, *read_translation(a.update))


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
