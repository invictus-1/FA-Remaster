// Strategic icons: the small symbols that stand for units seen from far away. Each unit's blueprint
// names its symbol (StrategicIconName), says from which distance it shows (Display.Mesh.IconFadeInZoom)
// and which symbol lies on top where several overlap (StrategicIconSortPriority, 0 on top).
//
// The symbols are the game's own little pictures (/textures/ui/common/game/strategicicons/<name>_rest.dds,
// 12 to 32 pixels). They are drawn the way the original does it: on the finished picture, over
// everything, pixel for pixel, their grey parts in the army's colour. All symbols a game uses are
// kept in one texture, so a whole army's are one draw call.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "shot_icons.h"
#include "view.h"

namespace moho {
class Vfs;
}

namespace render {

class StrategicIcons {
 public:
  StrategicIcons(gfx::Device* device, const moho::Vfs* vfs) : device_(device), vfs_(vfs) {}
  bool Init(std::string* error);

  // What a kind of unit shows.
  struct Kind {
    int icon = -1;       // which symbol (-1: none: the blueprint names none, or its file is missing)
    float fadeIn = 130;  // the zoom from which the symbol shows ([iconzoom] Measure: the width of the view at the ground under it)
    int priority = 128;  // 0 lies on top, 255 at the bottom
    int iconSelected = -1;  // the symbol of a selected unit (<name>_selected.dds; -1: the plain one)
    int iconBlip = -1;      // the symbol without its detail ("icon_land2_generic" for "icon_land2_directfire"):
                            // what a unit known by radar alone shows; -1: the plain one
    // the ring under a selected unit: half its extent along the unit's own x and z (the blueprint's
    // SelectionSizeX, SelectionSizeZ)
    float selectionX = 0.5f, selectionZ = 0.5f;
    bool selectionGiven = false;  // the blueprint says SelectionSizeX and Z (else the brackets go by the mesh)
    // the brackets' share of the selection square (SelectionThickness; 0: the game's 0.2), and where
    // the square's centre lies in the unit's own frame (SelectionCenterOffsetX / Y / Z)
    float selectionThickness = 0;
    float selectionOffset[3] = {0, 0, 0};
    // its life bar, in world units as the blueprint says them (LifeBarSize, LifeBarHeight,
    // LifeBarOffset): how wide, how high, and how far from the unit's middle toward the eye it
    // lies. Where the blueprint says none: by the selection's size.
    float lifeBarSize = 1, lifeBarHeight = 0.075f, lifeBarOffset = 0.5f;
    // A weapon of it shows its firing cycle (the blueprint's RenderFireClock: artillery, battleships,
    // missile launchers): its "work" is that cycle, which the original shows only on the unit under
    // the mouse or selected, not always as a build's.
    bool fireClock = false;
    // [lifebarrule] No life, shield or work bar over it, whatever is asked: its blueprint says LifeBarRender = false (ferry beacons) or
    // Display.HideLifebars = true, as the original's icon pass reads them (0x85c00d, 0x85c08c).
    bool noLifeBar = false;
    // [iconrules] It can fly (Air.CanFly); it is in the category CARRIER.
    bool flies = false, carrier = false;
    // The symbol of a unit under the mouse, plain and selected (<name>_over.dds, <name>_selectedover.dds; -1: none; -2: not asked for
    // yet: read when one is first pointed at, so that a pack with a symbol for every unit still has room in the symbols' texture).
    std::string name;
    mutable int iconOver = -2, iconSelectedOver = -2;
  };
  // [iconrules] What lies over what, as the original gathers them (0x85c25c..0x85c369) and draws them (0x85bbbf..0x85bcd5): units on
  // the ground, those that fly, those whose blueprint sorts them below 65, the selected, the one under the mouse; over all, the places
  // of a held formation (0x85c6e6). Within a group by the blueprints' priority, which the original does not ask there.
  enum Layer { kGround = 0, kFlying = 1, kFirst = 2, kSelected = 3, kPointedAt = 4, kPlaces = 5 };
  static int LayerOf(const Kind* kind, uint32_t unitLayer, bool selected, bool pointedAt) {
    return pointedAt ? kPointedAt : selected ? kSelected : kind->priority < 0x41 ? kFirst : (unitLayer & 0x30) != 0 ? kFlying : kGround;
  }
  // The kind a unit blueprint file describes ("/units/uel0201/uel0201_unit.bp"); read once.
  // Never null.
  const Kind* ForBlueprint(const std::string& blueprintPath);
  // [pick] A radar blip's symbol, as the original's: one of strategicIcons.lua's four GenericIcons by the unit's
  // Physics.MotionType ("": by its icon's name), else that name's own generic; -1 when the game's files have none.
  int BlipIcon(const std::string& name, const std::string& motion);
  // Says what the kind of that blueprint file shows, in place of reading the file (the values the
  // simulation has). `icon` empty: none; `fadeIn`, `selectionX`, `selectionZ` 0: not said.
  void Define(const std::string& blueprintPath, const std::string& icon, int priority, float fadeIn, float selectionX, float selectionZ,
              float lifeBarSize = 0, float lifeBarHeight = 0, float lifeBarOffset = 0, float selectionThickness = 0,
              const float* selectionOffset = nullptr);

