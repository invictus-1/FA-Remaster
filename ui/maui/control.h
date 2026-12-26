// The control tree: the engine side of the game's interface scripts (/lua/maui/*.lua).
//
// A control is made by a script: the Lua class instance calls InternalCreate<Kind>(self, parent),
// the engine makes its object, ties it to that table (`_c_object`), puts the layout LazyVars into
// the table (Left, Right, Top, Bottom, Width, Height, Depth) and calls self:OnInit(). From then on
// scripts drive it through the methods of moho.control_methods and of its own class table, and the
// engine calls back: OnFrame, OnHide, OnDestroy, HandleEvent, ...
//
// What the original does is noted with the address where it was read in the original executable
// ("FA exe 0x..."); what only follows from the scripts' use is marked "inferred".
#pragma once
#include <string>
#include <vector>
#include <utility>

#include "draw/draw.h"
#include "maui/lazyvar.h"
#include "script/lua.hpp"
#include "sim/script_object.h"

namespace moho::ui {

class DrawTarget;
class Frame;
class UiManager;
struct UiEvent;

class Control : public ScriptObject {
 public:
  Control() = default;
  ~Control() override = default;

  // The original's constructor (0x7867b0), in its order: the seven LazyVars are made, the object
  // is tied to the Lua table, a control with a parent joins the parent's children, takes the
  // parent's hidden state through SetHidden (so OnHide runs once, before the LazyVars are in the
  // table) and the parent's root frame; then the LazyVars go into the table.
  void Create(lua_State* L, int luaObj, Control* parent);
  // self:OnInit(), called by the Internal* creation functions after the constructor.
  void RunInit(lua_State* L) { RunScript(L, "OnInit"); }

  virtual const char* ClassName() const { return "control"; }
  // One line of this control's own state for Dump (texture, text, ...).
  virtual void Describe(std::string& out) const { (void)out; }
  // A control whose picture lies under every other control of its head whatever its Depth: the
  // main world view (see UiManager::Render).
  virtual bool DrawsBeneathAll() const { return false; }
  // A world view (FA exe CUIWorldView): its picture is the world, which the original draws between
  // the interface's first render pass and the later ones, whatever the view's own (UiManager::Render).
  virtual bool IsWorldView() const { return false; }
  // Draw this control alone (its children draw themselves). A plain control draws nothing.
  virtual void Draw(lua_State* L, DrawTarget& target) {
    (void)L;
    (void)target;
  }
  // The rectangle the LazyVars give right now.
  void GetRect(float* x0, float* y0, float* x1, float* y1) const {
    *x0 = left.Get(), *y0 = top.Get(), *x1 = right.Get(), *y1 = bottom.Get();
  }

  // Destroy (0x786ef0): leave the parent, join the root frame's list of dead controls (they are
  // deleted at the end of the frame), run self:OnDestroy(), then destroy the children, newest first.
  // Until that frame's end the control is still there, and the original tests "dead" (+0xec) only where it
  // draws (0x786fad) and gives frame steps (0x7965fb): a dead control can be destroyed again (OnDestroy runs
  // again: no test at 0x786ef0, and the script's Destroy 0x787ad0 reaches every control not yet deleted), be made
  // a parent (the constructor 0x7867b0 links the child into its list), be moved (SetParent) and take the keyboard
  // focus or the input capture. None of that leaves a pointer to it behind: see Frame::PurgeDeleted.
  virtual void Destroy(lua_State* L);
  void ClearChildren(lua_State* L);
  // SetHidden (0x787170): self:OnHide(hidden) runs first, every time. If it returns true nothing
  // else happens (the control keeps its state); otherwise the control and then every child,
  // oldest first, takes the new state.
  virtual void SetHidden(lua_State* L, bool hidden);
  bool IsHidden() const { return hidden_; }
  // DisableHitTest / EnableHitTest (0x787210): the flag, and with `recursive` the children's too.
  void SetHitTestDisabled(bool disabled, bool recursive);
  bool IsHitTestDisabled() const { return hitTestDisabled_; }
  // HitTest (0x787270): Left <= x < Right and Top <= y < Bottom (a bitmap may ask its picture too).
  // The render passes play no part in it (GetTopmostControl 0x7872e0 compares Depth alone).
  virtual bool HitTest(float x, float y) const;
  // SetParent (0x786ad0): nothing when it is the parent already; else the control leaves the list it is in and joins
  // the new parent's children. That list is its parent's children or, for a destroyed control, the frame's dead
  // list (the one list link, +0x34, serves both): a destroyed control moved under another parent is so taken off
  // the dead list and not deleted at the frame's end; it stays dead (not drawn, no frame steps) among its new
  // parent's children until that parent's children are destroyed. Moved under a destroyed parent it is deleted
  // with that parent (Frame::PurgeDeleted).
  void SetParent(Control* parent);
  void SetAlpha(float alpha, bool children);
  // The alpha a control's picture is drawn with: the high byte of its colour (+0xf4), which SetAlpha sets beside the
  // alpha itself (+0xf0) to alpha * 255 cut toward zero, at most 255 (FAF's SetAlpha, 0x1291575 / 0x12915bf ->
  // 0x1291556: mulss by 255, fisttp, cmova 255 on the low dword), as 0..255.
  unsigned AlphaByte() const;

