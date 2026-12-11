// (widgets.h)
#include "widgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "icons.h"
#include "imgui_internal.h"

namespace takumi {

Look look;
std::vector<Control>* controls = nullptr;

ImU32 Faded(ImU32 colour, float alpha) {
  const float a = static_cast<float>(colour >> IM_COL32_A_SHIFT) * alpha;
  return (colour & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::clamp(a, 0.0f, 255.0f) + 0.5f) << IM_COL32_A_SHIFT);
}
ImU32 Ink(float alpha) { return Faded(look.theme->ink, alpha); }

namespace {

std::string heading;  // over the next control
void Keep(const char* name, ImVec2 from, ImVec2 to, bool enabled) {
  if (!controls) return;
  controls->push_back({heading, std::string(name, ImGui::FindRenderedTextEnd(name)), from, to, ImGui::GetCurrentWindow()->ID, enabled});
  if (controls->back().name.empty()) controls->back().name = name;
}

// the place of the next control, taken; its state
struct Spot {
  ImRect box;
  ImGuiID id = 0;
  bool pressed = false, hovered = false, held = false, seen = false;
};
Spot Take(const char* name, ImVec2 size, bool enabled = true) {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  Spot s;
  s.box = ImRect(window->DC.CursorPos, ImVec2(window->DC.CursorPos.x + size.x, window->DC.CursorPos.y + size.y));
  s.id = window->GetID(name);
  Keep(name, s.box.Min, s.box.Max, enabled);
  ImGui::ItemSize(size, 0);
  s.seen = ImGui::ItemAdd(s.box, s.id);
  if (!s.seen) return s;
  if (enabled) s.pressed = ImGui::ButtonBehavior(s.box, s.id, &s.hovered, &s.held);
  else ImGui::ItemHoverable(s.box, s.id, 0);
  if (s.hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return s;
}
// 0 to 1 over an eighth of a second, for what the pointer is over
float Glow(ImGuiID id, bool on) {
  float* v = ImGui::GetStateStorage()->GetFloatRef(id, 0);
  const float step = ImGui::GetIO().DeltaTime * 8;
  *v = std::clamp(*v + (on ? step : -step), 0.0f, 1.0f);
  return *v;
}
ImU32 Between(ImU32 a, ImU32 b, float t) { return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a), ImGui::ColorConvertU32ToFloat4(b), t)); }
float Room() { return ImGui::GetContentRegionAvail().x; }

}  // namespace

void Known(const char* name) { Keep(name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true); }

void KnownAt(const char* kind, size_t number, ImVec2 at) {
  if (controls) controls->push_back({"", std::string(kind) + " " + std::to_string(number), at, at});
}

ImVec2 TextSize(const std::string& text, float size, bool bold) {
  return (bold ? look.bold : look.text)->CalcTextSizeA(S(size), FLT_MAX, 0, text.c_str());
}

void PutText(ImDrawList* list, ImVec2 at, const std::string& text, float size, ImU32 colour, bool bold, Align align, float most) {
  std::string shown = text;
  ImVec2 is = TextSize(shown, size, bold);
  while (most > 0 && is.x > most && shown.size() > 1) {
    size_t cut = text.size() > shown.size() || shown != text ? shown.size() - 3 : shown.size();  // (without the dots of the last try)
    do --cut;
    while (cut > 0 && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80);
    if (cut == 0) break;
    shown = shown.substr(0, cut) + "\xE2\x80\xA6";
    is = TextSize(shown, size, bold);
  }
  const float x = at.x - (align == kMiddle ? is.x / 2 : align == kRight ? is.x : 0);
  list->AddText(bold ? look.bold : look.text, S(size), ImVec2(std::round(x), std::round(at.y - is.y / 2)), colour, shown.c_str());
}

void PutIcon(ImDrawList* list, ImVec2 middle, const char* icon, float size, ImU32 colour) {
  const float k = S(size) / 20;
  DrawPath(list, icon, ImVec2(middle.x - 10 * k, middle.y - 10 * k), k, colour);
}

