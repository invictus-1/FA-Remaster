#include "map_play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../world.h"
#include "../world_picture.h"

namespace maptool {

namespace {

constexpr double kBase = 20;          // the world's clock where a play begins, seconds (a game's first blasts burn no plants)
constexpr double kStep = 1.0 / 30;    // of a play wound on
constexpr const char* kEmitters = "/effects/emitters/";
constexpr const char* kOurs = "/remastered";

std::string PartName(std::string path) {
  if (path.starts_with(std::string(kOurs) + kEmitters + "by_unit/")) path.erase(0, std::string(kOurs).size());  // (a unit's own: by_unit/url0402/...)
  if (path.starts_with(kEmitters)) path.erase(0, std::string(kEmitters).size());
  if (path.ends_with("_emit.bp")) path.resize(path.size() - 8);
  return path;
}

}  // namespace

const std::vector<std::pair<std::string, std::string>>& Player::Pieces() {
  static const std::vector<std::pair<std::string, std::string>> all = {{"fireball", "the explosion drawn as a volume, on big units (on, size)"},
                                                                       {"debris", "the pieces that fly, and the pile they leave (on)"},
                                                                       {"shock_wave", "the wave through grass and trees (on)"},
                                                                       {"dust", "the dust the blast kicks up (on)"},
                                                                       {"scorch", "the burnt mark on the ground (on, size)"},
                                                                       {"hot_metal", "the glow of fresh torn metal (on)"},
                                                                       {"shot", "the shells, missiles and bombs themselves (on, size)"}};
  return all;
}

bool Player::Has(const std::string& piece) const {
  if (wanted_.kind == Wanted::Death) return piece != "shot";
  return piece != "debris" && piece != "hot_metal";
}

bool Player::Start(const Wanted& wanted, const EffectTries& tries, std::string* why) {
  Stop();
  wanted_ = wanted;
  tries_ = tries;
  before_.clear();
  render::World& w = *picture_->world();
  looks_ = {true, w.blastWaves, w.blastDust, w.blastDebris, w.litSmoke, w.smokeShadows, w.heatShimmer, w.hotMetal, w.movementDust, w.volumeExplosions, w.waterRipples};
  if (!Again(why)) {
    Stop();
    return false;
  }
  picture_->SetPlay([this](render::World& world, double seconds) {
    if (!stand_) return;
    world.particles.played = world.ribbons.played = &played_;  // (only the play's own: the map has emitters too)
    stand_->Update(world, seconds, wanted_.right, [this](float x, float z) { return picture_->GroundHeight(x, z); });
    world.particles.played = world.ribbons.played = nullptr;
  });
  return true;
}

bool Player::Again(std::string* why) {
  render::World& w = *picture_->world();
  for (const auto& p : played_)
    if (std::none_of(before_.begin(), before_.end(), [&](const auto& b) { return b.path == p.path; })) before_.push_back(p);
  played_.clear();
  stand_.reset();
  w.ForgetPlay();
  Show();
  const render::MapData& map = w.map;
  render::FxStandSetup s;
  s.at = {wanted_.at.x, wanted_.kind == Wanted::Effect ? wanted_.at.y : 0, wanted_.at.z};
  if (wanted_.kind == Wanted::Death) {
    s.death = wanted_.unit;
  } else if (wanted_.kind == Wanted::Weapon) {
    s.fire = wanted_.unit;
    s.fireWeapons = wanted_.weapons;
    for (const std::string& w : wanted_.weapons) s.fireWeapons.push_back("+" + w);  // (switched on: fx_weapons.cpp)
    if (wanted_.weapons.empty()) s.fireWeapons = {"-"};  // (only the ones by an order: none would be all)
    s.manual = wanted_.orders;
    s.target = wanted_.target;
    s.fireAt = kDiesAt;
    s.holdAt = wanted_.holds;
    s.fireForward = {-wanted_.right.z, 0, wanted_.right.x};
  } else {
    (wanted_.shot ? s.shot : wanted_.entity ? s.entity : s.fx) = wanted_.effect;
    s.from = s.at;
    s.hit = wanted_.hit;
    s.faction = wanted_.faction;
  }
  s.to = {wanted_.at.x + wanted_.to.x, wanted_.to.y, wanted_.at.z + wanted_.to.z};
  s.toGiven = true;
  s.killAt = kDiesAt;
  s.overkill = wanted_.overkill;
  s.compare = wanted_.beside;
  s.spacing = wanted_.apart;
  s.spacingGiven = s.repeatGiven = true;
  s.repeat = 1e6f;
  s.color = wanted_.color;
  auto stand = std::make_unique<render::FxStand>();
  stand->SetGround([this](float x, float z) { return picture_->TerrainHeight(x, z); }, map.water.present, map.water.elevation,
                   [&map](float x, float z) -> int {
                     if (map.terrainTypes.empty() || map.width <= 0 || map.height <= 0) return -1;
                     const int cx = std::clamp(static_cast<int>(x), 0, map.width - 1), cz = std::clamp(static_cast<int>(z), 0, map.height - 1);
                     return map.terrainTypes[static_cast<size_t>(cz) * static_cast<size_t>(map.width) + static_cast<size_t>(cx)];
                   },
                   static_cast<float>(map.width), static_cast<float>(map.height));
  if (!stand->Init(vfs_, s, why)) return false;
  stand_ = std::move(stand);
  time_ = 0;
  target_ = -1;
  return true;
}

// What is tried, on the world.
void Player::Show() {
  render::World& w = *picture_->world();
  auto of = [&](const char* piece) {
    const auto t = tries_.find(piece);
    return t == tries_.end() ? render::Particles::Try() : t->second;
  };
  w.blastWaves = of("shock_wave").on;
  w.blastDust = of("dust").on;
  w.blastDebris = of("debris").on;
  w.hotMetal = of("hot_metal").on;
  w.volumeExplosions = true;
  w.volumes.tryHidden = !of("fireball").on;
  w.volumes.trySize = of("fireball").size;
  w.decals.scarSize = w.plantLife.burnSize = of("scorch").on ? of("scorch").size : 0;
  w.tryShot = of("shot").on ? of("shot").size : 0;
  w.litSmoke = w.smokeShadows = w.heatShimmer = w.movementDust = w.waterRipples = true;
  std::unordered_map<std::string, render::Particles::Try> emitters;
  for (const auto& [name, t] : tries_)
    if (!t.Plain() && std::none_of(Pieces().begin(), Pieces().end(), [&](const auto& p) { return p.first == name; })) emitters[(name.starts_with("by_unit/") ? kOurs : "") + (name.starts_with("/") ? std::string() : kEmitters) + name + (name.ends_with(".bp") || name.ends_with(".dds") ? "" : "_emit.bp")] = t;
  w.particles.SetTries(emitters);
  w.ribbons.SetTries(emitters);
}

void Player::Stop() {
  if (!looks_.any) return;
  picture_->SetPlay({});
  stand_.reset();
  if (render::World* w = picture_->world()) {
    w->ForgetPlay();
    w->particles.SetTries({});
    w->ribbons.SetTries({});
    w->tryShot = 1;
    w->volumes.tryHidden = false, w->volumes.trySize = 1, w->decals.scarSize = w->plantLife.burnSize = 1;
    w->blastWaves = looks_.waves, w->blastDust = looks_.dust, w->blastDebris = looks_.debris, w->litSmoke = looks_.smoke, w->smokeShadows = looks_.shadows;
    w->heatShimmer = looks_.shimmer, w->hotMetal = looks_.hot, w->movementDust = looks_.moving, w->volumeExplosions = looks_.volumes, w->waterRipples = looks_.ripples;
  }
  looks_ = {};
  played_.clear();
  target_ = -1;
  time_ = 0;
}

void Player::Seek(double to) {
  if (!On()) return;
  to = std::clamp(to, 0.0, static_cast<double>(wanted_.seconds));
  std::string why;
  if (to < time_ - 1e-6 && !Again(&why)) {
    std::fprintf(stderr, "moho64map: %s\n", why.c_str());
    return Stop();
  }
  target_ = to;
}

bool Player::Try(const EffectTries& tries, std::string* why) {
  tries_ = tries;
  if (!On()) return true;
  const double to = target_ >= 0 ? target_ : time_;
  if (!Again(why)) {
    Stop();
    return false;
  }
  if (paused) target_ = to;
  return true;
}

double Player::TickNow() const { return 1 + 10 * (kBase + time_); }

double Player::Tick(float seconds) {
  if (target_ >= 0) {
    time_ = std::min(time_ + kStep, target_);
    if (time_ >= target_) target_ = -1;
  } else if (!paused) {
    time_ += static_cast<double>(seconds * speed);
    if (time_ >= wanted_.seconds) {
      std::string why;
      if (!loop) time_ = wanted_.seconds, paused = true;
      else if (!Again(&why)) Stop();
    }
  }
  return TickNow();
}

std::vector<Player::Part> Player::Parts() const {
  std::vector<Part> out;
  auto add = [&](const render::Particles::Played& p) {
    static const char* const kinds[] = {"smoke", "dark", "glow", "glow", "smoke", "shimmer"};
    out.push_back({PartName(p.path), p.band == 1 ? "beam" : p.band == 2 ? "trail" : kinds[std::clamp(p.blend, 0, 5)], p.count, std::max(0.0, p.first - kBase), p.ours, p.covered});
  };
  for (const auto& p : played_) add(p);
  for (const auto& p : before_)
    if (std::none_of(played_.begin(), played_.end(), [&](const auto& n) { return n.path == p.path; })) add(p);
  std::stable_sort(out.begin(), out.end(), [](const Part& a, const Part& b) { return a.first < b.first; });
  return out;
}

}  // namespace maptool
