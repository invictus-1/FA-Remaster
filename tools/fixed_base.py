"""The built Windows program always loads at the address it was linked for (Chris's go-ahead, 2026-12-07).

A saved game (docs/save-load.md) is the game's memory, with pointers into the program, so the program must lie where it
lay when it saved, also after the PC was started again. Windows moves a program at each start of the PC only when its
header allows it (DYNAMIC_BASE 0x40, HIGH_ENTROPY_VA 0x20): both are cleared after the link. The price: that protection
is off for the program's own file (the system's DLLs keep theirs, and data still cannot run as code).

    from fixed_base import fix_base; fix_base("moho64.exe")      or      py tools/fixed_base.py moho64.exe
"""
import struct
import sys


def fix_base(exe):
    with open(exe, "r+b") as f:
        head = f.read(4096)
        pe = struct.unpack_from("<I", head, 0x3C)[0]
        if head[:2] != b"MZ" or head[pe:pe + 4] != b"PE\0\0":
            raise ValueError(exe + " is not a Windows program")
        at = pe + 24 + 70  # the optional header's DllCharacteristics
        f.seek(at)
        f.write(struct.pack("<H", struct.unpack_from("<H", head, at)[0] & ~0x60))


if __name__ == "__main__":
    fix_base(sys.argv[1])
