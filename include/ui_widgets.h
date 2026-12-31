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

// ── Section header (vapev4 style: dim label + faint rule, no accent tick) ──
inline void NyxSection(const char* label, const NyxPalette* p = nullptr)
{
    std::snprintf(g_nyxSection, sizeof(g_nyxSection), "%s", label);
    ImGui::Dummy({ 0.f, 10.f });
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float ww = ImGui::GetContentRegionAvail().x;
    float th = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 tcol = p ? ImGui::ColorConvertFloat4ToU32(p->textDim) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
    // vape divider: white line at ~7% alpha
    ImU32 lcol = IM_COL32(255, 255, 255, 18);
    if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
    dl->AddText({ pos.x, pos.y }, tcol, label);
    if (g_nyxFontBold) ImGui::PopFont();
    ImVec2 tsz = ImGui::CalcTextSize(label);
    float ly = pos.y + th * 0.5f + 1.f;
    dl->AddLine({ pos.x + tsz.x + 10.f, ly }, { pos.x + ww, ly }, lcol, 1.f);
    ImGui::Dummy({ ww, th + 6.f });
}

// fwd decls used by the toggle's optional bind chip
inline bool NyxKeyPicker(const char* id, int* vk, const char* (*vkNameFn)(int),
                         const NyxPalette* p = nullptr);
static inline const char* NyxVkNameFallback(int vk)
{
    static char b[8]; std::snprintf(b, sizeof(b), "0x%02X", vk); return b;
}

