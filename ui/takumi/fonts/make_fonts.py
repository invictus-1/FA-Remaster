"""Makes the two font files the map tool's window uses from Inter (rsms.me/inter, SIL Open Font License 1.1, OFL.txt here).

    py make_fonts.py <Inter.woff2, the variable font>     (needs fonttools and brotli)

Two weights of it (500 for text, 650 for titles), the letters of Latin, Greek and Cyrillic writing, figures of equal width (the
font's own "tnum") and the plain round a ("cv11") as the ordinary ones: Dear ImGui reads no font features.
"""
import os, sys
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from fontTools import subset

HERE = os.path.dirname(os.path.abspath(__file__))
LETTERS = [*range(0x20, 0x7f), *range(0xa0, 0x180), *range(0x370, 0x530), 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2026, 0x2032, 0x20ac,
           0x2190, 0x2192, 0x2212, 0x00d7]


def single(font, tag):
    """The glyphs a feature puts in another's place, one for one."""
    out, gsub = {}, font["GSUB"].table
    for record in gsub.FeatureList.FeatureRecord:
        if record.FeatureTag != tag:
            continue
        for i in record.Feature.LookupListIndex:
            for table in gsub.LookupList.Lookup[i].SubTable:
                table = getattr(table, "ExtSubTable", table)
                out.update(getattr(table, "mapping", {}) or {})
    return out


def make(source, weight, name):
    font = TTFont(source)
    axes = {a.axisTag: a.defaultValue for a in font["fvar"].axes}
    axes["wght"] = weight
    if "opsz" in axes:
        axes["opsz"] = 14
    font = instancer.instantiateVariableFont(font, axes)
    swap = {}
    for tag in ("tnum", "cv11"):
        swap.update(single(font, tag))
    for table in font["cmap"].tables:
        for code, glyph in list(table.cmap.items()):
            table.cmap[code] = swap.get(glyph, glyph)
    options = subset.Options()
    options.layout_features = []
    options.hinting = False
    options.name_IDs = [0, 1, 2, 4, 5, 6, 13, 14]
    options.notdef_outline = True
    cut = subset.Subsetter(options)
    cut.populate(unicodes=LETTERS)
    cut.subset(font)
    font.flavor = None
    out = os.path.join(HERE, name)
    font.save(out)
    print(out, os.path.getsize(out), "bytes,", len(font.getBestCmap()), "letters;", font["name"].getDebugName(5), "|", font["name"].getDebugName(0), "|", font["name"].getDebugName(13))


make(sys.argv[1], 500, "Inter-Medium.ttf")
make(sys.argv[1], 650, "Inter-Semibold.ttf")
