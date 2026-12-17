#pragma once
#include <Windows.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "ui_theme.h"
#include <cstring>
#include <cstdio>
#include <cctype>
#include <algorithm>

// v53 widget kit. The v52 kit hardcoded row heights (24px toggles, 58px
// value column, SameLine(132)) while the font is 15px * FontGlobalScale -
// at scale 1.15+ the glyphs were taller than their rows and got clipped
// mid-letter ("letters cropped out"). Every height/width here is now
// derived from the live font metrics, labels ellipsize instead of
// overflowing under the switch/slider, and custom-drawn text is clipped
// to its own row so descenders are never sliced by the next row.

// ── search state (menu sets g_nyxSection via NyxSection) ───────────────────
inline char g_nyxSearch[64] = {};
inline char g_nyxSection[40] = {};
inline bool g_nyxJustRebound = false; // consumed by the menu-toggle logic
extern ImFont* g_nyxFontBold;         // defined in overlay.cpp (may be null)

inline bool NyxSearchActive() { return g_nyxSearch[0] != '\0'; }

static inline void NyxStripId(const char* label, char* out, size_t outSz)
{
    size_t n = 0;
    for (const char* s = label; *s && n + 1 < outSz; ++s)
    {
        if (s[0] == '#' && s[1] == '#') break;
        out[n++] = *s;
    }
    out[n] = '\0';
    if (n == 0)
    {
        const char* id = label[0] == '#' && label[1] == '#' ? label + 2 : label;
        std::snprintf(out, outSz, "%s", id);
    }
}

inline bool NyxMatches(const char* label)
{
    if (!NyxSearchActive()) return true;
    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    char hay[160];
    std::snprintf(hay, sizeof(hay), "%s %s", g_nyxSection, disp);
    char needle[64];
    std::snprintf(needle, sizeof(needle), "%s", g_nyxSearch);
    for (char* p = hay; *p; ++p) *p = (char)std::tolower((unsigned char)*p);
    for (char* p = needle; *p; ++p) *p = (char)std::tolower((unsigned char)*p);
    return std::strstr(hay, needle) != nullptr;
}

// Shorten `text` with an ellipsis until it fits maxW at the current font.
// Writes into out (always NUL-terminated). Returns the drawn width.
static inline float NyxEllipsize(const char* text, float maxW, char* out, size_t outSz)
{
    if (maxW < 12.f) { out[0] = '\0'; return 0.f; }
    float w = ImGui::CalcTextSize(text).x;
    if (w <= maxW)
    {
        std::snprintf(out, outSz, "%s", text);
        return w;
    }
    const char* ell = "...";
    float ew = ImGui::CalcTextSize(ell).x;
    size_t n = std::strlen(text);
    while (n > 0 && ImGui::CalcTextSize(text, text + n).x + ew > maxW) --n;
    if (n + 4 >= outSz) n = outSz - 4;
    std::memcpy(out, text, n);
    std::strcpy(out + n, ell);
    out[outSz - 1] = '\0';
    return ImGui::CalcTextSize(out).x;
}

// Row height that always fits the current font plus breathing room.
static inline float NyxRowH(float minH = 26.f)
{
    return std::max(minH, ImGui::GetTextLineHeight() + 9.f);
}

// ── Section header: accent tick + label + rule ─────────────────────────────
inline void NyxSection(const char* label, const NyxPalette* p = nullptr)
{
    std::snprintf(g_nyxSection, sizeof(g_nyxSection), "%s", label);
    ImGui::Dummy({ 0.f, 10.f });
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float ww = ImGui::GetContentRegionAvail().x;
    float th = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 acc = p ? ImGui::ColorConvertFloat4ToU32(p->accent) : ImGui::GetColorU32(ImGuiCol_CheckMark);
    ImU32 tcol = p ? ImGui::ColorConvertFloat4ToU32(p->text) : ImGui::GetColorU32(ImGuiCol_Text);
    ImU32 lcol = p ? ImGui::ColorConvertFloat4ToU32(p->border) : ImGui::GetColorU32(ImGuiCol_Separator);
    dl->AddRectFilled(pos, { pos.x + 3.f, pos.y + th }, acc, 1.f);
    float lx = pos.x + 10.f;
    if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
    dl->AddText({ lx, pos.y }, tcol, label);
    if (g_nyxFontBold) ImGui::PopFont();
    ImVec2 tsz = ImGui::CalcTextSize(label);
    float ly = pos.y + th * 0.5f + 1.f;
    dl->AddLine({ lx + tsz.x + 10.f, ly }, { pos.x + ww, ly }, lcol, 1.f);
    ImGui::Dummy({ ww, th + 6.f });
}

