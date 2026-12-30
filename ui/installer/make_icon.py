#!/usr/bin/env python3
"""make_icon.py - an icon file (.ico) from its pictures. Only for making launcher.ico and game.ico anew; the build takes
the two files as they lie here.

    py -X utf8 ui/installer/make_icon.py <out.ico> <large.png> [<small.png>]

large.png: square, 256 pixels or more, with a transparent ground. small.png: a simpler drawing for the sizes up to 32
pixels, where the large one's detail is lost. Each size is stored as a PNG inside the .ico (Windows Vista and later read
PNG icons at every size). Needs Pillow.
"""
import io, struct, sys

from PIL import Image

SIZES = (16, 20, 24, 32, 40, 48, 64, 256)
SMALL = 32


def scaled(path, size):
    im = Image.open(path).convert("RGBA")
    if im.width != im.height or im.width < 256:
        sys.exit(f"make_icon: {path}: {im.width}x{im.height}, not a square of 256 pixels or more")
    # (scaled with the colours times their cover, so that a clear edge takes no colour from what lies under it)
    return im.convert("RGBa").resize((size, size), Image.LANCZOS, reducing_gap=3.0).convert("RGBA")


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    out, large, small = sys.argv[1], sys.argv[2], sys.argv[-1]
    blobs = []
    for s in SIZES:
        f = io.BytesIO()
        scaled(small if s <= SMALL else large, s).save(f, "PNG", optimize=True)
        blobs.append(f.getvalue())
    head, at = struct.pack("<HHH", 0, 1, len(SIZES)), 6 + 16 * len(SIZES)
    for s, b in zip(SIZES, blobs):
        head += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(b), at)
        at += len(b)
    with open(out, "wb") as f:
        f.write(head + b"".join(blobs))
    print(f"make_icon: {out} ({len(SIZES)} sizes, {at} bytes)")


if __name__ == "__main__":
    main()
