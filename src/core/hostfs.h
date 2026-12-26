// Host file system access.
//
// The game's init and Lua files name host paths the Windows way ("C:/Program Files (x86)/...",
// backslashes or slashes, any letter case). This layer accepts those paths everywhere:
//  - on Windows they are used directly;
//  - on other hosts a drive mapping turns "C:/" into a host directory, and every lookup is
//    case-insensitive, so Linux test machines see the same files the game would.
#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace moho::hostfs {

// Map a Windows drive letter to a host directory (non-Windows hosts; ignored on Windows).
void MapDrive(char drive, const std::string& hostRoot);
// Map a Windows path prefix ("C:/Users/Player/Downloads/SupComLab") to a host directory.
// Longest matching prefix wins; checked before drive mappings (non-Windows hosts).
void MapPrefix(const std::string& windowsPrefix, const std::string& hostDir);

// The original engine's display form of a host path: lower case, backslashes, "." and ".."
// collapsed, no trailing separator. Example: "c:\users\player\downloads\supcomlab\gamedata".
std::string DisplayPath(std::string_view path);

// Forward-slash form with "." and ".." collapsed, original letter case kept.
std::string CleanPath(std::string_view path);

// Resolve to an existing host path (case-insensitive on non-Windows). Empty if missing.
std::string Resolve(std::string_view path);

bool IsDirectory(std::string_view path);
bool IsFile(std::string_view path);

struct FileStat {
  bool isFolder = false;
  bool isReadOnly = false;
  uint64_t size = 0;
  int64_t writeTime = 0;  // seconds since the Unix epoch
};
std::optional<FileStat> Stat(std::string_view path);

// Names of the entries of a directory (not "." or ".."), sorted the way NTFS lists them.
std::vector<std::string> ListDirectory(std::string_view dir);

// Win32 FindFirstFile semantics: "dir/*", "dir/*.nx2", "dir/mod_info.lua". Returns entry names
// (with "." and ".." when the pattern matches them, as Windows does), sorted like NTFS.
std::vector<std::string> Glob(std::string_view pattern);

// Case-insensitive Windows wildcard match ('*', '?'); "*.*" matches every name.
bool WildcardMatch(std::string_view pattern, std::string_view name);

std::optional<std::string> ReadFile(std::string_view path);
// Parts of a file, each an offset and a size; nothing else of it is read. Each answer is what ReadFile(path).substr(offset,
// size) gives: short at the file's end, empty from it on. With `unlessBegins` not empty: nothing for a file beginning so.
std::optional<std::vector<std::string>> ReadFileParts(std::string_view path, const std::vector<std::pair<uint64_t, uint64_t>>& parts,
                                                      std::string_view unlessBegins = {});
// What was written to the file is on the disk when this returns, not in the system's memory: called before a new file is
// renamed over a good one, so that a power cut leaves the one or the other.
bool FlushToDisk(std::FILE* f);
// False when the file could not be made, the disk took fewer bytes than given, or the close failed.
bool WriteFile(std::string_view path, std::string_view data, bool onDisk = false);  // (onDisk: FlushToDisk before it is closed)
// Renames `from` to `to` in one step, replacing `to` when it exists (the whole old file or the whole new one is
// there, never half of each). Both on one drive. False when it failed; `from` then stays.
// (Not "ReplaceFile": that is a macro under <windows.h>, which names the function ReplaceFileA in a file that has
// the header and ReplaceFile in one that has not, so the two did not link: ui request 59.)
bool RenameOver(std::string_view from, std::string_view to);
// Renames `from` to `to` in one step only if there is no `to` yet; false when there is, or when it failed: `from`
// then stays. (On a file system without such a move: a hard link, then `from` removed.)
bool MoveNew(const std::filesystem::path& from, const std::filesystem::path& to);

// The folder of the running program (forward slashes, UTF-8), "" when the system does not say.
std::string ProgramFolder();
std::filesystem::path ProgramFile();  // the running program itself; empty when the system does not say

std::string ToLower(std::string_view s);

}  // namespace moho::hostfs