bool BeginPanel(const char* id, ImVec2 at, float width, float height, float pad, ImVec2 pivot, float most) {
  heading.clear();
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, pivot);
  if (height > 0) ImGui::SetNextWindowSize(ImVec2(S(width), S(height)));
  else ImGui::SetNextWindowSizeConstraints(ImVec2(S(width), 0), ImVec2(width > 0 ? S(width) : FLT_MAX, most > 0 ? most : FLT_MAX));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(pad), S(pad)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(kRound));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, std::max(1.0f, std::round(S(1) * 0.75f)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, look.theme->panel);
  ImGui::PushStyleColor(ImGuiCol_Border, look.theme->line);
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;
  if (height <= 0) flags |= ImGuiWindowFlags_AlwaysAutoResize;
  if (most > 0) flags &= ~ImGuiWindowFlags_NoScrollbar;
  else flags |= ImGuiWindowFlags_NoScrollWithMouse;
  const bool open = ImGui::Begin(id, nullptr, flags);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(4);
  return open;
}
void EndPanel() { ImGui::End(); }

void Gap(float pixels) { ImGui::Dummy(ImVec2(0, S(pixels))); }

void Hint(const char* text) {
  ImGui::PushFont(look.text, S(kSmall));
  ImGui::PushStyleColor(ImGuiCol_Text, look.theme->quiet);
  ImGui::PushTextWrapPos(0);
  ImGui::TextUnformatted(text);
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void Title(const char* text, const char* hint) {
  ImGui::PushFont(look.bold, S(kTitle));
  ImGui::TextUnformatted(text);
  ImGui::PopFont();
  if (!hint) return;
  Gap(4);
  Hint(hint);
}

void Heading(const char* text) {
  if (controls) heading = text;
  Gap(20);
  ImGui::PushFont(look.bold, S(kSmall));
  ImGui::PushStyleColor(ImGuiCol_Text, look.theme->quiet);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
  ImGui::PopFont();
  Gap(10);
}

void Tip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_AllowWhenDisabled)) return;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(7)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(kRoundInside));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, look.theme->panel | IM_COL32_A_MASK);
  ImGui::PushStyleColor(ImGuiCol_Border, look.theme->line);
  if (ImGui::BeginTooltip()) {
    ImGui::PushFont(look.text, S(kSmall));
    ImGui::PushTextWrapPos(S(260));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::EndTooltip();
  }
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(2);
}

bool Button(const char* label, ButtonLook how) {
  const std::string shown(label, ImGui::FindRenderedTextEnd(label));
  const float wide = TextSize(shown, kText, how.primary).x + (how.icon ? S(24) : 0);
  const float width = how.width < 0 ? Room() : how.width > 0 ? S(how.width) : wide + S(how.height < 32 ? 20 : 28);
  const Spot s = Take(label, ImVec2(width, S(how.height)), how.enabled);
  if (!s.seen) return false;
  ImDrawList* list = ImGui::GetWindowDrawList();
  const float glow = Glow(s.id, s.hovered), dim = how.enabled ? 1.0f : 0.45f;
  ImU32 colour = look.theme->text;
  if (how.primary) {
    list->AddRectFilled(s.box.Min, s.box.Max, how.enabled ? Between(look.theme->accent, Rgb(0xffffff), 0.10f * glow + (s.held ? 0.08f : 0)) : Ink(0.063f), S(kRoundInside));
    colour = how.enabled ? look.theme->onAccent : look.theme->quiet;
  } else if (how.on) {
    list->AddRectFilled(s.box.Min, s.box.Max, look.theme->soft, S(kRoundInside));
    colour = look.theme->chosen;
  } else {
    list->AddRectFilled(s.box.Min, s.box.Max, Ink(0.063f + 0.05f * glow + (s.held ? 0.04f : 0)), S(kRoundInside));
  }
  colour = how.primary ? colour : Faded(colour, dim);
  float x = s.box.GetCenter().x - wide / 2;
  if (how.icon) PutIcon(list, ImVec2(x + S(8), s.box.GetCenter().y), how.icon, 16, colour), x += S(24);
  PutText(list, ImVec2(x, s.box.GetCenter().y), shown, kText, colour, how.primary);
  return s.pressed;
}

