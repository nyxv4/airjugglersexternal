#pragma once
#include <Windows.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "ui_theme.h"
#include <cstring>
#include <cstdio>

// ── Section header: "LABEL ─────────────────────────" ────────────────────
inline void NyxSection(const char* label) {
    ImGui::Spacing();
    ImVec2 pos  = ImGui::GetCursorScreenPos();
    float  ww   = ImGui::GetContentRegionAvail().x;
    float  th   = ImGui::GetTextLineHeight();
    ImVec2 tsz  = ImGui::CalcTextSize(label);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 tcol  = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    ImU32 lcol  = ImGui::GetColorU32(ImGuiCol_Separator);
    dl->AddText(pos, tcol, label);
    float lx = pos.x + tsz.x + 6.f;
    float ly = pos.y + th * 0.5f;
    dl->AddLine({lx, ly}, {pos.x + ww, ly}, lcol, 1.f);
    ImGui::Dummy({ww, th + 2.f});
}

// ── Toggle (rounded capsule checkbox replacement) ─────────────────────────
// Returns true when the value changed.
inline bool NyxToggle(const char* label, bool* v, const NyxPalette& p) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;

    ImGuiContext&  g   = *GImGui;
    const ImGuiID  id  = win->GetID(label);
    const float    h   = ImGui::GetFrameHeight();          // capsule height
    const float    w   = h * 1.75f;                       // capsule width
    const float    r   = h * 0.5f;

    ImVec2 pos = ImGui::GetCursorScreenPos();
    // invisible button for interaction
    ImGui::InvisibleButton(label, {w + ImGui::GetStyle().ItemInnerSpacing.x +
                                   ImGui::CalcTextSize(label).x, h});
    bool hov     = ImGui::IsItemHovered();
    bool changed = false;
    if (ImGui::IsItemClicked()) { *v = !*v; changed = true; }

    // animation: lerp knob position
    float* anim = ImGui::GetStateStorage()->GetFloatRef(id, *v ? 1.f : 0.f);
    float  target = *v ? 1.f : 0.f;
    *anim = *anim + (target - *anim) * ImGui::GetIO().DeltaTime * 12.f;
    float t = *anim;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    // track
    ImVec4 offC = p.bg3;
    ImVec4 onC  = p.accent;
    ImVec4 trC  = { offC.x + (onC.x - offC.x) * t,
                    offC.y + (onC.y - offC.y) * t,
                    offC.z + (onC.z - offC.z) * t, 1.f };
    dl->AddRectFilled({pos.x, pos.y}, {pos.x + w, pos.y + h},
                      ImGui::ColorConvertFloat4ToU32(trC), r);
    // border
    dl->AddRect({pos.x, pos.y}, {pos.x + w, pos.y + h},
                ImGui::GetColorU32(ImGuiCol_Border), r, 0, 1.f);
    // knob
    float kx = pos.x + r + t * (w - h);
    float ky  = pos.y + r;
    dl->AddCircleFilled({kx, ky}, r - 2.5f, IM_COL32(255, 255, 255, 240));

    // label to the right
    ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x + w);
    // restore cursor Y
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - h +
                         (h - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::TextUnformatted(label);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()); // reset

    return changed;
}

// ── Thin accent slider ────────────────────────────────────────────────────
// Drop-in replacement for ImGui::SliderFloat with a thinner track.
inline bool NyxSliderFloat(const char* label, float* v,
                            float mn, float mx, const char* fmt = "%.2f") {
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize,   8.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,  ImVec2(4.f, 2.f));
    bool r = ImGui::SliderFloat(label, v, mn, mx, fmt);
    ImGui::PopStyleVar(2);
    return r;
}
inline bool NyxSliderInt(const char* label, int* v, int mn, int mx) {
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize,  8.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.f, 2.f));
    bool r = ImGui::SliderInt(label, v, mn, mx);
    ImGui::PopStyleVar(2);
    return r;
}

// ── Key picker button "[ X ]" ─────────────────────────────────────────────
// Shows a small button with the current key name. Click → enter capture
// mode; next key pressed becomes the new binding.
// Returns true if the value changed.
inline bool NyxKeyPicker(const char* id, int* vk, const char* vkNameFn(int)) {
    static const char* s_capturing = nullptr;
    bool changed = false;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "[ %s ]##kp_%s", vkNameFn(*vk), id);
    bool capturing = (s_capturing == id);
    if (capturing) {
        ImGui::PushStyleColor(ImGuiCol_Button,        {0.9f,0.4f,0.1f,1.f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {1.0f,0.5f,0.2f,1.f});
        std::snprintf(buf, sizeof(buf), "[ ... ]##kp_%s", id);
    }
    if (ImGui::SmallButton(buf)) s_capturing = id;
    if (capturing) {
        ImGui::PopStyleColor(2);
        for (int k = 1; k < 256; ++k) {
            if (k == VK_LBUTTON || k == VK_RBUTTON) continue;
            if (GetAsyncKeyState(k) & 0x8000) {
                *vk = k; s_capturing = nullptr; changed = true; break;
            }
        }
    }
    return changed;
}

// ── Accent-colored inline dot indicator ──────────────────────────────────
inline void NyxDot(ImU32 col) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float  r = ImGui::GetTextLineHeight() * 0.35f;
    ImGui::GetWindowDrawList()->AddCircleFilled(
        {p.x + r, p.y + ImGui::GetTextLineHeight() * 0.5f}, r, col);
    ImGui::Dummy({r * 2.f + 4.f, ImGui::GetTextLineHeight()});
    ImGui::SameLine(0, 0);
}

// ── Full-width styled button ──────────────────────────────────────────────
inline bool NyxButton(const char* label, ImVec2 sz = {0, 0}) {
    if (sz.x == 0) sz.x = ImGui::GetContentRegionAvail().x;
    if (sz.y == 0) sz.y = ImGui::GetFrameHeight() + 4.f;
    return ImGui::Button(label, sz);
}
