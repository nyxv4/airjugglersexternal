#pragma once
#include "ui_widgets.h"
#include <cmath>

namespace nyx::minui
{
inline float controlScale = 1.f;

namespace control
{
constexpr ImU32 blue = IM_COL32(93, 130, 247, 255);
constexpr ImU32 dim = IM_COL32(172, 176, 195, 255);
constexpr ImU32 text = IM_COL32(193, 196, 214, 255);
constexpr ImU32 muted = IM_COL32(106, 110, 128, 255);
constexpr ImU32 track = IM_COL32(28, 30, 46, 255);
constexpr ImU32 panel = IM_COL32(14, 16, 32, 255);

inline float width() { return std::max(1.f, ImGui::GetContentRegionAvail().x); }
inline float size(float pixels = 14.f) { return pixels * controlScale; }
inline float measure(const char* s, float px)
{
    return ImGui::GetFont()->CalcTextSizeA(px, FLT_MAX, 0.f, s).x;
}

// Normalize glyph advances across font atlases. Segoe UI's ascenders
// otherwise make the 14px row labels appear several points too small.
inline float fontPx(float pixels = 14.f)
{
    return size(pixels) * std::clamp(59.f / std::max(1.f, measure("AimAssist", 14.f)), .8f, 1.45f);
}

// Use the same size for measurement and drawing, including values and small badges.
inline void line(float left, float right, float cy, float px, ImU32 col, const char* s)
{
    if (right <= left || !s || !*s) return;
    ImFont* font = ImGui::GetFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos{left, cy - px * .5f};
    const float avail = right - left;
    const ImU32 ink = ImGui::GetColorU32(col);
    if (measure(s, px) <= avail + .5f)
        dl->AddText(font, px, pos, ink, s);
    else
    {
        const float dots = measure("...", px);
        if (avail < dots) return;
        const char* end = nullptr;
        pos.x += font->CalcTextSizeA(px, avail - dots, 0.f, s, nullptr, &end).x;
        dl->AddText(font, px, {left, pos.y}, ink, s, end);
        dl->AddText(font, px, pos, ink, "...");
    }
}

inline void tip(const char* message, const char* extra = nullptr)
{
    if (!message || !*message) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {size(5), size(5)});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, size(5));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, panel);
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(57, 60, 76, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(219, 222, 239, 255));
    if (ImGui::BeginTooltip())
    {
        ImGui::SetWindowFontScale(fontPx() / ImGui::GetFont()->FontSize / ImGui::GetIO().FontGlobalScale);
        ImGui::PushTextWrapPos(std::min(size(560), ImGui::GetIO().DisplaySize.x * .85f));
        ImGui::TextUnformatted(message);
        if (extra && *extra) ImGui::TextUnformatted(extra);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(3);
}

// Consume only new ImGui events from this menu. Profile binds are Windows VK codes.
inline int virtualKey(ImGuiKey key)
{
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z) return 'A' + key - ImGuiKey_A;
    if (key >= ImGuiKey_0 && key <= ImGuiKey_9) return '0' + key - ImGuiKey_0;
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) return VK_F1 + key - ImGuiKey_F1;
    if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9) return VK_NUMPAD0 + key - ImGuiKey_Keypad0;
    switch (key)
    {
    case ImGuiKey_MouseMiddle: return VK_MBUTTON;
    case ImGuiKey_MouseX1: return VK_XBUTTON1;
    case ImGuiKey_MouseX2: return VK_XBUTTON2;
    case ImGuiKey_LeftCtrl: return VK_LCONTROL;
    case ImGuiKey_RightCtrl: return VK_RCONTROL;
    case ImGuiKey_LeftShift: return VK_LSHIFT;
    case ImGuiKey_RightShift: return VK_RSHIFT;
    case ImGuiKey_LeftAlt: return VK_LMENU;
    case ImGuiKey_RightAlt: return VK_RMENU;
    case ImGuiKey_Tab: return VK_TAB;
    case ImGuiKey_CapsLock: return VK_CAPITAL;
    case ImGuiKey_Space: return VK_SPACE;
    case ImGuiKey_Enter: return VK_RETURN;
    case ImGuiKey_LeftArrow: return VK_LEFT;
    case ImGuiKey_RightArrow: return VK_RIGHT;
    case ImGuiKey_UpArrow: return VK_UP;
    case ImGuiKey_DownArrow: return VK_DOWN;
    case ImGuiKey_Home: return VK_HOME;
    case ImGuiKey_PageUp: return VK_PRIOR;
    case ImGuiKey_PageDown: return VK_NEXT;
    case ImGuiKey_Minus: return VK_OEM_MINUS;
    case ImGuiKey_Equal: return VK_OEM_PLUS;
    case ImGuiKey_Comma: return VK_OEM_COMMA;
    case ImGuiKey_Period: return VK_OEM_PERIOD;
    case ImGuiKey_Semicolon: return VK_OEM_1;
    case ImGuiKey_Slash: return VK_OEM_2;
    case ImGuiKey_GraveAccent: return VK_OEM_3;
    case ImGuiKey_LeftBracket: return VK_OEM_4;
    case ImGuiKey_Backslash: return VK_OEM_5;
    case ImGuiKey_RightBracket: return VK_OEM_6;
    case ImGuiKey_Apostrophe: return VK_OEM_7;
    default: return 0;
    }
}