  // Empties the list; `view` is what the frame is seen with.
  void Begin(const View& view);
  // A unit of that kind at that place in the world, of an army with that colour (rgb in 0..1).
  // Nothing is listed while the unit is nearer than its kind's distance, or out of the picture.
  // `selected`: its selected form, where the game's files have one.
  // `blip`: the unit is known by radar alone: its symbol at any distance, without its detail unless
  // `known` (the army has seen it before and knows what it is).
  // `share`: how much of it shows ([formlook] a unit's place in a held formation: a half).
  void Add(const Kind* kind, Vec3 position, Vec3 color, bool selected = false, bool blip = false, bool known = false, float share = 1, int layer = kGround, int under = -1);
  // [underlay] The picture under a unit's symbol by its name ("icon_objective_primary": <name>_rest.dds), for Add's and Blit's `under`; -1: none.
  int UnderlayIcon(const std::string& name);
  // [iconzoom] (Chris's second test, 2026-11-04: "drones seem to be faded their icons at certain viewing distance then pop
  // to full color at others") Where a unit at that place stands against its kind's fadeIn, as the original measures it
  // (CWldSession::RenderStrategicIcons 0x85c6a1..0x85c6e0): the width of the world the view spans at the depth (along the
  // view) of the ground or the water under it, times the camera's LOD scale (GeomCamera3::Init 0x470915..0x470b4f, the ui's
  // finding of 2026-12-11; the plain depth until then, which let the symbols come in 15 to 27% farther out) - not its distance from the eye, which grew toward the picture's edges and
  // shrank by an aircraft's height, so that one zoom showed some symbols of a kind and not others, a drone circling its
  // builder going in and out of its fade as it flew. The ground's height from `groundHeight` (none: the place itself).
  float Measure(Vec3 position) const;
  // The depth alone, times the LOD scale: what the marks' size goes by (markZoom, tuned with it).
  float Depth(Vec3 position) const;
  // How far a unit of that kind at that place has come in (0..1), by Measure and fadeShare: what Add draws it with (its
  // outline gives way to it by the same).
  float ComeIn(const Kind* kind, Vec3 position) const;
  // A life bar at a place in the world, as the original draws it: black, `widthPixels` wide and
  // `thick` high, `fraction` (0..1) of it filled, green down to red by how full; `drop` screen
  // pixels below the place (under the unit). Drawn with the symbols.
  // `kind` 1: the bar of a unit's work instead (a build, an upgrade, an enhancement: how far it
  // is), filled in orange; 2: the bar of its shield (how much of it is left), filled in blue; 3: its fuel, in pale yellow;
  // 4: its fuel run out, in red.
  void AddBar(Vec3 position, float fraction, float widthPixels, int kind = 0, float drop = 0, float thick = 4);
  // How many bars have been added this frame; and the point under those added since `from` (a count
  // before them): the middle of their width and the lower edge of the lowest, in pixels, as Draw lays
  // them out. False when none of them was added (off the screen).
  size_t BarCount() const { return bars_.size(); }
  bool BarsAnchor(size_t from, float* x, float* y) const;
  // A mark over a place in the world, whatever the distance and whether the symbols are shown or
  // not: the game's pause picture over a paused unit. `icon` from MarkIcon; `lift`: screen pixels
  // above the place.
  int MarkIcon(const std::string& name) { return Icon(name); }
  void AddMark(int icon, Vec3 position, float lift);
  // [stunmark] A mark over a place, as its picture is, at the symbols' size and round their middle at every zoom ("stunned").
  void AddPlainMark(int icon, Vec3 position);
  // [markzoom] A mark is twice its picture's size up to this zoom (Measure: about the camera's distance), then smaller in
  // step with the zoom, never under markSmall times its picture. markZoom 0: twice at every zoom, as before.
  float markZoom = 260.0f, markSmall = 0.75f;
  // [offmark] (issue 15, NukemD: the mark over a unit whose shield or stealth is off "looks super pixelated", "absurdly big at some
  // zoom levels") The mark drawn by us, a smooth sign made at the very size it is shown at, in the original's measure: its
  // picture is a sign 9 pixels wide straddling the top of the unit's symbol, 8 above its middle, drawn at the symbols' own
  // size. Ours is 14 symbol pixels wide close to the camera and goes down to 7 far out (by markZoom, as above: as small there as
  // Chris had it since 2026-12-03), and stands on the symbol's top. false: the game's picture enlarged, as before 2026-12-25.
  bool ownMark = true;
  // A picture from anywhere in the game's files, for AddUnder (`path` whole); -1 when it is not there.
  // `size`: made that many pixels across first (averaged down; 0: as it is), since symbols are
  // drawn pixel for pixel.
  int Picture(const std::string& path, int size = 0) { return Load(path + " at " + std::to_string(size), path, size); }
  float Pixel() const { return pixel_; }  // this frame's scale: screen pixels a symbol's pixel takes
  // A picture on a place in the world UNDER all the symbols, at its own size, `alpha` 0..1 of it
  // there: the icon the original shows on a mass or hydrocarbon deposit from far up (a unit's
  // symbol on the spot covers it). Shown whether the symbols are or not.
  void AddUnder(int icon, Vec3 position, float alpha);
  // The same symbol drawn into plain pixels (0xAARRGGBB rows from the top, `width` x `height`), its
  // middle at (x, y): for pictures made without the graphics card (a minimap).
  void Blit(const Kind* kind, Vec3 color, bool selected, int x, int y, uint32_t* pixels, int width, int height, bool blip = false, bool known = false, bool pointedAt = false, int under = -1);
  // Any of the pictures so, its middle at (cx, cy): its grey parts in `color`, none: all of it in its own colours.
  void BlitPicture(int icon, const Vec3* color, int cx, int cy, uint32_t* pixels, int width, int height) const;
  // [projicons] The shots seen from far up, as the original's CWldSession::RenderProjectileIcons (0x8621b0) shows them in
  // every world view and on the minimap: a nuke, an antinuke and a shell of the great guns by the symbol its blueprint
  // names (StrategicIconName, a whole path), every other shot as a small square of Display.StrategicIconSize pixels.
  using ShotSettings = ShotIconSettings;  // (shot_icons.h)
  ShotSettings shots;
  // [hitblink] A unit of the focus army that was just hit: its symbol goes out in part of the frames for this long, in
  // steps of the game's clock (ui_StrategicIconBlinkDuration, ui_StrategicIconBlinkRate; the original's 0x85dc06).
  float blinkSeconds = 0.5f, blinkRate = 0.6f;
  // Is the symbol of a unit hit at beat `hitTick` (0: never) out at beat `tick` + `blend`?
  bool BlinkedOut(uint32_t hitTick, uint32_t tick, float blend) const;
  // What a shot shows, by its blueprint file ("/projectiles/.../x_proj.bp"); read once, never null.
  struct ShotKind {
    bool shows = false;       // its blueprint has the category PROJECTILE (the effects' own have not)
    bool named = false;       // it names a symbol (one whose file is missing shows nothing, as the original's)
    int icon = -1;
    float square = 1;         // Display.StrategicIconSize
    uint32_t glow = 0;        // the symbol's light: 0x00BBGGRR, the mean of its bright pixels
  };
  const ShotKind* ShotFor(const std::string& blueprintPath);
  // Is the camera far enough out for them? `width`, `height`: its picture's (the zoom counts across the longer side).
  bool ShotsShown(const Camera& camera, int width, int height) const;
  // One shot, over all else of the symbols; `color`: its army's icon colour. `clock`: seconds, for the glow.
  void AddShot(const ShotKind* kind, Vec3 position, Vec3 color, double clock);
  // The same into plain pixels, its middle at the pixel (x, y), without the glow (the minimap; as Blit).
  void BlitShot(const ShotKind* kind, Vec3 color, int x, int y, uint32_t* pixels, int width, int height) const;
  int shotsDrawn = 0;  // in the last Draw
  // Draws the list into the current pass, which must be the window's.
  void Draw();

