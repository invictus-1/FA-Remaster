#!/usr/bin/env python3
"""fapack.py - the art packs' client: gets our remastered maps and units into the program's folder, and checks them.

One file and Python's standard library (3.8 or newer), so that it can go to the player: packaging/linux/get-art.sh
starts it. ui/tools/package.py uses the same functions for its unpack, fetch and verify, and the Windows installer
copies their behaviour (ui/installer; docs/ui-answers.md has both formats field by field).

    python3 fapack.py get --into <the program's folder> [--from <folder | packs.json | address>]
                          [--full | --all | --only <name,...>] [--list] [--yes]
        Reads the list, says what it would take (each pack, its sizes, from where), asks, then gets and installs the
        packs one after the other. Started again it goes on where it stopped, and skips what is there already.
    python3 fapack.py check --into <the program's folder>
        Every file of the download and of the packs against its size and sha256.

What is checked: each part of a pack against the list's size and sha256, then the whole pack's sha256, and only then
is the pack opened; every path in it before anything is written (inside the packs' own folder, no "..", nothing
absolute, no links, no file twice); every file's sha256 before any file gets its name.
Exit codes: 0 done, 1 not done (the answer was no, a wrong call, or `check` found something), 2 the list is
unreadable, 3 a part failed, 4 no space, 5 a pack failed its checks, 130 stopped.
"""
import argparse, bisect, datetime, hashlib, http.client, json, os, re, shutil, signal, sys, time, urllib.parse, zipfile, zlib

PREFIX = "package: "  # (what each line begins with; `get` and `check` speak to the player, without it)


CHUNK = 4 * 1024 * 1024  # (the size of each read and write while copying, packing and hashing)
# The kinds of art pack and the folder each one's files go under in the installed folder.
KINDS = {"maps": "maps", "units": "units", "units-faf": "units-faf", "units-mods": "units-mods"}


def say(text):
    print(PREFIX + text, flush=True)


def fail(text):
    sys.exit(PREFIX + "REFUSED: " + text)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(CHUNK)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def now_text():
    # (the PC's clock, as every date the lab writes)
    return datetime.datetime.now().astimezone().strftime("%Y-%m-%d %H:%M %z")


def walk_all(top):
    """Every file below a folder (nothing skipped), relative with "/", sorted."""
    found = []
    for base, dirs, files in os.walk(top):
        dirs.sort()
        for name in sorted(files):
            found.append(os.path.relpath(os.path.join(base, name), top).replace(os.sep, "/"))
    return found


def read_mods_json(path):
    if not path or not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


FORMAT1, FORMAT2 = "fapack 1", "fapack 2"
FORMATS = (FORMAT1, FORMAT2)
FILTERS = ("t16", "t8", "bc7m")
DDS_HEADERS = (128, 148)  # (a DDS header: 128 bytes, or 148 with the DX10 extension)
HD_SUFFIX = ".fatop"    # (an hd pack's entry: <the file's path>.fatop = the file's header and its top level)
GROUPS = ("", "hd", "ultra")
BC7_MODE = bytes((8 if v == 0 else (v & -v).bit_length() - 1) for v in range(256))
RUNS = re.compile(rb"(.)\1*", re.S)


def untranspose(data, bs):
    n = len(data) // bs
    out = bytearray(len(data))
    for i in range(bs):
        out[i::bs] = data[i * n:(i + 1) * n]
    return out


def bc7m_inverse(t, n):
    b0 = t[:n]
    modes = b0.translate(BC7_MODE)
    pos, groups = n, [None] * 9
    for m in range(9):
        k = modes.count(m)
        if k:
            groups[m] = memoryview(untranspose(t[pos:pos + 15 * k], 15))
            pos += 15 * k
    if pos != len(t):
        raise ValueError("bc7m: the groups do not add up to the data")
    at, pieces = [0] * 9, []
    for r in RUNS.finditer(modes):
        s, e = r.span()
        m, ln = modes[s], (e - s) * 15
        pieces.append(groups[m][at[m]:at[m] + ln])
        at[m] += ln
    rest = b"".join(pieces)
    out = bytearray(n * 16)
    out[0::16] = b0
    for j in range(15):
        out[j + 1::16] = rest[j::15]
    return out


def unfilter_body(name, body):
    """The inverse of filter_body: the standard library alone (unpack, fetch, verify and the installer's reference)."""
    if name not in FILTERS:
        raise ValueError(f"unknown filter {name!r}")
    bs = 8 if name == "t8" else 16
    n = len(body) // bs
    whole, tail = body[:n * bs], body[n * bs:]
    out = bc7m_inverse(whole, n) if name == "bc7m" else untranspose(whole, bs)
    out += tail
    return out


def unfilter_entry(entry, name, header):
    """A filtered entry's bytes back to the file: the header as it is, the rest unfiltered."""
    return bytes(entry[:header]) + bytes(unfilter_body(name, entry[header:]))


def safe_name(name, root):
    """Whether a name in a pack may be extracted: below the kind's own folder, "/" only, no "..", no absolute path,
    no drive letter or stream (":"), no empty part."""
    if "\\" in name or ":" in name or name.startswith("/") or "\0" in name:
        return False
    parts = name.split("/")
    if parts[-1] == "":
        parts = parts[:-1]  # (a folder's own entry)
    if any(p in ("", ".", "..") for p in parts):
        return False
    return parts[0] == root and len(parts) >= 2


def cmd_unpack(a):
    """One pack or several, in the order given (a base pack and then its hd pack: the originals)."""
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    for pack in a.pack:
        t0 = time.time()
        try:
            z = zipfile.ZipFile(pack)
        except (OSError, zipfile.BadZipFile) as e:
            fail(f"{pack} is not a pack: {e}")
        try:
            with z:
                n, nbytes, rec = install_zip(z, into, pack, None, None, None)
        except FetchError as e:
            fail(str(e))
        dt = time.time() - t0
        size = os.path.getsize(pack)
        say(f"unpacked {pack} into {into}: {n} files, {nbytes / 1e6:.1f} MB written, {dt:.1f} s, {nbytes / 1e6 / max(dt, 1e-3):.0f} "
            f"MB/s written ({size / 1e6 / max(dt, 1e-3):.0f} MB/s of pack); packs/{rec['name']}.json"
            + (f", textures {rec['textures']}" if rec.get("textures") else ""))