bool IconButton(const char* id, const char* icon, const std::string& tip, bool enabled, bool on, float size) {
  const Spot s = Take(id, ImVec2(S(size), S(size)), enabled);
  if (s.seen) {
    ImDrawList* list = ImGui::GetWindowDrawList();
    const float glow = Glow(s.id, s.hovered);
    const float ground = on ? 0.078f + 0.03f * glow : 0.06f * glow;
    if (ground > 0) list->AddRectFilled(s.box.Min, s.box.Max, Ink(ground), S(kRoundInside));
    PutIcon(list, s.box.GetCenter(), icon, 18, enabled ? Between(look.theme->quiet, look.theme->text, on ? 1 : glow) : Faded(look.theme->quiet, 0.45f));
  }
  Tip(tip);
  return s.pressed;
}

bool ToolButton(const char* label, const char* icon, bool on, bool enabled) {
  const Spot s = Take(label, ImVec2(Room(), S(kToolHeight)), enabled);
  if (!s.seen) return false;
  ImDrawList* list = ImGui::GetWindowDrawList();
  const float glow = Glow(s.id, s.hovered && !on);
  if (on) list->AddRectFilled(s.box.Min, s.box.Max, look.theme->soft, S(kRoundInside));
  else if (glow > 0) list->AddRectFilled(s.box.Min, s.box.Max, Ink(0.05f * glow), S(kRoundInside));
  const ImU32 colour = on ? look.theme->chosen : enabled ? Between(look.theme->quiet, look.theme->text, glow) : Faded(look.theme->quiet, 0.45f);
  const float x = s.box.GetCenter().x;
  PutIcon(list, ImVec2(x, s.box.Min.y + S(20)), icon, 20, colour);
  PutText(list, ImVec2(x, s.box.Min.y + S(42)), label, kTiny, colour, false, kMiddle);
  return s.pressed;
}

bool ShapeButton(const char* label, const char* icon, bool on, float width) {
  const Spot s = Take(label, ImVec2(width, S(66)));
  if (!s.seen) return false;
  ImDrawList* list = ImGui::GetWindowDrawList();
  const float glow = Glow(s.id, s.hovered && !on);
  list->AddRectFilled(s.box.Min, s.box.Max, on ? look.theme->soft : Ink(0.039f + 0.04f * glow), S(kRoundInside));
  const ImU32 colour = on ? look.theme->chosen : Between(look.theme->quiet, look.theme->text, glow);
  DrawPath(list, icon, ImVec2(s.box.GetCenter().x - S(20), s.box.Min.y + S(13)), S(1), colour, 1.8f);
  PutText(list, ImVec2(s.box.GetCenter().x, s.box.Min.y + S(49)), label, 11.5f, colour, false, kMiddle);
  return s.pressed;
}

bool Choice(const char* id, const char* const* words, int count, int* chosen) {
  bool changed = false;
  ImGui::PushID(id);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float room = Room(), each = room / static_cast<float>(count);
  // Equal parts; where a word needs more than its part, each gets its word's width and the same room around it.
  ImGui::PushFont(look.text, S(kSmall));
  float most = 0, all = 0;
  for (int i = 0; i < count; ++i) {
    const float w = ImGui::CalcTextSize(words[i]).x;
    most = std::max(most, w), all += w;
  }
  const float around = (room - all) / static_cast<float>(count);
  std::vector<float> widths(static_cast<size_t>(count), each);
  if (most > each - S(6) && around > 0)
    for (int i = 0; i < count; ++i) widths[static_cast<size_t>(i)] = ImGui::CalcTextSize(words[i]).x + around;
  ImGui::PopFont();
  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled(at, ImVec2(at.x + room, at.y + S(32)), Ink(0.063f), S(kRoundInside));
  for (int i = 0; i < count; ++i) {
    if (i) ImGui::SameLine(0, 0);
    const float part = widths[static_cast<size_t>(i)];
    const Spot s = Take(words[i], ImVec2(part, S(32)));
    if (!s.seen) continue;
    const bool on = i == *chosen;
    if (on) list->AddRectFilled(ImVec2(s.box.Min.x + S(2), s.box.Min.y + S(2)), ImVec2(s.box.Max.x - S(2), s.box.Max.y - S(2)), look.theme->soft, S(6));
    PutText(list, s.box.GetCenter(), words[i], kSmall, on ? look.theme->chosen : Between(look.theme->quiet, look.theme->text, Glow(s.id, s.hovered)), false, kMiddle, part - S(2));
    if (s.pressed && !on) *chosen = i, changed = true;
  }
  ImGui::PopID();
  return changed;
}

