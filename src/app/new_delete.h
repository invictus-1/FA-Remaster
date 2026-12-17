// The program's memory as the operating system counts it (src/app/new_delete.cpp).
#pragma once

namespace moho {

// Gives back to the system what the program has freed and the allocator still holds. For the moment after a load: a load
// uses and frees several GB, and mimalloc looks at freed blocks again only when something else is freed, so they stayed
// counted against the machine's memory (private bytes 32 s after the start of the same game, four starts: 7.6 to
// 19.2 GB; with every block given back at once 7.0 to 7.3: the ui's measure, 2026-12-17).
// From any thread; it takes some time (not for a thread that draws). Nothing in a build without mimalloc.
void ReturnFreedMemory();

}  // namespace moho