def cmd_verify(a):
    """The folder against manifest.json (when there is one) and every packs/*.json: missing, changed, not listed; and
    the textures' state: a base pack's reduced files "standard" or "full", agreeing with the hd pack's record."""
    top = os.path.abspath(a.folder)
    man_path = os.path.join(top, "manifest.json")
    packs = os.path.join(top, "packs")
    lists = []
    if os.path.isfile(man_path):
        with open(man_path, encoding="utf-8") as f:
            lists.append(("manifest.json", json.load(f)["files"]))
    elif not os.path.isdir(packs):
        fail(f"no manifest.json and no packs/ in {top}")
    else:
        say(f"no manifest.json in {top}: the packs' records only")
    records = {}
    if os.path.isdir(packs):
        for n in sorted(os.listdir(packs)):
            if n.lower().endswith(".json") and os.path.isfile(os.path.join(packs, n)):
                with open(os.path.join(packs, n), encoding="utf-8") as f:
                    r = json.load(f)
                records[n[:-5]] = r
                lists.append(("packs/" + n, r.get("files", [])))  # (an hd pack's rebuilt files: in its base's record)
    # (install.cfg, setup.json, uninstall.exe: the installer's own files; choices.cfg: packaging/linux/install.sh's)
    known = {"manifest.json", "install.cfg", "setup.json", "uninstall.exe", "choices.cfg", "units-mods/MODS.json"} | {"packs/" + n for n in (os.listdir(packs) if os.path.isdir(packs) else [])}
    listed = {}
    missing, changed, states = [], [], []
    for source, files in lists:
        for e in files:
            listed[e["path"].lower()] = source
            p = os.path.join(top, *e["path"].split("/"))
            if not os.path.isfile(p):
                missing.append((e["path"], source))
            elif os.path.getsize(p) != e["bytes"] or sha256_of(p) != e["sha256"]:
                changed.append((e["path"], source))
    problems = []
    for name, r in records.items():
        reduced = [e for e in r.get("files", []) if "reduced" in e]
        if reduced:
            full = sum(1 for e in reduced if e.get("state") == "full")
            state = r.get("textures")
            want = "full" if full == len(reduced) else "standard" if full == 0 else "mixed"
            states.append(f"{name}: textures {state} ({len(reduced) - full} standard, {full} full)")
            if state != want:
                problems.append(f"{name}: its record says textures {state}, its files are {want}")
            hd = r.get("hd_pack", "")
            if state == "full" and hd not in records:
                problems.append(f"{name}: textures full, but no record of its hd pack {hd}")
        if r.get("group") == "hd":
            b = records.get(r.get("base", ""))
            if not b or b.get("textures") != "full" or b.get("hd_installed") != name:
                problems.append(f"{name}: the hd pack's record is there, but its base {r.get('base')} is not full by it "
                                "(the base installed again since: install the hd pack again)")
    extra = [rel for rel in walk_all(top) if rel.lower() not in listed and rel not in known]
    count = sum(len(f) for _, f in lists)
    say(f"verify {top}: {count} files listed ({', '.join(f'{s} {len(f)}' for s, f in lists)}); "
        f"missing {len(missing)}, changed {len(changed)}, not listed {len(extra)}, records disagreeing {len(problems)}")
    for t in states:
        say("  " + t)
    for p, s in missing[:20]:
        say(f"  missing  {p} ({s})")
    for p, s in changed[:20]:
        say(f"  changed  {p} ({s})")
    for p in extra[:20]:
        say(f"  not listed  {p}")
    for t in problems:
        say(f"  record  {t}")
    sys.exit(1 if missing or changed or extra or problems else 0)


LIST_NAME = "packs.json"
LIST_FORMAT = "fapack-list 1"
RELEASE_MAX_FILES = 1000             # (GitHub: files of one release)
RELEASE_MAX_BYTES = 2 * 1024 ** 3    # (GitHub: each file must be smaller; 2147483648 bytes itself is too large)
PACK_NAME = re.compile(r"[A-Za-z0-9._ -]{1,80}")              # (pack.json's name: unpack's rule; packs/<name>.json)
PART_FILE = re.compile(r"([A-Za-z0-9][A-Za-z0-9._-]{0,79})\.fapack\.(\d{3})")
SHA256_TEXT = re.compile(r"[0-9a-f]{64}")


def pack_name_ok(name):
    return bool(PACK_NAME.fullmatch(name)) and name.strip(" .") == name


EXIT_LIST, EXIT_PART, EXIT_SPACE, EXIT_PACK = 2, 3, 4, 5
RETRIES = 5          # (attempts after the first one, for a broken connection or a server's 5xx; waits 1, 2, 4, 8, 16 s)
TIMEOUT = 60         # (seconds without a byte before a connection counts as broken)
REDIRECTS = 10
LIST_MAX_BYTES = 16 * 1024 * 1024
USER_AGENT = "FA-Remastered-fetch/1"


class FetchError(Exception):
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code


class Broken(Exception):
    """A connection that broke, or a server's 5xx: tried again after a wait."""


def retry_wait():
    # (PACKAGE_FETCH_RETRY_WAIT: the first wait in seconds; a test hook, so that a test of five failures is not 31 s)
    try:
        return float(os.environ.get("PACKAGE_FETCH_RETRY_WAIT", "1"))
    except ValueError:
        return 1.0


def is_url(text):
    return urllib.parse.urlsplit(text).scheme.lower() in ("http", "https")


def http_open(url, start):
    """GET url (with Range: bytes=<start>- when start > 0), following redirects (301, 302, 303, 307, 308) by hand
    with the SAME headers, so that the Range survives GitHub's 302 to its storage host. Returns (response,
    connection, the address that answered)."""
    for _ in range(REDIRECTS + 1):
        u = urllib.parse.urlsplit(url)
        if u.scheme.lower() not in ("http", "https") or not u.hostname:
            raise FetchError(EXIT_PART, f"not an http or https address: {url}")
        conn_type = http.client.HTTPSConnection if u.scheme.lower() == "https" else http.client.HTTPConnection
        conn = conn_type(u.hostname, u.port, timeout=TIMEOUT)
        headers = {"User-Agent": USER_AGENT, "Accept-Encoding": "identity"}
        if start > 0:
            headers["Range"] = f"bytes={start}-"
        try:
            conn.request("GET", (u.path or "/") + ("?" + u.query if u.query else ""), headers=headers)
            r = conn.getresponse()
        except (OSError, http.client.HTTPException) as e:
            conn.close()
            raise Broken(f"{type(e).__name__}: {e}")
        if r.status in (301, 302, 303, 307, 308):
            loc = r.getheader("Location")
            r.read()
            conn.close()
            if not loc:
                raise FetchError(EXIT_PART, f"{url}: a redirect ({r.status}) without a Location")
            url = urllib.parse.urljoin(url, loc)
            continue
        return r, conn, url
    raise FetchError(EXIT_PART, f"more than {REDIRECTS} redirects from {url}")


