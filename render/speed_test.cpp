#include "speed_test.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kSide = 1024;         // the target's pixels a side
// The texture's the memory kind reads (RGBA16F: 128 MB). More than a card's own caches: one that fits there is read many times
// faster, and only on the cards with large ones (the fastest have 64 to 128 MB, older and smaller ones 2 to 3) - a small card
// held against a large one's cache would look far slower than it is.
constexpr int kSource = 4096;
constexpr double kAim = 3.0;        // the milliseconds a kind's load is raised to
constexpr int kLate = 5;            // frames until the card's time is surely one of the load as it is now
constexpr int kHeld = 20;           // frames counted
constexpr double kMostSeconds = 20;   // from its shaders made on
constexpr double kMostWaiting = 180;  // from Start until then (a first start compiles many others)
constexpr int kMostLoad = 1 << 14;

// The names its stages are marked by.
const char* const kNames[2] = {"speed test: sums", "speed test: memory"};

// What the presets take on the card they were measured on, and that card's own result (CardSpeed::PresetMs): milliseconds =
// fixed + a megapixel's times the megapixels drawn. All 0: not measured yet, PresetMs is then below 0.
// [speedtable] Measured 12-26 in the game on an RTX 4090, Direct3D 12, the presets as a new player gets them: the middle of five scenes
// (a battle by the sea with 416 units, the whole map from far up, a base at night with its shields, the open sea in the rain, a battle
// of 160 units), 1440p and 4K, whole and with FSR 3 at 0.67 (its own passes taken off); a line through each preset's. The dearest scene
// takes up to a third more at 4K. Low was measured in the last scene alone and raised as Medium's middle is over its own (1.15).
// Preset 0 (Off): 12-15, never advised (SuggestedPreset stops at Low). The same card's speed test, five runs on 12-15: sums
// 0.002137-0.002149 ms a round, memory 0.2147-0.2290 (the middles).
struct PresetCost {
  double fixed, perMegapixel;
};
constexpr PresetCost kPresets[5] = {{0.79, 0.304}, {0.60, 0.820}, {1.70, 1.170}, {2.20, 1.600}, {2.60, 2.050}};
constexpr double kMeasuredSums = 0.002145, kMeasuredMemory = 0.224697;
// [fsradvice] FSR 3's own passes on the same card, milliseconds a megapixel of the window (12-26, eight runs at 1440p
// and 4K: 0.108 to 0.126).
constexpr double kFsr3PerMegapixel = 0.1115;
constexpr double kSlowPower = 1.2, kSlowMost = 3;  // [slowcards] (PresetMs)

const char kShader[] = R"hlsl(
cbuffer Load : register(b1) {
  int4 load;  // x: rounds; y: the frame
};
SamplerState smp : register(s3);  // (trilinear, wrapping: gfx.h's fixed samplers)
Texture2D<float4> source : register(t0);
RWTexture2D<float4> target : register(u0);

// A lit pixel's kind of arithmetic, over and over: directions made, a highlight, a fall-off. Each round takes what the
// round before gave, so none can be left out.
[numthreads(8, 8, 1)]
void Sums(uint3 id : SV_DispatchThreadID) {
  float3 n = normalize(float3(id.xy * 0.001 + 0.1, 1));
  float3 c = float3(id.xy * 0.0007, load.y * 0.01);
  for (int i = 0; i < load.x; ++i) {
    float3 l = normalize(float3(0.3, 1, 0.2) + c * 0.1);
    float3 h = normalize(l + n);
    float d = saturate(dot(n, l)), s = exp2((dot(n, h) - 1) * 48);
    float a = 1 / (1 + dot(c, c) * 0.25);
    c = frac(c * 0.7 + float3(d, s, a) * 0.6 + 0.05);
    n = normalize(n + c.zxy * 0.02);
  }
  target[id.xy] = float4(c, 1);
}

// The same texture read all over, four places a round that depend on what was read before, and written: what the passes
// over the whole picture do.
[numthreads(8, 8, 1)]
void Memory(uint3 id : SV_DispatchThreadID) {
  float2 at = (id.xy + 0.5) / 1024.0;
  float4 sum = 0;
  for (int i = 0; i < load.x; ++i) {
    float2 off = float2(i * 0.618034, i * 0.381966) + sum.xy * 1e-4;
    sum += source.SampleLevel(smp, at + off, 0);
    sum += source.SampleLevel(smp, at.yx * 1.3 + off.yx, 0);
    sum += source.SampleLevel(smp, at * 0.7 - off, 0);
    sum += source.SampleLevel(smp, 1 - at.yx + off, 0);
  }
  target[id.xy] = sum / max(load.x * 4, 1);
}

