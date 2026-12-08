// Takumi's Sound page: the game's sounds, each as the game has it and made anew from a few values (ui/sound/remaster.h), heard
// one against the other, equally loud. The game's files are only read. The values, stars and notes are kept in <work>/sounds.json
// as they are set.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace moho {
class Vfs;
}
namespace maptool {
struct UnitKind;
}

namespace takumi {

class SoundPage {
 public:
  // `aloud`: false plays into nothing (a test).
  SoundPage(const moho::Vfs* vfs, const std::string& work, const std::vector<maptool::UnitKind>* units, bool aloud);
  ~SoundPage();

  void Open(const std::string& unit);  // the page is shown, with that unit's sounds ("": all of them)
  void Leave();                        // silence

  // Each a panel of its own, but Side(), which is drawn within one.
  void List(float most);  // at the left, once a frame; `most`: its height in the window's pixels
  void Player();          // at the bottom
  void Side();
  void Keys();

  bool After() const;  // what is heard
  void SetAfter(bool after);
  bool CanUndo() const;
  bool CanRedo() const;
  void Undo();
  void Redo();

  std::function<void(const std::string&)> say;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace takumi
