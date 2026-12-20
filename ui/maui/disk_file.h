// The place on the disk of one of the file system's files, when it is a plain file there: for a reader that wants a
// part of a big file instead of the whole of it (a map's picture at the start of its .scmap, mappreview.cpp; a film
// read as it plays, simple_controls.cpp). Ours, only about time.
#pragma once
#include <string>

#include "core/hostfs.h"
#include "core/vfs.h"

namespace moho::ui {

// Empty when the file lies in an archive or in memory, or its place is not known: read it whole then (Vfs::ReadFile).
// (The file system shows a file's place in lower case: enough on Windows; elsewhere a disk may hold two files that
// differ only in that, so always empty there.)
inline std::string PlainDiskFile(const Vfs& vfs, const std::string& name, const Vfs::FileInfo& info) {
#ifdef _WIN32
  // (an archive's names may be in an old code page, which a path of the disk cannot hold: not even asked for)
  if (info.isFolder || info.isReadOnly) return {};
  const std::string shown = vfs.ChunkName(name);
  if (shown.size() < 2 || shown[1] == '/') return {};  // ("@/maps/...": held in memory, no path of the disk)
  return hostfs::Resolve(shown.substr(1));
#else
  (void)vfs, (void)name, (void)info;
  return {};
#endif
}

}  // namespace moho::ui
