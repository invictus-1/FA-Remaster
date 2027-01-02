#!/usr/bin/env python3
"""fapack.py - the art packs' client: gets our remastered maps and units into the program's folder, and checks them.

One file and Python's standard library (3.8 or newer), so that it can go to the player: packaging/linux/get-art.sh
starts it. ui/tools/package.py uses the same functions for its unpack, fetch and verify, and the Windows installer
copies their behaviour (ui/installer; docs/ui-answers.md has both formats field by field).

    python3 fapack.py get --into <the program's folder> [--from <folder | packs.json | address>]
                          [--full | --all | --only <name,...>] [--again] [--list] [--yes]
        Reads the list, says what it would take (each pack, its sizes, from where), asks, then gets and installs the
        packs one after the other. Started again it goes on where it stopped, and skips what is there already.
    python3 fapack.py check --into <the program's folder>
        Every file of the download and of the packs against its size and sha256.

What is checked: each part of a pack against the list's size and sha256, then the whole pack's sha256, and only then
is the pack opened; every path in it before anything is written (inside the packs' own folder, no "..", nothing
absolute, no links, no file twice); every file's sha256 before any file gets its name.
Exit codes: 0 done, 1 not done (the answer was no, or `check` found something), 2 the list is unreadable or the call
wrong, 3 a part failed, 4 no space, 5 a pack failed its checks, 130 stopped.
"""
import argparse, bisect, contextlib, datetime, errno, hashlib, http.client, json, os, re, shlex, shutil, signal, ssl, sys, time
import urllib.parse, zipfile

PREFIX = "package: "  # (what each line begins with; `get` and `check` speak to the player, without it)


CHUNK = 4 * 1024 * 1024  # (the size of each read and write while copying, packing and hashing)
# The kinds of art pack and the folder each one's files go under in the installed folder.
KINDS = {"maps": "maps", "units": "units", "units-faf": "units-faf", "units-mods": "units-mods"}


def plain(text, most):
    """A text for the terminal: no control characters (a list's, a server's), no longer than `most`."""
    return "".join(c if c.isprintable() else "?" for c in str(text))[:most]


def say(text):
    print(PREFIX + plain(text, 4000), flush=True)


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


# ("fapack 3": form 2 with "needs_program", the least program it may lie beside: a client before 1.2 refuses the form)
FORMAT1, FORMAT2, FORMAT3 = "fapack 1", "fapack 2", "fapack 3"
FORMATS = (FORMAT1, FORMAT2, FORMAT3)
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


def other_case(into, paths):
    """The first folder or file of these paths that would lie beside one whose name differs only by upper and lower case,
    in the folder or in the pack itself: (new, there), or None. (Linux keeps both, and the program would find one.)"""
    def same(x, y):  # (one and the same on Windows)
        try:
            return os.path.samefile(x, y)
        except OSError:
            return False
    seen, names = set(), {}
    for path in paths:
        at = ""
        for part in path.split("/"):
            above, at = at, f"{at}/{part}" if at else part
            if at in seen:
                continue
            seen.add(at)
            if above not in names:
                try:
                    names[above] = {n.lower(): n for n in os.listdir(os.path.join(into, *above.split("/")) if above else into)}
                except OSError:  # (not there yet)
                    names[above] = {}
            there = names[above].setdefault(part.lower(), part)
            if there != part and not same(os.path.join(into, *at.split("/")), os.path.join(into, *above.split("/"), there)):
                return at, f"{above}/{there}" if above else there
    return None


def cmd_unpack(a):
    """One pack or several, in the order given (a base pack and then its hd pack: the originals)."""
    into = os.path.abspath(a.into)
    if not os.path.isdir(into):
        fail(f"--into {into}: no such folder (the installed folder is made by the program's package)")
    for pack in a.pack:
        t0 = time.time()
        try:
            z = zipfile.ZipFile(pack)
        except Exception as e:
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
    # (install.cfg, setup.json, uninstall.exe, the launcher and previous/, the version it keeps: the installer's own files; choices.cfg: packaging/linux/install.sh's)
    known = {"manifest.json", "install.cfg", "setup.json", "uninstall.exe", "FA Remastered Launcher.exe", "choices.cfg", "units-mods/MODS.json"} | {"packs/" + n for n in (os.listdir(packs) if os.path.isdir(packs) else [])}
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
    extra = [rel for rel in walk_all(top) if rel.lower() not in listed and rel not in known and not rel.startswith("previous/")]
    if getattr(a, "own", False):  # (the player's: a download begun is known)
        extra = [rel for rel in extra if not rel.startswith("packs/download/")]
    count = sum(len(f) for _, f in lists)
    own = getattr(a, "own", False)  # (the player's check: files of their own, maps and mods, are no fault)
    say(f"verify {top}: {count} files listed ({', '.join(f'{s} {len(f)}' for s, f in lists)}); "
        f"missing {len(missing)}, changed {len(changed)}, not listed {len(extra)}, records disagreeing {len(problems)}")
    for t in states:
        say("  " + t)
    for p, s in missing[:20]:
        say(f"  missing  {p} ({s})")
    for p, s in changed[:20]:
        say(f"  changed  {p} ({s})")
    for p in extra[:20]:
        say(f"  not listed  {p}{' (no fault: yours, or left from another version)' if own else ''}")
    for t in problems:
        say(f"  record  {t}")
    if own:
        wrong = {s for _, s in missing + changed}
        names = sorted(s[len("packs/"):-len(".json")] for s in wrong if s.startswith("packs/"))
        if names:
            say(f"To put the packs right: ./get-art.sh --again --only {shlex.quote(','.join(names))} --from <where the packs are>")
        if "manifest.json" in wrong:
            say("Files of the program itself: unpack its download again, into a new folder.")
        if not (wrong or problems):
            say("Everything is right.")
    sys.exit(1 if missing or changed or problems or extra and not own else 0)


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