bool SwitchCard(const char* title, const char* hint, bool* on) {
  const float inside = Room() - S(24 + 34 + 12);
  ImGui::PushFont(look.text, S(kSmall));
  const float high = hint ? ImGui::CalcTextSize(hint, nullptr, false, inside).y + S(4) : 0;
  ImGui::PopFont();
  const Spot s = Take(title, ImVec2(Room(), S(24) + S(kText) * 1.22f + high));
  if (!s.seen) return false;
  if (s.pressed) *on = !*on;
  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled(s.box.Min, s.box.Max, Ink(0.039f + 0.025f * Glow(s.id, s.hovered)), S(kRoundInside));
  PutText(list, ImVec2(s.box.Min.x + S(12), s.box.Min.y + S(12) + S(kText) * 0.61f), title, kText, look.theme->text);
  if (hint) list->AddText(look.text, S(kSmall), ImVec2(s.box.Min.x + S(12), s.box.Min.y + S(16) + S(kText) * 1.22f), look.theme->quiet, hint, nullptr, inside);
  const float t = Glow(s.id + 1, *on), x = s.box.Max.x - S(12 + 34), y = s.box.GetCenter().y;
  list->AddRectFilled(ImVec2(x, y - S(10)), ImVec2(x + S(34), y + S(10)), Between(Ink(0.16f), look.theme->accent, t), S(10));
  const ImVec2 knob(x + S(10) + S(14) * t, y);
  if (look.theme->light) list->AddCircleFilled(knob, S(8), Rgb(0x101822, 0.25f));
  list->AddCircleFilled(knob, S(7), Rgb(0xffffff));
  return s.pressed;
}

Slid Track(const char* id, float* value, float low, float high, float width, const SliderLook& how) {
  Slid out;
  ImGuiIO& io = ImGui::GetIO();
  const Spot s = Take(id, ImVec2(width, S(18)));
  const size_t kept = controls ? controls->size() - 1 : 0;
  const auto keep = [&] {  // (its value as it is now)
    if (controls) (*controls)[kept].slider = true, (*controls)[kept].bySquare = how.bySquare, (*controls)[kept].value = *value, (*controls)[kept].low = low, (*controls)[kept].high = high;
  };
  keep();
  if (!s.seen) return out;
  const float left = s.box.Min.x, right = s.box.Max.x, y = s.box.GetCenter().y;
  if (s.held && ImGui::IsMouseDoubleClicked(0)) {
    *value = how.plain;
    out.changed = out.done = true;
    ImGui::ClearActiveID();
  } else if (s.held && (ImGui::IsItemActivated() || io.MouseDelta.x != 0)) {
    float t = std::clamp((io.MousePos.x - left) / (right - left), 0.0f, 1.0f);
    if (how.bySquare) t *= t;
    float v = low + (high - low) * t;
    const float step = std::pow(10.0f, static_cast<float>(-how.digits)) / how.as;
    v = std::clamp(std::round(v / step) * step, low, high);
    if (v != *value) *value = v, out.changed = true;
  }
  if (ImGui::IsItemDeactivated()) out.done = true;
  keep();
  float t = std::clamp((*value - low) / (high - low), 0.0f, 1.0f);
  if (how.bySquare) t = std::sqrt(t);
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 a(left, y - S(2)), b(right, y + S(2));
  const float x = left + (right - left) * t;
  if (how.from || how.to) {
    list->AddRectFilledMultiColor(a, b, how.from, how.to, how.to, how.from);
  } else {
    list->AddRectFilled(a, b, Ink(0.11f), S(2));
    list->AddRectFilled(a, ImVec2(x, b.y), how.grey ? Ink(0.5f) : look.theme->accent, S(2));
  }
  const float r = S(7) + S(1) * Glow(s.id, s.hovered || s.held);
  if (look.theme->light) list->AddCircleFilled(ImVec2(x, y), r + S(1), Rgb(0x101822, 0.25f));
  list->AddCircleFilled(ImVec2(x, y), r, Rgb(0xffffff));
  return out;
}

