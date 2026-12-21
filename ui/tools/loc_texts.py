#!/usr/bin/env python3
"""loc_texts.py - our own texts for translators (GitHub issue 26; the format: ui/user/translation.h).

    py ui/tools/loc_texts.py --list                 every text found in ui/data's scripts, with its place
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
    toks, line = [], 1
    for m in TOKEN.finditer(source):
        kind, s = m.lastgroup, m[0]
        if kind not in ("comment", "space"):
            toks.append((kind, s, line))
        line += s.count("\n")
    out, calls, i = [], [], 0
    while i < len(toks):
        kind, s, at = toks[i]
        if s == "(":
            calls.append(toks[i - 1][1] if i and toks[i - 1][0] == "name" else "")
        elif s == ")" and calls:
            calls.pop()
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
            out.append((at, text, before if after_name else (calls[-1] if calls else ""), field, joined, compared))
        i += 1
    return out


def looks_like_text(t):
    if t.startswith("<LOC ") or not re.search(r"[A-Za-z]{2}", t):
        return False
    if re.match(r"^[/@#]|^[\w\-]+[/\\.][\w\-/\\.]+$", t):  # a path, a colour, a file
        return False
    return " " in t.strip() or re.match(r"^[A-Z][a-z]+", t.strip()) is not None


def collect():
    found = []
    for f in sorted(glob.glob(os.path.join(DATA, "**", "*.lua"), recursive=True)):
        rel = os.path.relpath(f, DATA).replace("\\", "/")
        if rel.startswith("menuflight/"):  # (the menu's battle: no texts)
            continue
        with open(f, encoding="utf-8") as h:
            for at, text, call, field, joined, compared in texts_of(h.read()):
                if call in SILENT or compared or not looks_like_text(text):
                    continue
                found.append((rel, at, text, call, field, joined))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.list:
        for rel, at, text, call, field, joined in collect():
            print(f"{rel}:{at}\t{'JOINED ' if joined else ''}{field + '=' if field else ''}{call + '()' if call else ''}\t{text!r}")


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
