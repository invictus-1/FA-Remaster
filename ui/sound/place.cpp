#include "sound/place.h"

#include <algorithm>
#include <cmath>

namespace moho::ui::sound {
namespace {

constexpr float kPi = 3.14159265f;
constexpr int kRate = 48000;  // (Mixer::kRate)

float Smooth(float x, float from, float to) {
  const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// --- SET BY MEASURE AND FOR CHRIS'S EAR: every number of the look of it is here ---
constexpr int kRays = 16;
constexpr float kReach = 260;             // how far a wall is looked for (units)
constexpr float kSlope[2] = {0.03f, 0.18f};  // how steeply it stands over the place: from nothing to a whole wall
constexpr float kRise[2] = {2, 8};        // and how high (units): the ground's small waves are no walls
constexpr float kClosed = 0.5f;           // walls on this share of all sides: a valley as closed as the game's maps have them
                                          // (measured on nine: the land's half lies under 0.15, its most closed tenth over 0.4)
constexpr float kSpeed = 140;             // units a second an echo travels: a valley's far side answers after half a second
constexpr float kSoonest = 0.07f, kLatest = 1.6f;  // seconds
constexpr float kEcho = 0.38f;            // a whole wall's echo beside the sound itself, before its way takes from it
constexpr float kFades = 170;             // the way over which it loses half
constexpr float kFarFrom = 80;            // a longer way than this: the dull ring
constexpr float kEchoTone[2] = {4200, 1500};
constexpr float kIntoRoom = 0.4f;         // of the echoes, into the reverb: they roll
constexpr float kDeepTone = 480, kMuffledTone = 900;
constexpr float kDeepGain = 1.35f, kMuffledGain = 0.85f;

constexpr std::array<size_t, 8> kLines = {1447, 1811, 2203, 2731, 3301, 3989, 4621, 5503};
constexpr std::array<size_t, 2> kSmear = {211, 557};
constexpr float kTiny = 1e-18f;  // added to what the filters take: a sound dying away never comes to numbers too small for
                                 // the processor's quick way
constexpr size_t kRing = size_t{1} << 17;  // 2.7 s: the latest echo and a piece

float OnePole(float hz) { return 1 - std::exp(-2 * kPi * hz / kRate); }

}  // namespace

float GroundAt(const PlaceMap& m, float x, float z) {
  if (!std::isfinite(x) || !std::isfinite(z)) return 0;
  const int ix = std::clamp(static_cast<int>(std::lround(std::clamp(x, -1e6f, 1e6f))), 0, m.width);
  const int iz = std::clamp(static_cast<int>(std::lround(std::clamp(z, -1e6f, 1e6f))), 0, m.height);
  return m.raw[static_cast<size_t>(iz) * static_cast<size_t>(m.width + 1) + static_cast<size_t>(ix)] * m.scale;
}

float UnderWater(const PlaceMap& m, const float p[3]) {
  if (!m.raw || !m.hasWater || !(p[1] < m.water) || GroundAt(m, p[0], p[2]) >= m.water) return 0;
  return Smooth(m.water - p[1], 0, 0.5f);
}

PlaceEcho MeasurePlace(const PlaceMap& m, const float p[3]) {
  PlaceEcho out;
  if (!m.raw || m.width < 1 || m.height < 1) return out;
  const float level = m.hasWater ? m.water : -1e9f;
  const float from = std::max(p[1], std::max(GroundAt(m, p[0], p[2]), level)) + 1;
  std::array<PlaceEcho::Wall, kRays> walls;
  int wet = 0, all = 0;
  float closed = 0;
  for (int i = 0; i < kRays; ++i) {
    const float turn = 2 * kPi * static_cast<float>(i) / kRays, dx = std::cos(turn), dz = std::sin(turn);
    PlaceEcho::Wall& wall = walls[static_cast<size_t>(i)];
    for (float r = 4; r <= kReach; r += std::max(3.0f, r * 0.07f)) {
      const float x = p[0] + dx * r, z = p[2] + dz * r;
      if (x < 0 || z < 0 || x > static_cast<float>(m.width) || z > static_cast<float>(m.height)) break;  // (past the edge: open)
      const float ground = GroundAt(m, x, z), rise = ground - from;
      ++all;
      if (ground < level) ++wet;
      if (rise <= kRise[0]) continue;
      const float size = Smooth(rise / r, kSlope[0], kSlope[1]) * Smooth(rise, kRise[0], kRise[1]);
      if (size > wall.size * 1.15f) {  // (the nearest of about the same: its foot answers first)
        wall.size = size, wall.distance = r;
        wall.position[0] = x, wall.position[1] = ground, wall.position[2] = z;
      }
    }
    closed += wall.size;
  }
  out.closed = closed / kRays;
  out.sea = all ? static_cast<float>(wet) / static_cast<float>(all) : 0;
  // The strongest of them, none beside another taken.
  std::array<bool, kRays> gone{};
  while (out.count < static_cast<int>(out.walls.size())) {
    int best = -1;
    float most = 0.04f;
    for (int i = 0; i < kRays; ++i) {
      const PlaceEcho::Wall& w = walls[static_cast<size_t>(i)];
      const float loud = w.size / (1 + w.distance / kFades);
      if (!gone[static_cast<size_t>(i)] && loud > most) most = loud, best = i;
    }
    if (best < 0) break;
    out.walls[static_cast<size_t>(out.count++)] = walls[static_cast<size_t>(best)];
    for (int d = -2; d <= 2; ++d) gone[static_cast<size_t>((best + d + kRays) % kRays)] = true;
  }
  return out;
}

VoicePlace EchoesOf(const PlaceEcho& place, const float s[3], const float e[3], const std::function<float(const float[3])>& side) {
  auto apart = [](const float a[3], const float b[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); };
  VoicePlace v;
  v.room = 0.4f + 0.6f * std::min(1.0f, place.closed / kClosed);
  for (int i = 0; i < place.count; ++i) {
    const PlaceEcho::Wall& wall = place.walls[static_cast<size_t>(i)];
    const float way = std::max(0.0f, apart(s, wall.position) + apart(wall.position, e) - apart(s, e));  // (how much longer than the straight one)
    const float gain = kEcho * wall.size / (1 + way / kFades), right = side(wall.position);
    if (way > kLatest * kSpeed) continue;  // (too far to be heard as this sound's own; the reverb has it)
    VoicePlace::Tap& t = v.taps[static_cast<size_t>(v.count++)];
    t.delay = static_cast<int>(std::max(way / kSpeed, kSoonest) * kRate);
    t.distant = way > kFarFrom;
    t.left = gain * 0.5f * (1 - right * 0.65f), t.right = gain * 0.5f * (1 + right * 0.65f);
  }
  return v;
}

Room RoomOf(const PlaceEcho& place, float under) {
  Room r;
  const float c = std::sqrt(std::clamp(place.closed / kClosed, 0.0f, 1.0f));
  r.level = 0.12f + 0.18f * c - 0.03f * place.sea;  // (more, and a battle between steep slopes is mud: 2 to 4 dB under the guns at 0.45)
  r.seconds = 0.9f + 2.0f * c + 0.6f * place.sea * (1 - c);
  r.tone = 2200 + 1800 * c;
  r.level += (0.24f - r.level) * under, r.seconds += (1.7f - r.seconds) * under, r.tone += (900 - r.tone) * under;
  r.under = under;
  return r;
}

void PlaceMixer::LowPass::Set(float hz) {
  const float w = std::tan(kPi * hz / kRate), n = 1 / (1 + 1.41421356f * w + w * w);
  b0 = w * w * n, b1 = 2 * b0, a1 = 2 * (w * w - 1) * n, a2 = (1 - 1.41421356f * w + w * w) * n;
}

PlaceMixer::PlaceMixer() {
  for (size_t i = 0; i < 2; ++i) echoTone_[i].Set(kEchoTone[i]);
  deep_.Set(kDeepTone), muffled_.Set(kMuffledTone);
}

void PlaceMixer::Begin(int frames) {
  const size_t n = static_cast<size_t>(frames);
  if (echo_[0].empty()) {  // (its memory only once it is switched on: about 2 MB)
    for (auto& ring : echo_) ring.assign(kRing * 2, 0.0f);
    for (size_t i = 0; i < lines_.size(); ++i) lines_[i].ring.assign(kLines[i], 0.0f);
    for (size_t i = 0; i < smear_.size(); ++i) smear_[i].ring.assign(kSmear[i], 0.0f);
    room_ = target_;
    SetLines();
  }
  world_.assign(n * 2, 0.0f), water_.assign(n * 2, 0.0f), send_.assign(n, 0.0f);
}

void PlaceMixer::Add(const float* voice, int from, int to, const VoicePlace& place, float* roomNow, float* underNow) {
  if (to <= from) return;
  quiet_ = 0, empty_ = false;
  const float by = 1.0f / static_cast<float>(to - from);
  float under = *underNow;
  const float underStep = (place.under - under) * by;
  if (under == 0 && place.under == 0) {
    for (int i = from * 2; i < to * 2; ++i) world_[static_cast<size_t>(i)] += voice[i];
  } else {
    for (int i = from; i < to; ++i, under += underStep)
      for (size_t ear = 0; ear < 2; ++ear) {
        const size_t k = static_cast<size_t>(i) * 2 + ear;
        world_[k] += voice[k] * (1 - under), water_[k] += voice[k] * under;
      }
  }
  *underNow = place.under;
  float room = *roomNow;
  const float roomTo = place.room * (1 - 0.6f * place.under);  // (what is under water reaches the hills less)
  const float roomStep = (roomTo - room) * by;
  for (int i = from; i < to; ++i, room += roomStep) send_[static_cast<size_t>(i)] += (voice[i * 2] + voice[i * 2 + 1]) * room;
  *roomNow = roomTo;
  for (int t = 0; t < place.count; ++t) {
    const VoicePlace::Tap& tap = place.taps[static_cast<size_t>(t)];
    float* ring = echo_[tap.distant ? 1 : 0].data();
    size_t at = (at_ + static_cast<size_t>(from + tap.delay)) & (kRing - 1);
    for (int i = from; i < to;) {  // (straight runs, the ring's end between them)
      const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(to - i), kRing - at));
      float* out = ring + at * 2;
      const float* in = voice + i * 2;
      for (int k = 0; k < n; ++k) {
        const float mono = in[k * 2] + in[k * 2 + 1];
        out[k * 2] += mono * tap.left, out[k * 2 + 1] += mono * tap.right;
      }
      i += n, at = 0;
    }
  }
}

