#include "sim/scmap_file.h"

#include <cstring>
#include <type_traits>
#include <utility>

namespace moho {
namespace {

constexpr char kMagic[4] = {'M', 'a', 'p', 0x1a};
constexpr int kLargest = 8192;

// The two directions have the same calls, so that Fields below names the file's order once.
struct In {
  std::string_view file;
  size_t at = 0;
  const char* bad = nullptr;  // the first fault

  size_t left() const { return file.size() - at; }
  void Fail(const char* what) {
    if (!bad) bad = what;
  }
  void Bytes(void* to, size_t n) {
    if (bad || n > left()) return Fail("the file ends too early");
    if (n) std::memcpy(to, file.data() + at, n);
    at += n;
  }
  void Text(std::string& s) {
    const size_t end = bad ? std::string_view::npos : file.find('\0', at);
    if (end == std::string_view::npos) return Fail("the file ends too early");
    s.assign(file.substr(at, end - at));
    at = end + 1;
  }
  // A count of things of `least` bytes or more each; 0 after a fault.
  size_t Count(size_t, size_t least) {
    int32_t n = 0;
    Bytes(&n, 4);
    if (!bad && (n < 0 || static_cast<size_t>(n) > left() / least)) Fail("a count is too large");
    return bad ? 0 : static_cast<size_t>(n);
  }
  template <class V>
  void Sized(V& v, size_t n) {  // a field whose length the map's size gives
    if (bad || n > left() / sizeof(v[0])) return Fail("the file ends too early");
    v.resize(n);
    Bytes(v.data(), n * sizeof(v[0]));
  }
  void Rest(std::string& s) {
    if (bad) return;
    s.assign(file.substr(at));
    at = file.size();
  }
};

struct Out {
  std::string file;
  const char* bad = nullptr;