// ── Toggle: vape module card - the whole row is the toggle; solid green
// (with Vape's vertical gradient) when on, Light(Main,0.05) card when off.
// Small capsule on the right keeps the on/off state explicit. ──────────────
inline bool NyxToggle(const char* label, bool* v, const NyxPalette& p,
                      int* bindKey = nullptr,
                      const char* (*vkNameFn)(int) = nullptr)
{
    if (!NyxMatches(label)) return false;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;

    ImGuiContext& g = *GImGui;
    const ImGuiID id = win->GetID(label);
    const float rowH = NyxRowH(30.f);
    const float lh = ImGui::GetTextLineHeight();
    const float sw = 30.f, sh = 16.f, r = sh * 0.5f;
    float avail = ImGui::GetContentRegionAvail().x;
    const bool disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;

    char disp[96];
    NyxStripId(label, disp, sizeof(disp));

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // seraph/vape flow: right-click a module card to reveal its bind chip,
    // click the chip, then press a key. chip state lives in the storage int
    // next to the toggle id so it persists while the card stays visible.
    bool bindShown = false;
    if (bindKey)
    {
        int* flag = ImGui::GetStateStorage()->GetIntRef(id + 1, 0);
        // declared here; toggled after the invisible button is processed
        bindShown = (*flag != 0);
    }

    char btnId[128];
    std::snprintf(btnId, sizeof(btnId), "##tog_%s", label);
    bool changed = ImGui::InvisibleButton(btnId, { avail, rowH });
    bool hov = ImGui::IsItemHovered();
    if (changed) *v = !*v;
    if (bindKey && ImGui::IsItemClicked(ImGuiMouseButton_Right))
    {
        int* flag = ImGui::GetStateStorage()->GetIntRef(id + 1, 0);
        *flag = !*flag;
        bindShown = (*flag != 0);
    }

    float* anim = ImGui::GetStateStorage()->GetFloatRef(id, *v ? 1.f : 0.f);
    float target = *v ? 1.f : 0.f;
    *anim += (target - *anim) * std::min(1.f, ImGui::GetIO().DeltaTime * 14.f);
    float t = *anim;
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    if (disabled) t = 0.f;

    // card: off = Light(Main,0.05) ~ bg3; on = vape green vertical gradient.
    // vape module rows are flat edge-to-edge - square corners, no radius.
    const float rad = 0.f;
    if (t > 0.01f)
    {
        ImVec4 onT = p.accent, onB = { p.accent.x * 0.72f, p.accent.y * 0.72f, p.accent.z * 0.72f, 1.f };
        ImVec4 off = p.bg3;
        ImVec4 cT = { off.x + (onT.x - off.x) * t, off.y + (onT.y - off.y) * t, off.z + (onT.z - off.z) * t, 1.f };
        ImVec4 cB = { off.x + (onB.x - off.x) * t, off.y + (onB.y - off.y) * t, off.z + (onB.z - off.z) * t, 1.f };
        dl->AddRectFilledMultiColor(pos, { pos.x + avail, pos.y + rowH },
            ImGui::ColorConvertFloat4ToU32(cT), ImGui::ColorConvertFloat4ToU32(cT),
            ImGui::ColorConvertFloat4ToU32(cB), ImGui::ColorConvertFloat4ToU32(cB));
    }
    else
    {
        ImVec4 card = p.bg3;
        if (hov && !disabled) { card.x = std::min(1.f, card.x + 0.035f); card.y = std::min(1.f, card.y + 0.035f); card.z = std::min(1.f, card.z + 0.035f); }
        dl->AddRectFilled(pos, { pos.x + avail, pos.y + rowH },
            ImGui::ColorConvertFloat4ToU32(card), rad);
    }

    // label: white on the green card, dim otherwise (vape text brightens on)
    const float chipW = (bindKey && bindShown) ? 72.f : 0.f;
    char edisp[96];
    float labelMaxW = std::max(20.f, avail - sw - 22.f - chipW);
    NyxEllipsize(disp, labelMaxW, edisp, sizeof(edisp));
    float textY = pos.y + (rowH - lh) * 0.5f;
    ImVec4 tc = { p.textDim.x + (1.f - p.textDim.x) * t,
                  p.textDim.y + (1.f - p.textDim.y) * t,
                  p.textDim.z + (1.f - p.textDim.z) * t, disabled ? 0.45f : 1.f };
    dl->PushClipRect({ pos.x, pos.y }, { pos.x + avail - sw - 14.f - chipW, pos.y + rowH }, true);
    dl->AddText({ pos.x + 10.f, textY }, ImGui::ColorConvertFloat4ToU32(tc), edisp);
    dl->PopClipRect();

    // capsule switch: white track over the green card, dark track when off
    ImVec2 swPos = { pos.x + avail - sw - 8.f, pos.y + (rowH - sh) * 0.5f };
    ImVec4 trOff = { 0.f, 0.f, 0.f, 0.35f };
    ImVec4 trOn = { 1.f, 1.f, 1.f, 0.92f };
    ImVec4 trC = { trOff.x + (trOn.x - trOff.x) * t, trOff.y + (trOn.y - trOff.y) * t,
                   trOff.z + (trOn.z - trOff.z) * t, trOff.w + (trOn.w - trOff.w) * t };
    dl->AddRectFilled(swPos, { swPos.x + sw, swPos.y + sh },
                      ImGui::ColorConvertFloat4ToU32(trC), r);
    float kx = swPos.x + r + t * (sw - sh);
    float ky = swPos.y + r;
    ImU32 knob = *v ? ImGui::ColorConvertFloat4ToU32(p.accent)
                    : IM_COL32(200, 200, 200, 240);
    dl->AddCircleFilled({ kx, ky }, r - 3.5f, knob);

    // bind chip floats left of the capsule when right-click revealed it
    if (bindKey && bindShown)
    {
        ImVec2 post = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({ pos.x + avail - sw - 8.f - chipW - 4.f,
                                    pos.y + (rowH - lh) * 0.5f - 4.f });
        ImGui::PushID(id);
        char kid[64];
        std::snprintf(kid, sizeof(kid), "cardbind_%s", label);
        if (NyxKeyPicker(kid, bindKey,
                         vkNameFn ? vkNameFn : NyxVkNameFallback, &p))
            changed = true; // callers treat 'changed' as save-worthy
        ImGui::PopID();
        ImGui::SetCursorScreenPos(post);
    }

    return changed;
}