// ── Toggle: label left (ellipsized/clipped), capsule switch right ──────────
inline bool NyxToggle(const char* label, bool* v, const NyxPalette& p)
{
    if (!NyxMatches(label)) return false;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;

    ImGuiContext& g = *GImGui;
    const ImGuiID id = win->GetID(label);
    const float rowH = NyxRowH(26.f);
    const float lh = ImGui::GetTextLineHeight();
    const float sw = 34.f, sh = 19.f, r = sh * 0.5f;
    float avail = ImGui::GetContentRegionAvail().x;

    char disp[96];
    NyxStripId(label, disp, sizeof(disp));

    ImVec2 pos = ImGui::GetCursorScreenPos();
    float textY = pos.y + (rowH - lh) * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // label: ellipsize to the space left of the switch, clip to this row
    char edisp[96];
    float labelMaxW = std::max(20.f, avail - sw - 16.f);
    NyxEllipsize(disp, labelMaxW, edisp, sizeof(edisp));
    dl->PushClipRect({ pos.x, pos.y }, { pos.x + avail - sw - 8.f, pos.y + rowH }, true);
    dl->AddText({ pos.x, textY },
                ImGui::ColorConvertFloat4ToU32(*v ? p.text : p.textDim), edisp);
    dl->PopClipRect();

    // switch (right-aligned)
    ImVec2 swPos = { pos.x + avail - sw, pos.y + (rowH - sh) * 0.5f };
    ImGui::SetCursorScreenPos(swPos);
    char btnId[128];
    std::snprintf(btnId, sizeof(btnId), "##tog_%s", label);
    ImGui::InvisibleButton(btnId, { sw, sh });
    bool hov = ImGui::IsItemHovered();
    bool changed = false;
    if (ImGui::IsItemClicked()) { *v = !*v; changed = true; }

    float* anim = ImGui::GetStateStorage()->GetFloatRef(id, *v ? 1.f : 0.f);
    float target = *v ? 1.f : 0.f;
    *anim += (target - *anim) * ImGui::GetIO().DeltaTime * 14.f;
    float t = *anim;
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;

    ImVec4 offC = p.bg3, onC = p.accent;
    if (hov) { onC.x = std::min(1.f, onC.x + 0.08f); onC.y = std::min(1.f, onC.y + 0.08f); onC.z = std::min(1.f, onC.z + 0.08f); }
    ImVec4 trC = { offC.x + (onC.x - offC.x) * t, offC.y + (onC.y - offC.y) * t,
                   offC.z + (onC.z - offC.z) * t, 1.f };
    dl->AddRectFilled(swPos, { swPos.x + sw, swPos.y + sh },
                      ImGui::ColorConvertFloat4ToU32(trC), r);
    dl->AddRect(swPos, { swPos.x + sw, swPos.y + sh },
                ImGui::ColorConvertFloat4ToU32(p.border), r, 0, 1.f);
    float kx = swPos.x + r + t * (sw - sh);
    float ky = swPos.y + r;
    dl->AddCircleFilled({ kx, ky }, r - 3.f, IM_COL32(255, 255, 255, 248));

    ImGui::SetCursorScreenPos({ pos.x, pos.y + rowH });
    ImGui::Dummy({ avail, 0.f });
    return changed;
}

// ── Label column width ─────────────────────────────────────────────────────
// Sized to the actual label at the current font scale (v52 used a fixed
// 132px column in places, which clipped long labels at scale > 1).
inline float NyxLabelW(const char* disp)
{
    float avail = ImGui::GetContentRegionAvail().x;
    float w = ImGui::CalcTextSize(disp).x + 14.f;
    float minW = std::max(96.f, avail * 0.26f);
    float maxW = std::max(150.f, avail * 0.46f);
    // never starve the widget next to the label
    if (w < minW) w = minW;
    if (w > maxW) w = maxW;
    return w;
}

// Row layout helper: draw the label as a real text item, then position the
// cursor at (rowStart + labelW) on the SAME line for the widget. Absolute
// positioning is deliberate - SameLine(labelW) measures from the window
// edge (not the content edge, so widgets overlapped labels by the padding
// width) and SameLine after a non-item label jumps to the previous line
// (v53 bug: Key/Mode labels stacked while their widgets rendered a row up,
// so settings couldn't be changed where the labels were).
static inline ImVec2 NyxRowLabel(const char* disp, float labelW)
{
    ImVec2 rowStart = ImGui::GetCursorScreenPos();
    char edisp[96];
    NyxEllipsize(disp, std::max(16.f, labelW - 4.f), edisp, sizeof(edisp));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(edisp);
    ImGui::SetCursorScreenPos({ rowStart.x + labelW, rowStart.y });
    return rowStart;
}

static inline void NyxDrawLabel(const char* disp, float labelW)
{
    (void)NyxRowLabel(disp, labelW);
}

// ── Label-left slider with right-aligned value ─────────────────────────────
inline bool NyxSliderFloat(const char* label, float* v, float mn, float mx,
                           const char* fmt = "%.2f")
{
    if (!NyxMatches(label)) return false;
    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    float avail = ImGui::GetContentRegionAvail().x;
    const float labelW = NyxLabelW(disp);

    char buf[40];
    std::snprintf(buf, sizeof(buf), fmt, *v);
    const float valW = ImGui::CalcTextSize(buf).x + 8.f; // sized, not fixed 58px

    NyxRowLabel(disp, labelW);
    float sliderW = avail - labelW - valW - ImGui::GetStyle().ItemSpacing.x;
    if (sliderW < 70.f) sliderW = 70.f;
    ImGui::SetNextItemWidth(sliderW);
    ImGui::PushID(label);
    bool r = ImGui::SliderFloat("##sl", v, mn, mx, "");
    ImGui::PopID();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(buf);
    return r;
}

