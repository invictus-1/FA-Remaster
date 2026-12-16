// [setonsv123] Astra's SETONS_R, its second part: her look's numbers and masks read and made textures (setons_astra_look.h).
#include "setons_astra_look.h"

#include "png.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

bool AstraSetons::Open(gfx::Device* device, const std::function<std::optional<std::string>(const std::string&)>& read,
                       float sea, std::string* why) {
  Close(device);
  const std::optional<std::string> text = read("SETONS_R_astra_look.json");
  if (!text) { *why = "no SETONS_R_astra_look.json"; return false; }
  {  // (all of her delivery or none of it: her sea, which her meshes are baked to, and her 16 baked stream meshes)
    JsonValue j;
    std::string no;
    const double water = ReadJson(*text, &j, &no) ? j["waterLevelReference"].NumberOr(-1e9) : -1e9;
    if (!(std::abs(water - sea) < 0.01)) { *why = "the map's sea is not the one her meshes are baked to"; return false; }
    for (const char* n : {"spring_water", "trib_water", "fall_water", "fall_foam"})
      for (int l = 0; l < 4; ++l)
        if (!read(std::string("env/props/stream_") + n + "_lod" + std::to_string(l) + ".scm")) {
          *why = std::string("no env/props/stream_") + n + "_lod" + std::to_string(l) + ".scm";
          return false;
        }
  }
  // her masks: each a grey PNG of side x side (her names: SETONS_R_astra_<stem>.png, the surround's rock
  // SETONS_R_surround_astra_rock.png)
  std::string bad;
  auto readGrey = [&](const char* stem, unsigned side, std::vector<uint8_t>& out) {
    const std::string name = std::string(stem) == "surround_astra_rock" ? std::string("SETONS_R_surround_astra_rock.png")
                                                                       : "SETONS_R_astra_" + std::string(stem) + ".png";
    const std::optional<std::string> bytes = read(name);
    int w = 0, h = 0;
    std::string no;
    if (!bytes) no = "not found";
    else if (!ReadPng8(*bytes, 1, &w, &h, &out, &no)) {}
    else if (w != static_cast<int>(side) || h != static_cast<int>(side)) no = "not " + std::to_string(side) + " square";
    if (!no.empty() && bad.empty()) bad = name + ": " + no;
    return no.empty();
  };
  AstraMasks masks;
  if (!masks.Pack(*text, readGrey)) { *why = bad.empty() ? "her look's packRGBA is not as expected" : bad; return false; }
  auto make = [&](const AstraMasks::Plane& p) {
    static const gfx::Format kFormats[5] = {gfx::Format::Unknown, gfx::Format::R8, gfx::Format::RG8, gfx::Format::Unknown,
                                            gfx::Format::RGBA8};
    gfx::TextureDesc td;
    td.width = td.height = p.side;
    td.mips = 1;
    td.format = kFormats[p.channels];
    td.data = p.pixels.data();
    td.dataSize = p.pixels.size();
    return device->CreateTexture(td);
  };
  streamA = make(masks.streamA);
  streamB = make(masks.streamB);
  landA = make(masks.landA);
  landB = make(masks.landB);
  rock = make(masks.exterior);
  const bool made = streamA && streamB && landA && landB && rock;
  if (!made || !look.Load(*text, true, true, sea)) {
    *why = made ? "her look's numbers are not as expected" : "a texture could not be made";
    Close(device);
    return false;
  }
  return true;
}

void AstraSetons::Close(gfx::Device* device) {
  for (gfx::Texture* t : {&streamA, &streamB, &landA, &landB, &rock}) {
    if (*t && device) device->Destroy(*t);
    *t = {};
  }
  look = AstraLook{};
}

}  // namespace render
