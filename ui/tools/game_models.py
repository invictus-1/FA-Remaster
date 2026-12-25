"""Models of ours that hold points of the game's own: the packs carry our part only, the program adds the game's while it reads
(ui/app/game_points.h says the same from the other side).

part(data, bases) makes the file that ships: every point that lies on a point of the game's model of the same unit becomes a number
into that model and the difference of the bits (0 where they are equal); a point that is the game's with its whole part moved, turned
or sized the same with that move; every bone against the game's bone of its name; and every triangle whose three corners make a
triangle of the game's a number into the game's. whole(part, read) puts it together again, byte for byte.

    "FARPART1", then little-endian numbers of 32 bits:
    the whole file's length, its CRC-32, how many bases, how many moves
    each base:  length, CRC-32, the path's length, the path (filled up with zeros to a multiple of 4);
                where its points begin and how many they are, the same of its bones, of its triangles, the bytes of an index
    each move:  the number of the base; the first of its points that are moved and how many, the same of its triangles (a part of
                the base alone: a factory has some seventy moves); then 21 numbers of 64 bits: 12 for a place (three rows of
                four), 9 for a direction
    points:     where they begin in the whole file (17 words each) and how many; for each a number (0 none, else 1 + the place among
                the points of all the bases and then of all the moved bases, one after the other), then for each a mask
                (bit n set: word n is the base's plus what stands in the file, modulo 2 to the 32nd)
    bones:      the same with 27 words each, the moved bases left out
    triangles:  where they begin, how many, the bytes of an index; for each a number (0 none, else 1 + 6 x the triangle's place
                among all the bases' and the moved bases' + the order of its corners): what stands in the file is the difference to
                the first of our points that lies on that corner
    the file itself, with all that taken off
"""
import json, os, struct, zipfile, zlib

MAGIC = b"FARPART1"
NEAR = 1 / 20000  # a point lies on another within this share of the model's size
POINT, BONE = 17, 27  # words
ORDERS = ((0, 1, 2), (1, 2, 0), (2, 0, 1), (0, 2, 1), (2, 1, 0), (1, 0, 2))


class Bad(Exception):
    pass


def _np():
    import numpy
    return numpy


def shape(b):
    """((first point, points), (first bone, bones)) of an .scm file; None when it is none."""
    if len(b) < 48 or b[:4] != b"MODL":
        return None
    h = struct.unpack_from("<11i", b, 4)
    points, bones = (h[3], h[5]), (h[1], h[10])
    if min(points + bones) < 0 or points[0] + points[1] * 68 > len(b) or bones[0] + bones[1] * 108 > len(b):
        return None
    return points, bones


def _records(b, at, count, words):
    return _np().frombuffer(b, "<u4", count * words, at).reshape(-1, words)


def _pairs(ours, theirs, t, each=None):
    """(i, j) of every ours[i] and theirs[j] no farther apart than `t` in each direction and in all (`each`: a t for each of theirs)."""
    np = _np()
    cell, low = 4.0 * t, theirs.min(axis=0) - 8 * t
    inside = np.nonzero(((ours > low) & (ours < theirs.max(axis=0) + 8 * t)).all(axis=1))[0]
    ours = ours[inside]

    def key(p):
        c = np.floor((p - low) / cell).astype(np.int64)
        return (c[:, 0] * 73856093) ^ (c[:, 1] * 19349663) ^ (c[:, 2] * 83492791)
    k = key(theirs)
    order = np.argsort(k, kind="stable")
    k = k[order]
    found = []
    for sx in (-t, t):
        for sy in (-t, t):
            for sz in (-t, t):  # (the cells its eight corners lie in: whatever is near lies in one of them)
                q = key(ours + np.array([sx, sy, sz]))
                a, z = np.searchsorted(k, q, "left"), np.searchsorted(k, q, "right")
                n = z - a
                i = np.repeat(np.arange(len(q)), n)
                if len(i):
                    j = order[np.repeat(a - np.concatenate(([0], np.cumsum(n)[:-1])), n) + np.arange(n.sum())]
                    found.append(i.astype(np.int64) * len(theirs) + j)
    if not found:
        return np.zeros(0, np.int64), np.zeros(0, np.int64)
    both = np.unique(np.concatenate(found))
    i, j = both // len(theirs), both % len(theirs)
    near = ((ours[i] - theirs[j]) ** 2).sum(axis=1) <= (t if each is None else each[j]) ** 2
    return inside[i[near]], j[near]