def safe_address(url):
    """Whether what comes from there may hold the sums: https, or this PC."""
    u = urllib.parse.urlsplit(url)
    return u.scheme.lower() == "https" or u.hostname in ("127.0.0.1", "localhost", "::1")


def http_open(url, start, keep_safe=False):
    """GET url (with Range: bytes=<start>- when start > 0), following redirects (301, 302, 303, 307, 308) by hand
    with the SAME headers, so that the Range survives GitHub's 302 to its storage host. Returns (response,
    connection, the address that answered). keep_safe: no redirect away from https (for the list)."""
    for _ in range(REDIRECTS + 1):
        try:
            u = urllib.parse.urlsplit(url)
            port, host = u.port, u.hostname or ""
            host = host if host.isascii() else host.encode("idna").decode()
        except ValueError as e:
            raise FetchError(EXIT_PART, f"not an address: {url} ({e})")
        if u.scheme.lower() not in ("http", "https") or not host:
            raise FetchError(EXIT_PART, f"not an http or https address: {url}")
        if keep_safe and not safe_address(url):
            raise FetchError(EXIT_PART, f"it leads on to {url}, which is not https")
        # (letters beyond ASCII and blanks, as a player may type them; what is quoted already stays)
        target = "?".join(urllib.parse.quote(t, safe="/%:@!$&'()*+,;=~?[]") for t in ([u.path or "/"] + ([u.query] if u.query else [])))
        conn_type = http.client.HTTPSConnection if u.scheme.lower() == "https" else http.client.HTTPConnection
        conn = conn_type(host, port, timeout=TIMEOUT)
        headers = {"User-Agent": USER_AGENT, "Accept-Encoding": "identity"}
        if start > 0:
            headers["Range"] = f"bytes={start}-"
        try:
            conn.request("GET", target, headers=headers)
            r = conn.getresponse()
            moved = r.status in (301, 302, 303, 307, 308)
            if moved:
                loc = r.getheader("Location")
                r.read(1 << 16)
        except ssl.SSLCertVerificationError as e:
            conn.close()
            raise FetchError(EXIT_PART, f"{host}: its certificate is not trusted ({e.verify_message}); is this PC's date right?")
        except (OSError, http.client.HTTPException) as e:
            conn.close()
            raise Broken(f"{type(e).__name__}: {e}")
        if moved:
            conn.close()
            if not loc:
                raise FetchError(EXIT_PART, f"{url}: a redirect ({r.status}) without a Location")
            try:
                loc = loc.encode("latin-1").decode("utf-8")  # (http.client reads headers as Latin-1)
            except UnicodeError:
                pass
            try:
                url = urllib.parse.urljoin(url, loc)
            except ValueError as e:
                raise FetchError(EXIT_PART, f"{url}: a redirect to no address ({e})")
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
                r, conn, _ = http_open(src, 0, safe_address(src))
                try:
                    if r.status in (500, 502, 503, 504, 429):
                        raise Broken(f"the server answered {r.status} {r.reason}")
                    if r.status != 200:
                        raise FetchError(EXIT_LIST, f"the server answered {r.status} {r.reason}")
                    body = r.read(LIST_MAX_BYTES + 1)
                finally:
                    conn.close()
                break
            except FetchError as e:
                raise FetchError(EXIT_LIST, f"the list {src}: {e}")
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
    except (ValueError, RecursionError) as e:
        raise FetchError(EXIT_LIST, f"the list {src} is not JSON: {e}")
    # (this release's packs, where "packs" and "packs_now" name earlier ones' for the launchers that came with them: package.py publish)
    if isinstance(doc, dict):
        now, every = doc.pop("packs_now", None), doc.pop("packs_all", None)
        doc["packs"] = every if every is not None else now if now is not None else doc.get("packs")
    try:
        check_list(doc, src)
        for q in (q for p in doc["packs"] for q in p["parts"]):
            at = part_source(base, q["url"])
            if "\0" in at or is_url(base) and not (is_url(at) and urllib.parse.urlsplit(at).hostname):
                raise ValueError(f"no address: {q['url']!r}")
        if not is_url(base):
            beside_or_far(doc, base)
    except (TypeError, ValueError, AttributeError, OverflowError, RecursionError) as e:
        raise FetchError(EXIT_LIST, f"the list {src} is not one this script can use: {e}")
    return doc, base


