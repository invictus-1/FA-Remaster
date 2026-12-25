// [props] Our own props on a map (the map tool's prop commands), kept beside the map as an overlay's props.bin: what stands where,
// on the map or on the land outside it (surround.h), and which of the map's own props are not drawn. Picture only: the simulation
// keeps the map's props as they are, and never hears of ours.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace render {

// [rocks] A player's own props: kOwnProps<name>/<name>_prop.bp, served from the map tool's folder there. In the game they come with the
// map that uses them: env/takumi_props/<name>/ in its folder, or takumi_props/<name>/ in its overlay (World::OpenOverlay).
inline constexpr char kOwnProps[] = "/maps/takumi_props/";
// Whether a blueprint path that begins with kOwnProps is one of such a folder: one plain name, a slash, the file. (True for any other path.)
bool OwnPropPlace(std::string_view kind);

struct OverlayProp {
  uint32_t number = 0;      // its name for as long as it stands (never 0)
  uint32_t kind = 0;        // of OverlayProps::kinds
  float x = 0, z = 0;       // world units; it stands on the ground there
  float heading = 0;        // radians
  float size = 1;           // times its blueprint's
  float tilt = 0;           // 0 upright .. 1 with the ground's slope
  float sink = 0;           // the share of its height that is in the ground
  bool operator==(const OverlayProp&) const = default;
};

struct OverlayProps {
  struct Gone {             // one of the map's own, by its blueprint and the place the map's file gives it
    uint32_t kind = 0;
    float x = 0, z = 0;
    bool operator==(const Gone&) const = default;
  };
  static constexpr size_t kMost = 200000;

  std::vector<std::string> kinds;    // blueprint paths, lower case; only ever added to
  std::vector<OverlayProp> placed;   // by number, the smallest first
  std::vector<Gone> gone;

  bool Empty() const { return placed.empty() && gone.empty(); }
  uint32_t Kind(const std::string& blueprint);  // its place in `kinds`, put there if need be
  const OverlayProp* Find(uint32_t number) const;
  uint32_t NextNumber() const { return placed.empty() ? 1 : placed.back().number + 1; }
  std::string Write(int mapWidth, int mapHeight) const;
  // Those of a map of another size are refused. False with a piece of a sentence, and nothing changed.
  bool Read(std::string_view file, int mapWidth, int mapHeight, std::string* why);
};

}  // namespace render