def _alike(a, b, floats, near):
    """The mask of the words of `a` and `b` (records side by side) that are equal, or two numbers within `near`."""
    np = _np()
    same = a == b
    with np.errstate(invalid="ignore"):
        x, y = a[:, :floats].copy().view("<f4").astype(np.float64), b[:, :floats].copy().view("<f4").astype(np.float64)
        same[:, :floats] |= np.abs(x - y) <= near
    return same


def points_on(b, base):
    """(which point of the base each point of `b` lies on or -1, the mask of its words that are the base's too)."""
    return _on(b, _records(base, *shape(base)[0], POINT))


def _on(b, o, only=None, group=None):
    """`only`: the points of `b` still looked for. `group`: a number for each of `o`, rising: a point goes to the first group that has it."""
    np = _np()
    a = _records(b, *shape(b)[0], POINT)
    on, mask = np.full(len(a), -1, np.int64), np.zeros(len(a), np.uint32)
    if not len(o) or not len(a):
        return on, mask
    with np.errstate(invalid="ignore"):
        pa, po = a[:, :3].copy().view("<f4").astype(np.float64), o[:, :3].copy().view("<f4").astype(np.float64)
    if not np.isfinite(po).all():
        raise Bad("a model of the game's with places that are no numbers")
    pa[~np.isfinite(pa).all(axis=1)] = 1e30
    if only is not None:
        pa[~only] = 1e30
    if group is None:
        near = np.full(len(po), max(float(np.ptp(po, axis=0).max()) * NEAR, 1e-9))
    else:
        first = np.nonzero(np.diff(group, prepend=-1))[0]
        size = (np.maximum.reduceat(po, first) - np.minimum.reduceat(po, first)).max(axis=1)
        near = np.maximum(np.repeat(size, np.diff(np.append(first, len(po)))) * NEAR, 1e-9)
    i, j = _pairs(pa, po, float(near.max()), near)
    if not len(i):
        return on, mask
    if group is not None:
        least = np.full(len(a), np.iinfo(np.int64).max)
        np.minimum.at(least, i, group[j])
        keep = group[j] == least[i]
        i, j = i[keep], j[keep]
    same = _alike(a[i], o[j], 16, 1e-3)
    same[:, :3] = True
    best = np.lexsort((j, -same.sum(axis=1), i))  # (of several at one place the one most alike)
    first = best[np.concatenate(([True], i[best][1:] != i[best][:-1]))]
    on[i[first]] = j[first]
    mask[i[first]] = (same[first] * (1 << np.arange(POINT, dtype=np.int64))).sum(axis=1).astype(np.uint32)
    return on, mask


def bones_on(b, bases):
    """For each bone (its base or -1, its place there, the mask of the words that are that bone's too). Not by the name: a model
    may have two bones of one name, or the game's under another. The most alike of all the bases' is taken."""
    np = _np()
    at, n = shape(b)[1]
    where, on, mask, best = np.full(n, -1, np.int64), np.full(n, -1, np.int64), np.zeros(n, np.uint32), np.zeros(n, np.int64)
    mine = _records(b, at, n, BONE)
    for k, base in enumerate(bases):
        bat, bn = shape(base)[1]
        theirs = _records(base, bat, bn, BONE)
        for i in range(n if bn else 0):
            same = _alike(np.repeat(mine[i:i + 1], bn, axis=0), theirs, 23, 1e-4)
            score = same[:, :23].sum(axis=1)
            j = int(score.argmax())
            if score[j] > best[i]:
                where[i], on[i], best[i] = k, j, score[j]
                mask[i] = int((same[j] * (1 << np.arange(BONE, dtype=np.int64))).sum())
    return where, on, mask


def triangles(b):
    """(where they begin, how many, the bytes of an index)."""
    h = struct.unpack_from("<11i", b, 4)
    wide = 4 if h[0] == 6 else 2
    if min(h[6], h[7]) < 0 or h[6] + h[7] * wide > len(b):
        return 48, 0, wide
    return h[6], h[7] // 3, wide


def _corners(b):
    at, n, wide = triangles(b)
    return _np().frombuffer(b, "<u4" if wide == 4 else "<u2", n * 3, at).reshape(-1, 3).astype(_np().int64)