// What a line loses each time round, so that the whole is 60 dB down after room_.seconds.
void PlaceMixer::SetLines() {
  const float dull = OnePole(room_.tone);
  for (size_t i = 0; i < lines_.size(); ++i) {
    lines_[i].gain = std::exp(-6.9078f * static_cast<float>(kLines[i]) / (kRate * std::max(0.1f, room_.seconds)));
    lines_[i].dull = dull;
  }
}

void PlaceMixer::Clear() {
  for (auto& ring : echo_) std::fill(ring.begin(), ring.end(), 0.0f);
  for (Line& line : lines_) std::fill(line.ring.begin(), line.ring.end(), 0.0f);
  for (Line& line : smear_) std::fill(line.ring.begin(), line.ring.end(), 0.0f);
  for (LowPass* f : {&echoTone_[0], &echoTone_[1], &deep_, &muffled_}) f->s1[0] = f->s1[1] = f->s2[0] = f->s2[1] = 0;
  dulled_.fill(0);
  empty_ = true, hush_ = false;
}

void PlaceMixer::Finish(float* sum, int frames) {
  // Once nothing has come in for longer than an echo and the reverb last, there is nothing to work out.
  quiet_ += frames;
  if (!empty_ && quiet_ > static_cast<int64_t>((kLatest + 2 * room_.seconds) * kRate)) Clear();
  if (empty_) {
    room_ = target_, level_ = on_ ? 1.0f : 0.0f;
    SetLines();
    return;
  }
  const int kStep = 64;
  const float follow = 1 - std::exp(-static_cast<float>(kStep) / (0.35f * kRate));     // the place: over a third of a second
  const float dive = static_cast<float>(1) / (0.18f * kRate);                          // into the water and out of it
  const float fade = 1.0f / (0.1f * kRate);                                            // switched on and off
  for (int begin = 0; begin < frames; begin += kStep) {
    room_.level += (target_.level - room_.level) * follow, room_.seconds += (target_.seconds - room_.seconds) * follow;
    room_.tone += (target_.tone - room_.tone) * follow;
    SetLines();
    for (int i = begin; i < std::min(frames, begin + kStep); ++i) {
      const size_t k = static_cast<size_t>(i) * 2;
      room_.under += std::clamp(target_.under - room_.under, -dive, dive);
      level_ = std::clamp(level_ + (on_ && !hush_ ? fade : -fade), 0.0f, 1.0f);
      // The echoes that arrive now.
      float back[2] = {0, 0};
      for (size_t r = 0; r < 2; ++r) {
        float* ring = echo_[r].data() + at_ * 2;
        for (int ear = 0; ear < 2; ++ear) back[ear] += echoTone_[r](ear, ring[ear] + kTiny), ring[ear] = 0;
      }
      at_ = (at_ + 1) & (kRing - 1);
      // The reverb: eight lines, each fed by all of them (the matrix 1 - 2/8, which neither adds nor takes), a little duller and
      // softer each time round.
      float in = send_[static_cast<size_t>(i)] + (back[0] + back[1]) * kIntoRoom + kTiny;
      for (Line& s : smear_) {
        float& held = s.ring[s.at];
        const float v = in + held * 0.6f;
        in = held - v * 0.6f;
        held = v;
        if (++s.at == s.ring.size()) s.at = 0;
      }
      float out[8], all = 0;
      for (size_t l = 0; l < 8; ++l) all += out[l] = lines_[l].ring[lines_[l].at];
      all *= 0.25f;
      for (size_t l = 0; l < 8; ++l) {
        Line& line = lines_[l];
        dulled_[l] += ((out[l] - all) * line.gain + in * 0.35f - dulled_[l]) * line.dull;
        line.ring[line.at] = dulled_[l];
        if (++line.at == line.ring.size()) line.at = 0;
      }
      const float room[2] = {(out[0] - out[2] + out[4] - out[6]) * room_.level, (out[1] - out[3] + out[5] - out[7]) * room_.level};
      for (int ear = 0; ear < 2; ++ear) {
        const size_t e = static_cast<size_t>(ear);
        // A sound under water heard from above is muffled; the listener under water too, it is heard as the others there are.
        const float w = water_[k + e], held = muffled_(ear, w + kTiny) * kMuffledGain;
        const float dry = world_[k + e] + held + (w - held) * std::max(room_.under, 1 - level_);
        const float wet = dry + (back[ear] + room[ear]) * level_;
        const float deep = deep_(ear, wet + kTiny) * kDeepGain;
        sum[k + e] += wet + (deep - wet) * room_.under * level_;
      }
    }
  }
  if (level_ == 0 && (!on_ || hush_)) Clear();  // (faded out: what was still on its way is not heard at the next start)
}

}  // namespace moho::ui::sound