  // How many screen pixels one pixel of a symbol covers. 0: chosen from the picture's height
  // (1 up to 1440 lines, 2 for 2160), so symbols stay readable on a dense screen.
  float scale = 0;
  // The player's options (the game's "Scale strategic icons", ui_StrategicIconScale 1 / 1.5 / 2, and
  // "Always Show Strategic Icons", ui_AlwaysRenderStrategicIcons): symbols at least this large, where
  // `scale` is 0 (the larger of this and the one chosen from the height); and the symbols at every
  // distance, close up over the models too (no coming in by the blueprint's IconFadeInZoom).
  float playerScale = 1;
  bool always = false;
  // A symbol comes in over this share of its zoom, ending at the zoom (0.1: from 90% of it). [iconzoom] 0: at once, as
  // the original (RenderStrategicIcons compares the zoom with IconFadeInZoom and draws the symbol whole or not at all);
  // was 0.1, which left a kind whose zoom differs from its neighbours' (the UEF drones' 175 against most units' 130)
  // half see-through while the camera rested in that band. Viewer: --icon-fade <share>.
  float fadeShare = 0;
  // [iconzoom] The ground's height at a place (x, z; the water's level where it is higher), for Measure; none: the place's
  // own height is taken (the viewer without a map).
  std::function<float(float, float)> groundHeight;
  int drawn = 0;  // symbols in the last Draw
  bool showSymbols = true;  // false: Draw leaves the symbols out (the life bars are still drawn)