def moved(points, move):
    """The records of `points` under a move of 21 numbers, step for step as the program does it."""
    np = _np()
    out = points.copy()
    f = points[:, :12].copy().view("<f4").astype(np.float64)
    with np.errstate(all="ignore"):
        for v in range(4):
            for r in range(3):
                row = move[r * 4:r * 4 + 4] if v == 0 else move[12 + r * 3:15 + r * 3]
                a, b, c = f[:, v * 3] * row[0], f[:, v * 3 + 1] * row[1], f[:, v * 3 + 2] * row[2]
                a = a + b
                a = a + c
                if v == 0:
                    a = a + row[3]
                out[:, v * 3 + r] = a.astype("<f4").view("<u4")
    return out


def move_of(m):
    """The 21 numbers for a move given as 12 (three rows of four)."""
    np = _np()
    m = np.asarray(m, np.float64).reshape(3, 4)
    size = abs(np.linalg.det(m[:, :3])) ** (1 / 3)
    if not np.isfinite(m).all() or not 1e-6 < size < 1e6:
        raise Bad("a move that flattens the part or is none")
    return [float(x) for x in m.ravel()] + [float(x) for x in (m[:, :3] / size).ravel()]


def _places(theirs):
    """For each point the first one that lies at the very same place."""
    np = _np()
    if not len(theirs):
        return np.zeros(0, np.int64)
    _, first, back = np.unique(theirs[:, :3], axis=0, return_index=True, return_inverse=True)
    return first[back.reshape(-1)]


def _firsts(points, places):
    """For each place of the bases the first of our points that lies there, -1: none."""
    np = _np()
    first = np.full(len(places), -1, np.int64)
    on = np.nonzero(points > 0)[0][::-1]
    first[places[points[on].astype(np.int64) - 1]] = on
    return first


