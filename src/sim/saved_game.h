// Saved games for a host (docs/save-load.md). A game that is to be saved lies in its own block of memory: NewGameSim.
// One such game at a time; any other Sim beside it (the menu's flight) lies in ordinary memory.
//
//   std::unique_ptr<Sim> sim = NewGameSim(vfs, hookDirs, uids);       // then LoadRules, Start, Tick as ever
//   SaveGame(*sim, file, keyFile, text, data, &why);                  // between two beats
//   ReadSavedGame(file, keyFile, &text, &why);                        // what the host wrote, without loading
//   CheckSavedGame(file, keyFile, &why);                              // the whole file, before a running game is ended
//   sim.reset(); LoadGame(file, keyFile, vfs, &game, &why);           // from the menu or after a running game
//
// keyFile: where this install keeps its key (32 random bytes, made at the first save). A save is memory with function
// pointers in it, so a file that this install did not seal is never loaded. Keep the key out of problem reports and
// never ship one. A save fits only the program that wrote it.
#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "sim/sim.h"

namespace moho {

// Why not, for a host's own words. CantOpen: the file (or the key) cannot be read or written. WrongVersion: another
// build's. NotOurs: another install's, changed or damaged. Busy: a game still lies in the block (end it first), or this
// game does not lie in it. Failed: anything else. text: a piece of a sentence for the log.
struct SaveError {
  enum Code { None, CantOpen, WrongVersion, NotOurs, Busy, Failed } code = None;
  std::string text;
};

// A Sim in the block; an ordinary one, which cannot be saved, when the block is taken.
std::unique_ptr<Sim> NewGameSim(Vfs* vfs, const std::vector<std::string>& hookDirs, const std::vector<std::string>& uids);
bool CanSaveGame(const Sim& sim);

// text: up to 1 MB, for ReadSavedGame (the map, the mods to mount, the time, what the load dialog shows). data: what the
// host needs again once loaded, of any size (the game's record so far, its own state). No beat may be running. The game
// plays on as if it had not been saved. The old file stays until the new one is complete.
bool SaveGame(Sim& sim, const std::filesystem::path& file, const std::filesystem::path& keyFile, const std::string& text,
              const std::string& data, SaveError* why);

bool ReadSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, std::string* text, SaveError* why);

// The whole file read and proved as LoadGame does it; a running game is not touched. False: LoadGame would refuse it.
bool CheckSavedGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, SaveError* why);

struct LoadedGame {
  std::unique_ptr<Sim> sim;       // as it stood after its last beat, with the collect flags it had
  std::string text, data;         // as SaveGame was given them
  std::vector<std::string> sync;  // the interface's news from the scripts' OnPostLoad (as TakeSync gives them): hand them
                                  // over before the first beat's. The game itself has not run OnPostLoad, so it goes on
                                  // beat for beat as the unsaved one, and so does its record.
};
// vfs: mounted as the saved game's was (the same mods). The first lists taken from the Sim hold all that stands
// (Sim::TellHostAgain). The rules state for the interface: sim->MakeRules().
bool LoadGame(const std::filesystem::path& file, const std::filesystem::path& keyFile, Vfs* vfs, LoadedGame* out, SaveError* why);

}  // namespace moho
