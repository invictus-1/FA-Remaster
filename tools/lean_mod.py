#!/usr/bin/env python3
"""lean_mod.py <mod folder in> <mod folder out> [--check]: writes a copy of a mod whose functions hold the mod's own named
constants as literals. Made for M28's variant (mods/m28-variant): the same game, its scripts about 9 % less time a beat.
tools/build_zig.py writes the copy to <out>/mods/m28-variant, where the program looks first; the source folder is the one
to read and to change. The copy keeps every file header, the licence and the README (CC BY-NC-SA 4.0, see there).

A module of the mod (a file under lua/) that says once, at file level, `name = 'text'` or `name = 12`, and that no file
of the mod ever assigns again, is a constant (names that begin with ref or subref only, M28's own way to name its keys): every `Module.name` (through a file-level `local Module = import('...')`)
and, in its own file, every plain `name` INSIDE A FUNCTION becomes that literal, on the same line and column order. The
value is the same one the table look-up would give; code that runs while the files load is left alone (there a constant
may not be set yet).

It also leaves out, inside functions, what does nothing while the mod's debug and profiling switches are off, as they are
in a game: `if bDebugMessages == true then ... end` (without an else, in a function that turns bDebugMessages on only by
the global debug switch), that switch's own line, and the calls M28Profiler.FunctionProfiler(...). To debug the mod, play
the source folder, not this copy. Nothing else changes: not a line number, not a name, not an order.
"""
import hashlib, os, re, shutil, sys, time

TOK = re.compile(r'''(?P<c>--\[(?P<e1>=*)\[.*?\](?P=e1)\]|--[^\n]*|\#[^\n]*(?=\n))|(?P<s>\[(?P<e2>=*)\[.*?\](?P=e2)\]|'(?:\\.|[^'\\\n])*'|"(?:\\.|[^"\\\n])*")|(?P<n>0[xX][0-9a-fA-F]+|\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+(?:[eE][+-]?\d+)?)|(?P<i>[A-Za-z_]\w*)|(?P<o>\.\.\.|\.\.|==|~=|!=|<=|>=|.)|(?P<w>\s+)''', re.S)
SKIP = ('.idea', '.git', '.gitattributes', '.gitignore')   # an editor's and git's files: no part of the mod
OPEN = {'function', 'if', 'do', 'repeat'}          # `for` and `while` open with their `do`
BLOCKEND = {'end', 'until'}


def tokens(text):
    out, i = [], 0
    while i < len(text):
        m = TOK.match(text, i)
        k = m.lastgroup if m.lastgroup not in ('e1', 'e2') else ('c' if m.group('c') else 's')
        for g in 'csniow':
            if m.group(g) is not None: k = g
        if k == 'o' and m.group().isspace(): k = 'w'
        out.append((k, m.group())); i = m.end()
    return out


class File:
    def __init__(self, path, text):
        self.path, self.tok = path, tokens(text)
        assert ''.join(t for _, t in self.tok) == text, path
        self.code = [i for i, (k, _) in enumerate(self.tok) if k not in 'cw']   # indexes of the real tokens
        stack, self.depth, self.level = [], [], []                              # depth: functions around; level: blocks and brackets
        for i in self.code:
            k, t = self.tok[i]
            if k == 'i' and t in BLOCKEND or k == 'o' and t in ')}]':
                stack.pop()
            self.depth.append(sum(x == 'function' for x in stack)); self.level.append(len(stack))
            if k == 'i' and t in OPEN or k == 'o' and t in '({[':
                stack.append(t)
        assert not stack, (path, stack[:3])

    def at(self, j):
        return self.tok[self.code[j]] if 0 <= j < len(self.code) else ('', '')


GUARD = re.compile(r"if (M28Profiler \. )?bGlobalDebugOverride == true then bDebugMessages = true end")


