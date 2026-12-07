#include "sim/saved_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <random>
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

// This install's key. make: a new one when there is none yet.
bool InstallKey(const std::filesystem::path& file, bool make, pack::Digest* key, SaveError* why) {
  const auto u8 = file.u8string();
  const std::string name(u8.begin(), u8.end());
  if (const std::optional<std::string> have = hostfs::ReadFile(name); have && have->size() == key->size()) {
    std::memcpy(key->data(), have->data(), key->size());
    return true;
  }
  std::error_code ec;
  if (std::filesystem::exists(file, ec) || ec) return Fail(why, SaveError::CantOpen, "this install's key cannot be read");
  if (!make) return Fail(why, SaveError::NotOurs, "this install has no key yet, so the file is another one's");
  std::random_device random;  // (the system's own source: rand_s, getrandom)
  for (size_t i = 0; i < key->size(); ++i) (*key)[i] = static_cast<uint8_t>(random());
  if (!hostfs::WriteFile(name, std::string_view(reinterpret_cast<const char*>(key->data()), key->size())))
    return Fail(why, SaveError::CantOpen, "this install's key cannot be written");
  return true;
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
  pack::Digest key{};
  if (!InstallKey(keyFile, true, &key, why)) return false;
  const simheap::InGame inGame(&sim);
  // (the scripts' garbage stays out of the file: the cycle under way ends, then a whole one)
  for (int i = 0; i < 2; ++i) lua_setgcthreshold(sim.L(), 0);
  sim.BeforeSave();
  std::string* const kept = new std::string(data);
  simheap::SetRoot(kRootData, kept);
  if (const char* audit = getenv("MOHO64_SAVE_AUDIT"))  // (core/sim_heap_audit.cpp; a check)
    if (std::FILE* f = std::fopen(audit, "w")) {
      simheap::Audit(f);
      std::fclose(f);
    }
  const char* bad = "";
  const bool ok = simheap::Write(file, key, text, &bad);
  simheap::SetRoot(kRootData, nullptr);
  delete kept;
  return ok || Fail(why, bad);
}

bool ReadSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, std::string* text, SaveError* why) {
  *why = {};
  pack::Digest key{};
  if (!InstallKey(keyFile, false, &key, why)) return false;
  const char* bad = "";
  return simheap::ReadText(file, key, text, &bad) || Fail(why, bad);
}

bool CheckSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, SaveError* why) {
  *why = {};
  pack::Digest key{};
  if (!InstallKey(keyFile, false, &key, why)) return false;
  const char* bad = "";
  return simheap::Check(file, key, &bad) || Fail(why, bad);
}

bool LoadGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, Vfs* vfs, LoadedGame* out, SaveError* why) {
  *why = {};
  pack::Digest key{};
  if (!ReadSavedGame(file, keyFile, &out->text, why) || !InstallKey(keyFile, false, &key, why)) return false;
  if (!Vacate()) return Fail(why, SaveError::Busy, "a game still lies in the block");
  // Twice: the first copy runs the scripts' OnPostLoad for the interface's news and is thrown away.
  Sim* sim = ReadSim(file, key, vfs, why);
  if (!sim) return false;
  out->sync = sim->PostLoadSync();
  sim->LeaveBlock();
  simheap::SetRoot(kRootSim, nullptr);
  Vacate();
  if (!(sim = ReadSim(file, key, vfs, why))) return false;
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
