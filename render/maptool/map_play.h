// The map tool's player: a unit's death, its weapons firing, or one effect or shot, on the open map, by the game's scripts
// (render/fx_stand.h) and without a game, on a clock
// of its own: paused, slow, stepped, wound back. Going back is played again from the start, unseen frame by frame, with the
// same random numbers. What it is made of can be switched off and changed, to try it. The game's and our files stay as they are.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../fx_stand.h"
#include "../particles.h"
#include "core/vfs.h"

namespace render {
class WorldPicture;
}

namespace maptool {

// What is tried, by part: an emitter by its file's name without "_emit.bp", or one of Player::Pieces.
using EffectTries = std::map<std::string, render::Particles::Try>;

class Player {
 public:
  Player(render::WorldPicture* picture, moho::Vfs* vfs) : picture_(picture), vfs_(vfs) {}
  ~Player() { Stop(); }

  struct Wanted {
    enum Kind { Death, Weapon, Effect } kind = Death;
    std::string unit;                // (an effect's: "")
    // a weapon: which (none: all that shoot at the ground), those fired by an order, what they shoot at (a unit's id, "": the ground), and where, from `at`
    std::vector<std::string> weapons, orders;
    std::string target;
    render::Vec3 to;                 // (y: above the ground or the water)
    float holds = 0;                 // seconds into the play when it stops firing
    // an effect: the game's name for it, emitters with commas between, an effect entity or a shot (flying by `to`, `hit` what it meets)
    std::string effect, hit = "land", faction;
    bool shot = false, entity = false;
    // what is tried is kept by it, and its file named by it: a death's the unit's id
    std::string key;
    render::Vec3 at;       // (its height: the ground's)
    float heading = 0;     // radians
    bool beside = false;   // the original's death to the right of ours as `right` goes
    render::Vec3 right{1, 0, 0};
    float apart = 8;
    float overkill = 0.2f;
    float seconds = 12;
    render::Vec3 color{0.13f, 0.38f, 0.88f};
  };
  static constexpr float kDiesAt = 1;  // seconds into the play

  bool Start(const Wanted& wanted, const EffectTries& tries, std::string* why);
  void Stop();
  bool On() const { return stand_ != nullptr; }
  const std::string& Unit() const { return wanted_.unit; }
  const std::string& Key() const { return wanted_.key; }
  std::string Said() const { return stand_ ? stand_->FireSaid() : std::string(); }  // (what its weapons were told)
  const Wanted& What() const { return wanted_; }

  bool paused = false, loop = false;
  float speed = 1;
  double Time() const { return time_; }
  double Bound() const { return Seeking() ? target_ : time_; }  // (the moment it is being wound to, or stands at)
  float Seconds() const { return wanted_.seconds; }
  // To that moment: over the next frames, as fast as they are drawn.
  void Seek(double to);
  bool Seeking() const { return On() && target_ >= 0; }
  // (tried on what plays now: from the start again, and to where it was when it is paused)
  bool Try(const EffectTries& tries, std::string* why);
  // Time goes on (`seconds`: since the last frame). The tick to draw.
  double Tick(float seconds);
  double TickNow() const;

  struct Part {
    std::string name, kind;  // kind: glow, smoke, dark, shimmer (emitters), beam, trail, piece
    int count = 0;
    double first = 0;        // seconds into the play
    bool ours = false, covered = false;
  };
  std::vector<Part> Parts() const;
  // The parts that are no emitters, with what each is.
  static const std::vector<std::pair<std::string, std::string>>& Pieces();
  bool Has(const std::string& piece) const;  // (a weapon's play throws no debris, a death's no shots)

 private:
  bool Again(std::string* why);  // from the start
  void Show();
  render::WorldPicture* picture_;
  moho::Vfs* vfs_;
  Wanted wanted_;
  EffectTries tries_;
  std::unique_ptr<render::FxStand> stand_;
  std::vector<render::Particles::Played> played_, before_;  // (before_: of the plays before, for a part not reached yet)
  double time_ = 0, target_ = -1;
  struct Looks {
    bool any = false, waves, dust, debris, smoke, shadows, shimmer, hot, moving, volumes, ripples;
  } looks_;
};

}  // namespace maptool