  void Fail(const char* what) {
    if (!bad) bad = what;
  }
  void Bytes(const void* from, size_t n) {
    if (n) file.append(static_cast<const char*>(from), n);
  }
  void Text(const std::string& s) {
    if (s.find('\0') != std::string::npos) return Fail("a text holds a zero byte");
    file.append(s.c_str(), s.size() + 1);
  }
  size_t Count(size_t n, size_t) {
    if (n > 0x7fffffff) Fail("a list is too long");
    const int32_t v = static_cast<int32_t>(n);
    Bytes(&v, 4);
    return n;
  }
  template <class V>
  void Sized(const V& v, size_t n) {
    if (v.size() != n) return Fail("a field does not fit the map's size");
    Bytes(v.data(), n * sizeof(v[0]));
  }
  void Rest(const std::string& s) { file += s; }
};

template <class Io, class... T>
void Plain(Io& io, T&... values) {
  static_assert((std::is_trivially_copyable_v<T> && ...));
  (io.Bytes(&values, sizeof values), ...);
}
template <class Io, class... T>
void Texts(Io& io, T&... values) {
  (io.Text(values), ...);
}
// A list behind its count; `least`: the fewest bytes one entry has.
template <class Io, class V, class F>
void List(Io& io, V& v, size_t least, F entry) {
  const size_t n = io.Count(v.size(), least);
  if constexpr (!std::is_const_v<V>) v.resize(n);
  for (size_t i = 0; i < n && !io.bad; ++i) entry(v[i]);
}
template <class Io, class S>
void Blob(Io& io, S& s) {
  io.Sized(s, io.Count(s.size(), 1));
}

// M: ScmapFile (In) or const ScmapFile (Out).
template <class Io, class M>
void Fields(Io& io, M& m) {
  Plain(io, m.head, m.size, m.headEnd);
  Blob(io, m.preview);
  Plain(io, m.version, m.width, m.height, m.heightScale);
  if (io.bad) return;
  if (m.version != 53 && m.version != 56 && m.version != 60) return io.Fail("a map version other than 53, 56 and 60");
  if (m.width <= 0 || m.height <= 0 || m.width > kLargest || m.height > kLargest) return io.Fail("the map's size is out of range");
  const bool old = m.version == 53;
  const size_t w = static_cast<size_t>(m.width), h = static_cast<size_t>(m.height);
  io.Sized(m.heights, (w + 1) * (h + 1));
  if (!old) Plain(io, m.afterHeights);
  Texts(io, m.shader, m.background, m.skyCubemap);
  if (old) Texts(io, m.environment);
  else List(io, m.environments, 2, [&](auto& e) { Texts(io, e.name, e.file); });

  Plain(io, m.lightingMultiplier, m.sunDirection, m.sunAmbience, m.sunColor, m.shadowFill, m.specular, m.bloom, m.fogColor, m.fogStart, m.fogEnd);

  Plain(io, m.hasWater, m.waterElevation, m.waterDeep, m.waterAbyss, m.waterColor, m.waterColorLerp, m.refraction, m.fresnelBias, m.fresnelPower,
        m.unitReflection, m.skyReflection, m.sunShininess, m.sunStrength, m.waterSunDirection, m.waterSunColor, m.sunReflection, m.sunGlow);
  Texts(io, m.waterCubemap, m.waterRamp);
  Plain(io, m.waveRepeat);
  for (auto& wave : m.waves) {
    Plain(io, wave.movement);
    Texts(io, wave.texture);
  }
  List(io, m.waveGenerators, 70, [&](auto& g) {
    Texts(io, g.texture, g.ramp);
    Plain(io, g.position, g.rotation, g.velocity, g.rest);
  });

  if (old) {
    Texts(io, m.tileSet);
    List(io, m.oldLayers, 10, [&](auto& l) {
      Texts(io, l.albedo, l.normal);
      Plain(io, l.albedoScale, l.normalScale);
    });
  } else {
    Plain(io, m.minimap);
    if (m.version > 56) Plain(io, m.after56);
    for (auto& l : m.albedo) Texts(io, l.texture), Plain(io, l.scale);
    for (auto& l : m.normal) Texts(io, l.texture), Plain(io, l.scale);
  }
  Plain(io, m.afterLayers);

  List(io, m.decals, 60, [&](auto& d) {
    Plain(io, d.id, d.type);
    List(io, d.textures, 4, [&](auto& t) { Blob(io, t); });
    Plain(io, d.scale, d.position, d.rotation, d.cutoffLod, d.nearCutoffLod, d.army);
  });
  List(io, m.decalGroups, 9, [&](auto& g) {
    Plain(io, g.id);
    Texts(io, g.name);
    List(io, g.decals, 4, [&](auto& id) { Plain(io, id); });
  });
  Plain(io, m.normalMapSize);
  List(io, m.normalMaps, 4, [&](auto& t) { Blob(io, t); });
  if (old) Plain(io, m.afterNormalMaps);
  Blob(io, m.maskLow);
  if (!old) Blob(io, m.maskHigh);
  List(io, m.waterMaps, 4, [&](auto& t) { Blob(io, t); });
  io.Sized(m.foam, (w / 2) * (h / 2));
  io.Sized(m.flatness, (w / 2) * (h / 2));
  io.Sized(m.depthBias, (w / 2) * (h / 2));
  io.Sized(m.terrainTypes, w * h);

  if (m.version > 56) {
    auto& s = m.sky;
    Plain(io, s.position, s.horizonHeight, s.scale, s.subHeight, s.subDivisionsAxis, s.subDivisionsHeight, s.zenithHeight, s.horizonColor,
          s.zenithColor, s.decalGlow);
    Texts(io, s.albedo, s.glow);
    List(io, s.planets, 40, [&](auto& p) { Plain(io, p); });
    Plain(io, s.middleColor, s.cirrusMultiplier, s.cirrusColor);
    Texts(io, s.cirrusTexture);
    List(io, s.cirrusLayers, 20, [&](auto& l) { Plain(io, l); });
    Plain(io, s.clouds);
  }
  List(io, m.props, 61, [&](auto& p) {
    Texts(io, p.blueprint);
    Plain(io, p.position, p.axes, p.scale);
  });
  io.Rest(m.rest);
}

}  // namespace

bool ScmapFile::Read(std::string_view file, std::string* why) {
  if (file.substr(0, 4) != std::string_view(kMagic, 4)) return *why = "not a map file", false;
  In in{file, 4};
  ScmapFile m;
  Fields(in, m);
  if (in.bad) return *why = std::string(in.bad) + " (at byte " + std::to_string(in.at) + ")", false;
  *this = std::move(m);
  return true;
}

bool ScmapFile::Write(std::string* file, std::string* why) const {
  Out out;
  out.file.assign(kMagic, 4);
  Fields(out, *this);
  if (out.bad) return *why = out.bad, false;
  *file = std::move(out.file);
  return true;
}

}  // namespace moho
