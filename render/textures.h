// Textures by virtual path, each loaded once from the game's files.
#pragma once
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gfx.h"

namespace moho {
class Vfs;
}

namespace render {

// [landmaker] The texture readers' threads hold it (shared) while they look a file up and read it. A program that mounts something while
// they may run (the map tool; the game mounts all of it before) holds it alone meanwhile: the engine's file list has no lock of its own.
std::shared_mutex& FilesLock();

class TextureCache {
 public:
  TextureCache(gfx::Device* device, const moho::Vfs* vfs);
  ~TextureCache();  // [hitches] (stops FetchLater's thread)

  // The texture at a virtual path ("/env/evergreen2/layers/evgrass005_albedo.dds"). A missing or
  // unreadable file is reported once and gives `fallback`.
  gfx::Texture Get(const std::string& path, gfx::Texture fallback = {});
  // [logsink] The same for a texture that may well not be there (a look's optional picture): a missing file is said once
  // as information on stdout, not as a warning on stderr (a host's log counts warnings).
  gfx::Texture GetOptional(const std::string& path, gfx::Texture fallback = {});
  // [rocks] Lets go of the texture at a path, if it was made: its file is another now, and the next Get reads it. (The map tool.)
  void Drop(const std::string& path);
  // A texture from .dds bytes held in memory (the ones inside a map file). Not cached.
  gfx::Texture FromDds(std::string_view file, const char* what);
  // A cube map with a full chain of mip levels made here, each a blurrier copy of the one above
  // (the game's sky cubes have one level only). The modern lighting reads surroundings from it:
  // sharp levels for mirror-like surfaces, the blurriest for light from all sides.
  gfx::Texture SkyCube(const std::string& path);
  // Several .dds files as the layers of ONE texture (a shader reads it as an array): for sets too
  // large for a register each. The files must agree in size, format and number of mip levels (the
  // first one found sets them); a path that is empty, missing or disagrees leaves its layer black
  // and `present[i]` false. Nothing found: no texture. ([seasons] Sizes that differ by whole levels, of
  // one format: the set is read at the smallest, the larger ones from that size down, where their
  // files hold it: a season's material at its 4k tier among 8k ones.)
  gfx::Texture Layers(const std::vector<std::string>& paths, std::vector<bool>* present);

  // The texture detail setting: how many of the largest sizes to leave out of each texture loaded by
  // path (Get, Layers) that is larger than 256 and has the smaller sizes in its file: 0 all (as at
  // first), 1 half the width and height (a quarter of the memory), 2 a quarter. For cards with less
  // memory. Textures already loaded keep theirs: set it before a map is opened. Map data (FromDds),
  // cube maps and arrays of layers given whole stay whole.
  int detail = 0;
  // [texcap] The cap on a unit's texture: one loaded by path (Get, MakeAhead) from a unit's folder (UnitTexture) that is
  // wider or higher than this starts at the size that is not (its file's smaller sizes, as the detail setting takes them);
  // 0: no cap (the "Ultra" tier). So one file of 8192 serves both tiers: all of it for Ultra, from its 4096 size for the
  // rest, and a unit's set of 8192 (89 MB a map against 22 MB) costs a player nothing who has not asked for it. Nothing
  // else is capped: the ground's materials have 8192 tiers of their own. Set before a map is opened, as `detail`. No cap
  // by default (as before): the interface sets 4096 with its option for it.
  int unitCap = 0;
  // Whether a path is a unit's texture: in a remastered unit's folder (/preview/<id>/...) or under a /units/ folder
  // (the game's, a mod's).
  static bool UnitTexture(const std::string& path);
  // [layerlooks] The size of a texture that Get made (not one made ahead). False: not known.
  bool Size(gfx::Texture texture, int* width, int* height, int* mips) const;
  // What the textures made here take on the graphics card, in bytes (all their sizes).
  size_t bytes = 0;

