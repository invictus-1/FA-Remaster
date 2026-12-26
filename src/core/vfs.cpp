#include "core/vfs.h"
#include "core/sim_heap.h"

#include <algorithm>
#include <filesystem>

#include "core/hostfs.h"
#include "core/log.h"

namespace fs = std::filesystem;

namespace moho {

std::string Vfs::Normalize(std::string_view path) {
  std::string clean = hostfs::CleanPath(path);
  clean = hostfs::ToLower(clean);
  if (clean.empty() || clean[0] != '/') clean.insert(clean.begin(), '/');
  return clean;
}

void Vfs::AddFile(const std::string& vpath, FileRef ref) {
  if (files_.count(vpath)) {  // an earlier search path already provides it
    hidden_[vpath].push_back(std::move(ref));
    return;
  }
  files_.emplace(vpath, std::move(ref));
  // Register parent directories.
  size_t p = vpath.rfind('/');
  while (p != std::string::npos && p > 0) {
    std::string dir = vpath.substr(0, p);
    if (!dirs_.insert(dir).second) break;
    p = dir.rfind('/');
  }
}

bool Vfs::Mount(const std::string& hostPath, const std::string& mountPoint) {
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  std::string resolved = hostfs::Resolve(hostPath);
  std::string mp = Normalize(mountPoint);
  if (mp.back() != '/') mp += '/';
  std::string display = hostfs::DisplayPath(hostPath);
  if (resolved.empty()) return false;
  Logf(LogLevel::Info, "DISK: AddSearchPath: '%s', mounted as '%s'", display.c_str(), mp.c_str());
  MountPoint m;
  m.display = display;
  m.hostPath = resolved;
  m.mountPoint = mp;
  std::error_code ec;
  if (fs::is_directory(fs::u8path(resolved), ec)) {
    std::vector<std::pair<std::string, FileRef>> found;
    // A file's path below the folder: the walk hands out every path as the folder's own path plus the names below
    // it, so the part after the folder is the answer. fs::relative gives the same names but looks both paths up on
    // the disk first (it opened the file and the folder once per file: most of the time of mounting the mod
    // folders). It stays as the fallback for a path that does not start with the folder's.
    const fs::path root = fs::u8path(resolved);
    size_t unnamed = 0;  // files whose name is no Unicode text (half a pair, as a broken unpacker leaves it): not in the list
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (!it->is_regular_file(ec)) continue;
      std::string rel;
      try {
        fs::path below = it->path().lexically_relative(root);
        if (below.empty() || *below.begin() == ".." || *below.begin() == ".") below = fs::relative(it->path(), root, ec);
        auto relu = below.generic_u8string();
        rel.assign(relu.begin(), relu.end());
      } catch (const std::exception&) {  // (the conversion throws: one such file kept the program from starting)
        ++unnamed;
        continue;
      }
      FileRef ref;
      ref.relHost = rel;
      ref.size = it->file_size(ec);
      found.emplace_back(Normalize(mp + rel), std::move(ref));
    }
    if (unnamed) Logf(LogLevel::Warning, "DISK: %zu file(s) in '%s' left out: their names are not Unicode text", unnamed, display.c_str());
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; });
    const std::lock_guard<std::shared_mutex> lock(listsMutex_);
    const uint32_t idx = static_cast<uint32_t>(mounts_.size());
    mounts_.push_back(std::move(m));
    for (auto& f : found) {
      f.second.mount = idx;
      AddFile(f.first, std::move(f.second));
    }
    if (mp != "/") dirs_.insert(mp.substr(0, mp.size() - 1));
    return true;
  }
  m.zip = ZipArchive::Open(resolved);
  if (!m.zip) {
    Logf(LogLevel::Warning, "DISK: unable to open archive '%s'", display.c_str());
    return false;
  }
  const std::lock_guard<std::shared_mutex> lock(listsMutex_);
  const uint32_t idx = static_cast<uint32_t>(mounts_.size());
  mounts_.push_back(std::move(m));
  const auto& entries = mounts_.back().zip->Entries();
  size_t outsideOf = 0;  // entries whose name leads out of the mount point (".." in it): not in the list
  for (uint32_t i = 0; i < entries.size(); ++i) {
    if (entries[i].isDirectory) continue;
    std::string place = Normalize(mp + entries[i].name);
    if (place.compare(0, mp.size(), mp) != 0) {
      ++outsideOf;
      continue;
    }
    FileRef ref;
    ref.mount = idx;
    ref.entry = i;
    ref.size = entries[i].size;
    AddFile(place, std::move(ref));
  }
  if (outsideOf) Logf(LogLevel::Warning, "DISK: %zu file(s) in '%s' left out: their names lead out of '%s'", outsideOf, display.c_str(), mp.c_str());
  if (mp != "/") dirs_.insert(mp.substr(0, mp.size() - 1));
  return true;
}