def part(data, bases, moves=()):
    """The file that ships for `data`, or None when it holds nothing of `bases` ([(path, bytes)], the preferred ones first), nor
    of parts of them that were moved: `moves` = [(path of a base, 12 numbers)]."""
    np = _np()
    mine = shape(data)
    if not mine:
        raise Bad("no .scm file")
    bases = [(p.lower(), b) for p, b in bases]
    if odd := [p for p, b in bases if not shape(b)]:
        raise Bad(f"{odd[0]} is no model")
    n, bn = mine[0][1], mine[1][1]
    points, pmask, bones, bmask = np.zeros(n, np.int64), np.zeros(n, np.uint32), np.zeros(bn, np.int64), np.zeros(bn, np.uint32)
    use = []  # (base, move or None, on, mask, bones on, mask)
    done = np.zeros(n, bool)
    bwhere, bplaces, bm = bones_on(data, [b for _, b in bases])
    for k, (p, b) in enumerate(bases):
        on, mask = points_on(data, b)
        on, bon = np.where(done, -1, on), np.where(bwhere == k, bplaces, -1)
        if (on >= 0).any() or (bon >= 0).any():
            use.append((k, None, on, mask, bon, bm))
            done |= on >= 0
    lay = []  # (every move's points one after the other, looked through at once: a factory has hundreds of moves)
    for path, m in moves:
        k = next((k for k, (p, b) in enumerate(bases) if p == path.lower()), None)
        if k is None:
            raise Bad(f"a part moved from {path}, which is not among the bases")
        m = move_of(m)
        lay.append((k, m, moved(_records(bases[k][1], *shape(bases[k][1])[0], POINT), m)))
    if lay and not done.all():
        start = np.cumsum([0] + [len(z[2]) for z in lay])
        group = np.repeat(np.arange(len(lay)), np.diff(start))
        on, mask = _on(data, np.concatenate([z[2] for z in lay]), ~done, group)
        of = np.where(on >= 0, group[np.maximum(on, 0)], -1)
        for g in np.unique(of[of >= 0]):
            use.append((lay[g][0], lay[g][1], np.where(of == g, on - start[g], -1), mask, None, None))
        done |= on >= 0
    if not use:
        return None
    order = [k for k in range(len(bases)) if any(u[0] == k for u in use)]
    taken = [bases[k] for k in order]
    moving = []
    for k, m, on, *_ in use:
        if m:  # (of a moved base only from the first to the last point used, and the triangles between those)
            hit = on[on >= 0]
            low, high = int(hit.min()), int(hit.max()) + 1
            c = _corners(bases[k][1])
            t = np.nonzero(((c >= low) & (c < high)).all(axis=1))[0]
            moving.append((order.index(k), m, low, high - low, *((int(t[0]), int(t[-1] - t[0]) + 1) if len(t) else (0, 0))))
    all_ = sum(shape(b)[0][1] for _, b in taken) + sum(z[3] for z in moving)
    if len(taken) > 64 or len(moving) > 1024 or all_ > 2000000 or sum(len(b) for _, b in taken) > 256 << 20:  # (what the program takes)
        raise Bad(f"{len(taken)} models of the game's, {len(moving)} moves, {all_} points: more than the program takes")
    place, bplace, sizes = {}, {}, [shape(b) for _, b in taken]
    before = 0
    for x, (_, count) in enumerate(z[0] for z in sizes):
        place[(x, None)] = before
        before += count
    for y, (x, _, low, n_moved, *_) in enumerate(moving):
        place[(x, y)] = before - low
        before += n_moved
    before = 0
    for x, (_, count) in enumerate(z[1] for z in sizes):
        bplace[x] = before
        before += count
    y = 0
    for k, m, on, mask, bon, bm in use:
        x, hit = order.index(k), on >= 0
        points[hit], pmask[hit] = place[(x, y if m else None)] + on[hit] + 1, mask[hit]
        y += m is not None
        if bon is not None:
            hit = bon >= 0
            bones[hit], bmask[hit] = bplace[x] + bon[hit] + 1, bm[hit]
    head = [struct.pack("<8s4I", MAGIC, len(data), zlib.crc32(data), len(taken), len(moving))]
    for path, b in taken:
        name = path.encode("utf-8")
        head.append(struct.pack("<3I", len(b), zlib.crc32(b), len(name)) + name + bytes(-len(name) % 4) + struct.pack("<7I", *shape(b)[0], *shape(b)[1], *triangles(b)))
    for x, m, *part_ in moving:
        head.append(struct.pack("<5I21d", x, *part_, *m))
    head.append(struct.pack("<2I", *mine[0]) + points.astype("<u4").tobytes() + pmask.astype("<u4").tobytes())
    head.append(struct.pack("<2I", *mine[1]) + bones.astype("<u4").tobytes() + bmask.astype("<u4").tobytes())
    out = bytearray(data)
    files = [b for _, b in taken]
    theirs = _all_points(files, moving)
    _add(out, mine[0], POINT, points, pmask, theirs, -1)
    _add(out, mine[1], BONE, bones, bmask, np.concatenate([_records(b, *shape(b)[1], BONE) for b in files]), -1)
    places, corners = _places(theirs), _all_corners(files, moving)
    at, count, wide = triangles(data)
    ours, tris = _corners(data), np.zeros(count, np.int64)
    first = _firsts(points, places)
    if count and len(corners):
        inside = (ours < n).all(axis=1)
        on = np.where(inside[:, None], points[np.minimum(ours, max(n - 1, 0))], 0)
        full = np.nonzero((on > 0).all(axis=1))[0]
        good = (corners < len(places)).all(axis=1)
        known = {}
        for t in np.nonzero(good)[0]:
            c = places[corners[t]]
            for o, z in enumerate(ORDERS):
                known.setdefault((c[z[0]], c[z[1]], c[z[2]]), 1 + 6 * int(t) + o)
        for i in full:
            tris[i] = known.get(tuple(places[on[i] - 1]), 0)
        _tris(out, at, wide, tris, corners, places, first, -1)
    head.append(struct.pack("<3I", at, count, wide) + tris.astype("<u4").tobytes())
    made = b"".join(head) + bytes(out)
    if whole(made, lambda path, size, crc: next((b for p, b in taken if p == path and len(b) == size and zlib.crc32(b) == crc), None)) != data:
        raise Bad("it does not come out again as it was")
    return made


def _all_points(files, moving):
    own = [_records(b, *shape(b)[0], POINT) for b in files]
    return _np().concatenate(own + [moved(own[x][low:low + n], m) for x, m, low, n, *_ in moving])


