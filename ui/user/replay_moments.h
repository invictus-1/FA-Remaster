// What the moments' scan of a replay found, kept (ours, not the original's: 2026-12-13): the engine's scan
// (ScanReplayMoments, sim/moments.h) plays the whole replay a second time beside the one that is watched, minutes of a
// core's work for a big game; so a scan that went through to the replay's end is written to a small file of the user's
// folder, and the replay opened again takes it from there. The file goes by the replay's content (ReplayDigest), not its
// name: a replay renamed, moved or copied finds it, and nothing is written beside the player's replays.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "sim/moments.h"

namespace moho::ui {

// A scan's result, whole.
struct KeptMoments {
  int armies = 0;
  int lastTick = 0;  // the tick the replay ended at
  std::vector<Moment> moments;
  std::vector<std::vector<FightBucket>> fights;  // (Moments::fights: armies + 1 lists, dense, equally long)
};

// `<userDir>/replay_moments/<the digest, as a file's name>.txt`; "" without a user folder or a digest.
std::string MomentsFile(const std::string& userDir, const std::string& digest);

// `rules`: the number of the scan's rules the file was or is to be made by; `mods`: the mods' uids the replay is played with.
std::string FormatMoments(const std::string& digest, int rules, const std::vector<std::string>& mods, const KeptMoments& kept);
// False with the reason: another replay's, other rules, other mods, cut short, longer than the replay (`beats`: its
// stream's), or a line that is none of its own.
bool ParseMoments(const std::string& text, const std::string& digest, int rules, const std::vector<std::string>& mods, uint32_t beats, KeptMoments* out,
                  std::string* why);

// False when there is none (*why empty) or it is not used (*why says it).
bool LoadMoments(const std::string& file, const std::string& digest, int rules, const std::vector<std::string>& mods, uint32_t beats, KeptMoments* out,
                 std::string* why);
// Written whole under another name first, then renamed; after it at most `most` files stay in the folder, the latest
// written. False with the reason.
bool SaveMoments(const std::string& file, const std::string& digest, int rules, const std::vector<std::string>& mods, const KeptMoments& kept, size_t most,
                 std::string* why);

// The calling thread gives way to every other: the lowest priority short of idle (one whose end another waits for, as at
// the replay's close, still gets its turns). For the scan's thread.
void ThreadGivesWay();

}  // namespace moho::ui