  // Files read ahead (virtual paths): read on the worker threads, all together, and kept until
  // ReadFile takes them; what is here already as a texture, or kept, is left out. For the models
  // seen for the first time in a frame: their files' reading is most of their making. [freshkinds] One MakeAhead was asked
  // for and has not begun is read too, its bytes given to its job, which goes to the front of the queue.
  void Fetch(const std::vector<std::string>& paths);
  // A file's bytes: those read ahead (taken, and so let go of), else read now. Get reads through it,
  // and the models' meshes do.
  std::optional<std::string> ReadFile(const std::string& path);
  // [partread] As ReadFile, for making a picture: what was read ahead may be a streamed texture's small levels alone, and so is what
  // is read here where `smallAt` (StreamCap) says so.
  std::optional<std::string> Taken(const std::string& path, int smallAt = 0);
  // Lets go of what was read ahead and not taken.
  void DropFetched() { fetched_.clear(); }
  // [sidefiles] Lets go of one file read ahead (Fetch) and not taken, as a ReadFile of it would, nothing read: for a file
  // whose contents were had another way.
  void LetGoFetched(const std::string& path);
  // [hitches] Files read ahead without waiting: on a thread of their own, one after another, for what will be wanted in a
  // while (the next tier of a structure that has appeared, the material of a remastered pad laid somewhere), so that its
  // making later takes no reading. ReadFile takes them (waiting for the one being read, reading itself one still queued);
  // what is here already as a texture, kept or asked for is left out. Arrived: 1 a file's bytes are here (or it is made
  // already), 2 they were here and something has taken them since (a ReadFile of another's: read it again to have it),
  // -1 it cannot be read, 0 still to come (or never asked for).
  void FetchLater(const std::vector<std::string>& paths);
  int Arrived(const std::string& path);
  bool Made(const std::string& path) const;
  // [groundtier] Whether a file is there to be read (nothing read): for a tier of pictures that an install may lack.
  bool Exists(const std::string& path) const;
  // [spikes] Textures made ahead off the frames' thread, so that no frame waits for them (a unit kind an army may build, the
  // remastered scorches, the particles' pictures): each path's file read (or taken from what Fetch or FetchLater read), its
  // image parsed and cut to the texture detail setting, and the device's slow half of its making done (gfx.h,
  // PrepareTexture: its resource made and its images copied for the card), on two threads of the cache's own, in the
  // order asked. MakeAheadStep, on the frames' thread once a frame, finishes those done (FinishTexture: a handle and the
  // copies recorded, a small part of a Get's time), for at most `budgetMs` (one at least). A Get of one asked for and not
  // finished waits for it there, or makes it itself when it has not been begun: each is the texture Get would have made of
  // that path (the same file, the same detail and steps), only earlier. A path made, failed or asked for already is left
  // out. Ahead: asked for and not finished. AheadLeft: how many are.
  // `later`: after all asked for without it (what is wanted only once a battle begins: the scorches, the particles).
  void MakeAhead(const std::vector<std::string>& paths, bool later = false);
  int MakeAheadStep(double budgetMs);
  // [texstream] A test of Device::SwapTextures: every texture loaded by path made again from its file as it was and swapped
  // in behind its handle, the copy it replaces let go of. The picture must not change. The frames' thread, between frames.
  // How many were swapped (and *refused, those the device would not swap).
  int SwapTest(int* refused);
  // [texstream] Texture streaming (off unless set: the viewer's --texture-streaming; the game's option, on by default, through WorldPicture::SetTextureStreaming): a unit's texture (UnitTexture) larger
  // than `streamLow` is made first from its size that is not (its file's smaller levels), and its full size (the detail
  // setting and the unit cap as ever) made on the making threads once a model that uses it is drawn large enough to want it
  // (Want: its diameter in pixels x `streamMargin` past the small size), then swapped in behind the same handle
  // (Device::SwapTextures), the small one kept beside it. A full one not wanted for a while goes back to its small size when
  // the card is short of room (StreamStep). What holds a handle never knows.
  bool streaming = false;
  int streamLow = 512;
  bool streamShortTest = false;  // (--texture-stream-short: StreamStep counts the card as short of room)
  float streamMargin = 4;
  // A texture drawn this frame on something `pixels` across (the frames' thread). Any texture may be given: only streamed
  // ones are kept track of.
  void Want(gfx::Texture texture, float pixels);
  // Once a frame on the frames' thread, outside a pass (World::PrepareAhead): the full sizes made since swapped in, and, with
  // `shortOfRoom`, the full ones longest unwanted let go of (a few a frame).
  void StreamStep(bool shortOfRoom);
  // What streaming did: textures streamed (small now / full now), what the small ones save against their full sizes as far
  // as known, swaps in and out so far.
  int streamedSmall = 0, streamedFull = 0;
  size_t streamUps = 0, streamDowns = 0;
  bool Ahead(const std::string& path) const;
  size_t AheadLeft() const;
  int madeAhead = 0;            // [spikes] (finished so far)
  size_t madeAheadBytes = 0;    // (what they hold on the card)

