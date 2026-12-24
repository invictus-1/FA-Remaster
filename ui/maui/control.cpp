#include "maui/control.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/log.h"
#include "maui/host_call.h"
#include "maui/world_source.h"
#include "script/script_state.h"
#include "user/bindings.h"
#include "user/user_state.h"

namespace moho::ui {

// --- Control ---

void Control::AddLazyVar(lua_State* L, LazyVar& var, const char* field) {
  var.Create(L, 0.0f);
  var.SetOwner(this);
  PushObject(L, this);
  lua_pushstring(L, field);
  var.Push(L);
  lua_rawset(L, -3);
  lua_pop(L, 1);
}

void Control::Create(lua_State* L, int luaObj, Control* parent) {
  if (luaObj < 0) luaObj = lua_gettop(L) + luaObj + 1;
  LazyVar* vars[] = {&left, &right, &top, &bottom, &width, &height, &depth};
  for (LazyVar* v : vars) v->Create(L, 0.0f);
  BindObject(L, luaObj, this);
  if (parent) {
    parent_ = parent;
    parent->children_.push_back(this);
    SetHidden(L, parent->IsHidden());
    renderPass = parent->renderPass;
    root_ = parent->root_;
  }
  static const char* const kFields[] = {"Left", "Right", "Top", "Bottom", "Width", "Height", "Depth"};
  for (int i = 0; i < 7; ++i) {
    vars[i]->SetOwner(this);
    lua_pushstring(L, kFields[i]);
    vars[i]->Push(L);
    lua_rawset(L, luaObj);
  }
}

bool Control::RunScript(lua_State* L, const char* fn, int nargs, int nresults) {
  int base = lua_gettop(L) - nargs;
  lua_pushcfunction(L, ScriptTraceback);
  lua_insert(L, base + 1);
  PushObject(L, this);
  if (!lua_istable(L, -1)) {
    lua_settop(L, base);
    return false;
  }
  lua_pushstring(L, fn);
  GetHostTable(L, -2);
  if (!lua_isfunction(L, -1)) {
    lua_settop(L, base);
    return false;
  }
  lua_insert(L, base + 2);  // handler, function, args..., self
  lua_insert(L, base + 3);  // handler, function, self, args...
  if (lua_pcall(L, nargs + 1, nresults, base + 1) != 0) {
    LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
    lua_settop(L, base);
    return false;
  }
  lua_remove(L, base + 1);
  return true;
}

void Control::Destroy(lua_State* L) {
  if (parent_) {
    auto& sib = parent_->children_;
    sib.erase(std::remove(sib.begin(), sib.end(), this), sib.end());
  }
  parent_ = nullptr;
  // (Not on the list already: its first Destroy, or one after SetParent took it off the list again.)
  if (!onDeadList_ && root_ && root_ != this) root_->deadList_.push_back(this), onDeadList_ = true;
  dead_ = true;
  if (UserState* us = UserState::From(L)) us->ui().Forget(this);
  RunScript(L, "OnDestroy");
  ClearChildren(L);
}

void Control::ClearChildren(lua_State* L) {
  while (!children_.empty()) {
    Control* c = children_.back();  // newest first
    children_.pop_back();
    c->Destroy(L);
  }
}

void Control::SetHidden(lua_State* L, bool hidden) {
  lua_pushboolean(L, hidden);
  if (RunScript(L, "OnHide", 1, 1)) {
    bool handled = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    if (handled) return;
  }
  hidden_ = hidden;
  // A script's OnHide may add or remove children while we walk them.
  std::vector<Control*> kids = children_;
  for (Control* c : kids)
    if (std::find(children_.begin(), children_.end(), c) != children_.end()) c->SetHidden(L, hidden);
}

void Control::SetHitTestDisabled(bool disabled, bool recursive) {
  hitTestDisabled_ = disabled;
  if (recursive)
    for (Control* c : children_) c->SetHitTestDisabled(disabled, true);
}

bool Control::HitTest(float x, float y) const {
  return x >= left.Get() && x < right.Get() && y >= top.Get() && y < bottom.Get();
}

// READ (0x786ad0): the control joins the new parent's children as the newest, and nothing else of it changes, so its
// hidden state stays as it is (its root frame taken with it is ours: the original leaves it). A destroyed control leaves the dead list for the new parent's
// children (control.h).
void Control::SetParent(Control* parent) {
  if (parent == parent_ || !parent) return;
  for (const Control* c = parent; c; c = c->parent_)
    if (c == this) {  // (a control under itself: every walk of the tree would go round for ever)
      LogScriptError("SetParent: a control cannot be put under itself or under one of its own children; it stays where it is");
      return;
    }
  if (parent_) {
    auto& sib = parent_->children_;
    sib.erase(std::remove(sib.begin(), sib.end(), this), sib.end());
  }
  if (onDeadList_) {
    auto& gone = root_->deadList_;
    gone.erase(std::remove(gone.begin(), gone.end(), this), gone.end());
    onDeadList_ = false;
  }
  parent_ = parent;
  parent->children_.push_back(this);
  struct Walk {
    static void SetRoot(Control* c, Frame* root) {
      c->root_ = root;
      for (Control* k : c->children_) SetRoot(k, root);
    }
  };
  Walk::SetRoot(this, parent->root_);
}

void Control::SetAlpha(float a, bool children) {
  alpha = a;
  if (children)
    for (Control* c : children_) c->SetAlpha(a, true);
}

unsigned Control::AlphaByte() const {
  const float scaled = alpha * 255.0f;
  // (fisttp to 64 bits: out of range or NaN gives the indefinite integer, whose low dword is 0; then the low dword,
  // compared without sign, is held to 255)
  uint32_t low = 0;
  if (scaled == scaled && std::fabs(scaled) < 9.2e18f) low = static_cast<uint32_t>(static_cast<uint64_t>(static_cast<int64_t>(scaled)));
  return low > 255u ? 255u : low;
}

Control* CheckParent(lua_State* L) { return CheckControl<Control>(L, 2); }

namespace {

UiManager& Ui(lua_State* L) { return UserState::From(L)->ui(); }

// --- moho.control_methods ---

// Control:Destroy() (0x787ad0): a control that is destroyed already is left alone, without an
// error; the root frame cannot be destroyed.
int l_Destroy(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "Control:Destroy()", 1, lua_gettop(L));
  if (!lua_istable(L, 1)) return luaL_error(L, "Expected a game object. (Did you call with '.' instead of ':'?)");
  Control* c = dynamic_cast<Control*>(GetObject(L, 1));
  if (!c) return 0;
  if (c == c->root()) return luaL_error(L, "Cannot destroy the root frame");
  c->Destroy(L);
  return 0;
}

int l_GetParent(lua_State* L) {
  PushObject(L, CheckControl(L, 1)->parent());
  return 1;
}

int l_ClearChildren(lua_State* L) {
  CheckControl(L, 1)->ClearChildren(L);
  return 0;
}

int l_SetParent(lua_State* L) {  // (gives the control back, 0x787f7d)
  CheckControl(L, 1)->SetParent(CheckControl(L, 2));
  lua_pushvalue(L, 1);
  return 1;
}

int l_DisableHitTest(lua_State* L) {
  CheckControl(L, 1)->SetHitTestDisabled(true, lua_toboolean(L, 2) != 0);
  return 0;
}
int l_EnableHitTest(lua_State* L) {
  CheckControl(L, 1)->SetHitTestDisabled(false, lua_toboolean(L, 2) != 0);
  return 0;
}
int l_IsHitTestDisabled(lua_State* L) {
  lua_pushboolean(L, CheckControl(L, 1)->IsHitTestDisabled());
  return 1;
}

int l_Hide(lua_State* L) {
  CheckControl(L, 1)->SetHidden(L, true);
  return 0;
}
int l_Show(lua_State* L) {
  CheckControl(L, 1)->SetHidden(L, false);
  return 0;
}
int l_SetHidden(lua_State* L) {
  CheckControl(L, 1)->SetHidden(L, lua_toboolean(L, 2) != 0);
  return 0;
}
int l_IsHidden(lua_State* L) {
  lua_pushboolean(L, CheckControl(L, 1)->IsHidden());
  return 1;
}

int l_SetRenderPass(lua_State* L) {
  CheckControl(L, 1)->renderPass = static_cast<int>(luaL_checknumber(L, 2));
  return 0;
}
int l_GetRenderPass(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(CheckControl(L, 1)->renderPass));
  return 1;
}