  // What a scrollbar asks of the control it scrolls (FA exe: the control's virtual slots 18-22).
  // A control hands these to its script (IsScrollable, GetScrollValues, ScrollLines, ScrollPages,
  // ScrollSetTop); an item list answers them itself. Axis 0 is vertical, 1 horizontal ("Vert" and
  // "Horz" for scripts). GetScrollValues fills: range min, range max, visible min, visible max.
  virtual bool IsScrollable(lua_State* L, int axis);
  virtual void GetScrollValues(lua_State* L, int axis, float out[4]);
  virtual void ScrollLines(lua_State* L, int axis, float lines);
  virtual void ScrollPages(lua_State* L, int axis, float pages);
  virtual void ScrollSetTop(lua_State* L, int axis, float top);
  // The control a vertical scrollbar in sight scrolls (ours, for the wheel over a list: input.cpp MouseWheel); every
  // other control has none.
  virtual Control* ScrollsUpAndDown() const { return nullptr; }

  // An event for this control (FA exe: virtual slot 12, 0x7873a0): the script's
  // self:HandleEvent(event); true when it handled the event. Edit fields and item lists do their
  // own work here instead.
  virtual bool HandleEvent(lua_State* L, const UiEvent& e);
  // One frame of time for a control that asked for frame updates (slot 13, 0x787420):
  // self:OnFrame(seconds).
  virtual void FrameUpdate(lua_State* L, float seconds);
  // Give up the keyboard focus if this control has it (slot 15, 0x787480).
  virtual void AbandonKeyboardFocus(lua_State* L);
  // A mouse button went down on another control while this one had the keyboard focus (slot 16,
  // 0x787440): self:OnLoseKeyboardFocus(). The focus itself stays unless the script gives it up.
  virtual void LosingKeyboardFocus(lua_State* L) { RunScript(L, "OnLoseKeyboardFocus"); }
  // For a control that posted itself as the dragger (UiManager::PostEngineDragger): the mouse
  // moved, and the button was let go; or another dragger was posted over it (the original's
  // IMauiDragger slot 3, DragCancel).
  virtual void DragMove(lua_State* L, const UiEvent& e) { (void)L, (void)e; }
  virtual void DragRelease(lua_State* L, const UiEvent& e) { (void)L, (void)e; }
  virtual void DragCancel(lua_State* L) { (void)L; }

  // self:<name>(args): the `nargs` values on top of L are the arguments. Returns true when the
  // function exists and ran without error; then `nresults` results are on the stack. A script
  // error is logged.
  bool RunScript(lua_State* L, const char* name, int nargs = 0, int nresults = 0);

  Control* parent() const { return parent_; }
  Frame* root() const { return root_; }
  const std::vector<Control*>& children() const { return children_; }  // oldest first
  bool dead() const { return dead_; }

  LazyVar left, right, top, bottom, width, height, depth;
  std::string name;
  float alpha = 1.0f;
  // The render passes it draws in, a set of bits (+0xf8; FAF's uiutil.lua names them: 1 UIRP_UnderWorld,
  // 2 UIRP_World, 4 UIRP_Glow, 8 UIRP_PostGlow): 0 at first, the parent's at creation (0x786951), 8 for
  // a root frame (0x84ce94). See UiManager::Render.
  int renderPass = 0;
  bool needsFrameUpdate = false;

 protected:
  friend class Frame;
  friend class UiManager;
  // An extra LazyVar of a control class (BitmapWidth, TextAdvance, ...): made and put in the table.
  void AddLazyVar(lua_State* L, LazyVar& var, const char* field);

