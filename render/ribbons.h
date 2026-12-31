// Beams and trails: bands of texture that always turn their face to the camera.
//
// A beam (the game's BeamBlueprint: a laser, a tractor beam, a tracer) is one band from a start to
// an end, its texture sliding along it, its colour running from a start colour to an end colour.
// A trail (TrailEmitterBlueprint: the streak behind a missile or an aircraft's wing tip) is a band
// through the places its emitter has been, each place fading out along a ramp texture as it ages.
//
// What the vertices and textures are for was read from the game's effects/particle.fx (BeamVS,
// TrailVS and their pixel shaders). How the original fills them from the blueprints was read from
// the original program by the engine track (docs/engine-answers.md, render 10).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "beam_tracks.h"
#include "effect_try.h"
#include "gfx.h"
#include "linalg.h"
#include "state_hash.h"  // [fxthreads]
#include "textures.h"
#include "view.h"

namespace moho {
class Vfs;
}

namespace render {

class FxMirror;  // [fxmirror] fx_mirror.h
struct BpValue;

class Ribbons {
 public:
  Ribbons(gfx::Device* device, const moho::Vfs* vfs, TextureCache* textures) : tracks(device), device_(device), vfs_(vfs), textures_(textures) {}
  bool Init(std::string* error);
  // Beams and trails read the remastered effects' files where there are some (effect_files.h);
  // false: always the game's. The world sets it from its effects look.
  bool remastered = true;
  bool aeonBuild = false, aeonGold = false;  // [aeonbuild] (World::aeonBuild: the Aeon's build beams of the newer look, AeonNewFile)

  // A beam of that blueprint ("/effects/emitters/x_beam_01_emit.bp") from `start` to `end`, for
  // this frame. False when the blueprint cannot be read (reported once).
  // `faction` (here and below; "": none): whose the thing it is made on is. In the remastered look the
  // blueprint is read first from the visuals track's folder of that faction (effect_files.h).
  // `key` (0: none): the beam's own number from frame to frame, for the line it burns into the ground (`tracks`).
  // [beamlayers] A remaster's blueprint may have more bands laid over the main one, between the same ends (Layers), a
  // Brightness, and a Pulse (Kind, below).
  bool Beam(const std::string& blueprint, Vec3 start, Vec3 end, const std::string& faction = std::string(), uint64_t key = 0);
  BeamTracks tracks;  // (beam_tracks.h; the world sets what it asks of the map)
  // The same from `start` along `direction` (unit length), as long as the blueprint says.
  bool BeamAlong(const std::string& blueprint, Vec3 start, Vec3 direction, const std::string& faction = std::string());
  // A beam of a texture alone (the scripts' CreateAttachedBeam), adding its light, for this frame.
  void TextureBeam(const std::string& texture, Vec3 start, Vec3 end, float halfWidth);
  // A plain glowing band without a blueprint, for this frame: what stands in where the game's own
  // effect is not known yet. `color` is rgb in 0..1; `width` the whole width in world units.
  void PlainBeam(Vec3 start, Vec3 end, Vec3 color, float width);
  // Does that beam or trail blueprint add its light? Then a trail says its colour ramp's file and
  // a beam its own colour (as the blueprint gives it, by its alpha).
  // [shotlight] `picture` given: the picture drawn along it (its file), and `rampPath` is then the file drawn, too.
  bool Glows(const std::string& blueprint, std::string* rampPath, Vec3* color, const std::string& faction = std::string(), std::string* picture = nullptr);

  // Starts a trail of that blueprint at a place; Move it every frame to where its emitter is.
  // Returns its handle; 0 when the blueprint cannot be read.
  uint32_t StartTrail(const std::string& blueprint, Vec3 position, const std::string& faction = std::string());
  void MoveTrail(uint32_t trail, Vec3 position);
  // The trail grows no more; what is there fades out as it would have.
  void StopTrail(uint32_t trail);