int l_NeedsFrameUpdate(lua_State* L) {
  lua_pushboolean(L, CheckControl(L, 1)->needsFrameUpdate);
  return 1;
}
int l_SetNeedsFrameUpdate(lua_State* L) {
  CheckControl(L, 1)->needsFrameUpdate = lua_toboolean(L, 2) != 0;
  return 0;
}

// SetAlpha(alpha, children) (FA exe 0x789790): two or three arguments; a negative alpha is warned of and set to 0, one
// above 1 warned of and kept (each with the alpha cut to an integer, cvttss2si, and the control's name); then the
// control's alpha (+0xf0) and the alpha byte of its colour (+0xf7, AlphaByte), and with `children` those of
// everything below it too (FAF's 0x12915bf: the control, then DepthFirstSuccessor). The control is given back.
int l_SetAlpha(lua_State* L) {
  if (lua_gettop(L) < 2 || lua_gettop(L) > 3)
    return luaL_error(L, "%s\n  expected between %d and %d args, but got %d",
                      "SetAlpha(float, children) - Set the alpha of a given control, if children is true, also sets childrens alpha", 2, 3,
                      lua_gettop(L));
  lua_settop(L, 3);
  Control* c = CheckControl(L, 1);
  float a = static_cast<float>(luaL_checknumber(L, 2));  // (the original's Lua numbers are floats)
  auto whole = [](float f) { return f == f && std::fabs(f) < 2.1e9f ? static_cast<int>(f) : -2147483647 - 1; };  // (cvttss2si)
  if (a < 0.0f) {
    Logf(LogLevel::Warning, "Attempting to set a negative alpha value (%d) on control %s, setting to 0", whole(a), c->name.c_str());
    a = 0.0f;
  } else if (a > 1.0f) {
    Logf(LogLevel::Warning, "Attempting to set an alpha value higher than 1.0 (%d) on control %s, are you sure you wan to do that?",
         whole(a), c->name.c_str());
  }
  c->SetAlpha(a, lua_toboolean(L, 3) != 0);
  lua_settop(L, 1);
  return 1;
}
int l_GetAlpha(lua_State* L) {
  lua_pushnumber(L, CheckControl(L, 1)->alpha);
  return 1;
}

