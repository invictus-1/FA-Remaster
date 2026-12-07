// [planetair] What drifts in a planet's air beside our rain and snow (PlanetLight's `ash` and `crystalDust`, planet_light.h):
// ash, a few grey flakes that tumble down slowly and leave nothing on the ground; crystal dust, small glints that
// light up and go out, most of them round the map's crystals. And its vapour (`mist`, `steam`): sheets of mist lying on rivers
// and in hollows, torn at the edges; wisps of steam rising off wet land, none off the sea. As the rain (weather.h) each one's place follows from its
// number and the time alone, in boxes of fixed sizes, so that none moves while the camera zooms.
#pragma once
#include <string>
#include <vector>

#include "camera.h"
#include "gfx.h"
#include "scmap.h"
#include "view.h"

namespace render {

class PlanetAir {
 public:
  explicit PlanetAir(gfx::Device* device) : device_(device) {}
  // The map's crystals (the props whose blueprint's file name says so).
  void SetMap(const MapData& map);
  // Into the scene's pass, under a computed sky, after the rain and snow. `ash`, `dust`: how much, 0..1.
  void Draw(const View& view, const Camera& camera, float ash, float dust);
  // Into the scene's colour alone, reading its depth, with the particles: `mist` lying on the rivers and in the hollows, `steam`
  // rising off the land; 0..1 each.
  void DrawVapour(const View& view, const Camera& camera, gfx::Texture sceneDepth, float mist, float steam);
  // The last Draw's again, into the temporal upscaler's reactive mask.
  void DrawReactive(const View& view);

  float pixelScale = 1, windowShare = 1;  // (as Precipitation's)

 private:
  void Put(const View& view, bool reactive);
  bool Ready(bool reactive);
  gfx::Device* device_;
  gfx::Pipeline pipeline_, reactive_;
  bool tried_ = false, reactiveTried_ = false, drawn_ = false;
  Camera camera_;
  float ash_ = 0, dust_ = 0;
  std::vector<Vec3> crystals_;
  struct Place {
    Vec3 at;
    float much;  // 0..1
  };
  std::vector<Place> mistPlaces_, steamPlaces_;  // (SetMap: one to a cell of the map where there is any)
  gfx::Pipeline vapour_;
  bool vapourTried_ = false;
};

}  // namespace render
