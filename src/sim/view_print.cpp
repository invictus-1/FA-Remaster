// The picture's and the sound's own fingerprint (MOHO64_VIEWPRINT): sim/view_print.h says what it is.
#include "sim/view_print.h"

#include <chrono>
#include <cinttypes>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "core/log.h"
#include "sim/sim.h"
#include "sim/sim_view.h"

namespace moho {
namespace {

struct Hash {  // (the fingerprint's step, sim/fingerprint.cpp)
  uint64_t h = 0xcbf29ce484222325ull;
  void U32(uint32_t v) {
    h = (h ^ v) * 0x9e3779b97f4a7c15ull;
    h ^= h >> 29;
  }
  void U64(uint64_t v) {
    U32(static_cast<uint32_t>(v));
    U32(static_cast<uint32_t>(v >> 32));
  }
  void I(int v) { U32(static_cast<uint32_t>(v)); }
  void F(float f) {  // (the bits: -0 and 0 differ)
    uint32_t v;
    std::memcpy(&v, &f, 4);
    U32(v);
  }
  template <size_t N>
  void Fs(const float (&f)[N]) {
    for (float v : f) F(v);
  }
  void S(std::string_view s) {
    U32(static_cast<uint32_t>(s.size()));
    for (char c : s) U32(static_cast<unsigned char>(c));
  }
};

}  // namespace

std::unique_ptr<ViewPrint> ViewPrint::FromEnvironment(Sim& sim, const std::string& suffix) {
  const char* env = getenv("MOHO64_VIEWPRINT");
  if (!env || !*env) return nullptr;
  const std::string file = std::string(env) + suffix;
  auto p = std::unique_ptr<ViewPrint>(new ViewPrint);
  p->out_ = std::fopen(file.c_str(), "wb");
  if (!p->out_) {
    Logf(LogLevel::Warning, "moho64: cannot open the view print's file %s", file.c_str());
    return nullptr;
  }
  sim.collectEffects = sim.collectSounds = sim.collectShakes = sim.collectCopiedPoses = true;
  std::fprintf(p->out_, "# moho64 viewprint 1\n");
  return p;
}

ViewPrint::~ViewPrint() {
  if (out_) std::fclose(out_);
}

void ViewPrint::Beat(Sim& sim, uint32_t beat, const std::vector<EffectEvent>& effects,
                     const std::vector<SoundEvent>& sounds) {
  const auto t0 = std::chrono::steady_clock::now();
  Hash fx, snd, shake, pose, hide, wreck, beam, look;
  for (const EffectEvent& e : effects) {
    fx.I(e.kind);
    fx.U32(e.id);
    fx.S(e.name);
    fx.S(e.blueprint);
    fx.I(e.army);
    fx.U32(e.entity);
    fx.U32(e.entity2);
    fx.I(e.bone);
    fx.I(e.bone2);
    fx.Fs(e.position);
    fx.U32(e.hasOrientation);
    fx.Fs(e.orientation);
    fx.U32(e.hasPosition2);
    fx.Fs(e.position2);
    fx.U64(e.numbers.size());
    for (float v : e.numbers) fx.F(v);
    fx.S(e.text);
    fx.S(e.text2);
    fx.U32(e.tick);
  }
  for (const SoundEvent& e : sounds) {
    snd.I(e.kind);
    snd.U32(e.entity);
    snd.I(e.army);
    snd.S(e.bank);
    snd.S(e.cue);
    snd.S(e.rumbleBank);
    snd.S(e.rumbleCue);
    snd.Fs(e.position);
  }
  std::vector<ShakeEvent> shakes;
  ShakeEvents(sim, &shakes);
  for (const ShakeEvent& e : shakes) {
    shake.U32(e.entity);
    shake.I(e.army);
    shake.Fs(e.position);
    shake.F(e.radius);
    shake.F(e.maxShakeEpicenter);
    shake.F(e.minShakeAtRadius);
    shake.F(e.interval);
  }
  auto bones = [](Hash& h, const std::vector<BonePose>& list) {
    h.U64(list.size());
    for (const BonePose& b : list) {
      h.I(b.bone);
      h.Fs(b.position);
      h.Fs(b.orientation);
    }
  };
  std::vector<UnitPose> poses;
  UnitPoses(sim, &poses);
  for (const UnitPose& p : poses) {
    pose.U32(p.id);
    bones(pose, p.bones);
  }
  std::vector<UnitHiddenBones> hidden;
  HiddenBones(sim, &hidden);
  for (const UnitHiddenBones& u : hidden) {
    hide.U32(u.id);
    hide.U64(u.bones.size());
    for (int b : u.bones) hide.I(b);
  }
  std::vector<CopiedPose> copied;
  CopiedPoses(sim, &copied);
  for (const CopiedPose& c : copied) {
    wreck.U32(c.entityId);
    wreck.U32(c.unitId);
    wreck.U32(c.beat);
    wreck.U32(c.withUnitTransform);
    wreck.Fs(c.position);
    wreck.Fs(c.orientation);
    bones(wreck, c.bones);
  }
  std::vector<BeamView> beams;
  BeamViews(sim, &beams);
  for (const BeamView& b : beams) {
    beam.U32(b.id);
    beam.S(b.blueprint);
    beam.I(b.army);
    beam.U32(b.unit);
    beam.Fs(b.start);
    beam.Fs(b.end);
  }
  std::vector<UnitView> units;
  UnitViews(sim, &units);
  for (const UnitView& u : units) {
    look.U32(u.id);
    look.S(u.mesh);
    look.U32(u.hasShield);
    look.F(u.shieldRatio);
    look.Fs(u.scrollPrev);
    look.Fs(u.scroll);
    look.U32(u.parent);
  }
  std::vector<ProjectileView> shells;
  ProjectileViews(sim, &shells);
  for (const ProjectileView& p : shells) {
    look.U32(p.id);
    look.U32(p.launcher);
    look.I(p.muzzleBone);
    look.Fs(p.previous);
    look.U32(p.stepped);
    look.Fs(p.size);
    look.Fs(p.scaleVelocity);
    look.U32(p.vizFocus | p.vizAllies << 8 | p.vizEnemies << 16 | static_cast<uint32_t>(p.vizNeutrals) << 24);
    look.U32(p.stopped);
  }
  std::vector<EntityView> entities;
  EntityViews(sim, &entities);
  for (const EntityView& e : entities) {
    look.U32(e.id);
    look.U32(e.shield);
    look.S(e.mesh);
    look.Fs(e.position);
    look.Fs(e.orientation);
    look.Fs(e.scale);
    look.F(e.drawScale);
    look.U32(e.parent);
    look.I(e.parentBone);
    look.U32(e.vizFocus | e.vizAllies << 8 | e.vizEnemies << 16 | static_cast<uint32_t>(e.vizNeutrals) << 24);
  }
  Hash total;
  for (const Hash* h : {&fx, &snd, &shake, &pose, &hide, &wreck, &beam, &look}) total.U64(h->h);
  std::fprintf(out_, "%u %u %016" PRIx64 " fx=%016" PRIx64 " snd=%016" PRIx64 " shake=%016" PRIx64 " pose=%016" PRIx64
               " hide=%016" PRIx64 " wreck=%016" PRIx64 " beam=%016" PRIx64 " look=%016" PRIx64 "\n", beat, sim.tick(), total.h,
               fx.h, snd.h, shake.h, pose.h, hide.h, wreck.h, beam.h, look.h);
  ++beats_;
  effects_ += effects.size();
  sounds_ += sounds.size();
  shakes_ += shakes.size();
  seconds_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void ViewPrint::End(uint32_t beats) {
  std::fprintf(out_, "# end %u\n", beats);
  std::fflush(out_);
  Logf(LogLevel::Info, "viewprint: %u beats, %zu effect events, %zu sounds, %zu camera shakes; %.2f s (%.3f ms a beat)", beats_,
       effects_, sounds_, shakes_, seconds_, beats_ ? seconds_ * 1000.0 / beats_ : 0.0);
}

}  // namespace moho
