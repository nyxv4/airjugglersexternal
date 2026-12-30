// Headless ImGui regression tests. From the repo root in an x64 VS command prompt:
// if not exist build\min-ui mkdir build\min-ui
// cl /nologo /std:c++20 /utf-8 /EHsc /UNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Iinclude /Iext\imgui /Fo:build\min-ui\ /Fe:build\min-ui\tests.exe tools\min_ui_tests.cpp src\menu\settings.cpp ext\imgui\imgui.cpp ext\imgui\imgui_draw.cpp ext\imgui\imgui_tables.cpp ext\imgui\imgui_widgets.cpp
// build\min-ui\tests.exe
#include "ui_min_menu.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#ifdef NDEBUG
#error These tests require assertions. Compile with /UNDEBUG.
#endif

ImFont* g_nyxFontBold = nullptr;
using namespace nyx::minui;
namespace fs = std::filesystem;

static void testProfiles()
{
    // Never use the application's profile directory or the default profile.
    const fs::path dir = fs::current_path() / ("nyx-min-ui-test-" + std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(dir));
    const auto path = dir / "test.cfg";
    std::ofstream(path) << "ka_swingrange=16\nka_attackrange=12.5\nkillaura_key=75\n";
    g_cfg.kaFreshAim = g_cfg.kaRateLimit = true;
    g_cfg.kaTargetPlayers = false;
    assert(config::Load(path));
    assert(g_cfg.uiLayout == 1 && g_cfg.kaSwingRange == 16 && g_cfg.kaAttackRange == 12.5f);
    assert(g_cfg.kaTargetPlayers && !g_cfg.kaFreshAim && !g_cfg.kaRateLimit);
    assert(g_cfg.kaSwingLimit == 0 && g_cfg.kaAttackDelay == 0 && g_cfg.kaClicksPerTen == 35);

    g_cfg.uiLayout = 0;
    g_cfg.kaSwingLimit = 10;
    g_cfg.kaAttackDelay = .125f;
    g_cfg.kaFreshAim = g_cfg.kaRateLimit = true;
    g_cfg.kaTargetPlayers = false;
    g_cfg.kaClicksPerTen = 31;
    g_cfg.aimSwordOnly = g_cfg.projectileAim = g_cfg.projectileWall = true;
    g_cfg.projectilePart = 2;
    g_cfg.projectileFov = 300;
    g_cfg.projectileMs = 120;
    g_cfg.projectileTeam = false;
    g_cfg.triggerSword = true;
    g_cfg.fastPlace = true;
    g_cfg.triggerAngle = 90;
    g_cfg.triggerRange = 10;
    g_cfg.triggerCps = 5;
    g_cfg.collectMetal = g_cfg.collectStars = g_cfg.collectBees = false;
    g_cfg.collectKey = 'F';
    g_cfg.espKitRender = g_cfg.espHitFlash = g_cfg.uiUncap = true;
    g_cfg.espDrops = g_cfg.espCrops = g_cfg.espGenerators = false;
    assert(config::Save(path));
    g_cfg = Settings{};
    assert(config::Load(path));
    assert(g_cfg.uiLayout == 0 && g_cfg.kaSwingRange == 16 && g_cfg.kaAttackRange == 12.5f);
    assert(!g_cfg.kaTargetPlayers && g_cfg.kaFreshAim && g_cfg.kaRateLimit);
    assert(g_cfg.kaSwingLimit == 10 && g_cfg.kaAttackDelay == .125f && g_cfg.kaClicksPerTen == 31);
    assert(g_cfg.aimSwordOnly && g_cfg.projectileAim && g_cfg.projectileWall && !g_cfg.projectileTeam);
    assert(g_cfg.projectilePart == 2 && g_cfg.projectileFov == 300 && g_cfg.projectileMs == 120);
    assert(g_cfg.fastPlace && !g_cfg.cvAcOn);
    assert(g_cfg.triggerSword && g_cfg.triggerAngle == 90 && g_cfg.triggerRange == 10 && g_cfg.triggerCps == 5);
    assert(!g_cfg.collectMetal && !g_cfg.collectStars && !g_cfg.collectBees && g_cfg.collectKey == 'F');
    assert(g_cfg.espKitRender && g_cfg.espHitFlash && g_cfg.uiUncap);
    assert(!g_cfg.espDrops && !g_cfg.espCrops && !g_cfg.espGenerators);

    std::ofstream(path) << "ka_swinglimit=500\nka_attackdelay=nan\nka_clicksperten=-5\n"
                           "projectile_part=99\ntrigger_cps=invalid\n";
    assert(config::Load(path));
    assert(g_cfg.kaSwingLimit == 30 && g_cfg.kaAttackDelay == 0 && g_cfg.kaClicksPerTen == 1);
    assert(g_cfg.projectilePart == 3 && g_cfg.triggerCps == Settings{}.triggerCps);
    fs::remove(path);
    fs::remove(dir);
    std::puts("PASS  legacy profile defaults, new fields and invalid values");
}

