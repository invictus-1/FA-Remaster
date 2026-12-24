#include "sim/saved_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>

#include "core/hostfs.h"
#include "core/log.h"
#include "core/sim_heap.h"
#include "script/lua.hpp"
#include "sim/sim_snapshot.h"

namespace moho {
namespace {

constexpr int kRootSim = 0, kRootData = 2;
bool g_open = false;  // the block is ours and open (the hosts make and load games on one thread at a time)

bool Fail(SaveError* why, SaveError::Code code, std::string text) {
  why->code = code;
  why->text = std::move(text);
  return false;
}
bool Fail(SaveError* why, const char* text) {  // (core/sim_heap.cpp's reasons)
  const std::string_view t(text);
  SaveError::Code code = SaveError::Failed;
  if (t.find("cannot be") != t.npos) code = SaveError::CantOpen;
  else if (t.find("build") != t.npos || t.find("this version") != t.npos) code = SaveError::WrongVersion;
  else if (t.find("damaged") != t.npos || t.find("another PC") != t.npos) code = SaveError::NotOurs;
  return Fail(why, code, text);
}

// This install's key in memory: wiped when its holder goes (ui request 80: a crash or freeze dump holds the stacks, and
// a dump goes into a problem report).
struct Key {
  pack::Digest k{};
  Key() = default;
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;
  ~Key() { pack::Wipe(k.data(), k.size()); }
};

// The key's file, opened as the saved game's own (core/sim_heap.cpp) and without the C library's buffer, so that the
// key passes through no memory but the holder's.
struct KeyFileCloser {
  void operator()(std::FILE* f) const { std::fclose(f); }
};
std::unique_ptr<std::FILE, KeyFileCloser> OpenKeyFile(const std::filesystem::path& file, bool write) {
#ifdef _WIN32
  std::FILE* f = _wfopen(file.c_str(), write ? L"wb" : L"rb");
#else
  std::FILE* f = std::fopen(file.c_str(), write ? "wb" : "rb");
#endif
  if (f) std::setvbuf(f, nullptr, _IONBF, 0);
  return std::unique_ptr<std::FILE, KeyFileCloser>(f);
}

// This install's key. make: a new one when there is none yet.
bool InstallKey(const std::filesystem::path& file, bool make, Key* out, SaveError* why) {
  pack::Digest* const key = &out->k;
  if (auto f = OpenKeyFile(file, false)) {
    uint8_t more;
    if (std::fread(key->data(), 1, key->size(), f.get()) == key->size() && std::fread(&more, 1, 1, f.get()) == 0 && !std::ferror(f.get()))
      return true;
    pack::Wipe(key->data(), key->size());
    const bool readError = std::ferror(f.get()) != 0;
    f.reset();
    // (a file shorter than a key is none, as a power cut can leave one: it is set aside and a new one made, or no game
    // could be saved any more. A longer one may hold the key: left as it is.)
    std::error_code ec;
    if (!make || readError || std::filesystem::file_size(file, ec) >= key->size() || ec)
      return Fail(why, SaveError::CantOpen, "this install's key (savegames.key) cannot be read");
    std::filesystem::path aside = file;
    aside += ".broken";
    for (int k = 2; std::filesystem::exists(aside, ec) && k < 100; ++k) (aside = file) += ".broken" + std::to_string(k);
    std::filesystem::rename(file, aside, ec);
    if (std::error_code gone; ec && !std::filesystem::exists(file, gone) && !gone) return InstallKey(file, true, out, why);  // (another program has just set it aside)
    if (ec) return Fail(why, SaveError::CantOpen, "this install's key (savegames.key) cannot be read");
    if (std::filesystem::file_size(aside, ec) >= key->size() && !ec) {  // (another program made its key in between: back)
      hostfs::MoveNew(aside, file);
      return InstallKey(file, false, out, why);
    }
    Logf(LogLevel::Warning, "saved game: savegames.key was cut short: set aside beside it, a new one is made");
  }
  std::error_code ec;
  if (std::filesystem::exists(file, ec) || ec) {
    if (make && !ec) return InstallKey(file, false, out, why);  // (another program has just made it)
    return Fail(why, SaveError::CantOpen, "this install's key (savegames.key) cannot be read");
  }
  if (!make) return Fail(why, SaveError::NotOurs, "this install has no key yet, so the file is another one's");
  std::random_device random;  // (the system's own source: rand_s, getrandom)
  for (size_t i = 0; i < key->size(); ++i) (*key)[i] = static_cast<uint8_t>(random());
  // Written whole under a name of its own, then moved to the key's place only if that is free: of two programs that save
  // their first game at once the first one's key stays, and both go on with what the file holds then. (Only a disk without
  // such a move and without hard links leaves a moment open.)
  std::filesystem::path made = file;
  made += ".new" + std::to_string(random());
  auto f = OpenKeyFile(made, true);
  const bool wrote = f && std::fwrite(key->data(), 1, key->size(), f.get()) == key->size() && hostfs::FlushToDisk(f.get());
  const bool whole = f && std::fclose(f.release()) == 0 && wrote;
  pack::Wipe(key->data(), key->size());
  if (whole && !hostfs::MoveNew(made, file) && !std::filesystem::exists(file, ec) && !ec) std::filesystem::rename(made, file, ec);
  std::filesystem::remove(made, ec);
  if (!whole) return Fail(why, SaveError::CantOpen, "this install's key (savegames.key) cannot be written");
  return InstallKey(file, false, out, why);
}

// The block given back, when no game lies in it.
bool Vacate() {
  if (g_open && simheap::Root(kRootSim)) return false;
  if (g_open) simheap::Close();
  g_open = false;
  return true;
}

Sim* ReadSim(const std::filesystem::path& file, const pack::Digest& key, Vfs* vfs, SaveError* why) {
  const char* text = "";
  if (!simheap::Read(file, key, &text)) return Fail(why, text), nullptr;
  g_open = true;
  simheap::HookLua();
  Sim* sim = static_cast<Sim*>(simheap::Root(kRootSim));
  const simheap::InGame inGame(sim);
  sim->AfterLoad(vfs);
  return sim;
}

}  // namespace

std::unique_ptr<Sim> NewGameSim(Vfs* vfs, const std::vector<std::string>& hookDirs, const std::vector<std::string>& uids) {
  if (!Vacate() || !simheap::Open()) {
    Logf(LogLevel::Warning, "moho64: the game's block of memory is taken: this game cannot be saved");
    return std::make_unique<Sim>(vfs, hookDirs, uids);
  }
  g_open = true;
  simheap::HookLua();
  const simheap::Scope scope(simheap::kSimThreadHeap);
  auto sim = std::make_unique<Sim>(vfs, hookDirs, uids);
  simheap::SetRoot(kRootSim, sim.get());
  return sim;
}

bool CanSaveGame(const Sim& sim) { return simheap::Contains(&sim); }

bool SaveGame(Sim& sim, const std::filesystem::path& file, const std::filesystem::path& keyFile, const std::string& text,
              const std::string& data, SaveError* why) {
  *why = {};
  if (!CanSaveGame(sim)) return Fail(why, SaveError::Busy, "this game does not lie in the block");
  Key key;
  if (!InstallKey(keyFile, true, &key, why)) return false;
  const simheap::InGame inGame(&sim);
  // The scripts' garbage goes into the file as it is. A collection here is seen by the scripts: their weak tables lose
  // entries beats earlier than in the same game not saved, and the game goes another way (SCMP_008 with FAF and M28,
  // saved at 2673: another beat at 3646; its replay would run apart). MOHO64_SAVE_GC=1 collects, to compare sizes.
  if (const char* v = getenv("MOHO64_SAVE_GC"); v && *v == '1')
    for (int i = 0; i < 2; ++i) lua_setgcthreshold(sim.L(), 0);  // (the cycle under way ends, then a whole one)
  sim.BeforeSave();
  std::string* const kept = new std::string(data);
  simheap::SetRoot(kRootData, kept);
  if (const char* audit = getenv("MOHO64_SAVE_AUDIT"))  // (core/sim_heap_audit.cpp; a check)
    if (std::FILE* f = std::fopen(audit, "w")) {
      simheap::Audit(f);
      std::fclose(f);
    }
  const char* bad = "";
  const bool ok = simheap::Write(file, key.k, text, &bad);
  simheap::SetRoot(kRootData, nullptr);
  delete kept;
  return ok || Fail(why, bad);
}

bool ReadSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, std::string* text, SaveError* why) {
  *why = {};
  Key key;
  if (!InstallKey(keyFile, false, &key, why)) return false;
  const char* bad = "";
  return simheap::ReadText(file, key.k, text, &bad) || Fail(why, bad);
}