// ── min.exe option toggle: plain row, label left, mini capsule right ───────
// used inside expanded module bodies where a full module card is too heavy
inline bool NyxOptToggle(const char* label, bool* v, const NyxPalette& p)
{
    if (!NyxMatches(label)) return false;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const float rowH = NyxRowH(20.f);
    const float lh = ImGui::GetTextLineHeight();
    const float sw = 26.f, sh = 14.f, r = sh * 0.5f;
    float avail = ImGui::GetContentRegionAvail().x;
    const bool disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;

    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    char btnId[128];
    std::snprintf(btnId, sizeof(btnId), "##opt_%s", label);
    bool changed = ImGui::InvisibleButton(btnId, { avail, rowH });
    bool hov = ImGui::IsItemHovered();
    if (changed) *v = !*v;

    if (hov && !disabled)
        dl->AddRectFilled(pos, { pos.x + avail, pos.y + rowH },
            IM_COL32(255, 255, 255, 10), 3.f);
    ImVec4 tc = { p.textDim.x + (1.f - p.textDim.x) * (*v ? 1.f : 0.6f),
                  p.textDim.y + (1.f - p.textDim.y) * (*v ? 1.f : 0.6f),
                  p.textDim.z + (1.f - p.textDim.z) * (*v ? 1.f : 0.6f),
                  disabled ? 0.45f : 1.f };
    dl->AddText({ pos.x + 4.f, pos.y + (rowH - lh) * 0.5f },
                ImGui::ColorConvertFloat4ToU32(tc), disp);

    ImVec2 swPos = { pos.x + avail - sw - 4.f, pos.y + (rowH - sh) * 0.5f };
    ImVec4 trOff = { 0.f, 0.f, 0.f, 0.4f };
    ImVec4 trOn = { 0.45f, 0.47f, 0.85f, 1.f }; // min.exe periwinkle
    ImVec4 trC = *v ? trOn : trOff;
    dl->AddRectFilled(swPos, { swPos.x + sw, swPos.y + sh },
                      ImGui::ColorConvertFloat4ToU32(trC), r);
    float kx = swPos.x + r + (*v ? (sw - sh) : 0.f);
    dl->AddCircleFilled({ kx, swPos.y + r }, r - 3.f,
                        IM_COL32(240, 240, 245, disabled ? 110 : 240));
    return changed;
}

// ── min.exe module row: the whole row is the module. Click toggles, the ⋮
// grip (or click for option-less bools) expands options inline. Right side:
// status text, key chip, grip dots. Enabled = periwinkle fill. ──────────────
struct NyxModOpts
{
    int* bindKey = nullptr;
    const char* (*vkNameFn)(int) = nullptr;
    const char* status = nullptr;   // dim text before the chip ('found', ...)
    const char* tip = nullptr;      // hover tooltip
    bool expandable = true;         // draw the ⋮ grip / allow expansion
    bool defaultExpanded = false;   // start expanded (for pure panels)
    bool* changed = nullptr;        // out: on-state or bind changed this frame
};

