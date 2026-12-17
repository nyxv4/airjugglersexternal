#pragma once
#include "imgui.h"
#include "imgui_internal.h"
#include "ui_preferences.h"
#include "ui_theme.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace nyx::ui
{
inline constexpr ImVec4 NyxPalette::* surfaces[] = {
    &NyxPalette::bg, &NyxPalette::bg2, &NyxPalette::bg3, &NyxPalette::header,
    &NyxPalette::border, &NyxPalette::text, &NyxPalette::textDim
};
static_assert(std::size(surfaces) == std::size(roles));

inline void ApplyColors(NyxPalette& p, const Colors& colors)
{
    for (size_t i = 0; i < colors.size(); ++i)
    {
        const auto& t = colors[i];
        if (t.enabled) p.*surfaces[i] = {t.rgb[0], t.rgb[1], t.rgb[2], 1.f};
    }
}

inline void EditColors(const NyxPalette& p, Colors& colors)
{
    if (!ImGui::CollapsingHeader("Interface colors")) return;
    ImGui::TextWrapped("Edits follow your selected theme. Reset a color to use the theme default.");
    if (ImGui::Button("Reset all interface colors")) colors = {};
    for (size_t i = 0; i < colors.size(); ++i)
    {
        ImGui::PushID(roles[i].key);
        auto& tint = colors[i];
        auto c = p.*surfaces[i];
        if (ImGui::ColorEdit3(roles[i].label, &c.x, ImGuiColorEditFlags_NoInputs))
            tint = {true, {c.x, c.y, c.z}};
        if (tint.enabled)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset")) tint = {};
        }
        ImGui::PopID();
    }
}

struct Note
{
    const char* tab;
    const char* title;
    const char* lines[3];
};

// Standalone builds have no dependency on a checkout or a network connection.
inline constexpr Note history[] = {
    {"Latest", "What's new in NYX", {
        "Unlock the keybind panel in Config, drag its header, then click Lock. Save your config to keep the new position.",
        "Show only active shortcuts or see each key, mode and status.",
        "Adjust menu colors, fading and particles. Both Matcha themes now reload correctly."}},
    {"v58", "Opening the menu", {
        "Open the menu before joining a game with Right Shift or Insert.",
        "The version check now recognizes the installed release."}},
    {"v57", "Session information", {
        "An optional info bar shows frame rate and session time.",
        "The Matcha palette adds a cream background and green accents."}},
    {"v56", "Profiles and notifications", {
        "Choose a saved profile to load on startup.",
        "A notification feed and new watermark colors joined the interface."}},
    {"v53", "Scaling and visibility", {
        "A single HUD switch controls the on-screen widgets.",
        "Menu rows adjust to font size, with long labels shortened to fit."}},
    {"v50", "Search and saved settings", {
        "Search the menu for a control or section.",
        "Load and delete profiles from the saved config list."}},
};

struct Changelog
{
    bool checked = false;
    bool visible = false;
    int selected = 0;
    static constexpr const char* revision = "menu-1";
    std::filesystem::path marker = "config/ui-changelog-seen.txt";

    void OnOpen()
    {
        if (checked) return;
        checked = true;
        std::ifstream in(marker);
        std::string seen;
        visible = !std::getline(in, seen) || seen != revision;
    }

    void Show() { selected = 0; visible = true; }

    void Dismiss()
    {
        if (!visible) return;
        visible = false;
        std::error_code error;
        std::filesystem::create_directories(marker.parent_path(), error);
        // In a read-only folder simply show the notes again next launch.
        if (!error) std::ofstream(marker) << revision << '\n';
    }

    void Draw(const NyxPalette& p, ImFont* bold = nullptr)
    {
        const float line = ImGui::GetTextLineHeight();
        const float footer = ImGui::GetFrameHeightWithSpacing() + 4.f;
        const float h = std::max(line * 3, ImGui::GetContentRegionAvail().y - footer);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 10));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, p.bg);
        if (ImGui::BeginChild("##releases", {line * 7.5f, h}, ImGuiChildFlags_AlwaysUseWindowPadding))
        {
            if (bold) ImGui::PushFont(bold);
            ImGui::TextUnformatted("Changelog");
            if (bold) ImGui::PopFont();
            ImGui::Spacing();
            for (int i = 0; i < IM_ARRAYSIZE(history); ++i)
            {
                if (ImGui::Selectable(history[i].tab, i == selected, 0, {0, line + 5})) selected = i;
                if (i == selected)
                {
                    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRectFilled({a.x, b.y - 2}, {b.x, b.y},
                                                             ImGui::GetColorU32(p.accent));
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::PushID(selected);
        if (ImGui::BeginChild("##release_body", {0, h}, ImGuiChildFlags_AlwaysUseWindowPadding))
        {
            const auto& note = history[selected];
            if (bold) ImGui::PushFont(bold);
            ImGui::TextUnformatted(note.title);
            if (bold) ImGui::PopFont();
            ImGui::Separator();
            ImGui::Spacing();
            for (auto text : note.lines)
            {
                if (!text) break;
                const auto at = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddCircleFilled({at.x + 4, at.y + line * 0.5f},
                    3.f, ImGui::GetColorU32(p.accent));
                ImGui::Dummy({8, line});
                ImGui::SameLine();
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextUnformatted(text);
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
            }
            ImGui::Separator();
            ImGui::TextWrapped("Reopen these notes from Config > View changelog.");
        }
        ImGui::EndChild();
        ImGui::PopID();
        ImGui::PopStyleVar();
        if (ImGui::Button("Got it", {line * 7.5f, 0})) Dismiss();
    }
};

struct Fade
{
    float amount = 0.f;
    float Step(bool open, bool animated, float dt)
    {
        const float step = animated ? std::clamp(dt / 0.16f, 0.f, 1.f) : 1.f;
        amount = std::clamp(amount + (open ? step : -step), 0.f, 1.f);
        return amount * amount * (3.f - 2.f * amount);
    }
};

// Standard widgets and custom draw-list primitives must fade by the same factor.
inline void FadeWindow(ImGuiWindow* window, float alpha)
{
    if (alpha >= 1.f) return;
    for (auto& v : window->DrawList->VtxBuffer)
    {
        const unsigned a = (v.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
        v.col = (v.col & ~IM_COL32_A_MASK) | (unsigned(a * alpha + 0.5f) << IM_COL32_A_SHIFT);
    }
    for (auto* child : window->DC.ChildWindows) FadeWindow(child, alpha);
}

inline void Particles(ImDrawList* dl, ImVec2 pos, float width, float height, ImVec4 color)
{
    // Leave the title and the controls at either end unobstructed.
    const float span = width - 440.f;
    if (span <= 0.f) return;
    const float time = float(std::fmod(ImGui::GetTime(), 120.0));
    for (int i = 0; i < 32; ++i)
    {
        const float u = std::fmod(i * 0.618034f + time * (1 + i % 3) / 120.f, 1.f);
        const float y = 0.5f + 0.39f * std::sin(i * 13.37f + time * IM_PI / 5.f);
        color.w = (0.14f + 0.1f * (i % 4)) * std::sin(u * IM_PI);
        dl->AddCircleFilled({pos.x + 240.f + u * span, pos.y + y * height},
                            1.f + 0.45f * (i % 3), ImGui::GetColorU32(color), 8);
    }
}
}