bool CheckSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, SaveError* why) {
  *why = {};
  Key key;
  if (!InstallKey(keyFile, false, &key, why)) return false;
  const char* bad = "";
  return simheap::Check(file, key.k, &bad) || Fail(why, bad);
}

bool LoadGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, Vfs* vfs, LoadedGame* out, SaveError* why) {
  *why = {};
  Key key;
  if (!ReadSavedGame(file, keyFile, &out->text, why) || !InstallKey(keyFile, false, &key, why)) return false;
  if (!Vacate()) return Fail(why, SaveError::Busy, "a game still lies in the block");
  // Twice: the first copy runs the scripts' OnPostLoad for the interface's news and is thrown away.
  Sim* sim = ReadSim(file, key.k, vfs, why);
  if (!sim) return false;
  out->sync = sim->PostLoadSync();
  sim->LeaveBlock();
  simheap::SetRoot(kRootSim, nullptr);
  Vacate();
  if (!(sim = ReadSim(file, key.k, vfs, why))) return false;
  out->sim.reset(sim);
  const simheap::InGame inGame(sim);
  if (auto* kept = static_cast<std::string*>(simheap::Root(kRootData))) {
    simheap::Outside([&] {
      out->data = std::string(kept->data(), kept->size());
      return 0;
    });
    delete kept;
    simheap::SetRoot(kRootData, nullptr);
  }
  sim->TellHostAgain();
  if (sim->keepSnapshots) sim->snapshots().Update(*sim);
  return true;
}

}  // namespace moho