inline bool NyxModuleRow(const char* label, bool* on, const NyxPalette& p,
                         const NyxModOpts& o = {})
{
    const bool searching = NyxSearchActive();
    if (!NyxMatches(label) && !searching) return false;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiID id = win->GetID(label);
    const float rowH = NyxRowH(24.f);
    const float lh = ImGui::GetTextLineHeight();
    float avail = ImGui::GetContentRegionAvail().x;
    const bool disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;

    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID expId = id + 7;
    const ImGuiID bindId = id + 8;
    bool expanded = st->GetInt(expId, o.defaultExpanded ? 1 : 0) != 0;
    bool bindShown = o.bindKey && st->GetInt(bindId, 0) != 0;
    const bool showChip = o.bindKey && (*o.bindKey != 0 || bindShown);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gripW = o.expandable ? 18.f : 4.f;

    char btnId[128];
    std::snprintf(btnId, sizeof(btnId), "##mod_%s", label);
    ImGui::InvisibleButton(btnId, { avail - gripW, rowH });
    bool hov = ImGui::IsItemHovered();
    if (o.bindKey && ImGui::IsItemClicked(ImGuiMouseButton_Right))
    {
        bindShown = !bindShown;
        st->SetInt(bindId, bindShown ? 1 : 0);
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        if (on) { *on = !*on; if (o.changed) *o.changed = true; }
        else if (o.expandable)
        {
            expanded = !expanded;
            st->SetInt(expId, expanded ? 1 : 0);
        }
    }
    ImVec2 post = ImGui::GetCursorScreenPos();
    if (o.expandable)
    {
        ImGui::SetCursorScreenPos({ pos.x + avail - gripW, pos.y });
        char eid[160];
        std::snprintf(eid, sizeof(eid), "##mgrip_%s", label);
        if (ImGui::InvisibleButton(eid, { gripW, rowH }))
        {
            expanded = !expanded;
            st->SetInt(expId, expanded ? 1 : 0);
        }
        if (ImGui::IsItemHovered()) hov = true;
        ImGui::SetCursorScreenPos(post);
    }
    if (hov && o.tip) ImGui::SetTooltip("%s", o.tip);

    const bool on2 = on && *on;
    // row bg: enabled -> min.exe periwinkle, else hover tint
    if (on2)
        dl->AddRectFilled(pos, { pos.x + avail, pos.y + rowH },
                          IM_COL32(0x74, 0x78, 0xd6, 255), 3.f);
    else if (hov && !disabled)
        dl->AddRectFilled(pos, { pos.x + avail, pos.y + rowH },
                          IM_COL32(255, 255, 255, 12), 3.f);

    // name
    char disp[96];
    NyxStripId(label, disp, sizeof(disp));
    ImVec4 tc = on2 ? ImVec4(1.f, 1.f, 1.f, 1.f)
                    : ImVec4(0.78f, 0.78f, 0.80f, disabled ? 0.45f : 1.f);
    float rightW = gripW + (showChip ? 66.f : 0.f) +
                   (o.status ? ImGui::CalcTextSize(o.status).x + 6.f : 0.f);
    char edisp[96];
    NyxEllipsize(disp, std::max(20.f, avail - rightW - 12.f), edisp, sizeof(edisp));
    dl->AddText({ pos.x + 8.f, pos.y + (rowH - lh) * 0.5f },
                ImGui::ColorConvertFloat4ToU32(tc), edisp);

    // status text (dim, e.g. 'found' / 'finding' / 'swinging at x')
    if (o.status && o.status[0])
    {
        ImVec2 ss = ImGui::CalcTextSize(o.status);
        dl->AddText({ pos.x + avail - gripW - (showChip ? 66.f : 0.f) - ss.x - 6.f,
                      pos.y + (rowH - lh) * 0.5f },
                    ImGui::ColorConvertFloat4ToU32({ 0.62f, 0.62f, 0.66f, 0.9f }),
                    o.status);
    }

    // grip: three vertical dots (min.exe ⋮)
    if (o.expandable)
    {
        float gx = pos.x + avail - gripW * 0.5f;
        float gy = pos.y + rowH * 0.5f;
        ImU32 gc = IM_COL32(190, 190, 200, expanded ? 230 : 120);
        dl->AddCircleFilled({ gx, gy - 5.f }, 1.4f, gc);
        dl->AddCircleFilled({ gx, gy }, 1.4f, gc);
        dl->AddCircleFilled({ gx, gy + 5.f }, 1.4f, gc);
    }

    // key chip (always visible once bound, like min.exe; right-click reveals
    // the capture chip when unbound)
    if (showChip)
    {
        ImGui::SetCursorScreenPos({ pos.x + avail - gripW - 64.f,
                                    pos.y + (rowH - lh) * 0.5f - 4.f });
        ImGui::PushID(id);
        char kid[160];
        std::snprintf(kid, sizeof(kid), "rowbind_%s", label);
        if (NyxKeyPicker(kid, o.bindKey,
                         o.vkNameFn ? o.vkNameFn : NyxVkNameFallback, &p))
            if (o.changed) *o.changed = true;
        ImGui::PopID();
        ImGui::SetCursorScreenPos(post);
    }

    if (expanded || searching)
        std::snprintf(g_nyxSection, sizeof(g_nyxSection), "%s", disp);
    return expanded || searching;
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

// ── Label-left slider, vapev4 style: 4px dark track, thin fill, white knob ──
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
    const float valW = ImGui::CalcTextSize(buf).x + 8.f;

    ImVec2 rowStart = NyxRowLabel(disp, labelW);
    float sliderW = avail - labelW - valW - ImGui::GetStyle().ItemSpacing.x;
    if (sliderW < 70.f) sliderW = 70.f;

    const float rowH = ImGui::GetFrameHeight();
    const float trackH = 4.f;
    const float knobR = 7.f;
    ImVec2 tp = { rowStart.x + labelW, rowStart.y + (rowH - trackH) * 0.5f };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiContext& g = *GImGui;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const ImGuiID id = win->GetID(label);
    const bool disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;

    ImGui::InvisibleButton(label, { sliderW, rowH });
    bool held = ImGui::IsItemActive();
    bool hov = ImGui::IsItemHovered();
    bool changed = false;
    if ((held || (hov && ImGui::IsMouseClicked(0))) && !disabled)
    {
        float frac = (ImGui::GetIO().MousePos.x - tp.x) / sliderW;
        frac = std::clamp(frac, 0.f, 1.f);
        float nv = mn + frac * (mx - mn);
        if (nv != *v) { *v = nv; changed = true; }
    }

    // smooth knob travel (vape tween feel)
    float norm = (mx > mn) ? (*v - mn) / (mx - mn) : 0.f;
    norm = std::clamp(norm, 0.f, 1.f);
    float* anim = ImGui::GetStateStorage()->GetFloatRef(id, norm);
    *anim += (norm - *anim) * std::min(1.f, ImGui::GetIO().DeltaTime * 18.f);
    float at = std::clamp(*anim, 0.f, 1.f);

    ImU32 track = ImGui::ColorConvertFloat4ToU32({ 0.f, 0.f, 0.f, 0.45f });
    ImU32 fill = ImGui::GetColorU32(disabled ? ImGuiCol_TextDisabled : ImGuiCol_CheckMark);
    dl->AddRectFilled(tp, { tp.x + sliderW, tp.y + trackH }, track, 2.f);
    float fillW = sliderW * at;
    if (fillW > 0.5f)
        dl->AddRectFilled(tp, { tp.x + fillW, tp.y + trackH }, fill, 2.f);
    float kx = tp.x + fillW;
    dl->AddCircleFilled({ kx, tp.y + trackH * 0.5f },
        held ? knobR + 1.f : knobR,
        IM_COL32(255, 255, 255, disabled ? 110 : 235));

    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(buf);
    return changed;
}