def beside_or_far(doc, base):
    """A list read from disk: a part that lies beside it (its name and size) is taken there, whatever its address; one that does
    not is fetched: from its own address, or, where that is a bare name, from beside the list's place on the net ("at", written
    by package.py publish). Every part beside the list: nothing is downloaded. ("far": where a part that lies here can be had if its
    sum turns out wrong: an earlier release's part of a large pack has the same name and size.)"""
    at = doc.get("at", "")
    if at and not (isinstance(at, str) and is_url(at) and safe_address(at) and urllib.parse.urlsplit(at).hostname):
        raise ValueError(f"its own address is not an https one: {at!r}")
    for q in (q for p in doc["packs"] for q in p["parts"]):
        far = q["url"] if is_url(q["url"]) else urllib.parse.urljoin(at, q["url"]) if at else ""
        here = part_source(base, urllib.parse.quote(q["name"]) if is_url(q["url"]) else q["url"])
        if os.path.isfile(here) and os.path.getsize(here) == q["bytes"]:
            if is_url(q["url"]):
                q["url"] = urllib.parse.quote(q["name"])
            q["far"] = far
        elif far:
            q["url"] = far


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
        if not isinstance(p.get("kind"), str) or p["kind"] not in KINDS:
            bad(f"{n}: kind {p.get('kind')!r} is not one this script knows")
        for k in ("bytes", "installed_bytes", "file_count"):
            if not isinstance(p.get(k), int) or isinstance(p.get(k), bool) or not 0 <= p[k] < 1 << 50:
                bad(f"{n}: {k} is not a whole number")
        if not SHA256_TEXT.fullmatch(str(p.get("sha256", ""))):
            bad(f"{n}: sha256 is not 64 hex digits")
        if not isinstance(p.get("requires", []), list) or not all(isinstance(r, str) for r in p.get("requires", [])):
            bad(f"{n}: requires is not a list of names")
        if not isinstance(p.get("needs_program", 0), int) or isinstance(p.get("needs_program"), bool) or p.get("needs_program", 0) < 0:
            bad(f"{n}: needs_program is not a whole number")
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
    if os.path.islink(partial):
        raise FetchError(EXIT_PART, f"{partial} is a link to another place: nothing downloaded")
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
                b = r.read(min(1 << 18, size - have))  # (small: what one read holds when the line breaks is lost)
                if not b:
                    break
                try:
                    w.write(b)
                    w.flush()
                except OSError as e:
                    raise FetchError(EXIT_SPACE if no_room(e) else EXIT_PART, f"{name}: {e} (what is there of it stays)")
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
    times with a growing wait, each time resuming where the partial ends. When the part is a
    megabyte or more longer than it ever was, the line works: the count and the wait begin again (as the Windows setup's,
    ui/installer/download.cpp; "than it ever was": a server without Range begins at zero each time, and would never end)."""
    wait, tries, restarts = retry_wait(), 0, 0
    most = os.path.getsize(partial) if os.path.isfile(partial) else 0
    while True:
        if os.path.isfile(partial) and os.path.getsize(partial) > size:
            open(partial, "wb").close()  # (longer than the part: our own download, wrong; from zero)
            most = 0
        try:
            if fetch_once(src, partial, size, name, prog) == "done":
                return
            restarts += 1
            if restarts > 2:
                raise FetchError(EXIT_PART, f"{name}: the server's size is not the list's ({restarts} tries)")
            open(partial, "wb").close()
            most = 0
        except Broken as e:
            have = os.path.getsize(partial) if os.path.isfile(partial) else 0
            if have >= most + (1 << 20):
                most, wait, tries = have, retry_wait(), 0
            tries += 1
            if tries > RETRIES:
                raise FetchError(EXIT_PART, f"{name}: {e}; gave up after {tries} attempts")
            say(f"  {name}: {e}; again in {wait:.1f} s (attempt {tries + 1} of {RETRIES + 1}), resuming")
            time.sleep(wait)
            wait *= 2


def part_mark(st):
    """What tells that a part is still the file that was checked."""
    return st.st_size, st.st_mtime_ns, st.st_ino


def hash_part(path, size, sha, whole):
    """Whether a part file has the list's size and sha256; if it has, `whole` (the pack's sha256 so far) with the part
    fed in and the mark of the file as it was read (part_mark), else None."""
    if os.path.getsize(path) != size:
        return None
    w = whole.copy()
    h = hashlib.sha256()
    with open(path, "rb") as f:
        mark = part_mark(os.fstat(f.fileno()))
        while True:
            b = f.read(CHUNK)
            if not b:
                break
            h.update(b)
            w.update(b)
    return (w, mark) if h.hexdigest() == sha else None


def get_part(q, src, work, whole, prog):
    """One part, downloaded (or found already downloaded), checked, and renamed from .partial to its name. A part
    that is wrong is downloaded again ONCE from zero; wrong again, it is an error naming it, and its .partial removed
    (this command's own download). A part of a list read from disk is checked and read where it lies, not copied; one that
    is not the list's is left alone, and the right one downloaded where its address is known (q["url"] is that one then).
    Returns the pack's sha256 so far with this part in, and (the part's file, its mark)."""
    if not is_url(src):
        try:
            size = os.path.getsize(src)
            w = hash_part(src, q["bytes"], q["sha256"], whole)
        except OSError as e:
            raise FetchError(EXIT_PART, f"{q['name']}: {e}")
        if not w and q.get("far"):
            say(f"  {q['name']}: the file beside the list is another release's, or damaged (left as it is): downloading the right one")
            q["url"] = src = q.pop("far")
            size = q["bytes"]
            for n in (q["name"], q["name"] + ".partial"):
                with contextlib.suppress(OSError):
                    size = min(size, max(0, q["bytes"] - os.path.getsize(os.path.join(work, n))))
            if size > free_bytes(work):
                raise FetchError(EXIT_SPACE, f"{q['name']}: needs {size_text(size)}, {size_text(free_bytes(work))} free")
            prog.total += size
            return get_part(q, src, work, whole, prog)
        if not w:
            raise FetchError(EXIT_PART, f"{q['name']}: {src} is not the list's (size {size}, the list's {q['bytes']}, or its "
                                        f"sha256): not installed")
        return w[0], (src, w[1])
    final = os.path.join(work, q["name"])
    partial = final + ".partial"
    if os.path.isfile(final):
        w = hash_part(final, q["bytes"], q["sha256"], whole)
        if w:
            say(f"  {q['name']}: already downloaded and right")
            return w[0], (final, w[1])
        say(f"  {q['name']}: the copy already downloaded is wrong: downloading it again")
        os.replace(final, partial)
        open(partial, "wb").close()
    wrong = 0
    while True:
        fetch_bytes(src, partial, q["bytes"], q["name"], prog)
        w = hash_part(partial, q["bytes"], q["sha256"], whole)
        if w:
            os.replace(partial, final)
            return w[0], (final, w[1])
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

    def __init__(self, paths, marks=None):
        self.paths, self.marks = list(paths), marks
        self.sizes = [os.path.getsize(p) for p in self.paths]
        self.starts, t = [], 0
        for s in self.sizes:
            self.starts.append(t)
            t += s
        self.size, self.pos, self.f, self.fi = t, 0, None, -1

    def still(self):
        """Raises when a part is no longer the file that was checked (asked before anything is put in place)."""
        for p, mark in zip(self.paths, self.marks or []):
            if part_mark(os.stat(p)) != mark:
                raise OSError(f"{p} was changed while it was read")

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


def install_from_parts(part_paths, into, name, kind, pack_sha256, marks=None, installed_bytes=None):
    """Installs a pack read across its parts (fetch): install_zip over PartsReader. marks: the parts as they were checked;
    installed_bytes: what the list said it takes. Returns (files, bytes)."""
    reader = PartsReader(part_paths, marks)
    try:
        try:
            z = zipfile.ZipFile(reader)
        except Exception as e:  # (zipfile raises many kinds for a file made to trouble it)
            raise FetchError(EXIT_PACK, f"{name}: not a zip across its parts ({e}): nothing installed")
        with z:
            n, nbytes, _ = install_zip(z, into, name, name, kind, pack_sha256, reader.still, installed_bytes)
    finally:
        reader.close()
    return n, nbytes


def int_ok(v):
    return isinstance(v, int) and not isinstance(v, bool) and v >= 0


def place(into, path):
    """The full name of a file of the program's folder. Refused when it or a folder above it is a link, or lies elsewhere."""
    at = into
    for part in path.split("/"):
        at = os.path.join(at, part)
        if os.path.islink(at):
            raise FetchError(EXIT_PACK, f"{at} is a link to another place (put a real folder there): nothing installed")
    top, real = os.path.realpath(into), os.path.realpath(at)
    if os.path.commonpath([top, real]) != top:
        raise FetchError(EXIT_PACK, f"{path} would leave {into}: nothing installed")
    return real