inline const char* keyName(int vk)
{
    static char buf[16];
    if (vk == VK_LBUTTON) return "M1";
    if (vk == VK_RBUTTON) return "M2";
    if (vk == VK_MBUTTON) return "M3";
    if (vk == VK_XBUTTON1) return "M4";
    if (vk == VK_XBUTTON2) return "M5";
    if (vk == VK_SHIFT) return "Shift";
    if (vk == VK_MENU) return "Alt";
    if (vk == VK_CONTROL) return "Ctrl";
    for (int k = ImGuiKey_Tab; k < ImGuiKey_GamepadStart; ++k)
        if (virtualKey((ImGuiKey)k) == vk) return ImGui::GetKeyName((ImGuiKey)k);
    std::snprintf(buf, sizeof(buf), "0x%02X", vk);
    return buf;
}

struct Capture
{
    ImGuiID id = 0;
    int frame = -1;
    void update(int& bind)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(0) ||
            ImGui::IsMouseClicked(1) || !ImGui::IsWindowFocused())
        {
            id = 0;
            return;
        }
        int vk = 0;
        if (!ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
        {
            for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
                if (ImGui::IsKeyPressed((ImGuiKey)k, false) && (vk = virtualKey((ImGuiKey)k))) break;
            if (!vk) return;
        }
        bind = vk;
        g_nyxJustRebound = true;
        id = 0;
    }
};
} // namespace control