Slid Slider(const char* label, float* value, float low, float high, const SliderLook& how) {
  char text[48];
  const int digits = how.digits > 1 || std::fabs(*value * how.as) < 10 ? how.digits : 0;
  const bool zero = std::fabs(*value * how.as) < 0.5 * std::pow(10.0, -digits);  // (not "-0")
  std::snprintf(text, sizeof text, "%.*f%s%s", digits, zero ? 0.0 : static_cast<double>(*value * how.as), *how.unit ? " " : "", how.unit);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImDrawList* list = ImGui::GetWindowDrawList();
  const std::string shown(label, ImGui::FindRenderedTextEnd(label));
  PutText(list, ImVec2(at.x, at.y + S(8)), shown, kText, look.theme->text);
  PutText(list, ImVec2(at.x + Room(), at.y + S(8)), text, kText, look.theme->quiet, false, kRight);
  Gap(17);
  const Slid out = Track(label, value, low, high, Room(), how);
  Gap(7);
  return out;
}

Slid Tint(const char* label, float* rgb) {
  Slid out;
  ImGui::PushID(label);
  bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("open"), false);
  const Spot s = Take("##swatch", ImVec2(Room(), S(28)));
  if (controls) controls->back().name = label;
  if (s.seen) {
    if (s.pressed) *open = !*open;
    ImDrawList* list = ImGui::GetWindowDrawList();
    PutText(list, ImVec2(s.box.Min.x, s.box.GetCenter().y), label, kText, look.theme->text);
    // (a factor: 1 is shown as a middle grey, so that lighter ones can be seen too)
    auto part = [](float v) { return std::clamp(v * 0.62f, 0.0f, 1.0f); };
    const ImVec2 a(s.box.Max.x - S(52), s.box.Min.y + S(4)), b(s.box.Max.x, s.box.Max.y - S(4));
    list->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(part(rgb[0]), part(rgb[1]), part(rgb[2]), 1)), S(6));
    list->AddRect(a, b, Ink(*open ? 0.5f : 0.15f + 0.2f * Glow(s.id, s.hovered)), S(6), S(1));
  }
  if (*open) {
    Gap(4);
    const ImU32 dark = Rgb(0x2a2d31), full[3] = {Rgb(0xff5a4d), Rgb(0x55d06a), Rgb(0x4d94ff)};
    const char* names[3] = {"Red", "Green", "Blue"};
    for (int i = 0; i < 3; ++i) {
      SliderLook how;
      how.digits = 2;
      how.plain = 1;
      how.from = dark, how.to = full[i];
      const Slid part = Slider(names[i], &rgb[i], 0, 2, how);
      out.changed |= part.changed, out.done |= part.done;
    }
  }
  Gap(4);
  ImGui::PopID();
  return out;
}

Slid Colour(const char* label, float* rgb, const float* first, const char* unset) {
  Slid out;
  ImGui::PushID(label);
  bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("open"), false);
  const Spot s = Take("##swatch", ImVec2(Room(), S(28)));
  if (controls) controls->back().name = label;
  if (s.seen) {
    if (s.pressed) *open = !*open;
    ImDrawList* list = ImGui::GetWindowDrawList();
    PutText(list, ImVec2(s.box.Min.x, s.box.GetCenter().y), label, kText, look.theme->text);
    const ImVec2 a(s.box.Max.x - S(52), s.box.Min.y + S(4)), b(s.box.Max.x, s.box.Max.y - S(4));
    if (rgb[0] >= 0) list->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1)), S(6));
    else PutText(list, ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2), unset, kTiny, look.theme->quiet, false, kMiddle);
    list->AddRect(a, b, Ink(*open ? 0.5f : 0.15f + 0.2f * Glow(s.id, s.hovered)), S(6), S(1));
  }
  if (*open) {
    Gap(4);
    float now[3];
    for (int i = 0; i < 3; ++i) now[i] = rgb[0] >= 0 ? rgb[i] : first[i];
    ImGui::SetNextItemWidth(std::min(Room(), S(190)));
    if (ImGui::ColorPicker3("##picker", now, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_PickerHueBar)) {
      std::copy(now, now + 3, rgb);
      out.changed = true;
    }
    out.done = ImGui::IsItemDeactivatedAfterEdit();
  }
  Gap(4);
  ImGui::PopID();
  return out;
}