[numthreads(8, 8, 1)]
void Fill(uint3 id : SV_DispatchThreadID) {
  uint h = id.x * 1973u + id.y * 9277u;
  h = (h ^ (h >> 13)) * 1274126177u;
  target[id.xy] = float4(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u, 255) / 255.0;
}
)hlsl";

struct Load {
  int32_t rounds = 0, frame = 0, none[2] = {};
};

}  // namespace

double CardSpeed::PresetMs(int preset, double megapixels, double fsr3Megapixels) const {
  if (!Known() || preset < 0 || preset > 4 || kMeasuredSums <= 0 || kMeasuredMemory <= 0) return -1;
  for (int p = 1; p < 5; ++p)  // (all or none: the advice goes down from one to the next)
    if (kPresets[p].perMegapixel <= 0) return -1;
  if (kPresets[preset].perMegapixel <= 0) return -1;
  // (how many times slower: the two kinds' middle - how much of a picture is either was not measured)
  const double middle = 0.5 * (sums / kMeasuredSums + memory / kMeasuredMemory);
  // [slowcards] (a player's GTX 1080, 2026-12-29: 6.45 times slower by the two sums; the game's picture at Low, 1920x1080, took it 21.1 ms
  // whole and about 11.4 at a scale of 0.59, 9.2 and 9.5 times what the table says: older cards lose more in a real picture than in two
  // plain loops. By this power 9.4 times. Those between it and the measured one were not seen.
  // A GTX 1050 Ti, 21.7 times by the sums, took 17 to 25 times the table in battles seen from near, not the power's 40: so at most
  // `kSlowMost` over the middle.)
  const double slower = middle > 1 ? std::min(std::pow(middle, kSlowPower), middle + kSlowMost) : middle;
  return (kPresets[preset].fixed + kPresets[preset].perMegapixel * std::max(megapixels, 0.1) + kFsr3PerMegapixel * std::max(fsr3Megapixels, 0.0)) * slower;
}

std::string CardSpeed::Text(const std::string& card) const {
  char numbers[96];
  snprintf(numbers, sizeof numbers, "v%d|%.9f|%.9f|", kVersion, sums, memory);
  return numbers + card;
}

bool CardSpeed::FromText(const std::string& text, const std::string& card) {
  int version = 0, used = 0;
  double a = 0, b = 0;
  if (sscanf(text.c_str(), "v%d|%lf|%lf|%n", &version, &a, &b, &used) != 3 || used <= 0) return false;
  if (version != kVersion || !(a > 0) || !(b > 0) || !std::isfinite(a) || !std::isfinite(b) || text.substr(static_cast<size_t>(used)) != card) return false;
  sums = a;
  memory = b;
  return true;
}

namespace {
double SecondsSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }
}  // namespace

SpeedTest::~SpeedTest() = default;  // (what it made goes with the device)

bool SpeedTest::Running() const { return running_ && (ready_ ? SecondsSince(began_) <= kMostSeconds : SecondsSince(asked_) <= kMostWaiting); }

void SpeedTest::Stop(gfx::Device& device) {
  if (running_) End(device, true);
}

void SpeedTest::Start() {
  if (Running()) return;
  if (running_) {  // (one that waited too long and has seen no frame since: what it made is kept, its count begins anew)
    for (Kind& k : kinds_) {
      const gfx::Pipeline kept = k.pipeline;
      k = {};
      k.pipeline = kept;
    }
  } else {
    made_ = false;
    for (Kind& k : kinds_) k = {};
  }
  running_ = true;
  failed_ = ready_ = false;
  frames_ = 0;
  asked_ = std::chrono::steady_clock::now();
  result_ = {};
}

bool SpeedTest::Make(gfx::Device& device) {
  made_ = true;
  std::string error;
  const char* const entries[kKinds] = {"Sums", "Memory"};
  gfx::ComputeDesc cd;
  cd.source = kShader;
  device.BeginBackgroundPipelines();  // (made beside the frames, where the device can: none waits for them)
  cd.name = "speed test: its texture";
  cd.entry = "Fill";
  fill_ = device.CreateCompute(cd, &error);
  for (int k = 0; k < kKinds; ++k) {
    cd.name = kNames[k];
    cd.entry = entries[k];
    kinds_[k].pipeline = device.CreateCompute(cd, &error);
  }
  device.EndBackgroundPipelines();
  gfx::TargetDesc td;
  td.storage = true;
  td.format = gfx::Format::RGBA16F;
  td.width = td.height = kSide;
  target_ = device.CreateTarget(td);
  td.width = td.height = kSource;
  source_ = device.CreateTarget(td);
  if (fill_ && kinds_[0].pipeline && kinds_[1].pipeline && target_ && source_) return true;
  fprintf(stderr, "render: the card's speed test cannot run (%s)\n", error.c_str());
  return false;
}