def fetch_list(src):
    """The list (http, https or a local file) and the address its relative part addresses resolve against: the one
    ASKED for, not where a redirect led (GitHub's storage address of packs.json is not where the parts are)."""
    if is_url(src):
        wait, tries = retry_wait(), 0
        while True:
            try:
                r, conn, _ = http_open(src, 0)
                try:
                    if r.status in (500, 502, 503, 504, 429):
                        raise Broken(f"the server answered {r.status} {r.reason}")
                    if r.status != 200:
                        raise FetchError(EXIT_LIST, f"the list {src}: the server answered {r.status} {r.reason}")
                    body = r.read(LIST_MAX_BYTES + 1)
                finally:
                    conn.close()
                break
            except (Broken, OSError, http.client.HTTPException) as e:
                tries += 1
                if tries > RETRIES:
                    raise FetchError(EXIT_LIST, f"the list {src}: {e} ({tries} attempts)")
                say(f"the list: {e}; again in {wait:.1f} s")
                time.sleep(wait)
                wait *= 2
        base = src
    else:
        base = os.path.abspath(src)
        try:
            with open(base, "rb") as f:
                body = f.read(LIST_MAX_BYTES + 1)
        except OSError as e:
            raise FetchError(EXIT_LIST, f"the list {base}: {e}")
    if len(body) > LIST_MAX_BYTES:
        raise FetchError(EXIT_LIST, f"the list {src} is larger than {LIST_MAX_BYTES} bytes")
    try:
        doc = json.loads(body.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as e:
        raise FetchError(EXIT_LIST, f"the list {src} is not JSON: {e}")
    check_list(doc, src)
    return doc, base


def check_list(doc, src):
    """Everything fetch relies on in a list, before anything is downloaded; fields it does not know are ignored."""
    def bad(text):
        raise FetchError(EXIT_LIST, f"the list {src}: {text}")
    if not isinstance(doc, dict) or doc.get("format") != LIST_FORMAT:
        bad(f"format is not {LIST_FORMAT!r}")
    packs = doc.get("packs")
    if not isinstance(packs, list):
        bad("no packs")
    seen, part_names = set(), set()
    for p in packs:
        if not isinstance(p, dict) or not isinstance(p.get("name"), str) or not pack_name_ok(p["name"]):
            bad(f"a pack's name cannot be a file name: {p.get('name') if isinstance(p, dict) else p!r}")
        n = p["name"]
        if n in seen:
            bad(f"two packs are named {n}")
        seen.add(n)
        if p.get("kind") not in KINDS:
            bad(f"{n}: kind {p.get('kind')!r} is not one this script knows")
        for k in ("bytes", "installed_bytes", "file_count"):
            if not isinstance(p.get(k), int) or isinstance(p.get(k), bool) or p[k] < 0:
                bad(f"{n}: {k} is not a whole number")
        if not SHA256_TEXT.fullmatch(str(p.get("sha256", ""))):
            bad(f"{n}: sha256 is not 64 hex digits")
        if not isinstance(p.get("requires", []), list) or not all(isinstance(r, str) for r in p.get("requires", [])):
            bad(f"{n}: requires is not a list of names")
        if p.get("group", "") not in GROUPS:
            bad(f"{n}: group {p.get('group')!r} is not one this script knows")
        if not isinstance(p.get("base", ""), str) or (p.get("group") == "hd" and not p.get("base")):
            bad(f"{n}: base is not a pack's name (an hd pack names its base)")
        if p.get("base") and p["base"] not in p.get("requires", []):
            bad(f"{n}: its base {p['base']} is not among its requires")
        parts = p.get("parts")
        if not isinstance(parts, list) or not parts:
            bad(f"{n}: no parts")
        total, stem = 0, None
        for i, q in enumerate(parts, 1):
            # (a part's name is a file name of the download folder: checked, so that no list writes outside it)
            m = PART_FILE.fullmatch(str(q.get("name", ""))) if isinstance(q, dict) else None
            if not m or int(m.group(2)) != i or (stem is not None and m.group(1) != stem):
                bad(f"{n}: part {i} is not named <name>.fapack.{i:03d} (with the same <name> as its other parts)")
            stem = m.group(1)
            if q["name"].lower() in part_names:
                bad(f"{q['name']}: named twice in the list")
            part_names.add(q["name"].lower())
            if not isinstance(q.get("bytes"), int) or isinstance(q.get("bytes"), bool) or not 0 < q["bytes"] < RELEASE_MAX_BYTES:
                bad(f"{q['name']}: bytes is not a size from 1 to {RELEASE_MAX_BYTES - 1}")
            if not SHA256_TEXT.fullmatch(str(q.get("sha256", ""))):
                bad(f"{q['name']}: sha256 is not 64 hex digits")
            if not isinstance(q.get("url"), str) or not q["url"]:
                bad(f"{q['name']}: no url")
            total += q["bytes"]
        if total != p["bytes"]:
            bad(f"{n}: its parts hold {total} bytes, the pack {p['bytes']}")


def part_source(base, url):
    """Where a part is: an absolute http(s) address as it is; a relative one against the list's own address (or the
    list file's folder, for a list read from disk)."""
    if is_url(url):
        return url
    if is_url(base):
        return urllib.parse.urljoin(base, url)
    if urllib.parse.urlsplit(url).scheme:
        raise FetchError(EXIT_LIST, f"a part's address is neither http(s) nor relative: {url}")
    return os.path.join(os.path.dirname(base), *urllib.parse.unquote(url).split("/"))


class Progress:
    def __init__(self, total):
        self.total, self.done, self.t0, self.last = total, 0, time.time(), time.time()

    def add(self, n, part, have, size):
        self.done += n
        if time.time() - self.last >= 2:
            self.last = time.time()
            say(f"  {part}: {have / 1e6:.1f} of {size / 1e6:.1f} MB; this pack {self.done / 1e6:.0f} of {self.total / 1e6:.0f} MB "
                f"to download, {self.done / 1e6 / (self.last - self.t0):.1f} MB/s")


def fetch_once(src, partial, size, name, prog):
    """One request for the rest of a part: appended to <part>.partial. Returns "done" when the partial holds `size`
    bytes (or more, which the check then finds wrong), "restart" when it must start again from zero; raises Broken
    for what is tried again, FetchError for what is not."""
    have = os.path.getsize(partial) if os.path.isfile(partial) else 0
    r, conn, where = http_open(src, have)
    try:
        if r.status == 416:  # (the range asked for is past the server's end)
            m = re.fullmatch(r"bytes \*/(\d+)", (r.getheader("Content-Range") or "").strip())
            if have == size and m and int(m.group(1)) == size:
                return "done"  # (all of it was already here: the check decides)
            say(f"  {name}: the server answered 416 to bytes={have}- (its size {m.group(1) if m else 'not given'}): from zero")
            return "restart"
        if r.status in (500, 502, 503, 504, 429):
            raise Broken(f"the server answered {r.status} {r.reason}")
        if r.status not in (200, 206):
            raise FetchError(EXIT_PART, f"{name}: the server answered {r.status} {r.reason} ({where})")
        if r.status == 206:
            m = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+|\*)", (r.getheader("Content-Range") or "").strip())
            if not m or int(m.group(1)) != have:
                raise FetchError(EXIT_PART, f"{name}: the server sent the range {r.getheader('Content-Range')!r}, asked bytes={have}-")
            mode = "ab"
        else:  # (200: the whole part, from a server that ignores Range; the bytes already here are written again)
            if have:
                say(f"  {name}: the server sent the whole part (no Range support): starting it again from zero")
            mode, have = "wb", 0
        with open(partial, mode) as w:
            while have < size:
                b = r.read(min(CHUNK, size - have))
                if not b:
                    break
                w.write(b)
                have += len(b)
                prog.add(len(b), name, have, size)
        if have < size:
            raise Broken(f"the connection broke at {have} of {size} bytes")
        return "done"
    except (OSError, http.client.HTTPException) as e:
        raise Broken(f"{type(e).__name__}: {e} (at {os.path.getsize(partial) if os.path.isfile(partial) else 0} of {size} bytes)")
    finally:
        conn.close()


