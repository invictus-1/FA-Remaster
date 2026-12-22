// (ours, for tests) The calls the game makes to the sound system, written to a file as they come
// (MOHO64UI_SOUND_TRACE=<file>), and played again through a sound system of its own without a device: the sound is
// mixed here, a frame's length after each frame, so the same list gives the same samples. Two builds that mix the
// same samples from the same list play the same; the time each kind of call takes is counted along.
// Not in the list: the remastered sounds (SetRemastered: the list is played with the game's own) and what only asks
// (Playing, Prepared). Here and not in ui/sound: the map tool is built with that folder, without the sound system.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "sound/place.h"

namespace moho {
class Vfs;
}

namespace moho::ui::sound {

struct SoundCall {
  enum Kind : uint8_t { Play, Duck, Update, Start, Stop, StopAll, Volume, Pause, ResumeAll, Listener, PlayAt, SetLoop, MoveLoop, StopWorld, WorldEnabled, Language, kKinds };
  uint8_t kind = 0;
  int32_t number = 0;   // a handle, an entity, or the flag's value
  int32_t flag = 0;     // Play: prepareOnly, Stop: immediate, Pause: pause
  std::string a, b;     // bank and cue, the category, or the language
  std::array<float, 10> f{};  // the place; the listener's eye, focus, right, zoom; the seconds; the volume
};
const char* SoundCallName(int kind);
void WriteCall(std::FILE* file, const SoundCall& call);
bool ReadCalls(const std::string& file, std::vector<SoundCall>* out);
// A list made by chance (the same for the same seed): the world's sounds and the plain ones, running sounds set, moved
// and ended, stops of sounds that play and of sounds long over, volumes, pauses, ducks, the world off and on. From seed
// 100 on the voices' cues too, and the voices' language changed now and then.
std::vector<SoundCall> RandomCalls(const Vfs* vfs, uint32_t seed, int frames);

struct TraceResult {
  uint64_t samples = 0;   // of every sample mixed, every handle given and every answer of Playing
  int frames = 0, calls = 0, mostVoices = 0;
  int64_t voicesSum = 0;
  std::array<int, SoundCall::kKinds> count{};
  std::array<double, SoundCall::kKinds> ms{};
  double mixMs = 0, longestFrameMs = 0;  // (a frame's calls together, its mixing not)
};
// `ground`: with it the echo of the place is on (sound/place.h), over that map. `file`: what is mixed is added to it as it is (16
// bits, stereo, 48000 a second), from the first frame that begins `fromSeconds` in, for `seconds`.
struct TraceWay {
  std::function<PlaceMap()> ground;
  std::string file;
  double fromSeconds = 0, seconds = 1e9;
};
TraceResult PlayCalls(const Vfs* vfs, const std::vector<SoundCall>& calls, const TraceWay& way = {});

}  // namespace moho::ui::sound