def _all_corners(files, moving):
    np = _np()
    own, out, before = [_corners(b) for b in files], [], 0
    parts = [(x, 0, shape(b)[0][1], 0, len(own[x])) for x, b in enumerate(files)] + [(x, *rest) for x, _, *rest in moving]
    for x, low, n, t, tn in parts:
        c = own[x][t:t + tn] - low
        out.append(np.where(((c >= 0) & (c < n)).all(axis=1)[:, None], c + before, 1 << 40))
        before += n
    return np.concatenate(out) if out else np.zeros((0, 3), np.int64)


def _add(out, where, words, refs, masks, theirs, sign):
    np = _np()
    at, n = where
    if not n or not len(theirs):
        return
    rec = _records(bytes(out[at:at + n * words * 4]), 0, n, words)
    use = (np.asarray(masks, np.uint32)[:, None] >> np.arange(words, dtype=np.uint32) & 1).astype(bool) & (refs > 0)[:, None]
    base = theirs[np.maximum(refs, 1).astype(np.int64) - 1]
    out[at:at + n * words * 4] = np.where(use, rec + base if sign > 0 else rec - base, rec).astype("<u4").tobytes()


def _tris(out, at, wide, tris, corners, places, first, sign):
    np = _np()
    kind = "<u4" if wide == 4 else "<u2"
    hit = np.nonzero(tris > 0)[0]
    if not len(hit):
        return
    rec = np.frombuffer(bytes(out[at:at + len(tris) * 3 * wide]), kind).reshape(-1, 3).astype(np.int64)
    t, o = (tris[hit] - 1) // 6, (tris[hit] - 1) % 6
    base = first[places[corners[t[:, None], np.asarray(ORDERS)[o]]]]
    rec[hit] = (rec[hit] + sign * base) % (1 << (8 * wide))
    out[at:at + len(tris) * 3 * wide] = rec.astype(kind).tobytes()


def _head(made):
    """(length, CRC-32, bases [(path, length, CRC-32)], how many moves, where what follows the bases begins)."""
    if made[:8] != MAGIC:
        raise Bad("not one of these files")
    full, crc, n, moves = struct.unpack_from("<4I", made, 8)
    at, out = 24, []
    for _ in range(n):
        size, sum_, length = struct.unpack_from("<3I", made, at)
        out.append((made[at + 12:at + 12 + length].decode("utf-8"), size, sum_))
        at += 12 + length + -length % 4 + 28
    return full, crc, out, moves, at


def bases_of(made):
    """[(path, length, CRC-32)] of a file part() made; None for any other file."""
    return _head(made)[2] if made[:8] == MAGIC else None


def whole(made, read):
    """The file as it was; `read(path, length, crc)` gives a base's bytes, None when there is none such."""
    np = _np()
    full, crc, bases, moves, at = _head(made)
    files = [read(*b) for b in bases]
    if None in files:
        raise Bad(f"no {bases[files.index(None)][0]} of that kind")
    moving = []
    for _ in range(moves):
        x, low, n, t, tn, *m = struct.unpack_from("<5I21d", made, at)
        moving.append((x, m, low, n, t, tn))
        at += 188
    out = bytearray(made[len(made) - full:])
    theirs = _all_points(files, moving)
    kept = None
    for words, base in ((POINT, theirs), (BONE, np.concatenate([_records(b, *shape(b)[1], BONE) for b in files]))):
        start, n = struct.unpack_from("<2I", made, at)
        refs, masks = np.frombuffer(made, "<u4", n, at + 8), np.frombuffer(made, "<u4", n, at + 8 + 4 * n)
        at += 8 + 8 * n
        _add(out, (start, n), words, refs, masks, base, 1)
        kept = refs if kept is None else kept
    start, n, wide = struct.unpack_from("<3I", made, at)
    tris = np.frombuffer(made, "<u4", n, at + 12).astype(np.int64)
    if at + 12 + 4 * n + full != len(made):
        raise Bad("cut short")
    places = _places(theirs)
    _tris(out, start, wide, tris, _all_corners(files, moving), places, _firsts(kept, places), 1)
    if zlib.crc32(out) != crc:
        raise Bad("its sum is another")
    return bytes(out)