bool Vfs::MountMemoryFile(std::string_view vpath, std::string text, bool quiet) {
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  const std::string p = Normalize(vpath);
  const std::lock_guard<std::shared_mutex> lock(listsMutex_);
  if (files_.count(p)) return false;  // an earlier search path provides it: this one would not be seen
  if (!quiet) Logf(LogLevel::Info, "DISK: AddSearchPath: a file in memory, mounted as '%s'", p.c_str());
  MountPoint m;
  m.mountPoint = p.substr(0, p.rfind('/') + 1);
  m.memory = true;
  m.text = std::string_view(text);  // (a copy: the caller's may lie in the block)
  FileRef ref;
  ref.mount = static_cast<uint32_t>(mounts_.size());
  ref.size = m.text.size();
  mounts_.push_back(std::move(m));
  AddFile(p, std::move(ref));
  return true;
}

bool Vfs::SetMemoryFile(std::string_view vpath, std::string text) {
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  const std::lock_guard<std::shared_mutex> lock(listsMutex_);
  auto it = files_.find(Normalize(vpath));
  if (it == files_.end() || !mounts_[it->second.mount].memory) return false;
  it->second.size = text.size();
  mounts_[it->second.mount].text = std::string_view(text);
  return true;
}

namespace {
// The original resolves only rooted virtual paths: "mods/x/y.sca" is not found.
bool IsRooted(std::string_view p) { return !p.empty() && (p[0] == '/' || p[0] == '\\'); }
}  // namespace

bool Vfs::Exists(std::string_view vpath) const {
  if (!IsRooted(vpath)) return false;
  std::string p = Normalize(vpath);
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  return files_.count(p) || dirs_.count(p);
}

bool Vfs::IsFolder(std::string_view vpath) const {
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  return dirs_.count(Normalize(vpath)) > 0;
}

std::optional<Vfs::FileInfo> Vfs::GetFileInfo(std::string_view vpath) const {
  if (!IsRooted(vpath)) return std::nullopt;
  std::string p = Normalize(vpath);
  FileInfo info;
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  if (dirs_.count(p) || p == "/") {
    info.isFolder = true;
    return info;
  }
  auto it = files_.find(p);
  if (it == files_.end()) return std::nullopt;
  info.size = it->second.size;
  info.isReadOnly = mounts_[it->second.mount].zip != nullptr;
  info.writeTime = it->second.writeTime;
  return info;
}

std::optional<std::string> Vfs::ReadFile(std::string_view vpath) const {
  const std::string p = Normalize(vpath);
  Place place;
  {
    const std::shared_lock<std::shared_mutex> lock(listsMutex_);
    auto it = files_.find(p);
    if (it == files_.end()) return std::nullopt;
    place = PlaceOf(it->second);
  }
  auto bytes = ReadPlace(place);
  if (!filler_ || !bytes || bytes->compare(0, kPartMark.size(), kPartMark) != 0) return bytes;
  // (a game may be reading, whose memory goes when it ends or a save is read: what the filler makes and keeps lies outside it,
  // and the answer is the reader's own copy)
  std::optional<std::string> filled;
  {
    const simheap::Scope outside(-1);
    filled = filler_(p, std::string(std::string_view(*bytes)));
  }
  if (filled && simheap::tl_heap >= 0) return std::string(std::string_view(*filled));
  return filled;
}

std::optional<std::vector<std::string>> Vfs::ReadParts(std::string_view vpath, const std::vector<std::pair<uint64_t, uint64_t>>& parts) const {
  Place place;
  {
    const std::string p = Normalize(vpath);
    const std::shared_lock<std::shared_mutex> lock(listsMutex_);
    auto it = files_.find(p);
    if (it == files_.end()) return std::nullopt;
    place = PlaceOf(it->second);
  }
  if (!place.text && !place.zip)
    if (auto answers = hostfs::ReadFileParts(place.host, parts, filler_ ? kPartMark : std::string_view())) return answers;
  const auto bytes = ReadFile(vpath);
  if (!bytes) return std::nullopt;
  std::vector<std::string> answers;
  for (const auto& [offset, size] : parts)
    answers.push_back(offset < bytes->size() ? bytes->substr(static_cast<size_t>(offset), static_cast<size_t>(std::min<uint64_t>(size, bytes->size() - offset))) : std::string());
  return answers;
}