def fetch_bytes(src, partial, size, name, prog):
    """A part's bytes into <part>.partial, resuming what is there; a broken connection or a 5xx tried again RETRIES
    times with a growing wait, each time resuming where the partial ends."""
    wait, tries, restarts = retry_wait(), 0, 0
    while True:
        if os.path.isfile(partial) and os.path.getsize(partial) > size:
            open(partial, "wb").close()  # (longer than the part: our own download, wrong; from zero)
        try:
            if fetch_once(src, partial, size, name, prog) == "done":
                return
            restarts += 1
            if restarts > 2:
                raise FetchError(EXIT_PART, f"{name}: the server's size is not the list's ({restarts} tries)")
            open(partial, "wb").close()
        except Broken as e:
            tries += 1
            if tries > RETRIES:
                raise FetchError(EXIT_PART, f"{name}: {e}; gave up after {tries} attempts")
            say(f"  {name}: {e}; again in {wait:.1f} s (attempt {tries + 1} of {RETRIES + 1}), resuming")
            time.sleep(wait)
            wait *= 2


def hash_part(path, size, sha, whole):
    """Whether a part file has the list's size and sha256; if it has, `whole` (the pack's sha256 so far) with the part
    fed in, else None."""
    if os.path.getsize(path) != size:
        return None
    w = whole.copy()
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(CHUNK)
            if not b:
                break
            h.update(b)
            w.update(b)
    return w if h.hexdigest() == sha else None


def get_part(q, src, work, whole, prog):
    """One part, downloaded (or found already downloaded), checked, and renamed from .partial to its name. A part
    that is wrong is downloaded again ONCE from zero; wrong again, it is an error naming it, and its .partial removed
    (this command's own download). A part of a list read from disk is checked and read where it lies, not copied.
    Returns the pack's sha256 so far with this part in, and the part's file."""
    if not is_url(src):
        try:
            size = os.path.getsize(src)
            w = hash_part(src, q["bytes"], q["sha256"], whole)
        except OSError as e:
            raise FetchError(EXIT_PART, f"{q['name']}: {e}")
        if not w:
            raise FetchError(EXIT_PART, f"{q['name']}: {src} is not the list's (size {size}, the list's {q['bytes']}, or its "
                                        f"sha256): not installed")
        return w, src
    final = os.path.join(work, q["name"])
    partial = final + ".partial"
    if os.path.isfile(final):
        w = hash_part(final, q["bytes"], q["sha256"], whole)
        if w:
            say(f"  {q['name']}: already downloaded and right")
            return w, final
        say(f"  {q['name']}: the copy already downloaded is wrong: downloading it again")
        os.replace(final, partial)
        open(partial, "wb").close()
    wrong = 0
    while True:
        fetch_bytes(src, partial, q["bytes"], q["name"], prog)
        w = hash_part(partial, q["bytes"], q["sha256"], whole)
        if w:
            os.replace(partial, final)
            return w, final
        wrong += 1
        got = os.path.getsize(partial)
        if wrong >= 2:
            os.remove(partial)
            raise FetchError(EXIT_PART, f"{q['name']}: wrong twice (size {got}, the list's {q['bytes']}; sha256 not the "
                                        f"list's): not installed; its download removed")
        say(f"  {q['name']}: size {got} or sha256 not the list's: downloading it again from zero (once)")
        open(partial, "wb").close()


class PartsReader:
    """A pack's parts read as one file (read, seek, tell): zipfile.ZipFile takes it, so the pack is read across its
    parts and never joined into a second full copy."""

    def __init__(self, paths):
        self.paths = list(paths)
        self.sizes = [os.path.getsize(p) for p in self.paths]
        self.starts, t = [], 0
        for s in self.sizes:
            self.starts.append(t)
            t += s
        self.size, self.pos, self.f, self.fi = t, 0, None, -1

    def seekable(self):
        return True

    def readable(self):
        return True

    def writable(self):
        return False

    def tell(self):
        return self.pos

    def seek(self, offset, whence=0):
        p = offset if whence == 0 else self.pos + offset if whence == 1 else self.size + offset
        if p < 0:
            raise OSError("a seek before the start of the pack")
        self.pos = p
        return p

    def read(self, n=-1):
        if n is None or n < 0:
            n = self.size - self.pos
        out = []
        while n > 0 and self.pos < self.size:
            i = bisect.bisect_right(self.starts, self.pos) - 1
            if i != self.fi:
                if self.f:
                    self.f.close()
                self.f, self.fi = open(self.paths[i], "rb"), i
            off = self.pos - self.starts[i]
            self.f.seek(off)
            b = self.f.read(min(n, self.sizes[i] - off))
            if not b:
                raise OSError(f"{self.paths[i]} is shorter than it was")
            out.append(b)
            self.pos += len(b)
            n -= len(b)
        return b"".join(out)

    def flush(self):
        pass

    def close(self):
        if self.f:
            self.f.close()
        self.f, self.fi = None, -1


def install_from_parts(part_paths, into, name, kind, pack_sha256):
    """Installs a pack read across its parts (fetch): install_zip over PartsReader. Returns (files, bytes)."""
    reader = PartsReader(part_paths)
    try:
        try:
            z = zipfile.ZipFile(reader)
        except (zipfile.BadZipFile, OSError) as e:
            raise FetchError(EXIT_PACK, f"{name}: not a zip across its parts ({e}): nothing installed")
        with z:
            n, nbytes, _ = install_zip(z, into, name, name, kind, pack_sha256)
    finally:
        reader.close()
    return n, nbytes


def int_ok(v):
    return isinstance(v, int) and not isinstance(v, bool) and v >= 0