  // Moves time on to `now` (seconds).
  void Update(double now);
  // [restart] (World::RestartGame, the interface's request 45 R1) A new game on the same map: every trail and this frame's
  // beams let go of, the clock back at 0. The handles go on counting (one kept from before names nothing).
  void Clear() {
    trails_.clear();
    beams_.clear();
    tracks.Clear();
    now_ = 0;
  }
  // Draws this frame's beams and all trails into the current pass, which must be the scene's, and
  // forgets the beams.
  void Draw(const View& view);
  // [fxmirror] The same as the water mirrors them (World::waterFxMirror; fx_mirror.h): before Draw (it forgets nothing),
  // into the mirrored picture's pass (FxMirror::Begin), with the view it gave. All but what darkens what is behind it.
  // MirrorReady: its pipelines made now (false: they cannot be).
  void DrawMirror(const View& mirrored, const FxMirror& mirror);
  bool MirrorReady();
  bool Any() const { return !beams_.empty() || !trails_.empty(); }  // (anything for Draw this frame)

  // [effectspage] As Particles::SetTries and Particles::played, for beams and trails (a texture's beam: by its texture's path).
  void SetTries(const std::unordered_map<std::string, EffectTry>& tries);
  std::vector<EffectPlayed>* played = nullptr;

  float glow = 2.5f;  // as Particles::glow: the modern look's brightness of what adds its light
  // Tracers (modern look): a shell's trail that the game's files give as a plain white line (a trail
  // that adds its light and whose colour ramp is one of the "ramp_white" ones: tank shells, gauss
  // rounds) is drawn hot instead: white at the shell, through yellow and orange to a dull red where
  // it ends, wider at the shell and never thinner than a pixel. false: as the files say.
  bool tracers = true;
  // [tracerkinds] The tracer look is a shell's: hot metal. The files give the same plain white adding line for the
  // Seraphim's and the Aeon's energy shots (aero bolter, tau cannon, shrieker, chronotron, quarnon, sonic gun, disruptor,
  // quantum cannon) and for three torpedoes' trails under water, and the rule drew those orange too: a Seraphim bot's
  // bolts flew on orange lines beside their own violet sparks. A trail blueprint named "seraphim_", "aeon_" or
  // "torpedo" is drawn as its files say (white, adding, with the modern glow). true: as before, every one a tracer.
  bool tracersEnergy = false;
  // [contrailvapour] The game's contrails (an aircraft's trail blueprint with "contrail" in its name: the files give
  // contrail_polytrail_01 as a plain white line that adds its light, which the tracer rule above took for a shell's
  // trail and drew white hot with an orange end, as bright at one in the night as at noon). Modern look: drawn as
  // vapour instead: it covers (no light added), pale, lit by the hour's sun or moon and sky as a thin cloud is, in
  // the clouds' shadow where they shade it, widening a little as it ages, never thinner than a pixel (what it lacks
  // in width it lacks in how much shows), and it lights nothing. false: as before (a tracer while `tracers` is on).
  bool contrailVapour = true;
  // (photofix) A photo's frame: this many of its pixels make one of the window's (a tracer's least width is the
  // window's pixel, as the window shows it); 1 in the game's frames.
  float pixelScale = 1;
  int drawnBands = 0; // beams and trails in the last Draw
  // [bandpool] The bands laid for a view (Lay, for Draw and DrawMirror) on the jobs pool: the beams and trails cut into runs one
  // after the other, each run's bands laid into vertex lists of its own (one a batch), joined in the runs' order: the same
  // vertices in the same order as one thread's loop, to the bit (each band is worked out from what it is given alone).
  // 0 (the default since 2026-12-17: R4 at 1440p 0.53-0.62 ms -> 0.43-0.44): the pool's workers and the frames' thread;
  // 1: on the frames' thread, as before; n: that many
  // runs. Below kLayAloneFrom bands: one thread. layCheck (checks; viewer MOHO64_DEBUG_BANDCHECK): each Lay that went on
  // runs done again on one thread and compared, a line on stderr where they differ; layChecked / layDiffered count them.
  int layThreads = 0;
  bool layCheck = false;
  int layChecked = 0, layDiffered = 0;
  static constexpr size_t kLayAloneFrom = 256;
  // [fxthreads] (checks) the trails as Effects::Update leaves them, and the beams it asked for this frame
  void HashInto(StateHasher* h) const {
    h->Add(static_cast<uint64_t>(trails_.size()));
    for (const Trail& t : trails_) {
      h->Add(t.id), h->Add(t.head), h->Add(t.travelled), h->Add(t.headAt), h->Add(t.stopped), h->Add(static_cast<uint64_t>(t.points.size()));
      if (!t.points.empty()) h->Add(t.points.back().position), h->Add(t.points.back().born), h->Add(t.points.back().travelled);
    }
    h->Add(static_cast<uint64_t>(beams_.size()));
    h->Each(beams_, [](StateHasher& to, const PendingBeam& b) { to.Add(b.start), to.Add(b.end), to.Add(b.color), to.Add(b.halfWidth); });
  }