def _own(data):
    """(the file as it lies in what ships, which of its points lean on nothing, which of its bones); both None for a whole file."""
    np = _np()
    if data[:8] != MAGIC:
        return data, None, None
    full, _, _, moves, at = _head(data)
    at += 188 * moves
    out = []
    for _ in range(2):
        n = struct.unpack_from("<I", data, at + 4)[0]
        out.append(np.frombuffer(data, "<u4", n, at + 8) == 0)
        at += 8 + 8 * n
    return data[len(data) - full:], *out


def _keys(rec):
    """A number of 64 bits for each place (three words) that is no plain one: none of its numbers 0, not all of them 64ths."""
    np = _np()
    with np.errstate(all="ignore"):
        f = rec[:, :3].copy().view("<f4").astype(np.float64)
        good = np.isfinite(f).all(axis=1) & (np.abs(f) > 1e-3).all(axis=1) & (f * 64 != np.floor(f * 64)).any(axis=1)
        w = rec[:, :3].astype(np.uint64)
        k = w[:, 0] * np.uint64(0x9E3779B97F4A7C15) ^ w[:, 1] * np.uint64(0xC2B2AE3D27D4EB4F)
        k = (k ^ k >> np.uint64(29)) * np.uint64(0xBF58476D1CE4E5B9) ^ w[:, 2] * np.uint64(0x165667B19E3779F9)
    return k, good


_EVERY = {}


def every_place(files, but=()):
    """The places of all the models `files` = [(archive, name)] that none of the models `but` has, as numbers, rising: for a check
    that shares nothing with part()."""
    np = _np()
    key = tuple(files), tuple(but)
    if key not in _EVERY:
        out = [np.zeros(0, np.uint64)]
        for a, n in files:
            b = _read(a, n)
            if shape(b):
                k, good = _keys(_records(b, *shape(b)[0], POINT))
                out.append(np.unique(k[good]))
        _EVERY[key] = np.setdiff1d(np.concatenate(out), every_place(but), assume_unique=False) if but else np.unique(np.concatenate(out))
    return _EVERY[key]


def exact_in(data, places):
    """How many points of a file as it ships stand to the bit where one of `places` does."""
    np = _np()
    data, ours, _ = _own(data)
    if not shape(data) or not len(places):
        return 0
    k, good = _keys(_records(data, *shape(data)[0], POINT))
    if ours is not None:
        good &= ours
    k = k[good]
    return int((places[np.minimum(np.searchsorted(places, k), len(places) - 1)] == k).sum())


def rests_in(data, bases):
    """How many bones of a file as it ships have the whole rest of a bone of the game's."""
    data, _, ours = _own(data)
    if not shape(data):
        return 0
    theirs = {bytes(r) for _, b in bases for r in _records(b, *shape(b)[1], BONE)[:, :23].copy()}
    return sum(bytes(r) in theirs for i, r in enumerate(_records(data, *shape(data)[1], BONE)[:, :23].copy()) if ours is None or ours[i])


def left_in(data, bases):
    """How many points of a file as it ships lie on a point of the game's: what a pack must hold none of."""
    np = _np()
    data, ours, _ = _own(data)  # (a point that leans on the game's stands there as a difference, mostly 0: no place)
    if not shape(data):
        return 0
    hit = np.zeros(shape(data)[0][1], bool)
    for _, b in bases:
        if shape(b):
            hit |= _on(data, _records(b, *shape(b)[0], POINT), ours)[0] >= 0
    return int(hit.sum())


def same_in(data, bases):
    """How many points of a file as it ships lie on one of `bases` and have its place in the texture too: no chance."""
    np = _np()
    data, ours, _ = _own(data)
    if not shape(data):
        return 0
    hit = np.zeros(shape(data)[0][1], bool)
    for _, b in bases:
        if shape(b):
            on, mask = _on(data, _records(b, *shape(b)[0], POINT), ours)
            hit |= (on >= 0) & (mask >> 12 & 3 == 3)
    return int(hit.sum())


_ZIPS = {}


