// The game's virtual file system ("DISK" in the original): an ordered list of search paths,
// each a host directory or a zip archive mounted at a virtual directory. Virtual paths are
// lower case with forward slashes ("/lua/system/blueprints.lua"). When several search paths
// hold the same virtual file, the one mounted first wins.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/zip.h"

namespace moho {

class Vfs {
 public:
  struct FileInfo {
    bool isFolder = false;
    bool isReadOnly = false;
    uint64_t size = 0;
    int64_t writeTime = 0;
  };

  // Normalize a virtual path: lower case, '/', "." and ".." collapsed, leading '/'.
  static std::string Normalize(std::string_view path);

  // Add a search path. hostPath is a directory or an archive; mountPoint is a virtual dir.
  // Returns false when the host path does not exist.
  bool Mount(const std::string& hostPath, const std::string& mountPoint);

  // Add a search path that holds one file, `vpath`, whose bytes the host keeps in memory: nothing is written to
  // disk, so programs running side by side each see their own. It takes its place in the search order as Mount
  // does: mounted before the init file's paths, it wins over a file of the same path in them, and the other files
  // of their folder stay visible. Returns false when an earlier search path already provides `vpath`.
  // `quiet`: no line in the log (for thousands at once: the caller says their number).
  bool MountMemoryFile(std::string_view vpath, std::string text, bool quiet = false);
  // Replace the bytes of a file MountMemoryFile mounted; false when `vpath` is no such file. Not while another
  // thread may read that file.
  bool SetMemoryFile(std::string_view vpath, std::string text);

  bool Exists(std::string_view vpath) const;
  bool IsFolder(std::string_view vpath) const;
  std::optional<FileInfo> GetFileInfo(std::string_view vpath) const;
  std::optional<std::string> ReadFile(std::string_view vpath) const;
  // Parts of a file, each an offset and a size: each answer is what ReadFile(vpath).substr(offset, size) gives (short at the
  // end, empty from it on). Of a loose file only these bytes are read; a file in an archive or in memory, and one that is
  // filled (below), is read whole once and the parts are cut out. Any thread, as ReadFile.
  std::optional<std::vector<std::string>> ReadParts(std::string_view vpath, const std::vector<std::pair<uint64_t, uint64_t>>& parts) const;

  // A file whose first eight bytes are kPartMark is only a part: what the packs hold of a file that is otherwise the game's
  // own. ReadFile hands such a one to the filler and returns its answer (nothing: as if it could not be read); every other
  // file, and every file while no filler is set, comes back as it is stored. Set once, before other threads read. The filler
  // is called on whichever thread reads, several at a time, with no lock held: it may read through this Vfs itself (not its own
  // path by ReadFile: that would not end), and what it keeps lies outside the game's block (core/sim_heap.h). A mod's or a
  // map's file may begin with the mark too: its bytes are to be read as a stranger's. What maps a loose file by itself (wave
  // banks, movies) does not come this way: no such file is to be stored as a part.
  // GetFileInfo's size stays the stored file's.
  static constexpr std::string_view kPartMark = "FARPART1";
  using Filler = std::function<std::optional<std::string>(const std::string& vpath, std::string bytes)>;
  void SetFiller(Filler filler) { filler_ = std::move(filler); }

  // The file of this size and CRC-32 at `vpath` from whichever search path has it, those an earlier one hides too (a mod's
  // own version of a file hides the game's). Of an archive's files the directory names both numbers: HasVersion reads none of
  // them. ReadVersion checks the bytes it read and gives them as stored, never through the filler.
  bool HasVersion(std::string_view vpath, uint64_t size, uint32_t crc) const;
  std::optional<std::string> ReadVersion(std::string_view vpath, uint64_t size, uint32_t crc) const;

  // All files under `dir` (recursively) whose name matches `pattern`, sorted.
  std::vector<std::string> FindFiles(std::string_view dir, std::string_view pattern) const;

  // Host path -> virtual path ("DiskToLocal"). Virtual paths are returned normalized.
  std::string ToLocal(std::string_view sysOrLocalPath) const;

  // The chunk name the original gives a script: "@" + display host path of the file.
  std::string ChunkName(std::string_view vpath) const;

  size_t MountCount() const { return mounts_.size(); }
  size_t FileCount() const { return files_.size(); }

 private:
  struct MountPoint {
    std::string display;     // "c:\users\...\lua.nx2" (empty for a memory file)
    std::string hostPath;    // resolved host path
    std::string mountPoint;  // "/" or "/mods/x/"
    std::unique_ptr<ZipArchive> zip;
    bool memory = false;     // MountMemoryFile: the one file's bytes are `text`
    std::string text;
  };
  struct FileRef {
    uint32_t mount = 0;
    uint32_t entry = 0;   // zip entry index (archives)
    std::string relHost;  // relative host path (directories), original case
    uint64_t size = 0;
    int64_t writeTime = 0;
  };
  std::vector<MountPoint> mounts_;
  std::map<std::string, FileRef> files_;  // first mount wins
  std::map<std::string, std::vector<FileRef>> hidden_;  // the later mounts' files of a path that files_ holds, in their order
  std::set<std::string> dirs_;
  Filler filler_;

  // A mod's folders are mounted while other threads may be reading (a menu's map opening behind the game's start): held
  // shared round every look into the three lists above, alone round every change of them, never round the reading itself.
  mutable std::shared_mutex listsMutex_;

  void AddFile(const std::string& vpath, FileRef ref);

  // Where a file's bytes lie, taken from the lists under their lock: read after it.
  struct Place {
    const ZipArchive* zip = nullptr;  // (an archive once mounted stays where it is: only the lists move)
    uint32_t entry = 0;
    std::string host;
    std::optional<std::string> text;  // (a memory file's bytes)
  };
  Place PlaceOf(const FileRef& ref) const;  // the lock held
  static std::optional<std::string> ReadPlace(Place& place);
  std::vector<Place> VersionsOf(std::string_view vpath, uint64_t size) const;
};

}  // namespace moho