// ── Label-left combo ───────────────────────────────────────────────────────
inline bool NyxCombo(const char* label, int* v, const char* const* items, int count)
{
    if (!NyxMatches(label)) return false;
    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    float avail = ImGui::GetContentRegionAvail().x;
    const float labelW = NyxLabelW(disp);
    NyxRowLabel(disp, labelW);
    float w = avail - labelW - ImGui::GetStyle().ItemSpacing.x;
    if (w < 90.f) w = 90.f;
    ImGui::SetNextItemWidth(w);
    ImGui::PushID(label);
    bool r = ImGui::Combo("##cb", v, items, count);
    ImGui::PopID();
    return r;
}

// ── Key picker ─────────────────────────────────────────────────────────────
inline bool NyxKeyPicker(const char* id, int* vk, const char* (*vkNameFn)(int),
                         const NyxPalette* p = nullptr)
{
    if (!NyxMatches(id)) return false;
    static const char* s_capturing = nullptr;
    static bool s_armed = false;
    if ((GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) && s_capturing == id)
        s_capturing = nullptr;
    bool changed = false;
    bool capturing = (s_capturing == id);

    char buf[48];
    if (capturing)
        std::snprintf(buf, sizeof(buf), "[ ... ]");
    else
        std::snprintf(buf, sizeof(buf), "[ %s ]", *vk == 0 ? "NONE" : vkNameFn(*vk));

    if (capturing && p)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, p->accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p->accentHov);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, p->accentAct);
    }
    char btnId[96];
    std::snprintf(btnId, sizeof(btnId), "%s##kp_%s", buf, id);
    if (ImGui::SmallButton(btnId))
    {
        s_capturing = id;
        s_armed = false;
    }
    if (capturing)
    {
        if (p) ImGui::PopStyleColor(3);
        if (!s_armed)
        {
            bool anyDown = false;
            for (int k = VK_LBUTTON; k <= VK_RBUTTON; ++k)
                if (GetAsyncKeyState(k) & 0x8000) { anyDown = true; break; }
            if (!anyDown && !(GetAsyncKeyState(VK_XBUTTON1) & 0x8000) &&
                !(GetAsyncKeyState(VK_XBUTTON2) & 0x8000))
                s_armed = true;
        }
        else
        {
            static bool prevDown[256] = {};
            for (int k = 1; k < 256; ++k)
            {
                bool down = (GetAsyncKeyState(k) & 0x8000) != 0;
                bool edge = down && !prevDown[k];
                prevDown[k] = down;
                if (!edge) continue;
                if (k == VK_LBUTTON || k == VK_RBUTTON) continue;
                if (k == VK_ESCAPE) { s_capturing = nullptr; }
                else if (k == VK_DELETE || k == VK_BACK) { *vk = 0; s_capturing = nullptr; changed = true; }
                else { *vk = k; s_capturing = nullptr; changed = true; }
                break;
            }
            if (changed) g_nyxJustRebound = true;
        }
        if (ImGui::IsItemHovered() && !s_capturing)
            ImGui::SetTooltip("Click, then press a key\nEsc = cancel · Del = clear");
    }
    else if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Click, then press a key\nEsc = cancel · Del = clear");
    }
    return changed;
}

// ── Key row: label left, picker fills the rest ─────────────────────────────
inline bool NyxKeyRow(const char* label, const char* id, int* vk,
                      const char* (*vkNameFn)(int), const NyxPalette& p)
{
    if (!NyxMatches(label)) return false;
    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    float avail = ImGui::GetContentRegionAvail().x;
    const float labelW = NyxLabelW(disp);
    NyxRowLabel(disp, labelW);
    float w = avail - labelW - ImGui::GetStyle().ItemSpacing.x;
    if (w < 90.f) w = 90.f;
    ImGui::SetNextItemWidth(w);
    bool r = NyxKeyPicker(id, vk, vkNameFn, &p);
    return r;
}

// ── Button ─────────────────────────────────────────────────────────────────
inline bool NyxButton(const char* label, ImVec2 sz = { 0, 0 }, bool danger = false,
                      const NyxPalette* p = nullptr)
{
    if (sz.x == 0) sz.x = ImGui::GetContentRegionAvail().x;
    if (sz.y == 0) sz.y = ImGui::GetFrameHeight() + 4.f;
    if (danger && p)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, { p->red.x, p->red.y, p->red.z, 0.75f });
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p->red);
        bool r = ImGui::Button(label, sz);
        ImGui::PopStyleColor(2);
        return r;
    }
    return ImGui::Button(label, sz);
}