def new_file(path):
    """A file made anew, for writing: what a broken run left under this name goes first; never written through a link."""
    if os.path.lexists(path):
        os.remove(path)
    return open(path, "xb")


@contextlib.contextmanager
def undisturbed():
    """While the finished files get their names, a stop by hand waits for the end of it (it takes a moment)."""
    came, old = [], {}
    for s in ("SIGINT", "SIGTERM", "SIGHUP"):
        if hasattr(signal, s):
            try:
                old[s] = signal.signal(getattr(signal, s), lambda *_: came.append(1))
            except ValueError:  # (not the main thread: signals do not come here)
                pass
    try:
        yield
    finally:
        for s, h in old.items():
            signal.signal(getattr(signal, s), h if h is not None else signal.SIG_DFL)
    if came:
        raise KeyboardInterrupt


def no_room(e):
    return isinstance(e, OSError) and e.errno in (errno.ENOSPC, getattr(errno, "EDQUOT", errno.ENOSPC))


def broken_install(label, e):
    if no_room(e):
        return FetchError(EXIT_SPACE, f"{label}: no room left on the drive: nothing installed (this run's unfinished files removed)")
    return FetchError(EXIT_PACK, f"{label}: {type(e).__name__}: {e}: nothing installed (this run's .fapart files removed)")