// Send events only to the current, in-memory ImGui context.
static void frame(int count = 1)
{
    for (int i = 0; i < count; ++i)
    {
        ImGui::NewFrame();
        Draw();
        ImGui::Render();
    }
}
static void mouse(float x, float y, int button = 0)
{
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    frame();
    io.AddMouseButtonEvent(button, true);
    frame();
    io.AddMouseButtonEvent(button, false);
    frame(3); // Previous-frame heights are used when laying out stacked panels.
}
static void key(ImGuiKey k)
{
    ImGui::GetIO().AddKeyEvent(k, true);
    frame();
    ImGui::GetIO().AddKeyEvent(k, false);
    frame();
}

static void testMenu()
{
    g_cfg = Settings{};
    g_cfg.menuVisible = true;
    g_cfg.aimbotEnabled = false;
    g_cfg.aimbotKey = 'V';
    auto& io = ImGui::GetIO();
    auto& state = shell::layout();
    auto& combat = state.panels[shell::index(Category::Combat)];
    auto& blatant = state.panels[shell::index(Category::Blatant)];
    frame(4);
    assert(controlScale == 1 && combat.content == 9 * 40 && blatant.content == 8 * 40);

    const float x = combat.origin.x, y = combat.origin.y + 37;
    mouse(x + 64, y + 20);
    assert(g_cfg.aimbotEnabled && combat.content == 360);
    mouse(x + 64, y + 20, ImGuiMouseButton_Right);
    assert(g_cfg.aimbotEnabled && combat.content > 360);
    mouse(x + 110, y + 40 + 38);
    assert(g_cfg.aimbotRange == 103 && g_cfg.aimbotRangeCheck);
    mouse(x + 200, y + 20);
    assert(g_cfg.aimbotEnabled && combat.content == 360);

    mouse(x + 173, y + 20);
    key(ImGuiKey_J);
    assert(g_cfg.aimbotKey == 'J' && g_nyxJustRebound);
    mouse(x + 173, y + 20);
    key(ImGuiKey_Escape);
    assert(g_cfg.aimbotKey == 'J');
    mouse(x + 173, y + 20);
    key(ImGuiKey_Delete);
    assert(!g_cfg.aimbotKey && g_cfg.aimbotEnabled);

    const float kx = blatant.origin.x, ky = blatant.origin.y + 37 + 4 * 40;
    mouse(kx + 70, ky + 20, ImGuiMouseButton_Right);
    assert(!g_cfg.killauraEnabled && blatant.content > 8 * 40);
    mouse(kx + 41, ky + 40 + 4 * 50 + 38);
    assert(g_cfg.kaAttackDelay == .25f);
    mouse(kx + 200, ky + 20);
    assert(blatant.content == 8 * 40);
    std::puts("PASS  independent toggle, row expansion, sliders and key capture");

    mouse(900, 60);
    io.AddInputCharactersUTF8("aImAsSiSt");
    frame(4);
    assert(NyxSearchActive() && combat.content == 40 && blatant.content == 0);
    mouse(1053, 60);
    assert(!NyxSearchActive() && combat.content == 360 && blatant.content == 320);
    mouse(65, 150);
    assert(!combat.shown);
    mouse(65, 150);
    assert(combat.shown);
    io.AddMousePosEvent(x + 70, y - 17);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(x + 140, y + 32);
    frame(2);
    io.AddMouseButtonEvent(0, false);
    frame(2);
    assert(combat.moved && combat.origin.x != x);
    mouse(212, 112, ImGuiMouseButton_Right);
    assert(!combat.moved && combat.origin.x == x && combat.origin.y == y - 37);
    io.DisplaySize = {1280, 720};
    frame(4);
    assert(controlScale < 1.f);
    for (const char* name : shell::names)
    {
        ImGuiWindow* win = ImGui::FindWindowByName((std::string("##min_") + name).c_str());
        assert(win && win->Pos.x >= 0 && win->Pos.y >= 0);
        assert(win->Pos.x + win->Size.x <= io.DisplaySize.x);
        assert(win->Pos.y + win->Size.y <= io.DisplaySize.y);
    }
    std::puts("PASS  mixed-case search, clear, hide, drag, reset and resize");
}

int main()
{
    testProfiles();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.DisplaySize = {1918, 1078};
    io.Fonts->Build();
    testMenu();
    ImGui::DestroyContext();
}