int l_GetName(lua_State* L) {
  lua_pushstring(L, CheckControl(L, 1)->name.c_str());
  return 1;
}
int l_SetName(lua_State* L) {
  CheckControl(L, 1)->name = luaL_checkstring(L, 2);
  return 0;
}

int l_GetRootFrame(lua_State* L) {
  PushObject(L, CheckControl(L, 1)->root());
  return 1;
}

// ApplyFunction(func): func(control) for this control and everything below it.
void Apply(lua_State* L, Control* c) {
  lua_pushvalue(L, 2);
  PushObject(L, c);
  lua_call(L, 1, 0);
  std::vector<Control*> kids = c->children();
  for (Control* k : kids)
    if (!k->dead()) Apply(L, k);
}
int l_ApplyFunction(lua_State* L) {
  Control* c = CheckControl(L, 1);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  Apply(L, c);
  return 0;
}

int l_HitTest(lua_State* L) {
  Control* c = CheckControl(L, 1);
  lua_pushboolean(L, c->HitTest(static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3))));
  return 1;
}

int l_Dump(lua_State* L) {
  CheckControl(L, 1);
  Ui(L).Dump();
  return 0;
}

// Keyboard focus: AcquireKeyboardFocus(blocksKeyDown) (the control's virtual slot 14, 0x787460)
// and AbandonKeyboardFocus() (slot 15); see UiManager::SetFocus for who hears of it.
int l_AcquireKeyboardFocus(lua_State* L) {
  Ui(L).SetFocus(L, CheckControl(L, 1), lua_toboolean(L, 2) != 0);
  return 0;
}
int l_AbandonKeyboardFocus(lua_State* L) {
  CheckControl(L, 1)->AbandonKeyboardFocus(L);
  return 0;
}
int l_GetCurrentFocusControl(lua_State* L) {
  PushObject(L, Ui(L).focus);
  return 1;
}

