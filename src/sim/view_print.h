// The picture's and the sound's own fingerprint (MOHO64_VIEWPRINT=<file>): one text line per beat with a hash of what
// the simulation hands to a host that draws and plays sounds, without either: no window, no graphics card. The
// fingerprint of the state (sim/fingerprint.h) and the original's recordings hold none of it: a fault planted on
// 2026-12-21 (every emitter living a beat too long) passed the whole gate.
//
// The file has the form of the fingerprint's, with a line for the same beats (0 = after the start, paused ones
// included), and tools/twocopies.py --compare reads it: <beat> <tick> <total> and the parts
//   fx     the effect events since the line before (EffectEvents: made, called, ended, in their order)
//   snd    the sounds (SoundEvents)
//   shake  the camera shakes (ShakeEvents)
//   pose   the bones of every unit that are not at rest (UnitPoses)
//   hide   the hidden bones (HiddenBones)
//   wreck  the poses handed to wrecks (CopiedPoses)
//   beam   the beams (BeamViews)
//   look   what is drawn of units, shells and script entities beyond their place: mesh, shield, treads, scale, who may
//          see it (UnitViews, ProjectileViews, EntityViews)
// Floats are hashed by their bits.
// Not in it: the props' changes (PropEvents: a burnt tree's mesh, a scale; their places are in the state's fingerprint),
// who has seen which wreck (PropsSeen), the fog's circles of script entities (VisionCasters), hits, impacts and health
// (their lists are not kept for it), the interface's Sync table and print lines, and what a host makes of all this (the
// drawn picture, the mixed sound).
//
// A game saved and loaded within the run (MOHO64_SAVE_AT) tells its standing effects, loops and wreck poses again: the
// line of that beat, or the first one of MOHO64_LOAD, differs from an unbroken run's and must; the others do not.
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
  // From the environment; nullptr when MOHO64_VIEWPRINT is not set. The file is MOHO64_VIEWPRINT + suffix. Has the sim
  // keep the lists (collectEffects, collectSounds, collectShakes, collectCopiedPoses): call it before Sim::Start, as a
  // host sets them, or the effects made there are never told.
  static std::unique_ptr<ViewPrint> FromEnvironment(Sim& sim, const std::string& suffix = std::string());
  ~ViewPrint();
  ViewPrint(const ViewPrint&) = delete;
  ViewPrint& operator=(const ViewPrint&) = delete;
  // After beat `beat`, with the effects and sounds taken from the sim since the beat before.
  void Beat(Sim& sim, uint32_t beat, const std::vector<EffectEvent>& effects, const std::vector<SoundEvent>& sounds);
  void End(uint32_t beats);

 private:
  ViewPrint() = default;
  FILE* out_ = nullptr;
  uint32_t beats_ = 0;
  size_t effects_ = 0, sounds_ = 0, shakes_ = 0;
  double seconds_ = 0;
};

}  // namespace moho
