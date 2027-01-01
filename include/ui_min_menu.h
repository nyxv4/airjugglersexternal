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

namespace preview
{
inline bool& On(const char* key, bool def = false)
{
    auto [it, inserted] = g_cfg.uiPreviewOn.emplace(key, def);
    return it->second;
}

inline float& Float(const char* key, float def, float lo, float hi)
{
    auto [it, inserted] = g_cfg.uiPreviewFloats.emplace(key, def);
    if (inserted || !std::isfinite(it->second)) it->second = def;
    it->second = std::clamp(it->second, lo, hi);
    return it->second;
}

inline int& Int(const std::string& key, int def, int lo = -1000000, int hi = 1000000)
{
    auto [it, inserted] = g_cfg.uiPreviewInts.emplace(key, def);
    if (inserted) it->second = def;
    it->second = std::clamp(it->second, lo, hi);
    return it->second;
}

inline void Combo(const char* label, const char* key, int def, const char* const names[], int n)
{
    int& v = Int(key, def, 0, n - 1);
    minui::Combo(label, &v, names, n);
}

inline void BindMode(const char* key)
{
    static const char* const names[] = { "Hold", "Toggle", "Always" };
    int& v = Int(std::string("mode.") + key, 1, 0, 2);
    minui::Combo("Bind mode", &v, names, 3);
}

inline bool Row(const char* label, const char* tip, const char* key = nullptr,
                int defaultKey = 0, const char* status = nullptr)
{
    int* bind = key ? &Int(std::string("key.") + key, defaultKey, 0, 255) : nullptr;
    return minui::Row(label, &On(label), tip, bind, status);
}
} // namespace preview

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
    Switch("Hitreg pacing", &c.kaHitreg);
    if (c.kaHitreg) Slider("Hit period", &c.kaHitPeriodMs, 270.f, 400.f, "%.0f ms");
    Switch("Swing blink", &c.kaBlink);
    if (c.kaBlink)
    {
        Slider("Blink step", &c.kaBlinkStep, 0.5f, 4.f, "%.1f st");
        Slider("Blink hold", &c.kaBlinkMs, 30.f, 150.f, "%.0f ms");
    }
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
            c.hitfixEnabled ? (live.connected ? "found" : "finding") : nullptr))
    {
        ImGui::PushID("hitfix");
        Slider("Freeze", &c.hitfixMs, 40, 250, "%.0f ms");
        Slider("Target burst", &c.hitfixMult, 1, 5, "%.1f x");
        ImGui::PopID();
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
    if (Row("HitregAdjuster", &c.kaRateLimit, "Cap KillAura clicks over a rolling ten-second window. This cannot change server limits.",
            nullptr, c.kaRateLimit ? (live.connected ? "found" : "finding") : nullptr))
    {
        ImGui::PushID("hitreg");
        Integer("Clicks per 10s", c.kaClicksPerTen, 1, 200, "%.0f clicks");
        Note("Limits local clicks. Damage is decided by the game.");
        ImGui::PopID();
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
    if (preview::Row("Reach", "Offline preview of melee reach settings."))
    {
        ImGui::PushID("reach");
        Slider("Distance", &preview::Float("reach.distance", 18.f, 1.f, 30.f), 1.f, 30.f, "%.1f studs");
        Switch("Include tools", &preview::On("reach.tools"));
        preview::BindMode("reach");
        ImGui::PopID();
    }
    if (preview::Row("SilentAim", "Offline preview of silent aim settings.", "silent"))
    {
        ImGui::PushID("silent");
        Switch("Auto ping", &preview::On("silent.auto_ping"));
        Slider("Ping", &preview::Float("silent.ping", 60.f, 0.f, 300.f), 0.f, 300.f, "%.0f ms");
        Slider("FOV", &preview::Float("silent.fov", 150.f, 10.f, 500.f), 10.f, 500.f, "%.0f px");
        Slider("Distance", &preview::Float("silent.distance", 200.f, 5.f, 400.f), 5.f, 400.f, "%.0f studs");
        static const char* const parts[] = {"Head", "Torso", "Root", "Closest"};
        preview::Combo("Target part", "silent.part", 3, parts, 4);
        Switch("FOV circle", &preview::On("silent.circle"));
        Color("Circle color", &preview::Float("silent.circle_hue", .63f, 0.f, 1.f));
        Slider("Circle opacity", &preview::Float("silent.circle_alpha", .75f, 0.f, 1.f), 0.f, 1.f, "%.2f");
        Switch("Snaplines", &preview::On("silent.snaplines"));
        Color("Line color", &preview::Float("silent.line_hue", .0f, 0.f, 1.f));
        preview::BindMode("silent");
        ImGui::PopID();
    }
    if (Row("Triggerbot", &c.triggerAssist, "Click when the crosshair is on an enemy.",
            &preview::Int("key.trigger", 'F', 0, 255)))
    {
        ImGui::PushID("trigger");
        Slider("FOV", &c.triggerAngle, 1, 360, "%.0f degrees");
        Slider("Range", &c.triggerRange, 0, 60, "%.0f studs");
        Slider("CPS", &c.triggerCps, 1, 20);
        Switch("Sword check", &c.triggerSword);
        Switch("Wall check", &c.triggerWall);
        preview::BindMode("trigger");
        Note("Zero range removes the distance filter.");
        ImGui::PopID();
    }
    if (Row("Velocity", &c.cvVelOn, "Set horizontal and vertical percentages."))
    {
        ImGui::PushID("velocity");
        Slider("Horizontal", &c.cvVelH, 0, 100, "%.0f %%");
        Slider("Vertical", &c.cvVelV, 0, 100, "%.0f %%");
        Slider("Chance", &c.cvVelChance, 0, 100, "%.0f %%");
        Switch("Only near targets", &c.cvVelTargeting);
        ImGui::PopID();
    }
}

inline void Blatant()
{
    auto& c = g_cfg;
    if (Row("AntiFling", &c.antiFlingOn, "Configure the existing speed guard."))
    {
        ImGui::PushID("antifling");
        Slider("Max speed", &c.antiFlingVel, 20, 500);
        ImGui::PopID();
    }
    if (Row("Fling", &c.mxFling, "Configure the existing rotation power.",
            &preview::Int("key.fling", 'R', 0, 255)))
    {
        ImGui::PushID("fling");
        Slider("Power", &c.mxFlingPower, 1, 500);
        preview::BindMode("fling");
        ImGui::PopID();
    }
    if (Row("Fly", &c.flyOn, "Hold the key - WASD + Space/Shift. Capped at 23 studs in BedWars.", &c.flyKey))
    {
        ImGui::PushID("fly");
        Slider("Fly speed", &c.flySpeed, 5, 200);
        ImGui::PopID();
    }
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
    {
        ImGui::PushID("spin");
        Slider("Spin speed", &c.spinSpeed, 1, 2000, "%.0f deg/s");
        ImGui::PopID();
    }
    if (Row("WalkSpeed", &c.moveSpeedOn, "CFrame-stepped speed; capped at 23 studs in BedWars.",
            &preview::Int("key.walkspeed", 'G', 0, 255)))
    {
        ImGui::PushID("walkspeed");
        Slider("Walk speed", &c.moveSpeed, 16, 100, "%.0f studs/s");
        preview::BindMode("walkspeed");
        ImGui::PopID();
    }
}

inline void World()
{
    auto& c = g_cfg;
    if (Row("AutoCollect", &c.mxAutoCollect, "Press the selected prompt key near matching items."))
    {
        ImGui::PushID("collect");
        static const char* const keys[] = { "E", "F", "R", "Q" };
        int k = c.collectKey == 'F' ? 1 : c.collectKey == 'R' ? 2 : c.collectKey == 'Q' ? 3 : 0;
        if (Combo("Prompt key", &k, keys, 4)) c.collectKey = keys[k][0];
        Switch("Metals", &c.collectMetal);
        Switch("Bees", &c.collectBees);
        Switch("Stars", &c.collectStars);
        ImGui::PopID();
    }
    if (preview::Row("BedPatcher", "Offline preview of bed patching options."))
    {
        ImGui::PushID("bedpatch");
        static const char* const modes[] = {"Instant", "On damage", "On break"};
        preview::Combo("Mode", "bedpatch.mode", 0, modes, 3);
        Slider("Range", &preview::Float("bedpatch.range", 18.f, 1.f, 30.f), 1.f, 30.f, "%.0f studs");
        preview::BindMode("bedpatch");
        ImGui::PopID();
    }
    if (preview::Row("BreakRange", "Break blocks from farther away.", "breakrange"))
    {
        ImGui::PushID("breakrange");
        Slider("Break distance", &preview::Float("breakrange.distance", 18.f, 1.f, 18.f), 1.f, 18.f, "%.0f studs");
        preview::BindMode("breakrange");
        ImGui::PopID();
    }
    if (preview::Row("Extenders", "Offline preview of interaction extenders."))
    {
        ImGui::PushID("extenders");
        Slider("Interaction range", &preview::Float("extenders.range", 16.f, 1.f, 30.f), 1.f, 30.f, "%.0f studs");
        Switch("Include beds", &preview::On("extenders.beds"));
        preview::BindMode("extenders");
        ImGui::PopID();
    }
    if (preview::Row("FastBreak", "Offline preview of faster block breaking."))
    {
        ImGui::PushID("fastbreak");
        Slider("Break speed", &preview::Float("fastbreak.speed", 100.f, 0.f, 100.f), 0.f, 100.f, "%.0f%%");
        Switch("Pickaxe only", &preview::On("fastbreak.pickaxe"));
        preview::BindMode("fastbreak");
        ImGui::PopID();
    }
    if (preview::Row("FastConsume", "Keep part of the normal eat time.", "fastconsume"))
    {
        ImGui::PushID("fastconsume");
        Slider("Consume time", &preview::Float("fastconsume.time", 0.f, 0.f, 100.f), 0.f, 100.f, "%.0f%%");
        preview::BindMode("fastconsume");
        ImGui::PopID();
    }
    if (Row("FastPlace", &c.fastPlace, "Repeat right-clicks while held, using the block CPS range."))
    {
        ImGui::PushID("fastplace");
        if (Slider("CPS min", &c.cvAcBlockMin, 1, 20)) c.cvAcBlockMax = std::max(c.cvAcBlockMax, c.cvAcBlockMin);
        if (Slider("CPS max", &c.cvAcBlockMax, 1, 20)) c.cvAcBlockMin = std::min(c.cvAcBlockMin, c.cvAcBlockMax);
        ImGui::PopID();
    }
    if (preview::Row("NoSlowdown", "Walk at full speed while drawing a bow.", "noslowdown"))
    {
        ImGui::PushID("noslowdown");
        Switch("Bows", &preview::On("noslowdown.bows", true));
        Switch("Consumables", &preview::On("noslowdown.food"));
        preview::BindMode("noslowdown");
        ImGui::PopID();
    }
    if (preview::Row("PhaseMine", "Offline preview of phase mining."))
    {
        ImGui::PushID("phasemine");
        Slider("Range", &preview::Float("phasemine.range", 12.f, 1.f, 24.f), 1.f, 24.f, "%.0f studs");
        Switch("Pickaxe only", &preview::On("phasemine.pickaxe", true));
        preview::BindMode("phasemine");
        ImGui::PopID();
    }
    if (preview::Row("PickupRange", "Offline preview of pickup range."))
    {
        ImGui::PushID("pickuprange");
        Slider("Distance", &preview::Float("pickup.distance", 16.f, 1.f, 40.f), 1.f, 40.f, "%.0f studs");
        preview::BindMode("pickuprange");
        ImGui::PopID();
    }
    if (preview::Row("PlaceInsidePlayers", "Offline preview of placing blocks inside players."))
    {
        ImGui::PushID("placeinside");
        Switch("Instant break", &preview::On("placeinside.break"));
        preview::BindMode("placeinside");
        ImGui::PopID();
    }
    if (preview::Row("PlaceRange", "Offline preview of placement range."))
    {
        ImGui::PushID("placerange");
        Slider("Distance", &preview::Float("placerange.distance", 18.f, 1.f, 30.f), 1.f, 30.f, "%.0f studs");
        preview::BindMode("placerange");
        ImGui::PopID();
    }
}

inline void Utility()
{
    auto& c = g_cfg;
    if (preview::Row("AutoBank", "Offline preview of auto banking."))
    {
        ImGui::PushID("autobank");
        Switch("Deposit blocks", &preview::On("autobank.blocks", true));
        Slider("Delay", &preview::Float("autobank.delay", 500.f, 0.f, 5000.f), 0.f, 5000.f, "%.0f ms");
        ImGui::PopID();
    }
    if (preview::Row("AutoBuy", "Offline preview of automatic purchases."))
    {
        ImGui::PushID("autobuy");
        static const char* const items[] = {"Sword", "Armor", "Blocks", "Pickaxe"};
        preview::Combo("Item", "autobuy.item", 0, items, 4);
        Switch("Keep best item", &preview::On("autobuy.best", true));
        ImGui::PopID();
    }
    if (preview::Row("AutoFish", "Offline preview of fishing automation."))
    {
        ImGui::PushID("autofish");
        Switch("Auto reel", &preview::On("autofish.reel", true));
        Slider("Delay", &preview::Float("autofish.delay", 250.f, 0.f, 3000.f), 0.f, 3000.f, "%.0f ms");
        ImGui::PopID();
    }
    if (preview::Row("AutoKit", "Offline preview of kit automation."))
    {
        ImGui::PushID("autokit");
        static const char* const kits[] = {"Automatic", "Builder", "Collector", "Support"};
        preview::Combo("Kit", "autokit.kit", 0, kits, 4);
        ImGui::PopID();
    }
    if (preview::Row("AutoMushroom", "Offline preview of mushroom collection."))
    {
        ImGui::PushID("automushroom");
        Slider("Interval", &preview::Float("mushroom.interval", 1.f, .1f, 10.f), .1f, 10.f, "%.1f s");
        ImGui::PopID();
    }
    if (preview::Row("AutoTool", "Offline preview of automatic tool selection."))
    {
        ImGui::PushID("autotool");
        static const char* const tools[] = {"Best", "Sword", "Pickaxe", "Axe"};
        preview::Combo("Tool", "autotool.tool", 0, tools, 4);
        ImGui::PopID();
    }
    if (Row("BedAlarm", &c.mxBedAlarm, "Notify when an enemy approaches your bed."))
    {
        ImGui::PushID("bedalarm");
        Slider("Radius", &c.mxBedAlarmRadius, 5, 100, "%.0f studs");
        Switch("Defense blocks", &c.mxBedDefense);
        ImGui::PopID();
    }
    if (preview::Row("ChestSteal", "Offline preview of chest item transfer."))
    {
        ImGui::PushID("cheststeal");
        Switch("Prefer tools", &preview::On("chest.tools", true));
        Slider("Delay", &preview::Float("chest.delay", 75.f, 0.f, 1000.f), 0.f, 1000.f, "%.0f ms");
        ImGui::PopID();
    }
    if (Row("Counter", &c.mxCounter, "Show counts of scanned objects."))
    {
        ImGui::PushID("counter");
        Switch("Object ESP", &c.objEsp);
        ImGui::PopID();
    }
    if (preview::Row("DeviceSpoofer", "Device identity preview; the real device is unchanged."))
    {
        ImGui::PushID("device");
        static const char* const devices[] = {"Windows", "Mobile", "Console", "VR"};
        preview::Combo("Device", "device.type", 0, devices, 4);
        ImGui::PopID();
    }
    if (preview::Row("GetMatchHistory", "Preview match-history controls; no service is connected."))
    {
        ImGui::PushID("history");
        static const char* const ranges[] = {"Last match", "Last 5", "Last 20"};
        preview::Combo("Range", "history.range", 0, ranges, 3);
        Note("Preview only; no match data is fetched.");
        ImGui::PopID();
    }
    if (Row("Spectate", nullptr, "Choose a tracked player."))
    {
        ImGui::PushID("spectate");
        std::vector<const char*> names{"Off"};
        for (const auto& n : live.players) names.push_back(n.c_str());
        int idx = std::clamp(c.mxSpectate + 1, 0, int(names.size()) - 1);
        if (Combo("Player", &idx, names.data(), int(names.size()))) c.mxSpectate = idx - 1;
        if (names.size() == 1) Note("No tracked players.");
        ImGui::PopID();
    }
    if (Row("SpiesAndAlerts", nullptr, "Choose which alerts to show."))
    {
        ImGui::PushID("spies");
        Switch("Pearl alert", &c.mxPearlAlert);
        Switch("Recall spy", &c.mxRecallSpy);
        Switch("Status effects", &c.mxShowAffects);
        Switch("Generator alerts", &c.mxCyclerNotify);
        Slider("Early warning", &c.mxCyclerEarly, 0, 10, "%.1f s");
        ImGui::PopID();
    }
    if (preview::Row("WrenAutoBuy", "Offline preview of Wren shop purchases."))
    {
        ImGui::PushID("wrenbuy");
        static const char* const items[] = {"Priority list", "Weapons", "Utility", "Blocks"};
        preview::Combo("Priority", "wren.priority", 0, items, 4);
        ImGui::PopID();
    }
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
    {
        ImGui::PushID("bedview");
        Switch("Team check", &c.espTeamCheck);
        ImGui::PopID();
    }
    object("Beds", c.cvBedEsp, "Show bed markers.");
    object("ChestESP", c.cvStorageEsp, "Show nearby storage.");
    object("CropESP", c.espCrops, "Show crop markers.");
    if (Row("DroppedLootESP", &c.espDrops, "Show dropped items when Object ESP is enabled."))
    {
        ImGui::PushID("drops");
        Switch("Item amounts", &c.cvItemAmount);
        Switch("Object ESP", &c.objEsp);
        ImGui::PopID();
    }
    if (Row("FOVChanger", &c.customFov, "Change the field of view."))
    {
        ImGui::PushID("fovchange");
        Slider("FOV", &c.fovValue, 30, 120, "%.0f degrees");
        ImGui::PopID();
    }
    object("GeneratorESP", c.espGenerators, "Show generators and their tiers.");
    if (Row("Headless", &c.mxHeadless, "Toggle the existing local Headless option."))
    {
        ImGui::PushID("headless");
        Switch("Keep view", &preview::On("headless.view", true));
        ImGui::PopID();
    }
    if (Row("HitColor", &c.espHitFlash, "Flash a marker when observed health drops, from any source."))
    {
        ImGui::PushID("hitcolor");
        Color("Hit color", &preview::Float("hitcolor.hue", .0f, 0.f, 1.f));
        Slider("Opacity", &preview::Float("hitcolor.alpha", .7f, 0.f, 1.f), 0.f, 1.f, "%.2f");
        ImGui::PopID();
    }
    if (Row("InventoryESP", &c.mxInventoryEsp, "Show visible armor and held items."))
    {
        ImGui::PushID("inventoryesp");
        static const char* const places[] = {"Left", "Right", "Above"};
        preview::Combo("Position", "inventory.pos", 1, places, 3);
        ImGui::PopID();
    }
    if (Row("ItemESP", &c.objEsp, "Master switch for object and loot markers."))
    {
        ImGui::PushID("itemesp");
        Slider("Distance", &c.objEspDist, 10, 1000, "%.0f studs");
        Switch("Dropped loot", &c.espDrops);
        Switch("Generators", &c.espGenerators);
        ImGui::PopID();
    }
    if (Row("KitESP", &c.espKit, "Include the kit in the name label.", &preview::Int("key.kitesp", 'H', 0, 255)))
    {
        ImGui::PushID("kitesp");
        Switch("Teammates", &preview::On("kit.team"));
        preview::BindMode("kitesp");
        ImGui::PopID();
    }
    if (Row("KitRender", &c.espKitRender, "Show the detected kit in a colored badge."))
    {
        ImGui::PushID("kitrender");
        Switch("Show names", &preview::On("kitrender.names", true));
        ImGui::PopID();
    }
    if (preview::Row("MiniCam", "Offline preview of a minimap camera."))
    {
        ImGui::PushID("minicam");
        Slider("Size", &preview::Float("minicam.size", 180.f, 80.f, 400.f), 80.f, 400.f, "%.0f px");
        Slider("Opacity", &preview::Float("minicam.alpha", .85f, 0.f, 1.f), 0.f, 1.f, "%.2f");
        ImGui::PopID();
    }
    if (Row("BoxESP", &c.espBox))
    {
        ImGui::PushID("boxesp");
        Switch("Team check", &c.espTeamCheck);
        Switch("Show teammates", &c.espShowTeammates);
        ImGui::PopID();
    }
    if (Row("NameESP", &c.espName))
    {
        ImGui::PushID("nameesp");
        Switch("Distance", &c.espDistance);
        Switch("Tool", &c.espTool);
        ImGui::PopID();
    }
    if (Row("HealthBar", &c.espHealth))
    {
        ImGui::PushID("healthbar");
        Switch("Team check", &c.espTeamCheck);
        ImGui::PopID();
    }
    if (Row("Snaplines", &c.espSnaplines))
    {
        ImGui::PushID("snaplines");
        Color("Line color", &preview::Float("snapline.hue", .66f, 0.f, 1.f));
        Slider("Opacity", &preview::Float("snapline.alpha", .8f, 0.f, 1.f), 0.f, 1.f, "%.2f");
        ImGui::PopID();
    }
    if (Row("ToolESP", &c.espTool))
    {
        ImGui::PushID("toolesp");
        Switch("Distance", &c.espDistance);
        ImGui::PopID();
    }
    if (Row("Skeleton", &c.espSkeleton))
    {
        ImGui::PushID("skeleton");
        Switch("Head dot", &preview::On("skeleton.head", true));
        ImGui::PopID();
    }
    if (Row("Radar", &c.espRadar))
    {
        ImGui::PushID("radar");
        Slider("Size", &preview::Float("radar.size", 150.f, 80.f, 300.f), 80.f, 300.f, "%.0f px");
        ImGui::PopID();
    }
    if (Row("Crosshair", &c.xhOn))
    {
        ImGui::PushID("crosshair");
        Slider("Size", &c.xhSize, 4.f, 40.f, "%.0f px");
        Slider("Gap", &c.xhGap, 0.f, 20.f, "%.0f px");
        ImGui::PopID();
    }
}

inline void SettingsPanel()
{
    auto& c = g_cfg;
    static char profile[64] = "nyx";
    static const char* result = nullptr;
    if (Row("Configs", nullptr, "Save or load a named profile beside this installation."))
    {
        ImGui::PushID("configs");
        std::vector<std::string> found;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(config::Directory(), ec))
        {
            if (!entry.is_regular_file() || entry.path().extension() != ".cfg") continue;
            found.push_back(entry.path().stem().string());
        }
        std::sort(found.begin(), found.end());
        std::vector<const char*> names;
        names.reserve(found.size());
        int selected = -1;
        for (int i = 0; i < (int)found.size(); ++i)
        {
            names.push_back(found[i].c_str());
            if (found[i] == profile) selected = i;
        }
        if (!names.empty() && Combo("Saved profiles", &selected, names.data(), (int)names.size()) &&
            selected >= 0 && selected < (int)found.size())
        {
            std::snprintf(profile, sizeof(profile), "%s", found[selected].c_str());
            result = nullptr;
        }
        ImGui::Indent(10 * controlScale);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 10 * controlScale);
        if (ImGui::InputText("##profile", profile, sizeof profile)) result = nullptr;
        ImGui::Unindent(10 * controlScale);
        const auto path = config::ProfilePath(profile);
        if (Button("Save profile")) result = !path.empty() && config::Save(path) ? "Profile saved." : "Save failed.";
        if (Button("Load profile")) result = !path.empty() && config::Load(path) ? "Profile loaded." : "Load failed.";
        if (result) Note(result);
        ImGui::PopID();
    }
    if (Row("FPSBoost", nullptr, "Control the overlay's frame budget."))
    {
        ImGui::PushID("fpsboost");
        Switch("VSync", &c.vsync);
        Switch("Menu at refresh rate", &c.mxMenuRefresh);
        Integer("Overlay FPS", c.mxOverlayFps, 30, 500);
        ImGui::PopID();
    }
    if (Row("MINEXE", nullptr, "External build information."))
    {
        ImGui::PushID("identity");
        Note(live.connected ? "Game connected" : "Waiting for game");
        Note("Preview rows retain values without changing a game.");
        Note("Insert toggles the menu. End closes Nyx.");
        Switch("BedWars only", &c.bedwarsOnly);
        Switch("Game detection", &c.gameDetect);
        Switch("Load place profiles", &c.gameAutoLoad);
        ImGui::PopID();
    }
    if (Row("Menu", nullptr, "Appearance, controls and layout.", &c.menuKey))
    {
        ImGui::PushID("menu");
        if (Row("Menu key", nullptr, "Click the badge to rebind. Insert always works.", &c.menuKey))
            Note("Insert is the backup menu key.");
        Switch("Animations", &c.uiAnimations);
        Switch("Fade", &c.uiFade);
        Slider("Opacity", &c.uiOpacity, .5f, 1, "%.2f");
        Slider("Scale", &c.uiScale, .85f, 1.3f, "%.2f x");
        if (Button("Reset layout"))
        {
            shell::layout() = shell::Layout{};
            shell::layout().applied = g_cfg.minLayoutRevision;
            result = "Layout reset.";
        }
        if (Button("Classic Nyx menu")) { c.uiLayout = 0; g_nyxSearch[0] = 0; }
        Note("Right-click a row for options. Click the key badge to rebind. Ctrl+F searches.");
        ImGui::PopID();
    }
    if (Row("Overlay", nullptr, "HUD and status indicators."))
    {
        ImGui::PushID("overlay");
        Switch("HUD", &c.hudEnabled);
        Switch("Watermark", &c.watermark);
        Switch("Keybinds", &c.keybindList);
        Switch("Module list", &c.moduleList);
        Switch("Streamproof", &c.streamproof);
        Switch("Info bar", &c.mxInfoBar);
        Switch("Coordinates", &c.coordsHud);
        ImGui::PopID();
    }
    Row("UncapFPS", &c.uiUncap, "Remove the overlay frame cap. VSync still applies.");
    if (Row("Reset", nullptr, "Reset preview state and defaults."))
    {
        ImGui::PushID("reset");
        if (Button("Reset preview controls"))
        {
            g_cfg.uiPreviewOn.clear();
            g_cfg.uiPreviewFloats.clear();
            g_cfg.uiPreviewInts.clear();
            result = "Preview controls reset.";
        }
        if (Button("Reset appearance"))
        {
            c.uiAnimations = true;
            c.uiFade = true;
            c.uiOpacity = .97f;
            c.uiScale = 1.f;
            result = "Appearance reset.";
        }
        if (Button("Reset all settings"))
        {
            const bool visible = g_cfg.menuVisible;
            g_cfg = Settings{};
            g_cfg.menuVisible = visible;
            g_cfg.uiLayout = 1;
            shell::layout() = shell::Layout{};
            shell::layout().applied = g_cfg.minLayoutRevision;
            result = "All settings reset.";
        }
        if (result) Note(result);
        ImGui::PopID();
    }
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
        if (preview::Row("InfiniteKrystal", "Offline preview of crystal persistence."))
        {
            ImGui::PushID("krystal");
            Slider("Amount", &preview::Float("krystal.amount", 64.f, 1.f, 999.f), 1.f, 999.f, "%.0f");
            preview::BindMode("krystal");
            ImGui::PopID();
        }
        if (Row("InstantLumen", &g_cfg.mxBrightnessOn, "Brightness and exposure controls."))
        {
            ImGui::PushID("lumen");
            Slider("Brightness", &g_cfg.mxBrightness, 0, 5, "%.2f");
            Slider("Exposure", &g_cfg.mxExposure, -5, 5, "%.2f");
            Switch("No fog", &g_cfg.mxNoFog);
            ImGui::PopID();
        }
        break;
    }
}

inline void Draw()
{
    controlScale = FitScale(g_cfg.uiScale);
    shell::Sync(g_cfg);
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
