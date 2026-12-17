// Standalone ImGui tests. No game, renderer, network or overlay host is used.
#include "settings.h"
#include "ui_panels.h"
#include "ui_bind_panel.h"
#include <cassert>
#include <cstdio>

using namespace nyx::ui;
namespace fs = std::filesystem;

static void TestSettings()
{
    for (int theme = 0; theme < 10; ++theme)
    {
        g_cfg.uiTheme = theme;
        g_cfg.uiColors[0] = ParseTint("0.25 0.50 0.75");
        g_cfg.uiFade = g_cfg.keybindLocked = false;
        g_cfg.uiParticles = g_cfg.keybindActiveOnly = true;
        g_cfg.keybindX = 0.25f;
        g_cfg.keybindY = 0.75f;
        assert(config::Save("profile.cfg"));
        g_cfg = Settings{};
        assert(config::Load("profile.cfg"));
        assert(g_cfg.uiTheme == theme);
        assert(!g_cfg.uiFade && !g_cfg.keybindLocked);
        assert(g_cfg.uiParticles && g_cfg.keybindActiveOnly);
        assert(g_cfg.keybindX == 0.25f && g_cfg.keybindY == 0.75f);
        auto p = GetPalette(theme);
        const auto text = p.text;
        ApplyColors(p, g_cfg.uiColors);
        assert(p.bg.x == 0.25f && p.bg.y == 0.50f && p.bg.z == 0.75f);
        assert(p.text.x == text.x && p.text.y == text.y && p.text.z == text.z);
    }
    std::ofstream("profile.cfg") << "ui_theme=8\nui_animations=0\n";
    assert(config::Load("profile.cfg"));
    assert(g_cfg.uiTheme == 8 && !g_cfg.uiAnimations);
    assert(g_cfg.uiFade && !g_cfg.uiParticles && g_cfg.uiColors == Colors{});
    assert(g_cfg.keybindLocked && !g_cfg.keybindActiveOnly && g_cfg.keybindX == 0);
    std::ofstream("profile.cfg") << "keybind_x=nan\nkeybind_y=3\nui_scale=nan\nui_opacity=inf\n"
                                << "ui_color_text=1 1 1 garbage\nui_color_window=-1 0.2 0\n";
    assert(config::Load("profile.cfg"));
    assert(g_cfg.uiColors == Colors{} && g_cfg.keybindX == 0 && g_cfg.keybindY == 0);
    assert(g_cfg.uiScale == 1.f && g_cfg.uiOpacity == 0.97f);
    assert(!ParseTint("1 2").enabled && !ParseTint("0.1 nan 0").enabled);
    assert(Position("0.25x") == 0.f);
    std::puts("PASS  ten themes, color overrides, legacy and invalid profiles");
}

static void TestChanges(const NyxPalette& p)
{
    Changelog notes;
    notes.OnOpen();
    assert(notes.visible);
    ImGui::NewFrame();
    ImGui::SetNextWindowSize({620, 350});
    ImGui::SetNextWindowPos({0, 0});
    ImGui::Begin("##test", nullptr, ImGuiWindowFlags_NoDecoration);
    auto* win = ImGui::GetCurrentWindow();
    notes.Draw(p);
    assert(win->DC.ChildWindows.Size == 2);
    const int start = win->DrawList->VtxBuffer.Size;
    Particles(win->DrawList, {0, 0}, 620, 60, p.accent);
    assert(win->DrawList->VtxBuffer.Size > start);
    ImGui::End();
    FadeWindow(win, 0.5f);
    for (auto child : win->DC.ChildWindows)
        for (auto& v : child->DrawList->VtxBuffer) assert((v.col >> IM_COL32_A_SHIFT) <= 128);
    ImGui::Render();
    assert(ImGui::GetDrawData()->TotalVtxCount > 0);
    notes.Dismiss();
    Changelog next;
    next.OnOpen();
    assert(!next.visible);
    next.Show();
    assert(next.visible && next.selected == 0);
    std::ofstream(next.marker) << "previous-release";
    Changelog update;
    update.OnOpen();
    assert(update.visible);
    Fade fade;
    assert(fade.Step(true, true, 0.08f) == 0.5f);
    assert(fade.Step(false, true, 0.08f) == 0.f);
    assert(fade.Step(true, true, 1.f) == 1.f);
    assert(fade.Step(false, false, 0.f) == 0.f);
    std::puts("PASS  changelog, read marker, particles, fade reversal and nested draw lists");
}

static void TestPanel(const NyxPalette& p)
{
    assert(ToScreen(1.f, 800, 100) == 690);
    assert(ToScreen(0.f, 800, 100) == 10);
    assert(FromScreen(-5.f, 800, 100) == 0);
    assert(FromScreen(900.f, 800, 100) == 1);
    assert(FromScreen(1.f, 100, 100) == 0);
    const Shortcut rows[] = {
        {"Menu", 1, "Toggle", false, true}, {"Preview", 2, "Hold", true, true},
        {"Cleared", 0, "Hold", false, true}, {"Hidden", 3, "Toggle", true, false}
    };
    assert(rows[0].Show(false) && !rows[0].Show(true) && rows[1].Show(true));
    assert(!rows[2].Show(false) && !rows[3].Show(true));
    auto& io = ImGui::GetIO();
    BindPanel panel;
    bool locked = false, edit = true, activeOnly = false;
    float x = 0, y = 0;
    auto frame = [&](float mx, float my, bool pressed) {
        io.AddMousePosEvent(mx, my);
        io.AddMouseButtonEvent(0, pressed);
        ImGui::NewFrame();
        panel.Draw(p, rows, [](int k) { return k == 1 ? "SHIFT" : "F1"; },
                   edit, activeOnly, locked, x, y);
        ImGui::Render();
        return ImGui::FindWindowByName("##nyx_shortcuts");
    };
    frame(40, 20, false);
    frame(40, 20, true);
    frame(250, 150, true);
    auto* win = frame(250, 150, false);
    assert(x > 0.f && y > 0.f && win->Pos.x == 220 && win->Pos.y == 140);
    const float lockX = win->Pos.x + win->Size.x - 28, lockY = win->Pos.y + 15;
    frame(lockX, lockY, false);
    frame(lockX, lockY, true);
    frame(lockX, lockY, false);
    assert(locked);
    frame(25, 20, false);
    assert(ImGui::GetDrawData()->TotalVtxCount == 0);
    edit = false;
    io.DisplaySize = {380, 240};
    win = frame(20, 20, false);
    const float fullHeight = win->Size.y;
    assert(win->Pos.x + win->Size.x <= io.DisplaySize.x);
    assert(win->Pos.y + win->Size.y <= io.DisplaySize.y);
    assert(win->Flags & ImGuiWindowFlags_NoMouseInputs);
    activeOnly = true;
    assert(frame(20, 20, false)->Size.y < fullHeight);
    std::puts("PASS  shortcut filtering, drag, lock, noninteractive HUD and resize");
}

int main()
{
    const auto previous = fs::current_path();
    const auto dir = fs::temp_directory_path() / ("nyx-ui-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(dir)) return 2;
    fs::current_path(dir);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {800, 600};
    io.Fonts->Build();
    const auto palette = GetPalette(5);
    ApplyNyxTheme(palette);
    TestSettings();
    TestChanges(palette);
    TestPanel(palette);
    ImGui::DestroyContext();
    fs::current_path(previous);
    fs::remove(dir / "config/ui-changelog-seen.txt");
    fs::remove(dir / "config");
    fs::remove(dir / "profile.cfg");
    fs::remove(dir);
}
