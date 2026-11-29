#!/usr/bin/env python3
"""make_icon.py - the setup's icon, drawn here (no outside art): a dark rounded tile, a cyan ring and a white
rising chevron, the same mark the window draws in its title strip.

    py -X utf8 ui/installer/make_icon.py <out.ico>

Each size (16 to 256 pixels) is drawn from distance functions with 4x4 samples per pixel for smooth edges and
stored as a PNG inside the .ico (Windows Vista and later read PNG icons at every size). Standard library only.
"""
import math, struct, sys, zlib

ACCENT = (0x3D, 0xD6, 0xF5)
WHITE = (0xF1, 0xF5, 0xFB)
TILE = (0x0A, 0x0F, 0x1C)


def seg_dist(px, py, ax, ay, bx, by):
    # The distance from a point to the segment a-b.
    vx, vy, wx, wy = bx - ax, by - ay, px - ax, py - ay
    t = max(0.0, min(1.0, (wx * vx + wy * vy) / (vx * vx + vy * vy)))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def rounded_box(px, py, half, r):
    # The signed distance to a rounded square centred on 0, 0.
    qx, qy = abs(px) - half + r, abs(py) - half + r
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def shade(u, v):
    """Colour (r, g, b, a in 0..1) at u, v in -0.5..0.5 of the icon."""
    col, alpha = (0, 0, 0), 0.0
    if rounded_box(u, v, 0.47, 0.13) <= 0:
        col, alpha = TILE, 1.0
    ring = abs(math.hypot(u, v) - 0.30)
    if ring <= 0.045:
        col = ACCENT
    w = 0.045
    if min(seg_dist(u, v, -0.15, 0.075, 0.0, -0.08), seg_dist(u, v, 0.0, -0.08, 0.15, 0.075)) <= w:
        col = WHITE
    return col, alpha


def draw(size):
    rows = []
    n = 4
    for y in range(size):
        row = bytearray([0])  # PNG filter type 0 for the row
        for x in range(size):
            r = g = b = a = 0.0
            for sy in range(n):
                for sx in range(n):
                    u = (x + (sx + 0.5) / n) / size - 0.5
                    v = (y + (sy + 0.5) / n) / size - 0.5
                    c, al = shade(u, v)
                    r += c[0] * al; g += c[1] * al; b += c[2] * al; a += al
            k = n * n
            if a > 0:
                row += bytes([int(r / a + 0.5), int(g / a + 0.5), int(b / a + 0.5), int(a / k * 255 + 0.5)])
            else:
                row += bytes([0, 0, 0, 0])
        rows.append(bytes(row))
    return png(size, size, b"".join(rows))


def png(w, h, raw):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    out = sys.argv[1]
    sizes = [16, 20, 24, 32, 40, 48, 64, 256]
    images = [draw(s) for s in sizes]
    head = struct.pack("<HHH", 0, 1, len(sizes))
    offset = 6 + 16 * len(sizes)
    dirs, blobs = b"", b""
    for s, img in zip(sizes, images):
        dirs += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(img), offset + len(blobs))
        blobs += img
    with open(out, "wb") as f:
        f.write(head + dirs + blobs)
    print(f"make_icon: {out} ({len(sizes)} sizes, {6 + len(dirs) + len(blobs)} bytes)")


if __name__ == "__main__":
    main()