 private:
  struct Kind {  // a beam or trail blueprint
    bool ok = false, trail = false;
    gfx::Texture texture, ramp;
    int blend = 2;                 // 0 alpha, 1 darkening, 2 adding, 3 premultiplied
    float startColor[4] = {1, 1, 1, 1}, endColor[4] = {1, 1, 1, 1};  // beams
    float length = 10, halfWidth = 0.05f;
    float repeatRate = 0;          // beams: how often the texture repeats per world unit (0: once over the beam)
    float uShift = 0, vShift = 0;  // how fast the texture slides, per second
    float life = 1;                // trails: how long a place stays, seconds
    std::string rampPath;          // trails: the colour ramp's file
    std::string rampFile, pictureFile;  // [shotlight] the files drawn (the remastered ones where there are any)
    std::string file;              // [effectspage] the blueprint file it was read from (a faction's own, the remastered or the game's)
    bool hot = false;              // trails: a plain white one that adds its light (see `tracers`)
    bool vapour = false;           // [contrailvapour] trails: a contrail by its file's name (see `contrailVapour`)
    float tried[4] = {0, 0, 0, 0}; // [effectspage] rgb: another colour (0 its own), w: 1 + how strong (0: as ever)
    // [beamlayers] (beams of the remaster's blueprints; the game's have none of them) how bright (what adds its light, in the
    // modern look); its breath: from pulseLow to 1 and back every pulseSeconds (0: steady); the bands laid over it, in the
    // file's order, each what the main one is but for what it says itself (its brightness is 1 unless it says so); the line it burns into the ground
    float brightness = 1, pulseSeconds = 0, pulseLow = 1;
    std::vector<std::shared_ptr<Kind>> layers;
    BeamTracks::Style track;
    bool energy = false;           // [tracerkinds] trails: an energy shot's or a torpedo's by its file's name (see `tracersEnergy`)
  };
  // [beamlayers] The brightness of what glows for that kind now (options.y).
  float GlowOf(const Kind& k) const;
  void ReadBand(const BpValue& v, Kind* kind) const;  // (a beam's own fields, over what the kind has)
  void Push(const Kind* kind, Vec3 start, Vec3 end);   // (this frame's: the band and those laid over it)
  bool Vapour(const Kind& k) const { return contrailVapour && k.trail && k.vapour; }  // [contrailvapour]
  // [gausstip] A tracer's head swells to 4.3 times its width (LayRun). Not where it would then be wide for the trail's own length:
  // the game's second Gauss trail (gauss_cannon_polytrail_02) is about a unit long and half a unit wide; swollen, its head was
  // wider than it is long and its bright middle line stood across the flight (NukemD, issue 15). Such a trail keeps its file's
  // width. The swollen head's whole width against the way of a shell of the usual 25 units a second in the trail's life: up to a
  // fifth it reads as a bead at the tip (the game's others in use: 1 to 13 hundredths; that Gauss trail: 1.7).
  static bool Swells(const Kind& k) { return 2 * 4.3f * k.halfWidth <= 0.2f * 25 * k.life; }
  bool Hot(const Kind& k) const { return tracers && k.hot && (tracersEnergy || !k.energy); }  // [tracerkinds]
  struct Vertex {
    float position[3];
    float uv[2];
    float rampUv[2];
    uint32_t color;
  };
  struct Batch {  // what one draw call draws
    const Kind* kind;
    std::vector<Vertex> vertices;
  };
  struct TrailPoint {
    Vec3 position;
    double born;
    float travelled;  // how far the emitter had gone since the trail began
  };
  struct Trail {
    uint32_t id = 0;
    const Kind* kind = nullptr;
    std::vector<TrailPoint> points;  // oldest first
    Vec3 head;
    float travelled = 0;  // by the head
    double started = 0;
    double headAt = 0;  // (trails) when the emitter was last moved to the head (StopTrail lays it there as the last place)
    bool stopped = false;
  };
  const Kind* Blueprint(const std::string& path, const std::string& faction = std::string());
  const Kind* Asked(const Kind* kind, const std::string& path);  // [effectspage] as tried (null: switched off)
  std::unordered_map<std::string, EffectTry> tries_;
  std::unordered_map<const Kind*, std::unique_ptr<Kind>> tried_;
  const Kind* ReadKind(const std::string& path, const std::string& faction);  // (Blueprint's work, the first time it is asked)
  Trail* Find(uint32_t id);
  Batch* BatchFor(const Kind* kind);
  // One camera-facing quad from a to b, `half` wide to either side, onto `out` ([bandpool] a list of that kind's).
  void Band(const Kind& kind, std::vector<Vertex>* out, const View& view, Vec3 a, Vec3 b, float halfA, float halfB, const float uvA[2], const float uvB[2],
            const float rampA[2], const float rampB[2], uint32_t colorA, uint32_t colorB) const;

