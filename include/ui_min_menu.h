#pragma once
#include "settings.h"
#include "ui_min_controls.h"
#include "ui_min_shell.h"
#include "ka_logic.h"
#include <cstdio>
#include <string>
#include <vector>

namespace nyx::minui
{
struct Runtime
{
    const char* reason = nullptr;
    const ka::Clicks* clicks = nullptr;
    bool connected = false;
    std::vector<std::string> players;
};
inline Runtime live;
inline ImFont* menuFont = nullptr;

inline bool Button(const char* name)
{
    ImGui::Indent(10 * controlScale);
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(27, 30, 48, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(47, 54, 81, 255));
    const bool pressed = ImGui::Button(name, {ImGui::GetContentRegionAvail().x - 10 * controlScale, 29 * controlScale});
    ImGui::PopStyleColor(2);
    ImGui::Unindent(10 * controlScale);
    ImGui::Dummy({0, 4 * controlScale});
    return pressed;
}

inline void Unavailable(const char* label, const char* help = nullptr)
{
    Row(label, nullptr, help, nullptr, nullptr, false);
}

inline void Bind(int& mode)
{
    static const char* const names[] = { "Hold", "Toggle", "Always on" };
    Combo("Bind mode", &mode, names, 3);
}

inline void Integer(const char* label, int& value, int lo, int hi, const char* fmt = "%.0f")
{
    float n = static_cast<float>(value);
    if (Slider(label, &n, float(lo), float(hi), fmt)) value = int(std::round(n));
}

inline void KillAura()
{
    auto& c = g_cfg;
    Slider("Attack range", &c.kaAttackRange, 1, 30, "%.2f studs");
    Slider("Target range", &c.kaSwingRange, 1, 30, "%.0f studs");
    Slider("Swing range", &c.kaSwingLimit, 0, 30, "%.0f studs");
    Slider("Angle", &c.kaMaxAngle, 1, 360, "%.0f degrees");
    Slider("Attack speed", &c.kaAttackDelay, 0, 2, "%.2f s");
    Integer("Max targets", c.kaMaxTargets, 1, 10);
    Slider("Air hit chance", &c.kaAirHitChance, 0, 100, "%.0f %%");
    static const char* const targets[] = { "Distance", "Health" };
    Combo("Target mode", &c.kaTargetMode, targets, 2);
    Switch("Require left mouse", &c.kaRequireMouse);
    bool swingOnly = c.kaSwingMode == 1;
    if (Switch("Swing only", &swingOnly)) c.kaSwingMode = swingOnly ? 1 : 0;
    bool noSwing = c.kaSwingMode == 2;
    if (Switch("No swing", &noSwing)) c.kaSwingMode = noSwing ? 2 : 0;
    Switch("High hitreg", &c.kaFreshAim);
    Switch("Limit to items", &c.kaLimitToItems);
    Switch("Wall check", &c.killauraWallCheck);
    Switch("Target players", &c.kaTargetPlayers);
    Switch("Target NPCs", &c.kaTargetNpcs);
    Switch("Team check", &c.killauraTeamCheck);
    if (!c.kaTargetPlayers && !c.kaTargetNpcs) Note("Select players or NPCs.");
    if (c.kaSwingRange < c.kaAttackRange) Note("The shorter target range limits detection.");
    if (Button("Sync to default ranges"))
    {
        c.kaSwingRange = c.kaAttackRange = 13.f;
        c.kaSwingLimit = 0;
    }
    Note(!c.killauraEnabled ? "Disabled" : !live.connected ? "Waiting for game" :
         live.reason && *live.reason ? live.reason : "Close the menu to resume");
    if (live.clicks)
    {
        char buf[120];
        const auto& h = *live.clicks;
        std::snprintf(buf, sizeof buf, "Input: %llu sent | %llu failed\n10s: %zu clicks | %llu ms",
            h.sent, h.failed, h.recent.size(), h.delay);
        Note(buf);
    }
    Bind(c.killauraMode);
    if (c.killauraMode != 2 && !c.killauraKey) Note("Bind a key or choose Always on.");
    Rule("External input");
    Switch("Auto aim", &c.killauraAutoAim);
    Switch("Health check", &c.killauraHealthCheck);
    Switch("Face target", &c.kaFaceTarget);
    if (Slider("CPS min", &c.kaCpsMin, 1, 20)) c.kaCpsMax = std::max(c.kaCpsMin, c.kaCpsMax);
    if (Slider("CPS max", &c.kaCpsMax, 1, 20)) c.kaCpsMin = std::min(c.kaCpsMin, c.kaCpsMax);
    Note("Zero swing range uses attack range. Zero attack delay uses CPS. High hitreg requires a fresh target sample.");
}

inline void Combat()
{
    auto& c = g_cfg;
    if (Row("AimAssist", &c.aimbotEnabled, "Moves your aim onto a nearby target.", &c.aimbotKey))
    {
        ImGui::PushID("aim");
        if (Slider("Range", &c.aimbotRange, 5, 200, "%.0f studs")) c.aimbotRangeCheck = true;
        float smooth = c.aimbotSmoothing ? 100.f * (1.f - c.aimbotSmoothX) : 0.f;
        if (Slider("Smoothness", &smooth, 0, 99))
        {
            c.aimbotSmoothing = true;
            c.aimbotSmoothX = c.aimbotSmoothY = 1.f - smooth / 100.f;
        }
        Slider("Sensitivity", &c.aimbotSpeed, .1f, 5, "%.1f x");
        if (Slider("FOV", &c.aimbotFov, 10, 500, "%.0f px")) c.aimbotUseFov = true;
        Switch("Wall check", &c.aimbotWallCheck);
        Switch("Sword check", &c.aimSwordOnly);
        Switch("Team check", &c.aimbotTeamCheck);
        if (Switch("Show FOV circle", &c.aimbotDrawFov) && c.aimbotDrawFov) c.aimbotUseFov = true;
        Rule("Shake");
        float shake = c.aimbotShake ? c.aimbotShakeX : 0.f;
        if (Slider("Shake amount", &shake, 0, 10, "%.1f px"))
        {
            c.aimbotShake = shake > 0;
            c.aimbotShakeX = c.aimbotShakeY = shake;
        }
        Slider("Shake speed", &c.aimbotShakeSpeed, .1f, 4, "%.1f x");
        Bind(c.aimbotMode);
        ImGui::PopID();
    }
    if (Row("HitFix", &c.hitfixEnabled, "Controls the existing manual swing correction.", nullptr,
            c.hitfixEnabled && live.connected ? "ready" : nullptr))
    {
        Slider("Freeze", &c.hitfixMs, 40, 250, "%.0f ms");
        Slider("Target burst", &c.hitfixMult, 1, 5, "%.1f x");
    }
    if (Row("Hitboxes", &c.hitboxEnabled, "Configure size and bounds display.", &c.hitboxKey))
    {
        ImGui::PushID("boxes");
        if (Slider("Size X", &c.hitboxCvX, 0, 20, "%.1f")) c.hitboxCv = true;
        if (Slider("Size Y", &c.hitboxCvY, 0, 20, "%.1f")) c.hitboxCv = true;
        if (Slider("Size Z", &c.hitboxCvZ, 0, 20, "%.1f")) c.hitboxCv = true;
        Switch("Custom size", &c.hitboxCv);
        Switch("Show hitbox", &c.espHitbox);
        Bind(c.hitboxMode);
        ImGui::PopID();
    }
    if (Row("HitregAdjuster", &c.kaRateLimit, "Cap KillAura clicks over a rolling ten-second window. This cannot change server limits."))
    {
        Integer("Clicks per 10s", c.kaClicksPerTen, 1, 200, "%.0f clicks");
        Note("Limits local clicks. Damage is decided by the game.");
    }
    if (Row("ProjectileAim", &c.projectileAim, "Use a separate mouse aim profile with a ranged weapon."))
    {
        ImGui::PushID("projectile");
        Slider("FOV", &c.projectileFov, 10, 1000, "%.0f px");
        static const char* const parts[] = {"Head", "Torso", "Root", "Closest"};
        Combo("Aim at", &c.projectilePart, parts, 4);
        Switch("Team check", &c.projectileTeam);
        Switch("Wall check", &c.projectileWall);
        Slider("Ping compensation", &c.projectileMs, 0, 300, "%.0f ms");
        Note("Uses AimAssist's bind and smoothing.");
        ImGui::PopID();
    }
    Unavailable("Reach", "Native reach requires a game integration unavailable in Nyx.");
    Unavailable("SilentAim", "This external only supports visible mouse aiming.");
    if (Row("Triggerbot", &c.triggerAssist, "Click when the crosshair is on an enemy."))
    {
        ImGui::PushID("trigger");
        Slider("FOV", &c.triggerAngle, 1, 360, "%.0f degrees");
        Slider("Range", &c.triggerRange, 0, 60, "%.0f studs");
        Slider("CPS", &c.triggerCps, 1, 20);
        Switch("Sword check", &c.triggerSword);
        Switch("Wall check", &c.triggerWall);
        Note("Zero range removes the distance filter.");
        ImGui::PopID();
    }
    if (Row("Velocity", &c.cvVelOn, "Set horizontal and vertical percentages."))
    {
        Slider("Horizontal", &c.cvVelH, 0, 100, "%.0f %%");
        Slider("Vertical", &c.cvVelV, 0, 100, "%.0f %%");
        Slider("Chance", &c.cvVelChance, 0, 100, "%.0f %%");
    }
}

inline void Blatant()
{
    auto& c = g_cfg;
    if (Row("AntiFling", &c.antiFlingOn, "Configure the existing speed guard."))
        Slider("Max speed", &c.antiFlingVel, 20, 500);
    if (Row("Fling", &c.mxFling, "Configure the existing rotation power."))
        Slider("Power", &c.mxFlingPower, 1, 500);
    if (Row("Fly", &c.flyOn, "Hold the key - WASD + Space/Shift. Capped at 23 studs in BedWars.", &c.flyKey))
        Slider("Fly speed", &c.flySpeed, 5, 200);
    if (Row("Freecam", &c.mxFreecam, "Move the camera independently.", &c.mxFreecamKey))
    {
        ImGui::PushID("freecam");
        Slider("Speed", &c.mxFreecamSpeed, 1, 150, "%.0f studs/s");
        Bind(c.mxFreecamMode);
        ImGui::PopID();
    }
    const char* kaTip = c.killauraEnabled && live.connected && live.reason && *live.reason ?
        live.reason : "Track and click an eligible target. Open for input status.";
    if (Row("KillAura", &c.killauraEnabled, kaTip, &c.killauraKey))
    {
        ImGui::PushID("ka");
        KillAura();
        ImGui::PopID();
    }
    if (Row("Noclip", &c.noclipOn, "Configure the Noclip key.", &c.noclipKey))
    {
        ImGui::PushID("noclip");
        Bind(c.noclipMode);
        ImGui::PopID();
    }
    if (Row("Spinbot", &c.spinOn, "Set the rotation speed.", &c.spinKey))
        Slider("Spin speed", &c.spinSpeed, 1, 2000, "%.0f deg/s");
    if (Row("WalkSpeed", &c.moveSpeedOn, "CFrame-stepped speed; capped at 23 studs in BedWars."))
        Slider("Walk speed", &c.moveSpeed, 16, 100, "%.0f studs/s");
}

inline void World()
{
    auto& c = g_cfg;
    if (Row("AutoCollect", &c.mxAutoCollect, "Press the selected prompt key near matching items."))
    {
        static const char* const keys[] = { "E", "F", "R", "Q" };
        int k = c.collectKey == 'F' ? 1 : c.collectKey == 'R' ? 2 : c.collectKey == 'Q' ? 3 : 0;
        if (Combo("Prompt key", &k, keys, 4)) c.collectKey = keys[k][0];
        Switch("Metals", &c.collectMetal);
        Switch("Bees", &c.collectBees);
        Switch("Stars", &c.collectStars);
    }
    Unavailable("BedPatcher");
    Unavailable("BreakRange");
    Unavailable("Extenders", "The external cannot change the game's interaction distances.");
    Unavailable("FastBreak");
    Unavailable("FastConsume");
    if (Row("FastPlace", &c.fastPlace, "Repeat right-clicks while held, using the block CPS range."))
    {
        if (Slider("CPS min", &c.cvAcBlockMin, 1, 20)) c.cvAcBlockMax = std::max(c.cvAcBlockMax, c.cvAcBlockMin);
        if (Slider("CPS max", &c.cvAcBlockMax, 1, 20)) c.cvAcBlockMin = std::min(c.cvAcBlockMin, c.cvAcBlockMax);
    }
    Unavailable("NoSlowdown");
    Unavailable("PhaseMine");
    Unavailable("PickupRange");
    Unavailable("PlaceInsidePlayers");
    Unavailable("PlaceRange");
}

inline void Utility()
{
    auto& c = g_cfg;
    Unavailable("AutoBank");
    Unavailable("AutoBuy");
    Unavailable("AutoFish");
    Unavailable("AutoKit");
    Unavailable("AutoMushroom");
    Unavailable("AutoTool");
    if (Row("BedAlarm", &c.mxBedAlarm, "Notify when an enemy approaches your bed."))
        Slider("Radius", &c.mxBedAlarmRadius, 5, 100, "%.0f studs");
    Unavailable("ChestSteal");
    if (Row("Counter", &c.mxCounter, "Show counts of scanned objects."))
        Switch("Object ESP", &c.objEsp);
    Unavailable("DeviceSpoofer", "Device identity is unchanged.");
    Unavailable("GetMatchHistory", "No match history service is connected.");
    if (Row("Spectate", nullptr, "Choose a tracked player."))
    {
        std::vector<const char*> names{"Off"};
        for (const auto& n : live.players) names.push_back(n.c_str());
        int idx = std::clamp(c.mxSpectate + 1, 0, int(names.size()) - 1);
        if (Combo("Player", &idx, names.data(), int(names.size()))) c.mxSpectate = idx - 1;
        if (names.size() == 1) Note("No tracked players.");
    }
    if (Row("SpiesAndAlerts", nullptr, "Choose which alerts to show."))
    {
        Switch("Pearl alert", &c.mxPearlAlert);
        Switch("Recall spy", &c.mxRecallSpy);
        Switch("Status effects", &c.mxShowAffects);
        Switch("Generator alerts", &c.mxCyclerNotify);
        Slider("Early warning", &c.mxCyclerEarly, 0, 10, "%.1f s");
    }
    Unavailable("WrenAutoBuy");
}

inline void Render()
{
    auto& c = g_cfg;
    auto object = [&](const char* label, bool& flag, const char* help) {
        bool enabled = c.objEsp && flag;
        const bool before = enabled;
        if (Row(label, &enabled, help))
        {
            ImGui::PushID(label);
            Slider("Display distance", &c.objEspDist, 10, 1000, "%.0f studs");
            ImGui::PopID();
        }
        if (before != enabled)
        {
            flag = enabled;
            if (enabled) c.objEsp = true;
        }
    };
    if (Row("BedView", &c.mxBedDefense, "Display defense blocks around each bed."))
        Switch("Team check", &c.espTeamCheck);
    object("Beds", c.cvBedEsp, "Show bed markers.");
    object("ChestESP", c.cvStorageEsp, "Show nearby storage.");
    object("CropESP", c.espCrops, "Show crop markers.");
    if (Row("DroppedLootESP", &c.espDrops, "Show dropped items when Object ESP is enabled."))
    {
        Switch("Item amounts", &c.cvItemAmount);
        Switch("Object ESP", &c.objEsp);
    }
    if (Row("FOVChanger", &c.customFov, "Change the field of view."))
        Slider("FOV", &c.fovValue, 30, 120, "%.0f degrees");
    object("GeneratorESP", c.espGenerators, "Show generators and their tiers.");
    Row("Headless", &c.mxHeadless, "Toggle the existing local Headless option.");
    Row("HitColor", &c.espHitFlash, "Flash a marker when observed health drops, from any source.");
    Row("InventoryESP", &c.mxInventoryEsp, "Show visible armor and held items.");
    if (Row("ItemESP", &c.objEsp, "Master switch for object and loot markers."))
        Slider("Distance", &c.objEspDist, 10, 1000, "%.0f studs");
    Row("KitESP", &c.espKit, "Include the kit in the name label.");
    Row("KitRender", &c.espKitRender, "Show the detected kit in a colored badge.");
    Unavailable("MiniCam");
    Row("BoxESP", &c.espBox);
    Row("NameESP", &c.espName);
    Row("HealthBar", &c.espHealth);
    Row("Snaplines", &c.espSnaplines);
    Row("ToolESP", &c.espTool);
    Row("Skeleton", &c.espSkeleton);
    Row("Radar", &c.espRadar);
    Row("Crosshair", &c.xhOn);
}

inline void SettingsPanel()
{
    auto& c = g_cfg;
    if (Row("Configs", nullptr, "Save or load a profile beside this installation."))
    {
        static char profile[64] = "nyx";
        static const char* result = nullptr;
        ImGui::Indent(10 * controlScale);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 10 * controlScale);
        if (ImGui::InputText("##profile", profile, sizeof profile)) result = nullptr;
        ImGui::Unindent(10 * controlScale);
        const auto path = config::ProfilePath(profile);
        if (Button("Save profile")) result = !path.empty() && config::Save(path) ? "Profile saved." : "Save failed.";
        if (Button("Load profile")) result = !path.empty() && config::Load(path) ? "Profile loaded." : "Load failed.";
        if (result) Note(result);
    }
    if (Row("FPSBoost", nullptr, "Control the overlay's frame budget."))
    {
        Switch("VSync", &c.vsync);
        Switch("Menu at refresh rate", &c.mxMenuRefresh);
        Integer("Overlay FPS", c.mxOverlayFps, 30, 500);
    }
    if (Row("NYX", nullptr, "External build information."))
    {
        Note(live.connected ? "Game connected" : "Waiting for game");
        Note("Locked rows are unavailable in this build.");
        Note("Insert toggles the menu. End closes Nyx.");
        Switch("BedWars only", &c.bedwarsOnly);
        Switch("Game detection", &c.gameDetect);
        Switch("Load place profiles", &c.gameAutoLoad);
    }
    if (Row("Menu", nullptr, "Appearance, controls and layout."))
    {
        if (Row("Menu key", nullptr, "Click the badge to rebind. Insert always works.", &c.menuKey))
            Note("Insert is the backup menu key.");
        Switch("Animations", &c.uiAnimations);
        Switch("Fade", &c.uiFade);
        Slider("Opacity", &c.uiOpacity, .5f, 1, "%.2f");
        Slider("Scale", &c.uiScale, .85f, 1.3f, "%.2f x");
        if (Button("Reset layout")) shell::layout() = {};
        if (Button("Classic Nyx menu")) { c.uiLayout = 0; g_nyxSearch[0] = 0; }
        Note("Right-click a row for options. Click the key badge to rebind. Ctrl+F searches.");
    }
    if (Row("Overlay", nullptr, "HUD and status indicators."))
    {
        Switch("HUD", &c.hudEnabled);
        Switch("Watermark", &c.watermark);
        Switch("Keybinds", &c.keybindList);
        Switch("Module list", &c.moduleList);
        Switch("Info bar", &c.mxInfoBar);
        Switch("Coordinates", &c.coordsHud);
    }
    Row("UncapFPS", &c.uiUncap, "Remove the overlay frame cap. VSync still applies.");
}

inline void Contents(Category cat)
{
    switch (cat)
    {
    case Category::Combat: Combat(); break;
    case Category::World: World(); break;
    case Category::Blatant: Blatant(); break;
    case Category::Render: Render(); break;
    case Category::Utility: Utility(); break;
    case Category::Settings: SettingsPanel(); break;
    case Category::Inventory:
        Unavailable("InfiniteKrystal");
        Unavailable("InstantLumen");
        break;
    }
}

inline void Draw()
{
    controlScale = FitScale(g_cfg.uiScale);
    if (menuFont) ImGui::PushFont(menuFont);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f * controlScale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {5.f * controlScale, 4.f * controlScale});
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(213, 217, 232, 255));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(27, 30, 48, 255));
    Shell(controlScale, g_cfg.uiOpacity, Contents);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    if (menuFont) ImGui::PopFont();
}
}
