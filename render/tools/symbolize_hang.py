"""symbolize_hang.py LOG EXE: a hang dump (MOHO64_HANG_DUMP=<seconds>, hang_dump.h; the viewer's, or a game's log) with EXE's own frames by
function and line, by llvm-symbolizer (on the PATH: Visual Studio's LLVM tools). The exe names its symbols
moho64view.new.pdb (build.py links to that name, then renames it): a copy of moho64view.pdb by that name beside the exe.
([stalldump] frames after the first are return addresses: looked up one byte back, so that the line is the call's.)"""
import os
import re
import subprocess
import sys

log, exe = sys.argv[1], sys.argv[2]
text = open(log, encoding="utf-8", errors="replace").read()
for block in text.split("render: hang dump: thread ")[1:]:
    # (each frame line in order: every one after the thread's first is a return address, looked up one byte back)
    # (a game's log puts its level and "render:" before each line: a frame line is one that ends in [module+0x...])
    frames = [l for l in block.split("\n")[1:] if re.search(r"\[[^\]]+\+0x[0-9a-f]+\]\s*$", l)]
    mine = re.compile(r"\[" + re.escape(os.path.basename(exe)) + r"\+0x([0-9a-f]+)\]", re.IGNORECASE)
    offs = [int(m.group(1), 16) - (1 if i else 0) for i, l in enumerate(frames) for m in [mine.search(l)] if m]
    if len(offs) < 3:
        continue
    print("thread", block.split("\n")[0], len(offs), "frames of ours")
    r = subprocess.run(["llvm-symbolizer", "--obj=" + exe, "--relative-address", "--functions=short", "--no-inlines"],
                       input="\n".join("0x%x" % o for o in offs[:40]), capture_output=True, text=True)
    lines = [l for l in r.stdout.split("\n") if l.strip()]
    for i in range(0, len(lines) - 1, 2):
        where = lines[i + 1].split("fa-remaster-render")[-1]
        print("   ", lines[i], " ", where)