class Models:
    """Where the game's models lie: {"/units/<id>/<name>.scm": (archive, name in it)}, the game's own and FAF's apart."""

    def __init__(self, game, faf):
        self.game, self.faf = self._list(os.path.join(game, "gamedata")), self._list(faf)
        if not self.game:
            raise OSError(f"{game}: no archives of the game with models there")

    @staticmethod
    def _list(folder):
        out = {}
        for n in sorted(os.listdir(folder), key=str.lower) if os.path.isdir(folder) else []:
            p = os.path.join(folder, n)
            if os.path.isfile(p) and zipfile.is_zipfile(p):
                with zipfile.ZipFile(p) as z:
                    for i in z.namelist():
                        low = "/" + i.lower().replace("\\", "/").strip("/")
                        if low.endswith(".scm"):
                            out.setdefault(low, (p, i))
        return out

    def known(self, unit):
        """Whether the game or FAF has a unit or a projectile of this name."""
        return any(p.split("/")[2] == unit.lower() for t in (self.game, self.faf) for p in t if p.startswith(("/units/", "/projectiles/")))

    def only_faf(self, unit):
        """Whether FAF has a unit of this name and the game itself does not: without FAF nothing would ever draw it."""
        at = f"/units/{unit.lower()}/"
        return any(p.startswith(at) for p in self.faf) and not any(p.startswith(at) for p in self.game)

    def of(self, unit, more=()):
        """[(path, archive, name)] a unit's models may lean on: the game's own of the unit, the nearest level first; FAF's only
        for a unit the game does not have; then `more` of the game's."""
        for table in (self.game, self.faf):
            own = sorted(p for p in table if p.startswith((f"/units/{unit.lower()}/", f"/projectiles/{unit.lower()}/")))
            if own:
                break
        own += [p for p in sorted(set(more)) if p not in own]
        lost = [p for p in own if p not in table and p not in self.game]
        if lost:
            raise Bad(f"{unit}: the game has no {lost[0]}")
        return [(p, *(table[p] if p in table else self.game[p])) for p in own]


def moves_of(path):
    """{unit: [(path of the game's model, 12 numbers)]} of the list of moved parts: [{"u": unit, "moves": [{"frm", "m"}]}]."""
    out = {}
    with open(path, encoding="utf-8-sig") as f:
        for r in json.load(f):
            seen, l = set(), []
            for m in r["moves"]:
                p = "/" + m["frm"].split(":", 1)[-1].strip("/").lower()
                k = p, tuple(round(x, 7) for x in m["m"])
                if k not in seen:
                    seen.add(k)
                    l.append((p, [float(x) for x in m["m"]]))
            out[r["u"].lower()] = l
    return out


def _read(archive, name):
    if archive not in _ZIPS:
        _ZIPS[archive] = zipfile.ZipFile(archive)
    return _ZIPS[archive].read(name)


def pack_unit(job):
    """A unit's models as they ship: (unit, [(its place in the list, the file or None: as it is)], the bases, how many points that
    only FAF's version of the unit has are left in them, how many moves no file used)."""
    unit, files, bases, moves, faf, all_game, all_faf = job
    bases = [(p, _read(a, n)) for p, a, n in bases]
    fafs = [(p, _read(a, n)) for p, a, n in faf]
    out, needs, left, used = [], set(), 0, set()
    for i, src in files:
        if isinstance(src, bytes):
            data = src
        else:
            with open(src, "rb") as f:
                data = f.read()
        if data[:8] == MAGIC:
            raise Bad(f"{unit}: {src if isinstance(src, str) else i} is such a part already")
        if data[:4] == b"MODL" and not shape(data):
            raise Bad(f"{unit}: {src if isinstance(src, str) else i}: its header is wrong")
        if not shape(data):  # (by its name alone a model: nothing the game could draw)
            out.append((i, None))
            continue
        made = part(data, bases, moves)
        if left_in(made or data, bases):
            raise Bad(f"{unit}: points of the game's are left in it")
        if n := exact_in(made or data, every_place(all_game)):
            raise Bad(f"{unit}: {n} points of {src if isinstance(src, str) else i} stand to the bit where one of the game's models has one")
        if rests_in(made or data, bases):
            raise Bad(f"{unit}: the rest of a bone of the game's is left in it")
        if made:
            _, _, there, k, at = _head(made)
            for z in range(k):
                x, *m = struct.unpack_from("<I16x12d", made, at + 188 * z)
                used.add((there[x][0], tuple(m)))
        out.append((i, made))
        needs.update(bases_of(made) if made else [])
        # (one that only lies near one of FAF's is chance: a few in a hundred thousand do)
        left += max(same_in(made or data, fafs) if fafs else 0, exact_in(made or data, every_place(all_faf, all_game)))
    return unit, out, sorted(needs), left, sum((p.lower(), tuple(m)) not in used for p, m in moves)