  gfx::Device* device_;
  const moho::Vfs* vfs_;
  TextureCache* textures_;
  gfx::Pipeline pipelines_[4], trailPipelines_[4];
  gfx::Buffer buffer_;
  // [fxmirror] the mirrored variants (alpha, adding, premultiplied) and their vertices, made the first time
  gfx::Pipeline mirrorPipelines_[3];
  gfx::Buffer mirrorBuffer_;
  bool mirrorTried_ = false, mirrorMade_ = false;
  void Lay(const View& view);  // (the bands of Draw, laid for that view's eye)
  // [bandpool] Lay's bands from..to (the beams first, then the trails: one list) into `out` (one list a batch, by batches_'
  // place; their kinds' places in batchOf_); returns how many were laid
  int LayRun(const View& view, size_t from, size_t to, std::vector<std::vector<Vertex>>* out) const;
  std::vector<uint32_t> batchOf_;  // (Lay: each beam's and trail's batch, by batches_' place)
  std::vector<std::vector<std::vector<Vertex>>> runs_;  // (Lay on the pool: each run's lists)
  std::vector<int> runBands_;
  std::vector<std::vector<Vertex>> layMine_;  // (Lay: one run's lists, the batches' own lent; layCheck: the one thread's answer)
  std::unordered_map<std::string, std::unique_ptr<Kind>> kinds_;
  std::unordered_map<std::string, bool> factionFiles_;  // "<path>|remastered|<faction>" -> has the faction its own file
  // [zoomhitch] Blueprint's answers by the path as asked and the faction, for each look (the game's files, the remastered):
  // every beam is asked for each frame (Beam, BeamAlong, Glows), and making the key each time (the path made plain, the
  // look and faction added) took about a microsecond: some 1 ms a frame with a late game's 1,300 beams. The kinds are never
  // forgotten, so a pointer kept stays good.
  std::unordered_map<std::string, std::unordered_map<std::string, const Kind*>> quick_[4];  // (by look: the original's, the remaster's, with the Aeon's build look, that in gold)
  Kind plain_;
  struct PendingBeam {
    const Kind* kind;
    Vec3 start, end;
    Vec3 color;       // plain beams
    float halfWidth;
  };
  std::vector<PendingBeam> beams_;
  std::vector<Trail> trails_;
  std::vector<Batch> batches_;
  std::vector<Vertex> all_;
  uint32_t nextId_ = 1;
  double now_ = 0;
};

}  // namespace render