// --- creation ---

template <class T, class... A>
T* MakeControl(lua_State* L, A... args) {
  luaL_checktype(L, 1, LUA_TTABLE);
  Control* parent = CheckParent(L);
  T* c = new T(args...);
  c->Create(L, 1, parent);
  return c;
}

// InternalCreateGroup(luaobj, parent) (0x797390)
int l_InternalCreateGroup(lua_State* L) {
  if (lua_gettop(L) != 2)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "InternalCreateGroup(luaobj,parent)", 2, lua_gettop(L));
  MakeControl<Group>(L)->RunInit(L);
  return 0;
}

// The control classes that are not built yet: they exist, lay out and answer the control methods.
template <const char* ClassName>
int l_InternalCreatePlain(lua_State* L) {
  MakeControl<PlainControl>(L, ClassName)->RunInit(L);
  return 0;
}

constexpr char kMesh[] = "mesh", kMapPreview[] = "mappreview";

}  // namespace

void RegisterControlBindings(lua_State* L) {
  const char* cls = "CMauiControl";
  SetMethod(L, cls, "Destroy", l_Destroy);
  SetMethod(L, cls, "GetParent", l_GetParent);
  SetMethod(L, cls, "ClearChildren", l_ClearChildren);
  SetMethod(L, cls, "SetParent", l_SetParent);
  SetMethod(L, cls, "DisableHitTest", l_DisableHitTest);
  SetMethod(L, cls, "EnableHitTest", l_EnableHitTest);
  SetMethod(L, cls, "IsHitTestDisabled", l_IsHitTestDisabled);
  SetMethod(L, cls, "Hide", l_Hide);
  SetMethod(L, cls, "Show", l_Show);
  SetMethod(L, cls, "SetHidden", l_SetHidden);
  SetMethod(L, cls, "IsHidden", l_IsHidden);
  SetMethod(L, cls, "SetRenderPass", l_SetRenderPass);
  SetMethod(L, cls, "GetRenderPass", l_GetRenderPass);
  SetMethod(L, cls, "NeedsFrameUpdate", l_NeedsFrameUpdate);
  SetMethod(L, cls, "SetNeedsFrameUpdate", l_SetNeedsFrameUpdate);
  SetMethod(L, cls, "SetAlpha", l_SetAlpha);
  SetMethod(L, cls, "GetAlpha", l_GetAlpha);
  SetMethod(L, cls, "GetName", l_GetName);
  SetMethod(L, cls, "SetName", l_SetName);
  SetMethod(L, cls, "GetRootFrame", l_GetRootFrame);
  SetMethod(L, cls, "ApplyFunction", l_ApplyFunction);
  SetMethod(L, cls, "HitTest", l_HitTest);
  SetMethod(L, cls, "Dump", l_Dump);
  SetMethod(L, cls, "AcquireKeyboardFocus", l_AcquireKeyboardFocus);
  SetMethod(L, cls, "AbandonKeyboardFocus", l_AbandonKeyboardFocus);
  SetMethod(L, cls, "GetCurrentFocusControl", l_GetCurrentFocusControl);

  SetGlobal(L, "InternalCreateGroup", l_InternalCreateGroup);
  // Not built yet: the 3D mesh control and the map preview.
  SetGlobal(L, "InternalCreateMesh", l_InternalCreatePlain<kMesh>);
  SetGlobal(L, "InternalCreateMapPreview", l_InternalCreatePlain<kMapPreview>);
}

