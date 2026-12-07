// "Try in game": the game started on the open map, with the changes saved in Takumi, at the same place.
//
// How the game is started stands in a file game.txt beside the program, one argument a line, the game's program first; without it there is
// no game to start (Has). A line `prefs = <file>`: the player's preferences; the game gets a copy, his own file is not written. Only the
// map's name, the place and the light come from Takumi.
#pragma once
#include <string>
#include <vector>

namespace takumi {

class TryGame {
 public:
  ~TryGame();
  void Read(const std::string& work);
  bool Has() const { return !start_.empty(); }
  bool Running();
  // own: a map made in Takumi, in <work>/maps. `options`: the game's options; `game`: what comes after "--". False: `why`.
  bool Start(const std::string& map, bool own, const std::vector<std::string>& options, const std::vector<std::string>& game, std::string* why);

 private:
  std::string work_, prefs_;
  std::vector<std::string> start_;
  void* process_ = nullptr;
};

}  // namespace takumi