  Control* parent_ = nullptr;
  Frame* root_ = nullptr;
  std::vector<Control*> children_;
  bool hidden_ = false;
  bool hitTestDisabled_ = false;
  bool dead_ = false;
  bool onDeadList_ = false;  // in its root frame's deadList_ (the original's list link +0x34 in the frame's +0x124)
};

// A group: a control with nothing of its own (moho.group_methods).
class Group : public Control {
 public:
  const char* ClassName() const override { return "group"; }
};

// A control class whose own behaviour is not built yet: it lays out like any control, and its own
// methods are still logged stubs.
class PlainControl : public Control {
 public:
  explicit PlainControl(const char* className) : className_(className) {}
  const char* ClassName() const override { return className_; }

 private:
  const char* className_;
};

// A root frame: one per head (screen). It covers the head and owns the controls on it.
class Frame : public Control {
 public:
  const char* ClassName() const override { return "frame"; }
  void Destroy(lua_State* L) override;  // a root frame is not destroyed; see ClearFrame
  void MakeRoot() { root_ = this; }

  // One frame of time (0x7965a0): every living control below the frame that asked for frame
  // updates gets self:OnFrame(seconds), hidden or not, in depth-first order; then the controls
  // destroyed since the last frame are deleted.
  void Update(lua_State* L, float seconds);
  // PurgeDeleted (0x796510): every control on the dead list is deleted. As the original's destructor (0x786d00,
  // which deletes each child still in its list, 0x786d50..0x786d79), a control takes with it the children that
  // joined it after its Destroy (made with it as their parent, or moved under it by SetParent) and theirs, with no
  // OnDestroy for any of them; their script tables read as destroyed from then on. `ui` forgets each deleted
  // control (focus, capture, hover, dragger): the original holds those as weak pointers (the focus 0x10bd5ac in
  // MAUI_SetKeyboardFocus 0x79cc10, the capture stack 0x10bdbac of 8-byte links, 0x7a4540), which a deleted control
  // empties, so a control that took the focus or the capture after its Destroy has it until the frame's end, and
  // then nobody has (INFERRED: its entry gone from the capture stack at once; the original drops the emptied entries
  // when the stack is next asked for its top, 0x7a4720).
  void PurgeDeleted(UiManager* ui);
  // The largest Depth of the controls in the frame (GetTopmostDepth).
  float TopmostDepth() const;

  int head = 0;
  int targetHead = 0;

 private:
  friend class Control;
  static void DeleteWithChildren(Control* c, UiManager* ui);
  std::vector<Control*> deadList_;
};

// The interface as a whole: the root frames, the cursor, keyboard focus and input capture.
class UiManager {
 public:
  ~UiManager();

  // Make the root frame of each head the way the original does (0x7961b0): an instance of the
  // script class Frame from /lua/maui/frame.lua, then Left = Top = 0, Width and Height = the
  // head's size in pixels. One frame per entry of `sizes` (width, height), head 0 first: the
  // original's UI manager makes one per head of its device (0x84cc50: CMauiFrame::Create at
  // 0x84cdfc in a loop over [ctx+0x38], each sized by its own head's virtual +0x198,
  // 0x84ceae..0x84cf3d), so each head is its own space from 0,0 at its own size. Returns the
  // number of the head whose frame could not be made, or -1 when all were.
  int CreateRootFrames(lua_State* L, const std::vector<std::pair<int, int>>& sizes);
  // A head's frame takes a new size (head 0 without `head`).
  void Resize(int width, int height) { Resize(0, width, height); }
  void Resize(int head, int width, int height);
  // A head's window changed its size (IUIManager::OnResize 0x84cfc0, READ): with a frame for that head, the frame
  // takes the size (CMauiFrame::SetBounds 0x796550), then uimain.OnApplicationResize(head, width, height)
  // (MAUI_OnApplicationResize 0x83d9c0: FAF's deselects).
  void OnResize(lua_State* L, int head, int width, int height);
  Frame* GetFrame(int head) const;
  int NumFrames() const { return static_cast<int>(frames_.size()); }
  bool initialized() const { return !frames_.empty(); }

  void Update(lua_State* L, float seconds);
  // Draw a head's controls onto a target, in the original's order.
  void Render(lua_State* L, DrawTarget& target, int head);
  int renderingHead = 0;  // (the head Render draws now: a picture over the whole of head 1 is not offered to the card)
  // Log the tree of every head: one line per control with its class, name, rectangle, depth and state.
  void Dump() const;
  int CountControls() const;