def make_dirs(folder, made):
    """os.makedirs that remembers the folders it made (deepest last), so that a failed install removes them again."""
    todo = []
    while folder and not os.path.isdir(folder):
        todo.append(folder)
        parent = os.path.dirname(folder)
        if parent == folder:
            break
        folder = parent
    for d in reversed(todo):
        os.mkdir(d)
        made.append(d)


def undo(temps, made):
    """A failed install: this run's own .fapart files removed, then the folders it made, if empty."""
    for t in temps:
        if os.path.isfile(t):
            os.remove(t)
    for d in reversed(made):
        try:
            os.rmdir(d)
        except OSError:
            pass


def write_record(into, name, record):
    os.makedirs(os.path.join(into, "packs"), exist_ok=True)
    p = os.path.join(into, "packs", name + ".json")
    with open(p + ".new", "w", encoding="utf-8", newline="\n") as f:
        json.dump(record, f, indent=1)
    os.replace(p + ".new", p)


def install_zip(z, into, label, name_want, kind_want, pack_sha256):
    """Installs one pack ("fapack 1" or "fapack 2") from an open zip: the installer's reference (unpack and fetch).

    First every check that needs no file's bytes: pack.json (format, kind, root, name; for fetch the list's name and
    kind), every listed path below the kind's folder and inside `into`, no path twice (also not by case), the zip's
    entries exactly the listed files that are not copies, each entry's size, the fields of format 2 (a filter known
    and its header 128 or 148 bytes and no longer than the file, a copy_of naming a file of the pack that has bytes of
    its own and the same size and sha256). Then each file is written to <file>.fapart: inflated (zipfile checks the
    CRC), unfiltered, its size and sha256 checked; copies are copied from their file's .fapart. Any failure removes
    this run's .fapart files and raises FetchError: nothing installed. When all are written they are renamed into
    place, and the record packs/<name>.json is written last. An hd pack (group "hd") goes to install_hd.
    Returns (files, bytes written, the record)."""
    def bad(text):
        raise FetchError(EXIT_PACK, f"{label}: {text}: nothing installed")
    try:
        info = json.loads(z.read("pack.json"))
        listing = json.loads(z.read("pack-files.json"))
    except (KeyError, ValueError, zipfile.BadZipFile, OSError, zlib.error, EOFError) as e:
        bad(f"not a pack ({e})")
    if not isinstance(info, dict) or not isinstance(listing, dict):
        bad("pack.json or pack-files.json is not an object")
    fmt = info.get("format")
    if fmt not in FORMATS or info.get("kind") not in KINDS or info.get("root") != KINDS[info["kind"]]:
        bad(f"pack.json is not one this script knows ({fmt}, {info.get('kind')}, {info.get('root')})")
    name = str(info.get("name", ""))
    if not pack_name_ok(name):
        bad(f"its name {name!r} cannot be a file name")
    if name_want is not None and (name != name_want or info["kind"] != kind_want):
        bad(f"pack.json names {name} ({info['kind']}), the list {name_want} ({kind_want})")
    group = info.get("group", "") if fmt == FORMAT2 else ""
    if group not in GROUPS:
        bad(f"group {group!r} is not one this script knows")
    root = info["root"]
    files = listing.get("files")
    if not isinstance(files, list):
        bad("pack-files.json has no list of files")
    by, seen = {}, set()
    for f in files:
        if not isinstance(f, dict) or not isinstance(f.get("path"), str):
            bad("a file of pack-files.json has no path")
        p = f["path"]
        if not safe_name(p, root) or p.endswith("/"):
            bad(f"{p!r} would leave {root}/")
        if p.lower() in seen:
            bad(f"{p} is listed twice (perhaps only by upper and lower case)")
        seen.add(p.lower())
        by[p] = f
        if not int_ok(f.get("bytes")) or not SHA256_TEXT.fullmatch(str(f.get("sha256", ""))):
            bad(f"{p}: its bytes or sha256 is not right in pack-files.json")
        if fmt == FORMAT1 and any(k in f for k in ("filter", "copy_of", "top_of", "reduced")):
            bad(f"{p}: fields of format 2 in a pack of format 1")
        if "filter" in f:
            h = f.get("filter_header")
            if f["filter"] not in FILTERS:
                bad(f"{p}: filter {f['filter']!r} is not one this script knows")
            if not int_ok(h) or h not in DDS_HEADERS or h > f["bytes"]:
                bad(f"{p}: filter_header {h!r} is not a DDS header's length (128 or 148) within the file")
            if "copy_of" in f:
                bad(f"{p}: a copy with a filter")
    holders = [f for f in files if "copy_of" not in f]
    for f in files:
        if "copy_of" in f:
            c = f["copy_of"]
            src = by.get(c) if isinstance(c, str) else None
            if src is None or "copy_of" in src or c == f["path"]:
                bad(f"{f['path']}: copy_of {c!r} names no file of this pack with bytes of its own")
            if src["bytes"] != f["bytes"] or src["sha256"] != f["sha256"]:
                bad(f"{f['path']}: copy_of {c} has another size or sha256")
    members = [m for m in z.infolist() if m.filename not in ("pack.json", "pack-files.json")]
    escapes = [m.filename for m in members if not safe_name(m.filename, root)]
    if escapes:
        bad(f"{len(escapes)} entries would leave {root}/ (first: {escapes[0]!r})")
    links = [m.filename for m in members if (m.external_attr >> 28) == 0xA]  # (a link, by the Unix mode a zip can hold)
    if links:
        bad(f"{len(links)} entries are links (first: {links[0]!r})")
    mfiles = [m for m in members if not m.filename.endswith("/")]
    if len({m.filename.lower() for m in mfiles}) != len(mfiles):
        bad("an entry's name is there twice (perhaps only by upper and lower case)")
    if {m.filename for m in mfiles} != {f["path"] for f in holders}:
        bad("its entries are not the ones pack-files.json lists")
    mem = {m.filename: m for m in mfiles}
    for f in holders:
        if mem[f["path"]].file_size != f["bytes"]:
            bad(f"{f['path']}: {mem[f['path']].file_size} bytes, pack-files.json says {f['bytes']}")
    real_into = os.path.realpath(into)

    def dst_of(path):
        d = os.path.realpath(os.path.join(into, *path.split("/")))
        if os.path.commonpath([real_into, d]) != real_into:
            bad(f"{path} would leave {into}")
        return d
    if group == "hd":
        return install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad)
    for f in files:
        if "top_of" in f:
            bad(f"{f['path']}: top_of in a pack that is not an hd pack")
        r = f.get("reduced")
        if r is not None and not (isinstance(r, dict) and int_ok(r.get("full_bytes")) and SHA256_TEXT.fullmatch(str(r.get("full_sha256", "")))
                                  and pack_name_ok(str(r.get("hd_pack", "")))):
            bad(f"{f['path']}: its reduced field is not right")
    dsts = {f["path"]: dst_of(f["path"]) for f in files}
    temps, made, merge_mods, done = [], [], None, 0
    t0 = last = time.time()
    mods_path = "units-mods/MODS.json"
    try:
        for f in holders:
            m, dst = mem[f["path"]], dsts[f["path"]]
            if root == "units-mods" and f["path"] == mods_path:
                body = z.read(m)
                if hashlib.sha256(body).hexdigest() != f["sha256"]:
                    bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
                merge_mods = json.loads(body)  # (merged with what other packs put there, below)
                continue
            make_dirs(os.path.dirname(dst), made)
            tmp = dst + ".fapart"
            temps.append(tmp)
            h, n = hashlib.sha256(), 0
            if "filter" in f:
                data = unfilter_entry(z.read(m), f["filter"], f["filter_header"])
                h.update(data)
                n = len(data)
                with open(tmp, "wb") as w:
                    w.write(data)
                del data
            else:
                with z.open(m) as r, open(tmp, "wb") as w:
                    while True:
                        b = r.read(CHUNK)
                        if not b:
                            break
                        h.update(b)
                        w.write(b)
                        n += len(b)
            if n != f["bytes"] or h.hexdigest() != f["sha256"]:
                bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
            done += n
            if time.time() - last >= 10:
                last = time.time()
                say(f"  {label}: {done / 1e6:.0f} MB written, {done / 1e6 / (last - t0):.0f} MB/s")
        for f in files:
            if "copy_of" in f:
                dst = dsts[f["path"]]
                make_dirs(os.path.dirname(dst), made)
                temps.append(dst + ".fapart")
                shutil.copyfile(dsts[f["copy_of"]] + ".fapart", dst + ".fapart")
                done += f["bytes"]
    except BaseException as e:  # (anything, Ctrl+C too: this run's own .fapart files and folders removed, nothing installed)
        undo(temps, made)
        if isinstance(e, FetchError) or not isinstance(e, Exception):
            raise
        raise FetchError(EXIT_PACK, f"{label}: {type(e).__name__}: {e}: nothing installed (this run's .fapart files removed)")
    for t in temps:
        os.replace(t, t[:-len(".fapart")])
    if merge_mods is not None:  # (units-mods/MODS.json: one file for every mods pack, each pack's mods merged into it)
        p = os.path.join(into, "units-mods", "MODS.json")
        have = read_mods_json(p) or {"mods": {}}
        have.setdefault("mods", {}).update(merge_mods.get("mods", {}))
        have["made"] = now_text()
        have["why"] = "the mods' remasters installed from packs (package.py)"
        with open(p, "w", encoding="utf-8", newline="\n") as fo:
            json.dump(have, fo, indent=1)
    record = dict(info)
    record["installed"] = now_text()
    if pack_sha256:
        record["pack_sha256"] = pack_sha256
    rec_files, reduced = [], 0
    for f in files:
        if root == "units-mods" and f["path"] == mods_path:
            continue
        e = {"path": f["path"], "bytes": f["bytes"], "sha256": f["sha256"]}
        if "reduced" in f:
            e["state"] = "standard"
            e["reduced"] = f["reduced"]
            reduced += 1
        rec_files.append(e)
    record["files"] = rec_files
    if reduced:
        record["textures"] = "standard"
    write_record(into, name, record)
    return len(rec_files), done, record