Vfs::Place Vfs::PlaceOf(const FileRef& ref) const {
  const MountPoint& m = mounts_[ref.mount];
  Place place;
  if (m.memory) {
    place.text = m.text;
    return place;
  }
  place.zip = m.zip.get();
  place.entry = ref.entry;
  if (!place.zip) place.host = m.hostPath + "/" + ref.relHost;
  return place;
}

std::optional<std::string> Vfs::ReadPlace(Place& place) {
  if (place.text) return std::move(place.text);
  if (place.zip) return place.zip->Read(place.zip->Entries()[place.entry]);
  return hostfs::ReadFile(place.host);
}

std::vector<Vfs::Place> Vfs::VersionsOf(std::string_view vpath, uint64_t size) const {
  std::vector<Place> places;
  const std::string p = Normalize(vpath);
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  auto it = files_.find(p);
  if (it == files_.end()) return places;
  if (it->second.size == size) places.push_back(PlaceOf(it->second));
  if (auto more = hidden_.find(p); more != hidden_.end())
    for (const FileRef& ref : more->second)
      if (ref.size == size) places.push_back(PlaceOf(ref));
  return places;
}

bool Vfs::HasVersion(std::string_view vpath, uint64_t size, uint32_t crc) const {
  for (Place& place : VersionsOf(vpath, size)) {
    if (place.zip) {
      if (place.zip->Entries()[place.entry].crc == crc) return true;
      continue;
    }
    const auto bytes = ReadPlace(place);
    if (bytes && bytes->size() == size && ZipArchive::Crc32(*bytes) == crc) return true;
  }
  return false;
}

std::optional<std::string> Vfs::ReadVersion(std::string_view vpath, uint64_t size, uint32_t crc) const {
  for (Place& place : VersionsOf(vpath, size)) {
    if (place.zip && place.zip->Entries()[place.entry].crc != crc) continue;
    auto bytes = ReadPlace(place);
    if (bytes && bytes->size() == size && ZipArchive::Crc32(*bytes) == crc) return bytes;
  }
  return std::nullopt;
}

std::vector<std::string> Vfs::FindFiles(std::string_view dir, std::string_view pattern) const {
  std::vector<std::string> out;
  std::string d = Normalize(dir);
  if (d.back() != '/') d += '/';
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  for (auto it = files_.lower_bound(d); it != files_.end(); ++it) {
    if (it->first.compare(0, d.size(), d) != 0) break;
    size_t slash = it->first.rfind('/');
    std::string_view name(it->first.c_str() + slash + 1);
    if (hostfs::WildcardMatch(pattern, name)) out.push_back(it->first);
  }
  return out;
}

std::string Vfs::ToLocal(std::string_view path) const {
  std::string p(path);
  if (!p.empty() && p[0] == '@') p.erase(0, 1);
  std::string display = hostfs::DisplayPath(p);
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  for (const auto& m : mounts_) {
    if (m.memory) continue;  // (no host path)
    if (display.size() > m.display.size() && display.compare(0, m.display.size(), m.display) == 0 &&
        display[m.display.size()] == '\\') {
      std::string rel = display.substr(m.display.size() + 1);
      std::replace(rel.begin(), rel.end(), '\\', '/');
      return Normalize(m.mountPoint + rel);
    }
  }
  return Normalize(p);
}

std::string Vfs::ChunkName(std::string_view vpath) const {
  std::string p = Normalize(vpath);
  const std::shared_lock<std::shared_mutex> lock(listsMutex_);
  auto it = files_.find(p);
  if (it == files_.end()) return "@" + p;
  const MountPoint& m = mounts_[it->second.mount];
  if (m.memory) return "@" + p;  // (no host path to show)
  std::string rel = p.substr(m.mountPoint.size());
  std::replace(rel.begin(), rel.end(), '/', '\\');
  return "@" + m.display + "\\" + rel;
}

}  // namespace moho