def strip(f, tok):
    """Blanks the statements that do nothing with the switches off; gives how many."""
    n, code = len(f.code), f.code
    def text(j, q): return ' '.join(f.at(x)[1] for x in range(j, q + 1))
    def end_of(j):                                   # the `end` of the block that opens at j
        q = j + 1
        while f.level[q] != f.level[j]: q += 1
        return q
    def blank(j, q):
        for x in range(code[j], code[q] + 1):
            tok[x] = '\n' * f.tok[x][1].count('\n') if f.tok[x][0] in 'wsc' else ''
    count, j = 0, 0
    while j < n:
        if not (f.at(j)[1] == 'function' and f.depth[j] == 0): j += 1; continue
        last = end_of(j); guards, other = [], 0
        for x in range(j, last):                     # what may turn bDebugMessages on in this function
            if f.at(x)[1] == 'bDebugMessages' and f.at(x + 1)[1] == '=':
                if f.at(x + 2)[1] == 'false' and f.at(x + 3)[1] not in ('and', 'or', '=='): continue
                g = next((b for b in (x - 5, x - 7) if b > 0 and f.at(b)[1] == 'if'), None)
                if f.at(x + 3)[1] == 'end' and g and GUARD.fullmatch(text(g, x + 3)): guards.append((g, x + 3))
                else: other += 1
            elif f.at(x)[1] == 'bDebugMessages' and f.at(x + 1)[1] == ',' and f.at(x - 1)[1] in ('local', ',', '('): other += 1
        x = j
        while x < last:
            if not other and f.at(x)[1] == 'if' and text(x, x + 4) == 'if bDebugMessages == true then':
                q = end_of(x)
                if not any(f.at(y)[1] in ('else', 'elseif') and f.level[y] == f.level[x] + 1 for y in range(x, q)):
                    blank(x, q); count += 1; x = q + 1; continue
            if text(x, x + 3) == 'M28Profiler . FunctionProfiler (' and f.at(x - 1)[1] not in ('.', ':', '=', '(', ',', 'return', 'and', 'or', 'not', '==', '~=', '..'):
                q = x + 4
                while f.level[q] != f.level[x + 3]: q += 1
                if text(q, q) == ')': blank(x, q); count += 1; x = q + 1; continue
            x += 1
        if not other:
            for g, q in guards: blank(g, q); count += 1
        j = last + 1
    return count