def put_in_place(label, temps, last):
    """The finished files get their names, then last() writes the records: no stop by hand between them. When a rename fails
    the pack is half there: said so, and without a record of this version the next run takes it again."""
    with undisturbed():
        try:
            for t in temps:
                os.replace(t, t[:-len(".fapart")])
            last()
        except OSError as e:
            undo(temps, [])
            raise FetchError(EXIT_PACK, f"{label}: {e}: only a part of its files is in place. Put that right and start again")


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


def write_json(into, path, value):
    """A JSON file of the program's folder, whole or not at all."""
    p = place(into, path)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    try:
        with new_file(p + ".new") as f:
            f.write(json.dumps(value, indent=1).encode())
        os.replace(p + ".new", p)
    except BaseException:
        undo([p + ".new"], [])
        raise


def write_record(into, name, record):
    write_json(into, "packs/" + name + ".json", record)


def remove_dropped(into, label, name, root, now):
    """The files that the record here of this pack lists and its new version (`now`: its paths) no longer has: removed, so
    that the program does not go on reading them. Kept: what another record or manifest.json lists, and every file that is
    not as the record says (the player's own). Called with the new files in place and the former record still there: a run
    broken off here leaves that record, so the next one takes the pack again and comes by here again."""
    keep = {p.lower() for p in now}
    old = [e for e in record_of(name, into).get("files", []) if isinstance(e, dict) and isinstance(e.get("path"), str)
           and e["path"].lower() not in keep and safe_name(e["path"], root)]
    if not old:
        return
    folder = os.path.join(into, "packs")
    others = [os.path.join(folder, n) for n in os.listdir(folder) if n.lower().endswith(".json") and n.lower() != name.lower() + ".json"]
    try:
        for p in others + [os.path.join(into, "manifest.json")]:
            if os.path.isfile(p):
                with open(p, encoding="utf-8") as f:
                    keep |= {e["path"].lower() for e in json.load(f).get("files", [])}
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as e:
        say(f"  {label}: files this version no longer has are left here: {p} could not be read ({e})")
        return
    gone = 0
    for e in old:
        if e["path"].lower() in keep:
            continue
        try:
            at = place(into, e["path"])
            if not os.path.isfile(at):
                continue
            if os.path.getsize(at) != e.get("bytes") or sha256_of(at) != e.get("sha256"):
                say(f"  {label}: {e['path']} is no longer part of it and was changed here: left")
                continue
            os.remove(at)
            gone += 1
            up = os.path.dirname(e["path"])
            while "/" in up:  # (and its folders once empty, never the kind's own)
                os.rmdir(place(into, up))
                up = os.path.dirname(up)
        except (OSError, FetchError):  # (a folder that is not empty; a file held or behind a link: left)
            pass
    if gone:
        say(f"  {label}: {gone} files this version no longer has removed")


