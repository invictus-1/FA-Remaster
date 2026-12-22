// A small part of the graphics card for the slow steps: rows of numbers on the card, programs (HLSL, compiled when needed)
// that run once for every point, through Direct3D 12 and without a window. It works in small portions with a rest between
// them, so that the screen goes on smoothly beside it. Every failure is an exception; the caller goes on with the processor.
#pragma once
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "land.h"
#include "steps.h"

namespace terrain {

class Gpu {
 public:
  using Buffer = int;  // handles: two of them can be swapped
  using Kernel = int;
  static constexpr int kSlots = 14;      // u0..u13
  static constexpr int kConstants = 32;  // of 4 bytes, register b0; the first four are the size's (see Run)

  // The fastest card. Null when there is none or no compiler, with a sentence in `why`. `dxc`: the path of dxcompiler.dll,
  // empty: beside the program.
  static std::unique_ptr<Gpu> Open(const std::string& dxc, std::string* why);
  virtual ~Gpu() = default;

  std::string card;       // its name
  double portion = 3;     // ms of work given at once, about
  double rest = 0.7;      // ms of rest after each
  double worked = 0;      // ms the card worked, by its own clock
  double longest = 0;     // ms of the longest portion so far
  int portions = 0;

  // `floats` numbers, from `data` or all 0.
  virtual Buffer Make(size_t floats, const float* data = nullptr) = 0;
  virtual void Read(Buffer b, float* to, size_t floats) = 0;
  virtual void Free(Buffer b) = 0;
  // kPrelude goes in front of the text. The same text and name are compiled once.
  virtual Kernel Compile(const std::string& hlsl, const char* name) = 0;
  // Once for every point of nx x nz. `constants` start behind the four that Run sets itself.
  virtual void Run(Kernel k, std::initializer_list<Buffer> slots, const void* constants, size_t bytes, int nx, int nz) = 0;
  virtual void Finish() = 0;

  Buffer Make(const Field& f) { return Make(f.v.size(), f.v.data()); }
  void Read(Buffer b, Field* f) { Read(b, f->v.data(), f->v.size()); }

  // For the tests only: this text is replaced in every program that holds it, from now on, to plant a fault.
  std::string faultFrom, faultTo;
  int faults = 0;  // how often that was done

  // What every program begins with: the size, the points' loop (POINT), the hash of common.cpp.
  static const char* const kPrelude;
};

// How the slow steps were done, for the receipt.
struct Worker {
  std::unique_ptr<Gpu> gpu;  // null: the processor
  std::string card;          // its name, or "processor"
  std::string why;           // no card: the reason
  // `card` false: the processor was asked for.
  void Choose(bool card, const std::string& dxc);
};

// The same steps as RunWater and Slide (land.h), on the card: the same settings, the same model.
void RunWater(Gpu& gpu, const Json& settings, uint32_t seed, Land* land, WaterState* state);
void Slide(Gpu& gpu, const Json& settings, Land* land);
// By whichever there is; a card that fails is given up with a sentence and the step is done by the processor.
void RunWater(Worker& by, const Json& settings, uint32_t seed, Land* land);
void Slide(Worker& by, const Json& settings, Land* land);

// "terrain test": card against processor, nothing lost, and a planted fault for each test.
int TestGpu(int argc, char** argv);

}  // namespace terrain