def write_copy(src, dst, say=print):
    files = {}
    for d, dirs, names in os.walk(src):
        dirs[:] = [x for x in dirs if x not in SKIP]
        for n in names:
            if n.endswith('.lua'):
                p = os.path.join(d, n); rel = os.path.relpath(p, src).replace('\\', '/')
                with open(p, encoding='utf-8', errors='surrogateescape', newline='') as f: files[rel] = File(rel, f.read())
    modname = os.path.basename(os.path.normpath(src)).lower()
    consts, banned = {}, {r: set() for r in files}
    outside = set()   # names in any list assignment anywhere: no constant of any module
    alias = {}
    for rel, f in files.items():
        alias[rel] = {}
        n = len(f.code)
        for j in range(n):
            k, t = f.at(j)
            if k != 'i': continue
            # local X = import('/mods/<mod>/<file>')
            if t == 'local' and f.level[j] == 0 and f.at(j + 2)[1] == '=' and f.at(j + 3)[1] == 'import' and f.at(j + 5)[0] == 's':
                path = f.at(j + 5)[1][1:-1].lower(); pre = '/mods/' + modname + '/'
                if path.startswith(pre) and f.at(j + 7)[1] not in ('.', ':', '['):
                    hit = [r for r in files if r.lower() == path[len(pre):]]
                    if hit: alias[rel][f.at(j + 1)[1]] = hit[0]
    for rel, f in files.items():
        n = len(f.code); seen = {}; con = {}
        for j in range(n):
            k, t = f.at(j)
            if k != 'i': continue
            prev, nxt = f.at(j - 1)[1], f.at(j + 1)[1]
            if prev in ('.', ':'): continue
            if prev in ('local', 'function') or (prev == ',' and nxt in ('=', ',', 'in', ')')) or nxt == ',' and prev in ('(', 'for', ',') or nxt == 'in' or (prev == 'for'):
                # a declaration, a parameter, a loop variable, or possibly one: the plain name is not safe in this file
                if prev in ('local', 'for') or nxt == 'in' or prev == 'function': banned[rel].add(t)
            if nxt == '=' :
                seen[t] = seen.get(t, 0) + 1
                if f.level[j] == 0 and prev != 'local' and prev != ',':
                    v = j + 2; neg = f.at(v)[1] == '-'
                    if neg: v += 1
                    vk, vt = f.at(v)
                    ak, at = f.at(v + 1)
                    plain = ak in ('', 'i') and at not in ('and', 'or') or at == ';'
                    if vk in 'sn' and vk and plain and not (neg and vk == 's') and not vt.startswith('['):
                        con[t] = '(-' + vt + ')' if neg else vt
        # parameters and lists: any name inside a function's parameter list, or assigned in a list (a, b = ...)
        for j in range(n):
            if f.at(j)[1] == 'function':
                q = j + 1
                while f.at(q)[1] != '(': q += 1
                while f.at(q)[1] != ')':
                    if f.at(q)[0] == 'i': banned[rel].add(f.at(q)[1])
                    q += 1
            if f.at(j)[1] == 'local' or f.at(j)[1] == 'for':
                q = j + 1
                while f.at(q)[0] == 'i' and f.at(q)[1] != 'function' and f.at(q + 1)[1] == ',':
                    banned[rel].add(f.at(q)[1]); q += 2
                if f.at(q)[0] == 'i': banned[rel].add(f.at(q)[1])
            if f.at(j)[1] == ',' and f.at(j + 1)[0] == 'i' and f.at(j + 2)[1] == '=':   # a, b.c, d = ...: every name of the list
                q = j + 1
                while q >= 0 and (f.at(q)[0] == 'i' or f.at(q)[1] in (',', '.')): banned[rel].add(f.at(q)[1]); outside.add(f.at(q)[1]); q -= 1
        consts[rel] = {c: v for c, v in con.items() if seen[c] == 1 and c not in banned[rel] and re.match(r'(sub)?ref', c)}
    # an assignment from outside (Module.name = ..., also in a list) takes the name out
    for rel, f in files.items():
        for j in range(len(f.code)):
            k, t = f.at(j)
            if k == 'i' and t in alias[rel] and f.at(j - 1)[1] not in ('.', ':'):
                tgt = alias[rel][t]
                if f.at(j + 1)[1] == '.' and f.at(j + 3)[1] in ('=', ','):
                    if f.at(j + 3)[1] == '=' or f.level[j] == 0 or True:
                        if f.at(j + 3)[1] == '=': consts[tgt].pop(f.at(j + 2)[1], None)
                elif f.at(j + 1)[1] == '[':
                    say('note: %s indexes module %s by a value' % (rel, t))
    for rel in consts: consts[rel] = {c: v for c, v in consts[rel].items() if c not in outside}
    shutil.copytree(src, dst, dirs_exist_ok=False, ignore=shutil.ignore_patterns(*SKIP))
    total, dropped = {}, 0
    for rel, f in files.items():
        own, ali, done = consts[rel], alias[rel], 0
        bad = {a for a in ali if a in banned[rel] and sum(1 for j in range(len(f.code)) if f.at(j)[1] == a and f.at(j - 1)[1] in ('local', ',', '(', 'for')) > 1}
        tok = [t for _, t in f.tok]
        shadow = set()
        for j in range(len(f.code)):   # an alias declared again anywhere in the file (a local, a parameter): leave it alone
            if f.at(j)[1] in ali and f.at(j - 1)[1] == 'local' and f.level[j] > 0: shadow.add(f.at(j)[1])
        for j in range(len(f.code)):
            k, t = f.at(j)
            if k != 'i' or f.depth[j] == 0 or f.at(j - 1)[1] in ('.', ':'): continue
            if t in ali and t not in shadow and f.at(j + 1)[1] == '.' and f.at(j + 2)[0] == 'i':
                v = consts[ali[t]].get(f.at(j + 2)[1])
                if v is None or f.at(j + 3)[1] in ('=', '.', ':', '[', '('): continue
                a, b = f.code[j], f.code[j + 2]
                tok[a] = v
                for q in range(a + 1, b + 1): tok[q] = ''
                done += 1
            elif t in own and f.at(j + 1)[1] not in ('=', '.', ':', '[', '('):
                tok[f.code[j]] = v = own[t]; done += 1
        cut = strip(f, tok)
        dropped += cut
        done += cut
        for i, (_, t) in enumerate(f.tok):      # (a number right beside `..` would run into it: 1..x)
            if tok[i] is not t and tok[i][-1:].isdigit():
                q = next((tok[x] for x in range(i + 1, len(tok)) if tok[x]), ' ')
                if q[0] == '.' or q[0].isalnum() or q[0] == '_': tok[i] += ' '
                q = next((tok[x] for x in range(i - 1, -1, -1) if tok[x]), ' ')
                if q[-1] == '.': tok[i] = ' ' + tok[i]
        if done:
            with open(os.path.join(dst, rel), 'w', encoding='utf-8', errors='surrogateescape', newline='') as o: o.write(''.join(tok))
        if done or consts[rel]: total[rel] = (len(consts[rel]), done)
    for r, (c, d) in sorted(total.items()): say('%-40s %4d constants, %6d places changed' % (r, c, d))
    say('statements left out: %d' % dropped)
    say('all: %d constants, %d places changed' % (sum(c for c, _ in total.values()), sum(d for _, d in total.values())))