 private:
  bool OnScreen(Vec3 position, float* x, float* y) const;
  struct Rect {
    int x = 0, y = 0, width = 0, height = 0;  // in the shared texture
  };
  struct Listed {
    float x, y;  // the centre, in screen pixels
    int icon;
    uint32_t color;  // 0xAABBGGRR; alpha: how far it has come in
    int priority;
    int layer = 0;  // [iconrules] (Layer)
    int under = -1;  // [underlay] the picture right under it, in its own colours
    bool plain = false;  // [stunmark] itself in its own colours
  };
  int PictureOf(const Kind* kind, bool selected, bool blip, bool known, bool pointedAt);
  struct Vertex {
    float x, y, u, v;
    uint32_t color;
  };
  struct Bar {
    float x, y, width, fraction;
    int kind;  // 0 life, 1 work, 2 shield, 3 fuel, 4 no fuel left
    float thick;
  };
  std::vector<Bar> bars_;
  struct Shot {  // [projicons]
    float x, y;       // the centre, in screen pixels
    int icon;         // -1: a square
    float square;     // its side, in screen pixels
    uint32_t color;   // 0xAABBGGRR, of the square
    uint32_t glow;    // 0xAABBGGRR; alpha 0: none
  };
  std::vector<Shot> shotList_;
  std::unordered_map<std::string, std::unique_ptr<ShotKind>> shotKinds_;
  int Icon(const std::string& name, const char* suffix = "_rest");
  int Load(const std::string& key, const std::string& path, int size = 0);  // into the symbols' texture; known by `key`
  int Put(const std::string& key, int width, int height, const uint8_t* pixels);  // (the same for pixels at hand: RGBA rows)
  int OwnMark(int size);  // [offmark] our sign, `size` screen pixels wide
  float marksMadeFor_ = -1;  // [offmark] the scale (pixel_) whose sizes were all made

  gfx::Device* device_;
  const moho::Vfs* vfs_;
  gfx::Pipeline pipeline_;
  gfx::Buffer buffer_;
  // the shared texture: symbols are added in rows as they are first asked for
  static constexpr int kAtlasSize = 1024;  // ([lightcheck] was 512: an icon pack with a symbol for each unit ran out of room, and the units after it had none)
  std::vector<uint8_t> atlasPixels_;
  gfx::Texture atlas_;
  bool atlasChanged_ = false;
  int rowX_ = 1, rowY_ = 1, rowHeight_ = 0;
  std::vector<Rect> rects_;
  std::unordered_map<std::string, int> iconByName_;
  std::unordered_map<std::string, std::unique_ptr<Kind>> kinds_;
  struct Said {  // what Define was told, until a unit of that kind is first shown
    std::string icon;
    int priority = 0;
    float fadeIn = 0, selectionX = 0, selectionZ = 0, lifeBarSize = 0, lifeBarHeight = 0, lifeBarOffset = 0;
    float selectionThickness = 0;
    float selectionOffset[3] = {0, 0, 0};
  };
  std::unordered_map<std::string, Said> said_;

  View view_;
  float pixel_ = 1;  // this frame's scale
  std::vector<Listed> listed_, marks_, under_;
  std::vector<uint32_t> order_;
  std::vector<Vertex> vertices_;
};

}  // namespace render