  gfx::Texture White() const { return white_; }            // (1, 1, 1, 1)
  gfx::Texture Black() const { return black_; }            // (0, 0, 0, 0)
  gfx::Texture FlatNormal() const { return flatNormal_; }  // (0.5, 0.5, 1, 0.5): a normal pointing straight out
  gfx::Texture GreyCube() const { return greyCube_; }      // a cube map of one colour, for a missing sky

 private:
  gfx::Texture Make(std::string_view file, const char* what, int drop, int cap = 0);  // ([texcap] cap: its largest side at most)
  // [texstream] A streamed texture: by its handle's id. `other`: while full, the small one (swapped out, kept); `asked`: its
  // full size is being made; `wanted`: the frame it was last wanted in.
  // `pending`: its full size made, the swap refused for now (a warm frame being recorded, recorders out): tried again each
  // frame (pendingSwaps_). `retryAt`: a full size that could not be made is not asked for again before that frame. The
  // sizes, for Size(): the full one's while it is in, the small one's kept meanwhile.
  struct Streamed {
    std::string key;
    gfx::Texture other, pending;
    bool full = false, asked = false;
    uint64_t wanted = 0, retryAt = 0;
    int smallSide = 0;
    size_t smallBytes = 0, fullBytes = 0, pendingBytes = 0;
    int fullW = 0, fullH = 0, fullMips = 0, smallW = 0, smallH = 0, smallMips = 0;
  };
  std::unordered_map<uint32_t, Streamed> streamed_;
  std::vector<uint32_t> pendingSwaps_;
  uint64_t streamFrame_ = 1;
  bool SwapUp(uint32_t id, Streamed& e);
  int StreamCap(const std::string& key) const;  // (the cap a streamed texture is first made at; 0: not streamed)
  void EnsureMaking();
  gfx::Device* device_;
  const moho::Vfs* vfs_;
  std::unordered_map<std::string, gfx::Texture> cache_;
  struct Sides {
    int width, height, mips;
    size_t bytes = 0;
  };
  std::unordered_map<uint32_t, Sides> sides_;  // [layerlooks] (by the texture's id)
  std::unordered_map<std::string, std::string> fetched_;  // read ahead, not yet taken
  struct Later;                   // [hitches] (FetchLater's queue and thread: textures.cpp)
  std::unique_ptr<Later> later_;  // (made the first time it is asked for)
  struct Making;                    // [spikes] (MakeAhead's jobs and threads: textures.cpp)
  std::unique_ptr<Making> making_;  // (made the first time it is asked for)
  gfx::Texture FinishAhead(const std::string& key);  // [spikes] (a job done: its texture into the cache)
  gfx::Texture white_, black_, flatNormal_, greyCube_;
};

}  // namespace render