def install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad):
    """An hd pack ON TOP of its installed base: each reduced file rebuilt to the original = the blob (the original's
    header and level 0) + the reduced file without its own header, written to <file>.fapart with its sha256 checked
    against the original's, and when all are written renamed over the reduced files. Refused when the base's record is
    not there (an hd pack without its base), names another hd pack, or a file is neither the base's reduced file nor
    already the original (then it is left as it is: "already full"). The base's record then names each file's full
    size and sha256 (state "full") and says textures "full"; the hd pack's own record lists what it rebuilt."""
    name = info["name"]
    base = info.get("base")
    if not isinstance(base, str) or not pack_name_ok(base):
        bad("an hd pack that names no base pack")
    rec_path = os.path.join(into, "packs", base + ".json")
    if not os.path.isfile(rec_path):
        bad(f"the hd pack of {base}, which is not installed here (no packs/{base}.json): install {base} first")
    try:
        with open(rec_path, encoding="utf-8") as fi:
            brec = json.load(fi)
    except (OSError, ValueError) as e:
        bad(f"packs/{base}.json is unreadable ({e})")
    if brec.get("hd_pack") != name:
        bad(f"packs/{base}.json names the hd pack {brec.get('hd_pack')!r}, not {name}")
    bfiles = {e.get("path"): e for e in brec.get("files", []) if isinstance(e, dict)}
    for f in files:
        t = f.get("top_of")
        if not isinstance(t, str) or f["path"] != t + HD_SUFFIX:
            bad(f"{f['path']}: an hd entry is named <its file>{HD_SUFFIX} and names that file in top_of")
        e = bfiles.get(t)
        r = e.get("reduced") if e else None
        hb, rb, rs = f.get("header_bytes"), f.get("reduced_bytes"), f.get("reduced_sha256")
        if not (isinstance(r, dict) and r.get("hd_pack") == name and r.get("full_sha256") == f.get("full_sha256")
                and r.get("full_bytes") == f.get("full_bytes")):
            bad(f"{t}: not a reduced file of {base} that this hd pack completes")
        if not (int_ok(hb) and hb in DDS_HEADERS and int_ok(rb) and SHA256_TEXT.fullmatch(str(rs or "")) and int_ok(f.get("full_bytes"))
                and f["bytes"] >= hb and f["full_bytes"] == f["bytes"] + rb - hb):
            bad(f"{t}: its blob ({f['bytes']} bytes) and its reduced file do not make the original's size")
        dst_of(t)
    temps, done, rebuilt, already = [], 0, [], 0
    t0 = last = time.time()
    try:
        for f in files:
            t = f["top_of"]
            dst = dst_of(t)
            holder = by[f["copy_of"]] if "copy_of" in f else f
            raw = z.read(mem[holder["path"]])
            blob = unfilter_entry(raw, holder["filter"], holder["filter_header"]) if "filter" in holder else raw
            del raw
            if len(blob) != f["bytes"] or hashlib.sha256(blob).hexdigest() != f["sha256"]:
                bad(f"{f['path']}: its sha256 is not the one pack-files.json lists")
            if not os.path.isfile(dst):
                bad(f"{t} is not installed (install {base} again)")
            size = os.path.getsize(dst)
            rebuilt.append({"path": t, "bytes": f["full_bytes"], "sha256": f["full_sha256"]})
            if size == f["full_bytes"] and sha256_of(dst) == f["full_sha256"]:
                already += 1
                continue
            if size != f["reduced_bytes"]:
                bad(f"{t} is neither {base}'s reduced file nor the original ({size} bytes)")
            tmp = dst + ".fapart"
            temps.append(tmp)
            hr, hf = hashlib.sha256(), hashlib.sha256()
            hf.update(blob)
            with open(dst, "rb") as r, open(tmp, "wb") as w:
                w.write(blob)
                head = r.read(f["header_bytes"])
                hr.update(head)
                while True:
                    b = r.read(CHUNK)
                    if not b:
                        break
                    hr.update(b)
                    hf.update(b)
                    w.write(b)
            del blob
            if hr.hexdigest() != f["reduced_sha256"]:
                bad(f"{t} is neither {base}'s reduced file nor the original (its sha256)")
            if hf.hexdigest() != f["full_sha256"]:
                bad(f"{t}: the rebuild is not the original (sha256)")
            done += f["full_bytes"]
            if time.time() - last >= 10:
                last = time.time()
                say(f"  {label}: {done / 1e6:.0f} MB rebuilt, {done / 1e6 / (last - t0):.0f} MB/s")
    except BaseException as e:  # (anything, Ctrl+C too: this run's own .fapart files removed, nothing installed)
        undo(temps, [])
        if isinstance(e, FetchError) or not isinstance(e, Exception):
            raise
        raise FetchError(EXIT_PACK, f"{label}: {type(e).__name__}: {e}: nothing installed (this run's .fapart files removed)")
    for tmp in temps:
        os.replace(tmp, tmp[:-len(".fapart")])
    for f in files:
        e = bfiles[f["top_of"]]
        e["bytes"], e["sha256"], e["state"] = f["full_bytes"], f["full_sha256"], "full"
    reduced = [e for e in brec.get("files", []) if isinstance(e, dict) and "reduced" in e]
    brec["textures"] = "full" if all(e.get("state") == "full" for e in reduced) else "standard"
    brec["hd_installed"] = name
    write_record(into, base, brec)
    record = dict(info)
    record["installed"] = now_text()
    if pack_sha256:
        record["pack_sha256"] = pack_sha256
    record["files"] = []
    record["rebuilt"] = rebuilt
    record["already_full"] = already
    write_record(into, name, record)
    return len(rebuilt), done, record