bool Tile(const char* id, const std::string& label, ImTextureID picture, bool on, float width, bool twoLines) {
  const Spot s = Take(id, ImVec2(width, width + S(twoLines ? 36.0f : 22.0f)));
  if (!s.seen) return false;
  ImDrawList* list = ImGui::GetWindowDrawList();
  const ImVec2 b(s.box.Max.x, s.box.Min.y + width);
  if (picture) list->AddImageRounded(picture, s.box.Min, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S(kRoundInside));
  else list->AddRectFilled(s.box.Min, b, Ink(0.063f), S(kRoundInside));
  const float glow = Glow(s.id, s.hovered);
  if (on || glow > 0) {
    const float out = S(3);
    list->AddRect(ImVec2(s.box.Min.x - out, s.box.Min.y - out), ImVec2(b.x + out, b.y + out), on ? look.theme->accent : Ink(0.35f * glow), S(kRoundInside) + out, S(2));
  }
  // (too long for one line: cut at the last space that fits)
  size_t cut = std::string::npos;
  if (twoLines && TextSize(label, kTiny).x > width + S(4))
    for (size_t at = label.find(' '); at != std::string::npos; at = label.find(' ', at + 1))
      if (cut == std::string::npos || TextSize(label.substr(0, at), kTiny).x <= width + S(4)) cut = at;
  const ImU32 colour = on ? look.theme->text : look.theme->quiet;
  PutText(list, ImVec2(s.box.GetCenter().x, b.y + S(13)), label.substr(0, cut), kTiny, colour, false, kMiddle, width + S(4));
  if (cut != std::string::npos) PutText(list, ImVec2(s.box.GetCenter().x, b.y + S(27)), label.substr(cut + 1), kTiny, colour, false, kMiddle, width + S(4));
  return s.pressed;
}

bool Search(const char* id, char* text, size_t size, const char* empty, bool glass) {
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(glass ? 34.0f : 12.0f), S(8)));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(kRoundInside));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, Ink(0.063f));
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, look.theme->quiet);
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, look.theme->soft);
  ImGui::SetNextItemWidth(Room());
  const bool changed = ImGui::InputTextWithHint(id, empty, text, size);
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  if (glass) PutIcon(ImGui::GetWindowDrawList(), ImVec2(a.x + S(18), (a.y + b.y) / 2), icon::kSearch, 16, look.theme->quiet);
  ImGui::PopStyleColor(3);
  ImGui::PopStyleVar(2);
  return changed;
}

bool Row(const char* id, const std::string& text, const std::string& small, bool on) {
  const Spot s = Take(id, ImVec2(Room(), S(34)));
  if (!s.seen) return false;
  ImDrawList* list = ImGui::GetWindowDrawList();
  if (on) list->AddRectFilled(s.box.Min, s.box.Max, look.theme->soft, S(kRoundInside));
  else if (s.hovered) list->AddRectFilled(s.box.Min, s.box.Max, Ink(0.06f), S(kRoundInside));
  const float y = s.box.GetCenter().y, right = small.empty() ? 0 : TextSize(small, kTiny).x + S(12);
  PutText(list, ImVec2(s.box.Min.x + S(10), y), text, kText, on ? look.theme->chosen : look.theme->text, false, kLeft, s.box.GetWidth() - S(20) - right);
  if (!small.empty()) PutText(list, ImVec2(s.box.Max.x - S(10), y), small, kTiny, look.theme->quiet, false, kRight);
  return s.pressed;
}

}  // namespace takumi