  // SetUIControlsAlpha (FA exe 0x84df70, CUIManager+0x68): one factor on the alpha of every
  // control drawn, in every head (1 at first; not held to any range).
  float controlsAlpha = 1.0f;
  Control* focus = nullptr;                // keyboard focus
  Control* hover = nullptr;                // the control the cursor was last over (MouseEnter / MouseExit)
  // The world view that last heard an event (FA exe CUIWorldView::UpdateSelection 0x86f520 writes the session's
  // cursor info, +0x4b0, from the view's own camera for every event the view gets, 0x8705e0, and each frame for the
  // view the mouse is in, 0x871171): the place under the mouse is asked of it (GetMouseWorldPos 0x842c30 reads +0x4b4;
  // over the minimap it is the minimap's place). Null: none yet, or it died (maui/worldview.cpp CursorView).
  Control* cursorView = nullptr;
  float mouseX = 0, mouseY = 0;            // where the mouse was last reported, in mouseHead's pixels
  // The head the mouse was last reported on (UiEvent::head): each head's frame is its own space from 0,0, so mouseX
  // and mouseY are that head's pixels. INFERRED (the original: one event mapper per head window, its own root frame
  // at [mapper+0x2c], 0x7a4ab2).
  int mouseHead = 0;
  // The mouse was reported at all. Until then mouseX, mouseY (0,0) are no place: nothing is under the mouse and no
  // screen's edge is reached (GitHub issue 19: a new game's view slid to the top left until the mouse was first moved).
  // A window says where the pointer stands while the interface has heard no event of the mouse itself (PointerStands,
  // input.h); mouseHeard: it has, and goes by the events from then on.
  bool mouseKnown = false;
  bool mouseHeard = false;
  int draggerRef = LUA_NOREF;              // the active dragger's script table (PostDragger), if any
  int draggerKey = 0;                      // the key code whose release ends it
  Control* engineDragger = nullptr;        // a control dragging by itself (an edit field's mouse selection)
  // The engine's own draggers (the original posts a C++ dragger object the same way scripts post
  // theirs): until the button `key` is let go, mouse moves go to control->DragMove and the release
  // to control->DragRelease. A script dragger that was active is cancelled.
  void PostEngineDragger(lua_State* L, Control* control, int key);
  std::vector<Control*> inputCapture;      // the capture stack; the last entry gets the input
  // Ours, not the original's (the re-test panel, user/retest.h; set only in a program started with --retest): a control
  // whose own controls get the mouse before the capture stack does, so that the panel can be clicked while a dialog
  // of the game holds the input (the Options dialog, the score screen: two of the screens its items are for).
  Control* overCapture = nullptr;
  void Forget(Control* c);                 // a control died: drop it from focus and capture
  // Give the keyboard focus to a control or to none (MAUI_SetKeyboardFocus, FA exe 0x79cc10): the
  // control that had it until now hears self:OnKeyboardFocusChange(), also when it is given the
  // focus again; the new one hears nothing. `blocksKeyDown` is kept as the original keeps it
  // (what reads it is with the key maps).
  void SetFocus(lua_State* L, Control* c, bool blocksKeyDown = true);
  bool focusBlocksKeyDown = false;
  // The host's window is the one in front (WindowFocus, input.h): IsKeyDown says no key is held otherwise.
  bool windowInFront = true;

 private:
  std::vector<Frame*> frames_;
  float scaleTaken_ = -1;  // (InterfaceScaleAsked as Update last took it)
  std::vector<std::pair<int, int>> pixels_;  // each head's window in pixels, head 0 first
  std::vector<std::pair<int, int>> sizes_;   // each head's frame (in pixels, or units of a larger interface)

