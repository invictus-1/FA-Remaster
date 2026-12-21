// The picture's and the sound's own fingerprint (MOHO64_VIEWPRINT=<file>): one text line per beat with a hash of what
// the simulation hands to a host that draws and plays sounds, without either: no window, no graphics card. The
// fingerprint of the state (sim/fingerprint.h) and the original's recordings hold none of it: a fault planted on
// 2026-12-21 (every emitter living a beat too long) passed the whole gate.
//
// The file has the form of the fingerprint's (tools/twocopies.py --compare reads it): <beat> <tick> <total> and the parts
//   fx     the effect events of the beat (EffectEvents: made, called, ended, in their order, with place and numbers)
//   snd    the sounds (SoundEvents)
//   shake  the camera shakes (ShakeEvents)
//   pose   the bones of every unit (UnitPoses)
//   beam   the beams (BeamViews)
// Floats are hashed by their bits. Not in it: what a host makes of these (the drawn picture, the mixed sound).
//
// It only reads the simulation; the lists it takes are kept for hosts and nothing reads them back. Off (the default):
// a test of a null pointer a beat. The lists are emptied by taking them, so there is one taker: the host's loop takes
// the effects and the sounds and hands them in (app/main.cpp).
#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace moho {

class Sim;
struct EffectEvent;
struct SoundEvent;

class ViewPrint {
 public:
  // From the environment; nullptr when MOHO64_VIEWPRINT is not set. The file is MOHO64_VIEWPRINT + suffix. Sets the
  // sim's collectEffects, collectSounds and collectShakes: call it before the first beat.
  static std::unique_ptr<ViewPrint> FromEnvironment(Sim& sim, const std::string& suffix = std::string());
  ~ViewPrint();
  ViewPrint(const ViewPrint&) = delete;
  ViewPrint& operator=(const ViewPrint&) = delete;
  // After beat `beat`, with the effects and sounds taken from the sim since the beat before.
  void Beat(const Sim& sim, uint32_t beat, const std::vector<EffectEvent>& effects, const std::vector<SoundEvent>& sounds);
  void End(uint32_t beats);

 private:
  ViewPrint() = default;
  FILE* out_ = nullptr;
  uint32_t beats_ = 0;
  size_t effects_ = 0, sounds_ = 0, shakes_ = 0;
  double seconds_ = 0;
};

}  // namespace moho