// ── Label-left combo (vapev4: dark field, dim text) ────────────────────────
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
    ImGui::PushStyleColor(ImGuiCol_FrameBg, { 0.f, 0.f, 0.f, 0.35f });
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, { 0.f, 0.f, 0.f, 0.5f });
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    bool r = ImGui::Combo("##cb", v, items, count);
    ImGui::PopStyleColor(3);
    ImGui::PopID();
    return r;
}

// ── Key picker ─────────────────────────────────────────────────────────────
inline bool NyxKeyPicker(const char* id, int* vk, const char* (*vkNameFn)(int),
                         const NyxPalette* p)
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

    // vape bind chip: white@8% rect, dim text; green while capturing
    if (p)
    {
        ImVec4 chip = { 1.f, 1.f, 1.f, 0.08f };
        ImVec4 chipHov = { 1.f, 1.f, 1.f, 0.14f };
        if (capturing) { chip = p->accent; chipHov = p->accentHov; }
        ImGui::PushStyleColor(ImGuiCol_Button, chip);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, chipHov);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, chip);
        ImGui::PushStyleColor(ImGuiCol_Text, capturing ? ImVec4(1, 1, 1, 1)
            : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    char btnId[96];
    std::snprintf(btnId, sizeof(btnId), "%s##kp_%s", buf, id);
    bool pressed = ImGui::SmallButton(btnId);
    if (p) ImGui::PopStyleColor(4);
    if (pressed)
    {
        s_capturing = id;
        s_armed = false;
    }
    if (capturing)
    {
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

// ── Button (vapev4: Light(Main,0.05) bg, Light(Main,0.0875) hover) ─────────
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
    if (p)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, p->bg3);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, p->headerHov);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, p->bg3);
    }
    bool r = ImGui::Button(label, sz);
    if (p) ImGui::PopStyleColor(3);
    return r;
}