void SpeedTest::End(gfx::Device& device, bool failed) {
  for (Kind& k : kinds_) {
    if (k.pipeline) device.Destroy(k.pipeline);
    k.pipeline = {};
  }
  if (fill_) device.Destroy(fill_);
  fill_ = {};
  if (source_) device.Destroy(source_);
  if (target_) device.Destroy(target_);
  source_ = target_ = {};
  running_ = false;
  failed_ = failed;
  if (failed) fprintf(stderr, "render: the card's speed test ended without a result after %d frames\n", frames_);
}

void SpeedTest::DeviceGone() {
  if (!running_) return;
  for (Kind& k : kinds_) k = {};
  fill_ = {};
  source_ = target_ = {};
  running_ = false;
  failed_ = true;
}

void SpeedTest::Frame(gfx::Device& device) {
  if (!running_) return;
  if (!Running()) return End(device, true);  // (it took too long)
  if (!made_ && !Make(device)) return End(device, true);
  ++frames_;
  if (!ready_) {
    const gfx::Pipeline all[] = {fill_, kinds_[0].pipeline, kinds_[1].pipeline};
    for (const gfx::Pipeline p : all)
      if (!device.PipelineReady(p)) return;
    // (one that could not be made would leave the one before it bound: that one's work timed under its name)
    for (const gfx::Pipeline p : all)
      if (!device.PipelineMade(p)) return End(device, true);
    ready_ = true;
    began_ = std::chrono::steady_clock::now();
    device.SetPipeline(fill_);
    device.SetTexture(0, {});
    device.SetStorage(0, source_);
    device.Dispatch(kSource / 8, kSource / 8);
    device.SetStorage(0, {});
  }
  // what the card took for the newest frame it has finished
  std::vector<std::pair<const char*, double>> stages;
  device.TakeTimes(&stages);
  bool all = true;
  for (int i = 0; i < kKinds; ++i) {
    Kind& k = kinds_[i];
    if (k.load == 0) {
      k.load = 8;
      all = false;
      continue;
    }
    double ms = -1;
    for (const auto& s : stages)
      if (std::strcmp(s.first, kNames[i]) == 0) ms = s.second;
    if (++k.settled > kLate && ms > 0) {
      if (k.held) {
        if (static_cast<int>(k.times.size()) < kHeld) k.times.push_back(ms / k.load);
      } else if (ms < kAim * 0.7 && k.load < kMostLoad) {  // (more: eight times at the most, then looked at again)
        k.load = std::clamp(static_cast<int>(k.load * std::min(kAim / ms, 8.0)), k.load + 1, kMostLoad);
        k.settled = 0;
      } else if (ms > kAim * 2 && k.load > 1) {  // (a slow card: no frame of the menu held up for long)
        k.load = std::max(static_cast<int>(k.load * kAim / ms), 1);
        k.settled = 0;
      } else {
        k.held = true;
      }
    }
    all = all && static_cast<int>(k.times.size()) >= kHeld;
  }
  if (all) {
    double out[kKinds];
    for (int i = 0; i < kKinds; ++i) {
      std::vector<double>& t = kinds_[i].times;
      std::sort(t.begin(), t.end());
      const size_t quarter = std::max<size_t>(t.size() / 4, 1);
      out[i] = 0;
      for (size_t n = 0; n < quarter; ++n) out[i] += t[n] / static_cast<double>(quarter);
    }
    result_.sums = out[0];
    result_.memory = out[1];
    constexpr size_t kMiddle = kHeld / 2;
    printf("render: the card's speed test: sums %.6f ms a round (middle %.6f, %d rounds a frame), memory %.6f (middle %.6f, %d), %d frames, %.2f s\n",
           result_.sums, kinds_[0].times[kMiddle], kinds_[0].load, result_.memory, kinds_[1].times[kMiddle],
           kinds_[1].load, frames_, SecondsSince(began_));
    return End(device, false);
  }
  Load load;
  load.frame = frames_;
  for (int i = 0; i < kKinds; ++i) {
    load.rounds = kinds_[i].load;
    device.Mark(kNames[i]);
    device.SetPipeline(kinds_[i].pipeline);
    device.SetConstants(1, &load, sizeof load);
    device.SetTexture(0, i == 1 ? source_ : gfx::Texture{});
    device.SetStorage(0, target_);
    device.Dispatch(kSide / 8, kSide / 8);
  }
  device.SetStorage(0, {});
  device.SetTexture(0, {});
  device.Mark("speed test: over");  // (what comes before the frame's own first stage is not the last kind's)
}

}  // namespace render