def free_bytes(path):
    # (PACKAGE_TEST_FREE_BYTES: a test hook that pretends the drive has that much free)
    if os.environ.get("PACKAGE_TEST_FREE_BYTES"):
        return int(os.environ["PACKAGE_TEST_FREE_BYTES"])
    return shutil.disk_usage(path).free


def up_to_date(p, into):
    """Whether this very pack of the list is installed already (its record has the list's sha256)."""
    try:
        with open(os.path.join(into, "packs", p["name"] + ".json"), encoding="utf-8") as f:
            fresh = json.load(f).get("pack_sha256") == p["sha256"]
        if fresh and p.get("group") == "hd":
            # (an hd pack is up to date only while its base still holds its files full: a base installed again
            # since, a newer version of it, made them standard again)
            with open(os.path.join(into, "packs", p.get("base", "") + ".json"), encoding="utf-8") as f:
                b = json.load(f)
            fresh = b.get("textures") == "full" and b.get("hd_installed") == p["name"]
        return fresh
    except (OSError, ValueError, AttributeError):
        return False


def bytes_to_get(p, base, work):
    """What of a pack's parts is still to be downloaded (nothing of a list read from disk)."""
    to_get = 0
    for q in p["parts"]:
        final = os.path.join(work, q["name"])
        if not is_url(part_source(base, q["url"])) or os.path.isfile(final) and os.path.getsize(final) == q["bytes"]:
            continue
        partial = final + ".partial"
        have = os.path.getsize(partial) if os.path.isfile(partial) else 0
        to_get += q["bytes"] - have if have <= q["bytes"] else q["bytes"]
    return to_get


def fetch_pack(p, base, into, work, keep):
    """One pack: up to date, or downloaded, checked and installed. Returns its summary line."""
    name = p["name"]
    if up_to_date(p, into):
        say(f"{name}: up to date (packs/{name}.json has its sha256)")
        return f"{name}: up to date"
    parts = p["parts"]
    to_get = bytes_to_get(p, base, work)
    drive = lambda x: os.path.splitdrive(os.path.realpath(x))[0].lower()
    needs = {}
    needs[drive(work)] = needs.get(drive(work), 0) + to_get
    needs[drive(into)] = needs.get(drive(into), 0) + p["installed_bytes"]
    for d, need in needs.items():
        at = work if drive(work) == d else into
        free = free_bytes(at)
        if need > free:
            raise FetchError(EXIT_SPACE, f"{name}: needs {need / 1e6:.1f} MB on {d or at} ({to_get / 1e6:.1f} MB of parts still to "
                                         f"download, {p['installed_bytes'] / 1e6:.1f} MB installed), {free / 1e6:.1f} MB free: nothing done")
    say(f"{name}: {len(parts)} parts, {p['bytes'] / 1e6:.1f} MB ({to_get / 1e6:.1f} MB to download), "
        f"{p['installed_bytes'] / 1e6:.1f} MB installed")
    prog = Progress(to_get)
    whole = hashlib.sha256()
    t0 = time.time()
    files = []
    for q in parts:
        whole, at = get_part(q, part_source(base, q["url"]), work, whole, prog)
        files.append(at)
    dt_get = time.time() - t0
    if whole.hexdigest() != p["sha256"]:
        raise FetchError(EXIT_PACK, f"{name}: every part is right but the whole is not the list's sha256 (the list is wrong): "
                                    f"nothing installed; the parts are kept")
    t1 = time.time()
    n, nbytes = install_from_parts(files, into, name, p["kind"], p["sha256"])
    dt_inst = time.time() - t1
    if not keep:
        for q, at in zip(parts, files):  # (only this pack's own downloaded parts, in the work folder: never a list's on this PC)
            if is_url(part_source(base, q["url"])):
                os.remove(at)
    line = (f"{name}: installed {n} files, {nbytes / 1e6:.1f} MB; downloaded {prog.done / 1e6:.1f} MB in {dt_get:.1f} s "
            f"({prog.done / 1e6 / max(dt_get, 1e-3):.1f} MB/s), checked and installed in {dt_inst:.1f} s"
            f"{'; parts kept' if keep else ''}")
    say(line)
    return line


def chosen(doc, names, everything, full):
    """The list's packs by name, and the names to install in order, each pack's requires before it: the ones named, or
    every pack, or every one that is not optional (full: and the full textures of those)."""
    by = {p["name"]: p for p in doc["packs"]}
    if names:
        want = [n.strip() for n in names.split(",") if n.strip()]
        missing = [n for n in want if n not in by]
        if missing:
            raise FetchError(EXIT_LIST, f"the list does not hold {', '.join(missing)} (it holds {', '.join(by)})")
    elif everything:
        want = list(by)
    else:
        want = [n for n, p in by.items() if not p.get("optional")]
        if full:
            want += [n for n, p in by.items() if p.get("group") == "hd" and p.get("base") in want]
    order = []

    def add(n, chain):  # (a pack's requires before it)
        if n in order:
            return
        if n in chain:
            raise FetchError(EXIT_LIST, f"the packs require each other in a ring: {' -> '.join(chain + [n])}")
        if n not in by:
            raise FetchError(EXIT_LIST, f"{chain[-1]} requires {n}, which the list does not hold")
        for r in by[n].get("requires", []):
            add(r, chain + [n])
        order.append(n)
    for n in want:
        add(n, [])
    return by, order