 public:
  // A head's window in pixels (head 0 without `head`; 0 for a head that has none).
  int pixelWidth(int head = 0) const { return head >= 0 && head < static_cast<int>(pixels_.size()) ? pixels_[static_cast<size_t>(head)].first : 0; }
  int pixelHeight(int head = 0) const { return head >= 0 && head < static_cast<int>(pixels_.size()) ? pixels_[static_cast<size_t>(head)].second : 0; }
  // Its root frame's size: the same, or fewer units with the interface made larger (maui/ui_scale.h).
  int width(int head = 0) const { return head >= 0 && head < static_cast<int>(sizes_.size()) ? sizes_[static_cast<size_t>(head)].first : 0; }
  int height(int head = 0) const { return head >= 0 && head < static_cast<int>(sizes_.size()) ? sizes_[static_cast<size_t>(head)].second : 0; }
  // The mouse at the screen's edge moves the view (set by a host whose window fills the screen
  // and keeps the mouse inside; in a window on the desktop the mouse just leaves).
  bool edgeScroll = false;
  // The interface asks the host to hold the mouse pointer: hidden and kept where it is, while the
  // mouse's moves still arrive (as a place that goes on past the screen's edge). The world view
  // sets it while the camera is dragged or turned, as the original does ("scrubbing", FA exe
  // 0x86de30); a live window follows it.
  bool holdPointer = false;

 private:
};

// The control behind a script value. CheckControl raises the original's errors: "Expected a game
// object...", "Game object has been destroyed", "Incorrect type of game object...".
template <class T = Control>
T* CheckControl(lua_State* L, int idx) {
  return CheckObject<T>(L, idx);
}

// One control's hold on another that may be destroyed first (a scrollbar and the control it
// scrolls): it keeps the other's script table and asks it for the control each time.
class WeakControl {
 public:
  WeakControl() = default;
  ~WeakControl() { Clear(); }
  WeakControl(const WeakControl&) = delete;
  WeakControl& operator=(const WeakControl&) = delete;
  void Set(lua_State* L, int idx);  // the control's table at idx
  void Clear();
  Control* Get() const;             // nullptr once the control is destroyed

 private:
  lua_State* L_ = nullptr;
  int ref_ = LUA_NOREF;
};

void RegisterControlBindings(lua_State* L);        // control.cpp: moho.control_methods, groups, plain controls
void RegisterFrameBindings(lua_State* L);          // ui_manager.cpp: frames, cursor, focus, capture
// The mouse pointer as the scripts last set it (ui_manager.cpp): its texture and hot spot, and
// whether it is hidden. False when the scripts have set no cursor yet.
bool CurrentCursor(lua_State* L, std::string* texture, int* hotX, int* hotY, bool* hidden);
void RegisterBitmapBindings(lua_State* L);         // bitmap.cpp
void RegisterTextBindings(lua_State* L);           // text.cpp
void RegisterScrollbarBindings(lua_State* L);      // scrollbar.cpp
void RegisterItemListBindings(lua_State* L);       // itemlist.cpp
void RegisterEditBindings(lua_State* L);           // edit.cpp
void RegisterSimpleControlBindings(lua_State* L);  // simple_controls.cpp: border, histogram, movie
void RegisterInputBindings(lua_State* L);          // input.cpp: the host's input debugging functions
void RegisterWindowTestBindings(lua_State* L);     // app/window_sdl.cpp: SDL's own events for tests (SDL builds; elsewhere none)
void RegisterMapPreviewBindings(lua_State* L);     // mappreview.cpp
void RegisterWorldViewBindings(lua_State* L);      // worldview.cpp: the world view control, cameras
void AdvanceCameras(lua_State* L, float seconds);  // worldview.cpp: one frame of every camera (its zoom glides)
// With MOHO64UI_DRAW_PROFILE set: where drawing the interface went, by kind of control (ui_manager.cpp).
void LogDrawProfile();
// With MOHO64UI_LONG_FRAMES set: the control whose Draw took longest in the last UiManager::Render ("" when none took
// 0.5 ms), described (its class and what it shows), and its time.
const std::string& SlowestControlDrawn(double* ms);

// The parent argument of an Internal* creation function (stack index 2): a control not yet deleted (one destroyed
// earlier in the frame will do, as in the original: Control::Destroy).
Control* CheckParent(lua_State* L);
// A picture a control would stretch over `dst` (its texels `src`, whole ones) at `alpha`, handed to the graphics card
// instead (UserState::Config::cardBackdrop, maui/world_source.h) when `dst` is the whole of `target` and nothing of the
// interface has been drawn under it this frame (DrawTarget::Blank), or all of that is hidden by it (opaque, at full
// strength: DrawTarget::DropBelow): the loading screen's film, the "IN TRANSIT" cover, the lobby's background. True:
// taken (the control draws nothing of it); false: the control draws it itself. Ours, not the original's.
bool OfferToCard(lua_State* L, DrawTarget& target, const Rect& dst, const Image& image, const Rect& src, float alpha);

}  // namespace moho::ui