def install_zip(z, into, label, name_want, kind_want, pack_sha256, still=lambda: None, installed_bytes=None):
    """Installs one pack ("fapack 1" or "fapack 2") from an open zip: the installer's reference (unpack and fetch).

    First every check that needs no file's bytes: pack.json (format, kind, root, name; for fetch the list's name and
    kind), every listed path below the kind's folder and inside `into`, no path twice (also not by case), the zip's
    entries exactly the listed files that are not copies, each entry's size, the fields of format 2 (a filter known
    and its header 128 or 148 bytes and no longer than the file, a copy_of naming a file of the pack that has bytes of
    its own and the same size and sha256). Then each file is written to <file>.fapart: inflated (zipfile checks the
    CRC), unfiltered, its size and sha256 checked; copies are copied from their file's .fapart. Any failure removes
    this run's .fapart files and raises FetchError: nothing installed. When all are written they are renamed into
    place, what the version here had and this one has not is removed (remove_dropped), and the record packs/<name>.json is
    written last. An hd pack (group "hd") goes to install_hd.
    Returns (files, bytes written, the record)."""
    def bad(text):
        raise FetchError(EXIT_PACK, f"{label}: {text}: nothing installed")
    try:
        if max(z.getinfo(n).file_size for n in ("pack.json", "pack-files.json")) > LIST_MAX_BYTES * 8:
            raise ValueError("its own lists are too large")
        info = json.loads(z.read("pack.json"))
        listing = json.loads(z.read("pack-files.json"))
    except Exception as e:
        bad(f"not a pack ({e})")
    if not isinstance(info, dict) or not isinstance(listing, dict):
        bad("pack.json or pack-files.json is not an object")
    fmt = info.get("format")
    if fmt not in FORMATS or not isinstance(info.get("kind"), str) or info["kind"] not in KINDS or info.get("root") != KINDS[info["kind"]]:
        bad(f"pack.json is not one this script knows ({fmt}, {info.get('kind')}, {info.get('root')})")
    needs = info.get("needs_program", 0)
    if not isinstance(needs, int) or isinstance(needs, bool) or needs < 0 or (fmt == FORMAT3) != (needs > 0):
        bad("its format and the program it needs do not fit")
    if needs > program_here(into) and os.path.isfile(os.path.join(into, "manifest.json")):
        bad("it needs a newer FA Remastered than the one here (get the new version first)")
    if fmt == FORMAT3:  # (read as form 2, and so is its record)
        fmt = info["format"] = FORMAT2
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
        if p.lower().endswith(".fapart"):
            bad(f"{p}: a name this script keeps for its unfinished files")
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
    for p in by:
        up = p.lower()
        while "/" in up:
            up = up.rpartition("/")[0]
            if up in seen:
                bad(f"{p}: a folder and a file of one name")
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

    def dst_of(path):
        d = place(into, path)
        if os.path.isdir(d):
            bad(f"{path} is a folder here")
        return d
    place(into, "packs/" + name + ".json")
    if group == "hd":
        return install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad, still, installed_bytes)
    if installed_bytes is not None and sum(f["bytes"] for f in files) != installed_bytes:
        bad(f"it holds {sum(f['bytes'] for f in files)} bytes, the list says {installed_bytes}")
    for f in files:
        if "top_of" in f:
            bad(f"{f['path']}: top_of in a pack that is not an hd pack")
        r = f.get("reduced")
        if r is not None and not (isinstance(r, dict) and int_ok(r.get("full_bytes")) and SHA256_TEXT.fullmatch(str(r.get("full_sha256", "")))
                                  and pack_name_ok(str(r.get("hd_pack", "")))):
            bad(f"{f['path']}: its reduced field is not right")
    dsts = {f["path"]: dst_of(f["path"]) for f in files}
    clash = other_case(into, dsts)
    if clash:
        bad(f"{clash[0]} would come beside {clash[1]}, the same name in other upper and lower case; rename or move that one, and start again")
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
                merge_mods = mods_merged(into, json.loads(body))  # (with what other packs put there; written below)
                continue
            make_dirs(os.path.dirname(dst), made)
            tmp = dst + ".fapart"
            temps.append(tmp)
            h, n = hashlib.sha256(), 0
            if "filter" in f:
                data = unfilter_entry(z.read(m), f["filter"], f["filter_header"])
                h.update(data)
                n = len(data)
                with new_file(tmp) as w:
                    w.write(data)
                del data
            else:
                with z.open(m) as r, new_file(tmp) as w:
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
                with open(dsts[f["copy_of"]] + ".fapart", "rb") as r, new_file(dst + ".fapart") as w:
                    shutil.copyfileobj(r, w, CHUNK)
                done += f["bytes"]
        still()
    except BaseException as e:  # (anything, Ctrl+C too: this run's own .fapart files and folders removed, nothing installed)
        undo(temps, made)
        if isinstance(e, FetchError) or not isinstance(e, Exception):
            raise
        raise broken_install(label, e)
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

    def last():
        if merge_mods is not None:
            write_json(into, mods_path, merge_mods)
        remove_dropped(into, label, name, root, by)
        write_record(into, name, record)
    put_in_place(label, temps, last)
    return len(rec_files), done, record


def mods_merged(into, new):
    """units-mods/MODS.json: one file for every mods pack, this pack's mods merged into it."""
    have = read_mods_json(place(into, "units-mods/MODS.json")) or {}
    for doc in (have, new):
        if not isinstance(doc, dict) or not isinstance(doc.get("mods", {}), dict):
            raise ValueError("units-mods/MODS.json is not a list of mods")
    have["mods"] = {**have.get("mods", {}), **new.get("mods", {})}
    have["made"] = now_text()
    have["why"] = "the mods' remasters installed from packs (package.py)"
    return have


def install_hd(z, into, label, info, files, by, mem, dst_of, pack_sha256, bad, still, installed_bytes):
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
    if installed_bytes is not None and sum(f["full_bytes"] for f in files) != installed_bytes:
        bad(f"its originals hold {sum(f['full_bytes'] for f in files)} bytes, the list says {installed_bytes}")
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
            with open(dst, "rb") as r, new_file(tmp) as w:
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
        still()
    except BaseException as e:  # (anything, Ctrl+C too: this run's own .fapart files removed, nothing installed)
        undo(temps, [])
        if isinstance(e, FetchError) or not isinstance(e, Exception):
            raise
        raise broken_install(label, e)
    for f in files:
        e = bfiles[f["top_of"]]
        e["bytes"], e["sha256"], e["state"] = f["full_bytes"], f["full_sha256"], "full"
    reduced = [e for e in brec.get("files", []) if isinstance(e, dict) and "reduced" in e]
    brec["textures"] = "full" if all(e.get("state") == "full" for e in reduced) else "standard"
    brec["hd_installed"] = name
    record = dict(info)
    record["installed"] = now_text()
    if pack_sha256:
        record["pack_sha256"] = pack_sha256
    record["files"] = []
    record["rebuilt"] = rebuilt
    record["already_full"] = already
    put_in_place(label, temps, lambda: (write_record(into, base, brec), write_record(into, name, record)))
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