NOTE = 'LEAN_COPY.txt'   # in the copy: what it is, the files_key of its own files and the source_key it was made from (its last line)


def files_key(folder, h=None):
    """A hash of every file of a folder (name and content), but for what is not copied and the copy's own note."""
    h = h or hashlib.sha256()
    for d, dirs, names in os.walk(folder):   # (not sorted(os.walk()): that walks everything before a folder can be left out)
        dirs[:] = sorted(x for x in dirs if x not in SKIP)
        for n in sorted(x for x in names if x not in SKIP and x != NOTE):
            p = os.path.join(d, n)
            h.update(os.path.relpath(p, folder).replace('\\', '/').encode() + b'\0')
            with open(p, 'rb') as f: h.update(hashlib.sha256(f.read()).digest())
    return h.hexdigest()


def source_key(src):
    """A hash of every file of the mod and of this tool: the copy is made again when it changes."""
    with open(__file__, 'rb') as f: return files_key(src, hashlib.sha256(f.read()))


def key_of(dst):
    """The source_key a copy was made from; empty if it is none, or if one of its files is not as it was made."""
    try:
        with open(os.path.join(dst, NOTE), encoding='ascii') as f: words = f.read().split()
        return words[-1] if 'files' in words and words[words.index('files') + 1] == files_key(dst) else ''
    except (OSError, IndexError, ValueError): return ''


def move(a, b):
    """A rename that waits a few seconds for a virus scanner or the like to let go of a file (Windows)."""
    for k in range(20):
        try: return os.rename(a, b)
        except PermissionError:
            if k == 19: raise
            time.sleep(0.25)


def refresh(src, dst):
    """Makes the copy if it is missing or not of this source; True if it was made. It is written whole in <out>/new_mods and
    then moved to its place in <out>/mods, so a half-written one is never found; the one before goes to <out>/old_mods.
    Raises LeanError with a plain sentence if it cannot; the copy that was there is then still there."""
    dst = os.path.abspath(dst)
    if not os.path.isfile(os.path.join(src, 'mod_info.lua')): raise LeanError('%s is no mod' % src)
    if os.path.exists(os.path.join(src, NOTE)): raise LeanError('%s is a made copy, not the source' % src)
    if os.path.isdir(dst) and not os.path.isfile(os.path.join(dst, NOTE)): raise LeanError('%s is there and not a made copy: not touched' % dst)
    key = source_key(src)
    if key_of(dst) == key: return False
    stamp, name = '%s_%d' % (time.strftime('%Y%m%d_%H%M%S'), os.getpid()), os.path.basename(os.path.normpath(src))
    out = os.path.dirname(os.path.dirname(dst))
    work, old = os.path.join(out, 'new_mods', name + '_' + stamp), os.path.join(out, 'old_mods', name + '_until_' + stamp)
    try:
        for d in (os.path.dirname(dst), os.path.dirname(work), os.path.dirname(old)): os.makedirs(d, exist_ok=True)
        write_copy(src, work, say=lambda t: None)
        with open(os.path.join(work, NOTE), 'w', encoding='ascii', newline='\n') as f:
            f.write('This folder is made by a program (FA Remastered, tools/lean_mod.py) from mods/' + name + ' of\n'
                    'https://github.com/invictus-1/FA-Remaster: the same mod, with its named constants written as their values and\n'
                    'its switched-off debug lines left out, so that it runs faster. Read and change the mod there, not here.\n'
                    'The licence is the mod\'s own (LICENSE and README.md in this folder).\n'
                    'Its files ' + files_key(work) + '\n'
                    'Made from source ' + key + '\n')
        had = os.path.isdir(dst)
        if had: move(dst, old)
        try: move(work, dst)
        except OSError:
            if had: move(old, dst)
            raise
    except OSError as e:
        raise LeanError('the copy of %s was not made (%s); is a game running from %s?' % (name, e, out))
    return True


class LeanError(Exception):
    pass


if __name__ == '__main__':
    args = [x for x in sys.argv[1:] if x != '--check']
    if len(args) != 2: sys.exit(__doc__)
    if '--check' in sys.argv:     # is the copy there, of this source and as it was made?
        if key_of(args[1]) != source_key(args[0]): sys.exit('lean_mod: %s is not a copy of %s as it is now' % (args[1], args[0]))
        print('lean_mod: current')
    else:
        try: print('lean_mod: ' + ('wrote ' if refresh(*args) else 'current: ') + args[1])
        except LeanError as e: sys.exit('lean_mod: %s' % e)