// The badge and dots have disjoint click zones. A clipped row still returns
// its stored expansion state so options below it can scroll into view.
inline bool Row(const char* label, bool* enabled = nullptr, const char* tip = nullptr,
                int* bind = nullptr, const char* status = nullptr, bool available = true)
{
    using namespace control;
    if (!NyxMatches(label) || ImGui::GetCurrentWindow()->SkipItems) return false;
    static Capture capture;
    const ImGuiID id = ImGui::GetID(label);
    const int frame = ImGui::GetFrameCount();
    const bool interactive = available && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), h = size(34), right = p.x + w, cy = p.y + h * .5f;
    ImGuiStorage* state = ImGui::GetStateStorage();
    bool expanded = available && state->GetBool(id);
    bool pressed = ImGui::InvisibleButton(label, {w, h});
    const bool visible = ImGui::IsItemVisible();
    if (capture.id == id)
    {
        if (!bind || !interactive || !visible || frame != capture.frame + 1) capture.id = 0;
        else { capture.frame = frame; capture.update(*bind); }
    }
    if (!visible) return expanded;

    const bool hov = ImGui::IsItemHovered();
    const float mx = ImGui::GetIO().MousePos.x;
    const bool gear = mx >= right - size(32);
    const char* key = capture.id == id ? "..." : (bind && *bind ? keyName(*bind) : "");
    const float chipW = std::clamp(measure(key, fontPx(11)) + size(10), size(20), size(68));
    const float chipL = right - size(36) - chipW;
    const bool badge = interactive && bind && !gear && mx >= chipL - size(3);
    if (hov && interactive) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (interactive)
    {
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) || (pressed && (gear || (!enabled && !badge))))
        {
            expanded = !expanded;
            state->SetBool(id, expanded);
        }
        else if (pressed && badge) { capture = {id, frame}; key = "..."; }
        else if (pressed && enabled) { *enabled = !*enabled; ImGui::MarkItemEdited(id); }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool active = available && enabled && *enabled;
    if (active || (hov && interactive))
        dl->AddRectFilled(p, {right, p.y + h}, ImGui::GetColorU32(
            active ? blue : IM_COL32(255, 255, 255, 7)));
    dl->AddRectFilled({p.x, p.y + h - 1.f}, {right, p.y + h},
                      ImGui::GetColorU32(IM_COL32(0, 0, 0, active ? 70 : 15)));

    const ImU32 fg = active ? IM_COL32_WHITE : (!available ? dim : (enabled ? text : IM_COL32(211, 215, 232, 255)));
    float stop = right - size(31);
    if (!available) status = nullptr;
    else if (bind)
    {
        const bool armed = capture.id == id;
        ImVec2 a{chipL, cy - size(10.5f)}, b{right - size(36), cy + size(10.5f)};
        dl->AddRectFilled(a, b, ImGui::GetColorU32(armed && !active ? blue :
            IM_COL32(255, 255, 255, armed || (hov && badge) ? 48 : 20)), size(4));
        const ImU32 ink = armed || active || (hov && badge) ? IM_COL32_WHITE : IM_COL32(140, 144, 162, 255);
        if (*key)
        {
            const float off = std::max(size(3), (chipW - measure(key, fontPx(11))) * .5f);
            line(a.x + off, b.x - size(2), cy, fontPx(11), ink, key);
        }
        else
        {
            // Unbound shortcut marker.
            const float x = (a.x + b.x) * .5f;
            dl->AddRect({x - size(5), cy - size(3)}, {x + size(3), cy + size(5)},
                        ImGui::GetColorU32(ink), size(2));
            dl->AddRect({x - size(3), cy - size(5)}, {x + size(5), cy + size(3)},
                        ImGui::GetColorU32(ink), size(2));
        }
        stop = chipL - size(6);
    }
    if (status && *status)
    {
        const float left = std::max(p.x + w * .52f, stop - measure(status, fontPx(11)));
        line(left, stop, cy, fontPx(11), active ? IM_COL32_WHITE : dim, status);
        stop = left - size(6);
    }
    char name[120];
    NyxStripId(label, name, sizeof(name));
    line(p.x + size(14), stop, cy, fontPx(), fg, name);
    const float x = right - size(20);
    if (available)
    {
        const ImU32 dot = ImGui::GetColorU32(active || (hov && gear) ? IM_COL32_WHITE : muted);
        for (int i = -1; i <= 1; ++i)
            dl->AddCircleFilled({x, cy + i * size(6)}, size(1.55f), dot);
    }
    else
    {
        const ImU32 ink = ImGui::GetColorU32(muted);
        dl->AddRect({x - size(2.5f), cy - size(5)}, {x + size(2.5f), cy + size(1)}, ink, size(2.5f));
        dl->AddRectFilled({x - size(4), cy - size(1)}, {x + size(4), cy + size(5)}, ink, size(1));
        dl->AddCircleFilled({x, cy + size(2)}, size(1), ImGui::GetColorU32(panel));
    }
    if (hov && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    {
        if (!available) control::tip("Unavailable in this build.", tip);
        else if (badge) control::tip("Click to bind a key. Esc cancels. Delete clears.");
        else if (tip && *tip) control::tip(tip, status);
        else if (status && *status) control::tip(status);
    }
    return expanded;
}

inline bool Slider(const char* label, float* v, float lo, float hi, const char* fmt = "%.0f")
{
    using namespace control;
    if (ImGui::GetCurrentWindow()->SkipItems) return false;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), left = p.x + size(10), right = p.x + w - size(10);
    const float cy = p.y + size(29), start = left + size(8), end = right - size(8);
    ImGui::InvisibleButton(label, {w, size(42)});
    const bool held = ImGui::IsItemActive() ||
        (ImGui::IsItemHovered() && ImGui::IsMouseDown(ImGuiMouseButton_Left));
    bool changed = false;
    if (held && hi > lo && end > start)
    {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - start) / (end - start), 0.f, 1.f);
        int precision = 2;
        if (fmt)
        {
            for (const char* p = fmt; p[0] && p[1]; ++p)
            {
                if (p[0] == '%' && p[1] == '.' && p[2] >= '0' && p[2] <= '9')
                {
                    precision = p[2] - '0';
                    break;
                }
            }
        }
        const float power = std::pow(10.f, (float)std::clamp(precision, 0, 6));
        const float value = std::clamp(std::round((lo + t * (hi - lo)) * power) / power, lo, hi);

        if (*v != value) { *v = value; changed = true; ImGui::MarkItemEdited(ImGui::GetItemID()); }
    }
    if (!ImGui::IsItemVisible()) return changed;
    if (held || ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    char name[120], value[64];
    NyxStripId(label, name, sizeof(name));
    std::snprintf(value, sizeof(value), fmt, *v);
    const float x = right - measure(value, fontPx(11));
    line(left, x - size(6), p.y + size(14), fontPx(11), dim, name);
    line(x, right, p.y + size(14), fontPx(11), dim, value);
    const float t = hi > lo && std::isfinite(*v) ? std::clamp((*v - lo) / (hi - lo), 0.f, 1.f) : 0.f;
    const float knob = start + t * (end - start);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(blue);
    dl->AddRectFilled({left, cy - size(2)}, {right, cy + size(2)}, ImGui::GetColorU32(track), size(2));
    if (knob - size(8) > left)
        dl->AddRectFilled({left, cy - size(2)}, {knob - size(8), cy + size(2)}, ink, size(2));
    dl->AddCircleFilled({knob, cy}, size(8), ImGui::GetColorU32(panel));
    dl->AddCircleFilled({knob, cy}, size(held ? 7.5f : 7.f), ink);
    return changed;
}

