// The map tool's files on disk: those of one save written together, and names for what is put aside.
#pragma once
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace maptool {

// The first free of file + ending, file + ending + "2", "3" ...: what was put aside before is not written over. "": none could be looked for.
inline std::string AsideName(const std::string& file, const std::string& ending) {
  std::error_code error;
  for (int n = 1; n < 100000; ++n) {
    const std::string name = file + ending + (n > 1 ? std::to_string(n) : "");
    const bool there = std::filesystem::exists(std::filesystem::path(name), error);
    if (error) return {};
    if (!there) return name;
  }
  return {};
}

// [wholesave] The files of one save, all of them or none: each is written beside its target first (".new"), and only once all are there
// do they take their targets' places, a copy of the old ones kept beside them (".old") until Keep. What is not kept by then is taken back
// when the set goes: the new files away, the old ones in their places again. A target is never missing, not even if the program ends
// half-way: the old one is copied, not moved, and the new one goes over it in one rename.
class SaveSet {
 public:
  SaveSet() = default;
  SaveSet(const SaveSet&) = delete;
  SaveSet& operator=(const SaveSet&) = delete;
  ~SaveSet() {
    Back(nullptr);
    std::error_code no;
    // Only a file of ours: a folder by that name is not touched.
    for (const File& f : files_)
      if (std::filesystem::is_regular_file(std::filesystem::path(f.to + ".new"), no)) std::filesystem::remove(std::filesystem::path(f.to + ".new"), no);
  }
  // `to`'s new bytes, beside it for now (its folder is made); false: they could not be written.
  bool Add(const std::string& to, const std::string& bytes) {
    Known(to);
    std::error_code no;
    std::filesystem::create_directories(std::filesystem::path(to).parent_path(), no);
    std::ofstream out(std::filesystem::path(to + ".new"), std::ios::binary);
    out << bytes;
    out.close();
    return static_cast<bool>(out);
  }
  // One whose new file something else writes beside it (`to` + ".new").
  void Added(const std::string& to) { Known(to); }
  // All in their targets' places. False: one could not be (`why`: which, and what the system said), and every old file is in its place again.
  bool Place(std::string* why) {
    for (File& f : files_) {
      const std::filesystem::path to(f.to), fresh(f.to + ".new"), old(f.to + ".old");
      std::error_code error;
      f.had = std::filesystem::exists(to, error);
      if (error) return *why = f.to + ": " + error.message(), Back(why), false;
      if (f.had) {
        // An .old left by an earlier save (one that could not be put back, or a stop before Keep) may be the only copy of an older file:
        // it is kept under the first free name <file>.old1, .old2 ..., never overwritten.
        // (status and is_regular_file with an error code report a missing file as an error; exists does not: here a missing one is none)
        const std::filesystem::file_type was = std::filesystem::symlink_status(old, error).type();
        if (was == std::filesystem::file_type::not_found) error.clear();
        if (!error && was == std::filesystem::file_type::regular) {  // (a folder by that name is not ours: copy_file below fails on it)
          std::filesystem::path aside;
          for (int n = 1; !error && (aside.empty() || std::filesystem::exists(aside, error)); ++n) aside = f.to + ".old" + std::to_string(n);
          if (!error) std::filesystem::rename(old, aside, error);  // (a name that cannot be looked at is never renamed over)
        }
        if (error) return *why = f.to + ".old: " + error.message(), Back(why), false;
        std::filesystem::copy_file(to, old, std::filesystem::copy_options::none, error);
        if (error) return *why = f.to + ": " + error.message(), Back(why), false;
      }
      std::filesystem::rename(fresh, to, error);
      if (error) {
        std::error_code no;
        if (f.had) std::filesystem::remove(old, no);  // its old one is still in place: the copy goes
        return *why = f.to + ": " + error.message(), Back(why), false;
      }
      f.placed = true;
    }
    return true;
  }
  // After Place: the old files in their places again (as on a failure), one that cannot be is added to `why`.
  void Undo(std::string* why) { Back(why); }
  // The new files stay: the old ones away.
  void Keep() {
    std::error_code no;
    for (File& f : files_) {
      if (f.placed && f.had) std::filesystem::remove(std::filesystem::path(f.to + ".old"), no);
      f.placed = false;
    }
  }

 private:
  struct File {
    std::string to;
    bool had = false, placed = false;  // an old file was there; the new one is in its place
  };
  // The old files in their places again, the last placed first; where there was none, the new one away. One that cannot be put back
  // is added to `why` (its old one stays as <file>.old).
  void Back(std::string* why) {
    for (auto f = files_.rbegin(); f != files_.rend(); ++f) {
      if (!f->placed) continue;
      std::error_code error;
      if (f->had) std::filesystem::rename(std::filesystem::path(f->to + ".old"), std::filesystem::path(f->to), error);
      else std::filesystem::remove(std::filesystem::path(f->to), error);
      if (error && why) *why += "; and " + f->to + " could not be put back as it was (" + error.message() + (f->had ? ": the old one is " + f->to + ".old)" : ")");
      f->placed = false;
    }
  }
  // A target once only: named again (in another case too), its new bytes replace the earlier ones, as the last written won before.
  void Known(const std::string& to) {
    auto low = [](std::string s) {
      for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c == '\\' ? '/' : c)));
      return s;
    };
    for (const File& f : files_)
      if (low(f.to) == low(to)) return;
    files_.push_back({to});
  }
  std::vector<File> files_;
};

}  // namespace maptool