bool OfferToCard(lua_State* L, DrawTarget& target, const Rect& dst, const Image& image, const Rect& src, float alpha) {
  // (a game's interface state, the loading screen's included: the pictures the request was for; and the front end's
  // backgrounds: the lobby's faction painting, stretched over the window, was painted again on every frame of the
  // lobby's opening, as a fill fading in under it changed the whole window)
  UserState* user = UserState::From(L);
  CardBackdrop* card = user->config().cardBackdrop;
  if (!card || !image.valid()) return false;
  if (user->ui().renderingHead != 0) return false;  // ([head2] the card's backdrop is the main window's: head 1 draws its own)
  const float W = static_cast<float>(target.Width()), H = static_cast<float>(target.Height());
  auto near = [](float a, float b) { return std::fabs(a - b) < 0.5f; };
  if (!near(dst.x0, 0) || !near(dst.y0, 0) || !near(dst.x1, W) || !near(dst.y1, H)) return false;
  // (whole texels, inside the picture, left to right and top to bottom: else the software way's own sampling)
  IntRect texels{static_cast<int>(std::lround(src.x0)), static_cast<int>(std::lround(src.y0)), static_cast<int>(std::lround(src.x1)),
                 static_cast<int>(std::lround(src.y1))};
  if (std::fabs(src.x0 - static_cast<float>(texels.x0)) > 1e-3f || std::fabs(src.y0 - static_cast<float>(texels.y0)) > 1e-3f ||
      std::fabs(src.x1 - static_cast<float>(texels.x1)) > 1e-3f || std::fabs(src.y1 - static_cast<float>(texels.y1)) > 1e-3f)
    return false;
  if (texels.empty() || texels.x0 < 0 || texels.y0 < 0 || texels.x1 > image.width || texels.y1 > image.height) return false;
  if (!target.Blank()) {
    // Something of the interface lies under it (FAF's "IN TRANSIT" cover lies over the game's panels; the lobby's
    // painting over the main menu's veil and a fill fading in under it): it goes to the card only while it hides all of
    // that, opaque at full strength; what lies under it is then not drawn at all (DrawTarget::DropBelow). While it
    // fades, the software way draws it, between what lies under and over it.
    if (WithAlpha(0xff000000u, alpha) >> 24 != 255) return false;
    static uint64_t checkedSerial = 0;  // (the last picture looked at, and whether those texels were all opaque)
    static IntRect checkedTexels;
    static bool checkedOpaque = false;
    if (image.serial != checkedSerial || texels.x0 != checkedTexels.x0 || texels.y0 != checkedTexels.y0 || texels.x1 != checkedTexels.x1 ||
        texels.y1 != checkedTexels.y1) {
      checkedSerial = image.serial, checkedTexels = texels, checkedOpaque = true;
      for (int y = texels.y0; y < texels.y1 && checkedOpaque; ++y) {
        const uint32_t* row = image.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(image.width);
        for (int x = texels.x0; x < texels.x1; ++x)
          if (row[x] >> 24 != 255) {
            checkedOpaque = false;
            break;
          }
      }
    }
    if (!checkedOpaque || !card->Take(image, texels, alpha)) return false;
    target.DropBelow();
    return true;
  }
  return card->Take(image, texels, alpha);
}

}  // namespace moho::ui