inline bool Switch(const char* label, bool* v)
{
    using namespace control;
    if (ImGui::GetCurrentWindow()->SkipItems) return false;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), cy = p.y + size(15), right = p.x + w - size(8);
    const bool clicked = ImGui::InvisibleButton(label, {w, size(30)});
    if (clicked) { *v = !*v; ImGui::MarkItemEdited(ImGui::GetItemID()); }
    if (!ImGui::IsItemVisible()) return clicked;
    const bool hov = ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    char name[120];
    NyxStripId(label, name, sizeof(name));
    line(p.x + size(12), right - size(28), cy, fontPx(), text, name);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 off = hov ? IM_COL32(98, 102, 118, 255) : IM_COL32(47, 50, 66, 255);
    dl->AddRectFilled({right - size(22), cy - size(6)}, {right, cy + size(6)},
                      ImGui::GetColorU32(*v ? blue : off), size(6));
    dl->AddCircleFilled({right - size(*v ? 6.f : 16.f), cy}, size(4), ImGui::GetColorU32(panel));
    return clicked;
}

inline bool Color(const char* label, float* hue)
{
    using namespace control;
    if (!hue || ImGui::GetCurrentWindow()->SkipItems) return false;
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), left = p.x + size(10), right = p.x + w - size(10);
    ImGui::InvisibleButton("##label", {w, size(30)});
    const bool hov = ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    *hue = std::clamp(std::isfinite(*hue) ? *hue : .66f, 0.f, 1.f);
    float r = 0.f, g = 0.f, b = 0.f;
    ImGui::ColorConvertHSVtoRGB(*hue, .72f, .95f, r, g, b);
    const ImVec2 sp{right - size(24), p.y + size(7)};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    char name[120];
    NyxStripId(label, name, sizeof(name));
    line(p.x + size(12), right - size(32), p.y + size(15), fontPx(), text, name);
    dl->AddRect({sp.x - size(5), sp.y + size(2)}, {sp.x, sp.y + size(13)},
                ImGui::GetColorU32(muted), size(2));
    dl->AddRectFilled({sp.x + size(5), sp.y}, {sp.x + size(24), sp.y + size(15)},
                      IM_COL32((int)(r * 255.f), (int)(g * 255.f), (int)(b * 255.f), 255), size(3));
    ImVec2 q = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##hue", {w, size(24)});
    const bool held = ImGui::IsItemActive();
    bool changed = false;
    if (held)
    {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - left) / std::max(1.f, right - left), 0.f, 1.f);
        if (*hue != t) { *hue = t; changed = true; ImGui::MarkItemEdited(ImGui::GetItemID()); }
    }
    if (ImGui::IsItemVisible())
    {
        if (held || ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const float y = q.y + size(11);
        for (int i = 0; i < 6; ++i)
        {
            float r0, g0, b0, r1, g1, b1;
            ImGui::ColorConvertHSVtoRGB(i / 6.f, .72f, .95f, r0, g0, b0);
            ImGui::ColorConvertHSVtoRGB((i + 1) / 6.f, .72f, .95f, r1, g1, b1);
            dl->AddRectFilledMultiColor({left + (right - left) * i / 6.f, y - size(2)},
                {left + (right - left) * (i + 1) / 6.f, y + size(2)},
                IM_COL32((int)(r0 * 255.f), (int)(g0 * 255.f), (int)(b0 * 255.f), 255),
                IM_COL32((int)(r1 * 255.f), (int)(g1 * 255.f), (int)(b1 * 255.f), 255),
                IM_COL32((int)(r1 * 255.f), (int)(g1 * 255.f), (int)(b1 * 255.f), 255),
                IM_COL32((int)(r0 * 255.f), (int)(g0 * 255.f), (int)(b0 * 255.f), 255));
        }
        const float knob = left + *hue * (right - left);
        dl->AddCircleFilled({knob, y}, size(5), IM_COL32_WHITE);
    }
    ImGui::PopID();
    return changed;
}

