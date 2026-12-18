// [hangdump] A watch for a viewer that has stopped: with MOHO64_HANG_DUMP=<seconds> set, when no frame has ended for that
// long (from the start, until the first), every thread's stack is written to stderr once, by function and line (dbghelp,
// loaded when needed; the exe's .pdb beside it), and again after the next stop. For finding where a hang is, without a
// debugger (render/tools/symbolize_hang.py names the program's own frames afterwards). The stacks on Windows (x64) only; elsewhere
// the watch's lines alone (that it is on, each stop and how long).
// [stalldump] Also in games (WorldPicture::DrawToWindow: a frame drawn is a beat), and down to 0.05 s, for the frames that
// stall a moment (MOHO64_HANG_DUMP=0.1: where a frame of 0.1 s or longer waits); at most 30 dumps a run (the viewer's too), the
// time a dump takes not counted against the next frame. A held thread's return addresses are only unwound while it is held
// (no heap, no dbghelp, no print), and a thread held longer than half a second is let go: a stall cannot become a hang.
// A game minimised, or a long load without frames drawn, is dumped once as well: read the dump's lines with that in mind.
#pragma once

namespace render {

// Starts the watch (once; nothing when the variable is not set).
void HangDumpStart();
// A frame has ended.
void HangDumpBeat();

}  // namespace render
