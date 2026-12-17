#pragma once
#include "imgui.h"
#include "imgui_internal.h"
#include "ui_theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <span>

namespace nyx::ui
{
struct Shortcut
{
    const char* name;
    int key;
    const char* mode;
    bool active;
    bool enabled;

    bool Show(bool activeOnly) const
    {
        return enabled && key > 0 && key < 256 && (!activeOnly || active);
    }
};

inline float Travel(float screen, float size)
{
    return std::max(0.f, screen - size - 20.f);
}

inline float ToScreen(float fraction, float screen, float size)
{
    const float margin = std::clamp((screen - size) * 0.5f, 0.f, 10.f);
    return margin + std::round(std::clamp(fraction, 0.f, 1.f) * Travel(screen, size));
}

inline float FromScreen(float pixel, float screen, float size)
{
    const float travel = Travel(screen, size);
    return travel > 0.f ? std::clamp((pixel - 10.f) / travel, 0.f, 1.f) : 0.f;
}

struct BindPanel
{
    ImVec2 grab{};

    // This panel only renders the caller's snapshot. It never polls or binds keys.
    void Draw(const NyxPalette& p, std::span<const Shortcut> rows, const char* (*keyName)(int),
              bool menuOpen, bool activeOnly, bool& locked, float& x, float& y)
    {
        if (menuOpen && locked) return;
        const auto screen = ImGui::GetIO().DisplaySize;
        if (screen.x < 1.f || screen.y < 1.f) return;

        const float line = ImGui::GetTextLineHeight();
        const float pad = 12.f;
        const float header = line + 17.f;
        const float rowH = line + 9.f;
        float nameW = 0, keyW = 0, modeW = 0;
        int total = 0, active = 0;
        for (const auto& row : rows)
        {
            if (!row.Show(false)) continue;
            // Keep the width stable as the active set changes.
            nameW = std::max(nameW, ImGui::CalcTextSize(row.name).x);
            keyW = std::max(keyW, ImGui::CalcTextSize(keyName(row.key)).x);
            modeW = std::max(modeW, ImGui::CalcTextSize(row.mode).x);
            active += row.active;
            ++total;
        }
        const int shown = activeOnly ? active : total;
        const float width = std::min(screen.x, std::max(line * 15.f,
            nameW + keyW + modeW + ImGui::CalcTextSize("OFF").x + pad * 6.f));
        const float height = std::min(screen.y, header + rowH * std::max(1, shown) + 10.f);
        ImGui::SetNextWindowPos({ToScreen(x, screen.x, width), ToScreen(y, screen.y, height)});
        ImGui::SetNextWindowSize({width, height});
        ImGui::SetNextWindowBgAlpha(0.94f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, p.bg2);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
        if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("##nyx_shortcuts", nullptr, flags))
        {
            if (menuOpen && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))
                ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            auto* dl = ImGui::GetWindowDrawList();
            const auto a = ImGui::GetWindowPos();
            const float right = a.x + width - pad;
            const auto pri = ImGui::GetColorU32(p.text);
            const auto dim = ImGui::GetColorU32(p.textDim);
            const auto accent = ImGui::GetColorU32(p.accent);
            const float top = a.y + (header - line) / 2.f;
            dl->AddText({a.x + pad, top}, pri, "Keybinds");
            dl->AddLine({a.x + pad, a.y + header}, {right, a.y + header}, ImGui::GetColorU32(p.border));
            if (menuOpen)
            {
                // The lock remains accessible if the panel covers its own settings.
                const float lockW = ImGui::CalcTextSize("Lock").x + 16.f;
                ImGui::SetCursorScreenPos(a);
                ImGui::InvisibleButton("##drag", {width - lockW - pad, header});
                if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                const auto mouse = ImGui::GetMousePos();
                if (ImGui::IsItemActivated()) grab = {mouse.x - a.x, mouse.y - a.y};
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
                {
                    x = FromScreen(mouse.x - grab.x, screen.x, width);
                    y = FromScreen(mouse.y - grab.y, screen.y, height);
                }
                ImGui::SetCursorScreenPos({right - lockW, a.y + 4.f});
                if (ImGui::Button("Lock", {lockW, header - 8.f})) locked = true;
            }
            else
            {
                char count[32];
                std::snprintf(count, sizeof(count), "%d on", active);
                dl->AddText({right - ImGui::CalcTextSize(count).x, top}, accent, count);
            }
            float ty = a.y + header + 5.f + (rowH - line) * 0.5f;
            if (shown == 0)
                dl->AddText({a.x + pad, ty}, dim, total ? "No active binds" : "No keybinds set");
            for (const auto& row : rows)
            {
                if (!row.Show(activeOnly)) continue;
                const float keyX = a.x + 2 * pad + nameW;
                const char* state = row.active ? "ON" : "OFF";
                dl->AddText({a.x + pad, ty}, row.active ? pri : dim, row.name);
                dl->AddText({keyX, ty}, pri, keyName(row.key));
                dl->AddText({keyX + keyW + pad, ty}, dim, row.mode);
                dl->AddText({right - ImGui::CalcTextSize(state).x, ty}, row.active ? accent : dim, state);
                ty += rowH;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
    }
};
}