def cmd_fetch(a):
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    lines = []
    try:
        doc, base = fetch_list(a.list)
        by, order = chosen(doc, a.packs, a.all, False)
        work = os.path.abspath(a.work or os.path.join(into, "packs", "download"))
        os.makedirs(work, exist_ok=True)
        say(f"fetch from {a.list}: {len(doc['packs'])} packs in the list (made {doc.get('made')}, commit {doc.get('commit')}); "
            f"this run: {', '.join(order)}")
        for n in order:
            lines.append(fetch_pack(by[n], base, into, work, a.keep_parts))
    except FetchError as e:
        lines.append("FAILED: " + str(e))
        for x in lines:
            say("summary: " + x)
        sys.exit(e.code)
    for x in lines:
        say("summary: " + x)


# ---- the player's side --------------------------------------------------------------------------------------------

def size_text(n):
    return f"{n / 1e9:.1f} GB" if n >= 1e9 else f"{n / 1e6:.1f} MB"


def plain(text, most):
    """A text of the list for the terminal: no control characters, no longer than `most`."""
    return "".join(c if c.isprintable() else "?" for c in str(text))[:most]


def cmd_get(a):
    """Says what would be taken, asks, takes it: the packs of a list into the program's folder."""
    into = os.path.abspath(a.into)
    if not os.path.isfile(os.path.join(into, "manifest.json")):
        sys.exit(f"{into} is not the folder of FA Remastered (no manifest.json in it).")
    src = a.from_ or (os.path.join(into, LIST_NAME) if os.path.isfile(os.path.join(into, LIST_NAME)) else "")
    if not src:
        sys.exit("Say where the packs are: --from <the folder they were downloaded into, or the address of their list packs.json>")
    if is_url(src):
        u = urllib.parse.urlsplit(src)
        if u.scheme.lower() != "https" and u.hostname not in ("127.0.0.1", "localhost", "::1"):
            # (the list holds the sums everything else is checked against)
            sys.exit(f"The list must come from an https address: {plain(src, 300)}")
    elif os.path.isdir(src):
        src = os.path.join(src, LIST_NAME)
    doc, base = fetch_list(src)
    by, order = chosen(doc, a.only, a.all, a.full)
    if not order:
        sys.exit("The list holds no pack to take.")
    work = os.path.join(into, "packs", "download")
    todo = [n for n in order if not up_to_date(by[n], into)]
    get = {n: bytes_to_get(by[n], base, work) for n in todo}
    sources = {part_source(base, q["url"]) for n in todo for q in by[n]["parts"]}
    remote = sorted({plain(urllib.parse.urlsplit(s).hostname, 100) for s in sources if is_url(s)})
    say(f"Our remastered maps and units, from {plain(base, 300)} (made {plain(doc.get('made'), 40)}):")
    for n, p in by.items():
        sizes = f"{size_text(p['bytes'])}, {size_text(p['installed_bytes'])} unpacked"
        if n in order:
            what = sizes if n in todo else "there already"
        elif a.list:
            what = "there already" if up_to_date(p, into) else f"not chosen ({sizes})"
        else:
            continue
        say(f"  {n:<22} {plain(p.get('title') or n, 50):<50} {what}")
    if not todo:
        say("Everything chosen is there already.")
        return
    room = sum(by[n]["installed_bytes"] for n in todo) + max(get.values())
    free = free_bytes(into)
    say((f"To download: {size_text(sum(get.values()))} from {', '.join(remote)}." if remote else "The packs are on this PC: nothing is downloaded.")
        + f" Room needed in {into}: {size_text(room)} (free: {size_text(free)}).")
    if a.list:
        return
    if room > free:
        raise FetchError(EXIT_SPACE, "Not enough room: nothing done. Fewer packs: --only <name,...>")
    if not a.yes:
        try:
            answer = input("Get them now? [y/N] ")
        except EOFError:
            answer = ""
            say("")
        if answer.strip().lower() not in ("y", "yes"):
            sys.exit("Nothing done." if sys.stdin and sys.stdin.isatty() else "Nothing done (no yes; --yes goes on without asking).")
    made = []
    make_dirs(work, made)
    try:
        for i, n in enumerate(todo, 1):
            say(f"[{i} of {len(todo)}]")
            fetch_pack(by[n], base, into, work, False)
    finally:
        undo([], [os.path.dirname(work), work])  # (the two folders, where they are empty: a download begun stays)
    say("Done. The game finds them at its next start.")


def main():
    global PREFIX
    PREFIX = ""
    ap = argparse.ArgumentParser(prog=os.environ.get("FAPACK_NAME") or "fapack.py",
                                 description="Gets our remastered maps and units into the program's folder, and checks them.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("get", help="show what there is, ask, get it")
    p.add_argument("--into", required=True, help=argparse.SUPPRESS)
    p.add_argument("--from", dest="from_", metavar="WHERE", help="the folder the packs were downloaded into, or the address of their list (packs.json)")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--full", action="store_true", help="with the full textures (the largest textures at twice the size)")
    g.add_argument("--all", action="store_true", help="every pack of the list")
    g.add_argument("--only", metavar="NAME,...", help="only these packs, and what they need")
    p.add_argument("--list", action="store_true", help="only show what there is")
    p.add_argument("--yes", action="store_true", help="do not ask")
    p = sub.add_parser("check", help="check every file against its sum")
    p.add_argument("--into", required=True, help=argparse.SUPPRESS)
    a = ap.parse_args()
    for s in ("SIGTERM", "SIGHUP"):  # (a closed terminal too: stopped as by Ctrl+C, this run's unfinished files removed)
        if hasattr(signal, s):
            signal.signal(getattr(signal, s), signal.default_int_handler)
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    try:
        if a.cmd == "get":
            cmd_get(a)
        else:
            a.folder = a.into
            cmd_verify(a)
    except FetchError as e:
        print(plain(e, 2000), file=sys.stderr)
        sys.exit(e.code)
    except OSError as e:  # (a folder that may not be written, a full or lost drive)
        print(f"Stopped: {plain(e, 500)}", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        print("\nStopped. Start it again and it goes on from here: what is downloaded stays.", file=sys.stderr)
        sys.exit(130)


if __name__ == "__main__":
    main()