def fetch_pack(p, base, into, work, keep, again=False):
    """One pack: up to date (again: taken all the same), or downloaded, checked and installed. Returns its summary line."""
    name = p["name"]
    if not again and up_to_date(p, into):
        say(f"{name}: up to date (packs/{name}.json has its sha256)")
        return f"{name}: up to date"
    parts = p["parts"]
    far = any(is_url(part_source(base, q["url"])) for q in parts)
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
    say(f"{name}: {len(parts)} parts, {p['bytes'] / 1e6:.1f} MB{f' ({to_get / 1e6:.1f} MB to download)' if far else ''}, "
        f"{p['installed_bytes'] / 1e6:.1f} MB installed")
    prog = Progress(to_get)
    whole = hashlib.sha256()
    t0 = time.time()
    files = []
    for q in parts:
        whole, at = get_part(q, part_source(base, q["url"]), work, whole, prog)
        files.append(at)
    dt_get = time.time() - t0
    far = any(is_url(part_source(base, q["url"])) for q in parts)  # (one beside the list may have been wrong)
    if whole.hexdigest() != p["sha256"]:
        raise FetchError(EXIT_PACK, f"{name}: every part is right but the whole is not the list's sha256 (the list is wrong): "
                                    f"nothing installed; the parts are kept")
    t1 = time.time()
    n, nbytes = install_from_parts([f for f, _ in files], into, name, p["kind"], p["sha256"], [m for _, m in files], p["installed_bytes"])
    dt_inst = time.time() - t1
    if not keep:
        for q, (at, _) in zip(parts, files):  # (only this pack's own downloaded parts, in the work folder: never a list's on this PC)
            if is_url(part_source(base, q["url"])):
                os.remove(at)
    got = f"; downloaded {prog.done / 1e6:.1f} MB in {dt_get:.1f} s ({prog.done / 1e6 / max(dt_get, 1e-3):.1f} MB/s)" if far else ""
    line = (f"{name}: installed {n} files, {nbytes / 1e6:.1f} MB{got}, checked and installed in {dt_inst:.1f} s"
            f"{'; parts kept' if keep and far else ''}")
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


def record_of(name, into):
    """An installed pack's record, or {}."""
    try:
        with open(os.path.join(into, "packs", name + ".json"), encoding="utf-8") as f:
            r = json.load(f)
        return r if isinstance(r, dict) else {}
    except (OSError, ValueError):
        return {}


def whole_here(p, into):
    """Whether a pack is up to date and its files are all there with their sizes (--check looks inside them)."""
    try:
        return up_to_date(p, into) and all(os.path.getsize(os.path.join(into, *e["path"].split("/"))) == e["bytes"]
                                           for e in record_of(p["name"], into).get("files", []))
    except (OSError, KeyError, TypeError, AttributeError):
        return False