inline bool Combo(const char* label, int* v, const char* const names[], int n)
{
    using namespace control;
    if (ImGui::GetCurrentWindow()->SkipItems || n <= 0) return false;
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), left = p.x + size(10), right = p.x + w - size(10), cy = p.y + size(20);
    if (ImGui::InvisibleButton("##select", {w, size(40)})) ImGui::OpenPopup("##options");
    const bool hov = ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRect({left, cy - size(15)}, {right, cy + size(15)},
                ImGui::GetColorU32(hov ? IM_COL32(51, 54, 70, 255) : track), size(6));
    char name[120], content[256];
    NyxStripId(label, name, sizeof(name));
    std::snprintf(content, sizeof(content), "%s - %s", name, *v >= 0 && *v < n ? names[*v] : "Select");
    line(left + size(10), right - size(28), cy, fontPx(13), text, content);
    const float arrow = right - size(16);
    const ImU32 ink = ImGui::GetColorU32(muted);
    dl->AddLine({arrow - size(4), cy - size(2)}, {arrow, cy + size(1)}, ink);
    dl->AddLine({arrow, cy + size(1)}, {arrow + size(4), cy - size(2)}, ink);

    bool changed = false;
    if (ImGui::IsPopupOpen("##options"))
    {
        const auto screen = ImGui::GetIO().DisplaySize;
        const float maxH = std::min(screen.y * .6f, size(250));
        const float wanted = std::min(maxH, n * (ImGui::GetTextLineHeight() + size(10)) + size(10));
        const bool above = p.y + size(36) + wanted > screen.y && p.y >= wanted;
        ImGui::SetNextWindowPos({left, above ? p.y + size(3) : p.y + size(37)}, ImGuiCond_Always,
                                {0.f, above ? 1.f : 0.f});
        ImGui::SetNextWindowSizeConstraints({right - left, 0}, {right - left, maxH});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {size(10), size(10)});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, size(10)});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, size(5));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, panel);
        ImGui::PushStyleColor(ImGuiCol_Text, text);
        ImGui::PushStyleColor(ImGuiCol_Header, blue);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(63, 82, 143, 255));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, blue);
        if (ImGui::BeginPopup("##options"))
        {
            for (int i = 0; i < n; ++i)
            {
                ImGui::PushID(i);
                const bool selected = i == *v;
                if (ImGui::Selectable(names[i], selected) && !selected) { *v = i; changed = true; }
                if (selected) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar(3);
    }
    ImGui::PopID();
    return changed;
}

inline void Note(const char* message)
{
    using namespace control;
    if (!message || !*message || ImGui::GetCurrentWindow()->SkipItems) return;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), wrap = std::max(1.f, w - size(20));
    ImFont* font = ImGui::GetFont();
    const float h = font->CalcTextSizeA(fontPx(12), FLT_MAX, wrap, message).y + size(8);
    ImGui::Dummy({w, h});
    if (ImGui::IsItemVisible())
        ImGui::GetWindowDrawList()->AddText(font, fontPx(12), {p.x + size(10), p.y + size(4)},
            ImGui::GetColorU32(dim), message, nullptr, wrap);
}

inline void Rule(const char* label)
{
    using namespace control;
    if (ImGui::GetCurrentWindow()->SkipItems) return;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = width(), left = p.x + size(10), right = p.x + w - size(10), cy = p.y + size(11);
    ImGui::Dummy({w, size(22)});
    line(left, right, cy, fontPx(11), dim, label);
    const float x = left + measure(label, fontPx(11)) + size(7);
    if (x < right) ImGui::GetWindowDrawList()->AddLine({x, cy}, {right, cy}, ImGui::GetColorU32(track));
}
} // namespace nyx::minui
