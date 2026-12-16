// [factoryflow] The Cybran factories' machinery and construction of a private fork (its factory handoff v006:
// route80.h, pass89's main / machinery / mesh_renderer / models and pass61's effects / build_effects), behind one switch.
// Off unless --factory-flow <folder> names the private data and every file of it reads; off, nothing of this runs: no frame
// is copied or routed, no vertex tagged, no build beam dropped, no draw's numbers encoded, no shader source changed.
//
// <folder> holds (the fork read them from its working folder):
//   stages.json   the 444 meshes tagged, each by its file's size, FNV-1a hash and vertex count (pass89/local)
//   layers.bin    their vertices' tags, one float each in the order of stages.json (pass89/local; its integer part: a
//                 product carried on a land deck, cargo80; its fraction: when the plate is welded in, the section reveal)
//   contacts.bin  the air and naval factories' 81 product tracks (match15)
//   URB0201.bin, ZRB9501.bin, URB0301.bin, ZRB9601.bin  the land upgrades' motion tables (unified05)
//
// The passes talk to the rest through the maps below (the fork's pilot.h) and fake frame bones: a unit whose one bone has
// position[1] -2016 (an air or naval factory's upgrade, its parts' glow rows carry the cut: Refit16) or bone 71 at -1906
// (a land factory's upgrade: the receiver's motion table, PrivateUpgrade).
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "frame.h"

namespace render {

struct ModelBone;
struct Pose;

namespace factory_flow {

// set by Load before the pipelines and the models are made; never on without all of its data
inline bool on = false;

// Reads the folder's files. One line and the switch left off when one is missing or not as expected.
bool Load(const std::string& folder);

// (the fork's Lift16::step: smoothstep of v from a to b)
float Step(float v, float a, float b);

namespace DeckOrders {
struct Command {
  float t;
  bool rollback;
  bool harbor = false;
};
struct Torch {
  unsigned bone;
  float pivot[3];
};
struct Row {
  char host[8], unit[8];
  unsigned frames, n;
  Torch heads[6];
  float track[276][21];
  float sample(float p, unsigned j) const;
};
struct Station {
  const Row* row = nullptr;
  float frame = 0;
  unsigned owner = 0;
  int sign = 1;
  bool cancel = false;
};
inline std::map<unsigned, Station> docks;     // air and naval factories at work (produce)
inline std::map<unsigned, float> basin;       // naval factories' pontoon plunge, 0..1 (produce)
inline std::map<unsigned, Command> current;   // every factory whose machinery follows a product (draw, produce)
}  // namespace DeckOrders

namespace cargo80 {
inline std::map<unsigned, float> load;  // a carried product's draw key (its id + 1): its frame on the deck
inline std::map<unsigned, int> host;    // a land factory's id: which product it carries (1..5)
int pick(const std::string& id);
inline constexpr float span[] = {0, 0.20444f, 0.2872f, 0.1447f, 0.2121f, 0.259f};
}  // namespace cargo80

// models.cpp LoadScm: `standing` the file as stood (before [scmmend]: its size and hash are the fingerprint), `vertices` the
// vertices that go on. A mesh of stages.json: its tagged copy in `tagged`, true.
bool TagVertices(const std::string& standing, int64_t vertexCount, const char* vertices, std::string* tagged);

// main.cpp: the frame's copy with the three passes run on it (upgrades, land pickup and carry, air and naval production).
// Route: on a new frame (before the effects, which read the docks). Routed: the copy for the world (routed now when Route
// was not called since the last Routed).
void Route(const Frame& frame, double tick);
const Frame& Routed(const Frame& frame, double tick);

// mesh_renderer.cpp BuildRows: a fake-boned upgrade's rows written in place of the bones' (true), else false
bool BuildRows(const std::vector<ModelBone>& bones, const Pose& pose, bool glows, float* out);

// mesh_renderer.cpp Init: the fork's shader parts spliced into a models' source (FACTORY_FLOW defined at its top). False,
// the source untouched, when one of the places it goes is not found once.
bool SpliceShaders(std::string* source);

}  // namespace factory_flow
}  // namespace render