def one_at_a_time(into):
    """Holds the folder for this run (a lock on the folder itself: no file, gone with the run)."""
    try:
        import fcntl
    except ImportError:  # (Windows: its installer sees to that)
        return None
    fd = os.open(into, os.O_RDONLY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        sys.exit("It is running already for this folder.")
    except OSError:  # (a drive without locks)
        pass
    return fd


def program_here(into):
    """The number of the program in this folder (manifest.json "program"; before 1.2 it said none: 0)."""
    try:
        with open(os.path.join(into, "manifest.json"), encoding="utf-8") as f:
            n = json.load(f).get("program", 0)
        return n if isinstance(n, int) and not isinstance(n, bool) else 0
    except (OSError, ValueError, AttributeError):
        return 0


def own_list(into):
    """The address of the list this program was released with (manifest.json "list", since 1.3), or "": the maps and units that
    fit it, where the newest release's may need a newer program."""
    try:
        with open(os.path.join(into, "manifest.json"), encoding="utf-8") as f:
            at = json.load(f).get("list", "")
        return at if isinstance(at, str) and is_url(at) else ""
    except (OSError, ValueError, AttributeError):
        return ""


def leave_newer(doc, program):
    """Takes out of the list what needs a newer program than this one ("needs_program"), and what requires it. Their names."""
    out = {p["name"] for p in doc["packs"] if p.get("needs_program", 0) > program}
    while True:
        more = {p["name"] for p in doc["packs"] if set(p.get("requires", [])) & out} - out
        if not more:
            break
        out |= more
    gone = [p for p in doc["packs"] if p["name"] in out]
    doc["packs"] = [p for p in doc["packs"] if p["name"] not in out]
    return gone


NEWER = "{}: needs a newer FA Remastered than this one. Get the new version first, then run get-art.sh again."


def cmd_get(a):
    """Says what would be taken, asks, takes it: the packs of a list into the program's folder."""
    into = os.path.abspath(a.into)
    if not os.path.isfile(os.path.join(into, "manifest.json")):
        sys.exit(f"{into} is not the folder of FA Remastered (no manifest.json in it).")
    src = a.from_ or (os.path.join(into, LIST_NAME) if os.path.isfile(os.path.join(into, LIST_NAME)) else own_list(into))
    if not src:
        sys.exit("Say where the packs are: --from <the folder they were downloaded into, or the address of their list packs.json>")
    if is_url(src):
        if not safe_address(src):  # (the list holds the sums everything else is checked against)
            sys.exit(f"The list must come from an https address: {plain(src, 300)}")
    elif os.path.isdir(src):
        src = os.path.join(src, LIST_NAME)
    if not a.list:
        one_at_a_time(into)
    doc, base = fetch_list(src)
    newer = leave_newer(doc, program_here(into))
    asked = {n.strip() for n in (a.only or "").split(",")} & {p["name"] for p in newer}
    if asked:
        sys.exit("\n".join(NEWER.format(n) for n in sorted(asked)))
    for p in newer:
        if p.get("group", "") == "":
            say(NEWER.format(p["name"]))
    by, order = chosen(doc, a.only, a.all, a.full)
    # (a base pack comes with standard textures: where the full ones are installed they are taken again after it; a pack that is
    # new here comes as all the others here are)
    rest = {t for t in (record_of(n, into).get("textures") for n, p in by.items() if not p.get("group")) if t}
    for n in list(order):
        if record_of(n, into).get("textures") == "full" or rest == {"full"} and not by[n].get("group") and not record_of(n, into):
            full = [m for m, p in by.items() if p.get("group") == "hd" and p.get("base") == n]
            order += [m for m in full if m not in order]
            if not full and not whole_here(by[n], into):
                say(f"Note: the list has no full textures for {n}; it goes back to the standard ones.")
    if not order:
        sys.exit("The list holds no pack to take.")
    work = place(into, "packs/download")
    todo = []
    for n in order:
        if a.again or not whole_here(by[n], into) or by[n].get("group") == "hd" and by[n]["base"] in todo:
            todo.append(n)
    gone = [q["name"] for n in todo for q in by[n]["parts"] for at in [part_source(base, q["url"])] if not is_url(at) and not (os.path.isfile(at) and os.path.getsize(at) == q["bytes"])]
    if gone:  # (a list of 1.2 or before on this PC: it does not say where it came from)
        own = own_list(into)
        gone = (f"{len(gone)} of the files needed are not beside {plain(base, 300)}, or not whole, and it does not say where to get them: "
                f"{', '.join(gone[:6])}{', ...' if len(gone) > 6 else ''}. Put them there, or take the list from the net: "
                f"--from {own or '<the address of packs.json>'}")
        if not a.list:
            raise FetchError(EXIT_PART, gone)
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
    spare = any(q.get("far") for n in todo for q in by[n]["parts"])  # (their sums are looked at as each is taken)
    say(gone if gone else (f"To download: {size_text(sum(get.values()))} from {', '.join(remote)}." if remote else "The packs are on this PC: nothing is downloaded.")
        + (" (A file here that proves to be another release's is downloaded anew.)" if spare and not gone else "")
        + f" Room needed in {into}: {size_text(room)} (free: {size_text(free)}).")
    if a.list:
        return
    if room > free:
        raise FetchError(EXIT_SPACE, "Not enough room: nothing done. Fewer packs: --only <name,...>")
    if not a.yes:
        try:
            answer = input("Get them now? [y/N] ")
        except (EOFError, RuntimeError):  # (nobody there to ask)
            answer = ""
            say("")
        if answer.strip().lower() not in ("y", "yes"):
            sys.exit("Nothing done." if sys.stdin and sys.stdin.isatty() else "Nothing done (no yes; --yes goes on without asking).")
    made = []
    make_dirs(work, made)
    try:
        for i, n in enumerate(todo, 1):
            say(f"[{i} of {len(todo)}]")
            fetch_pack(by[n], base, into, work, False, True)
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
    p.add_argument("--from", dest="from_", metavar="WHERE", help="the folder the packs were downloaded into, or the address of their list (packs.json); "
                   "left out: a packs.json beside the program, else this version's own on the net")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--full", action="store_true", help="with the full textures (the largest textures at twice the size)")
    g.add_argument("--all", action="store_true", help="every pack of the list")
    g.add_argument("--only", metavar="NAME,...", help="only these packs, and what they need")
    p.add_argument("--again", action="store_true", help="also the packs that are here already (to put damaged files right)")
    p.add_argument("--list", action="store_true", help="only show what there is")
    p.add_argument("--yes", action="store_true", help="do not ask")
    p = sub.add_parser("check", help="check every file against its sum")
    p.add_argument("--into", required=True, help=argparse.SUPPRESS)
    name = os.environ.get("FAPACK_NAME")
    if name:  # (started by get-art.sh, whose words are these)
        for p in sub.choices.values():
            p.usage = f"{name} [--from WHERE] [--full | --all | --only NAME,...] [--again] [--list] [--yes]\n       {name} --check"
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
            a.folder, a.own = a.into, True
            cmd_verify(a)
    except FetchError as e:
        print(plain(e, 2000), file=sys.stderr)
        sys.exit(e.code)
    except Exception as e:  # (a folder that may not be written, a lost drive, a record nobody can read)
        print(f"Stopped: {'' if isinstance(e, OSError) else type(e).__name__ + ': '}{plain(e, 500)}", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        print("\nStopped. Start it again and it goes on from here: what is downloaded stays.", file=sys.stderr)
        sys.exit(130)


if __name__ == "__main__":
    main()
