#include "settings.h"
#include <fstream>
#include <sstream>
#include <unordered_map>

Settings g_cfg;

static std::unordered_map<std::string, std::string> read_kv(const char* path)
{
    std::unordered_map<std::string, std::string> kv;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line))
    {
        auto eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#') continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return kv;
}

// safe parsers - stoi/stof throw on bad input and a single corrupt
// config line was crashing the exe on startup (the "won't reopen" bug)
static int toInt(const std::string& s, int def) { try { return std::stoi(s); } catch (...) { return def; } }
static float toFloat(const std::string& s, float def) { try { return std::stof(s); } catch (...) { return def; } }

bool config::Load(const char* path)
{
    {
        std::ifstream probe(path);
        if (!probe) return false; // missing file: keep current settings untouched
    }
    auto kv = read_kv(path);
    auto get = [&](const char* k, const char* def) {
        auto it = kv.find(k); return it == kv.end() ? std::string(def) : it->second;
    };
    auto clampi = [](int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); };
    g_cfg.espBox = get("esp_box", "1") == "1";
    g_cfg.espName = get("esp_name", "1") == "1";
    g_cfg.espDistance = get("esp_distance", "1") == "1";
    g_cfg.espHealth = get("esp_health", "1") == "1";
    g_cfg.espSnaplines = get("esp_snaplines", "0") == "1";
    g_cfg.espTeamCheck = get("esp_teamcheck", "1") == "1";
    g_cfg.espShowTeammates = get("esp_teammates", "0") == "1";
    g_cfg.espKit = get("esp_kit", "1") == "1";
    g_cfg.espVisCheck = get("esp_vischeck", "0") == "1";
    g_cfg.espVisRay = get("esp_visray", "0") == "1";
    g_cfg.espChams = get("esp_chams", "0") == "1";
    g_cfg.espSkeleton = get("esp_skeleton", "0") == "1";
    g_cfg.objEsp = get("obj_esp", "1") == "1";
    g_cfg.objEspDist = toFloat(get("obj_esp_dist", "250"), 250.f);
    if (g_cfg.objEspDist < 10.f) g_cfg.objEspDist = 10.f;
    if (g_cfg.objEspDist > 1000.f) g_cfg.objEspDist = 1000.f;
    g_cfg.espHitbox = get("esp_hitbox", "0") == "1";
    g_cfg.espHitboxDist = toFloat(get("esp_hitbox_dist", "200"), 200.f);
    if (g_cfg.espHitboxDist < 25.f) g_cfg.espHitboxDist = 25.f;
    if (g_cfg.espHitboxDist > 500.f) g_cfg.espHitboxDist = 500.f;
    g_cfg.espHitboxColor = clampi(toInt(get("esp_hitbox_color", "0"), 0), 0, 2);
    g_cfg.aimbotEnabled = get("aimbot_enabled", "1") == "1";
    g_cfg.aimbotKey = toInt(get("aimbot_key", "88"), 88);
    g_cfg.aimbotMode = clampi(toInt(get("aimbot_mode", "1"), 1), 0, 2);
    g_cfg.aimbotFov = toFloat(get("aimbot_fov", "120"), 120.f);
    if (g_cfg.aimbotFov < 10.f) g_cfg.aimbotFov = 10.f;
    if (g_cfg.aimbotFov > 500.f) g_cfg.aimbotFov = 500.f;
    g_cfg.aimbotRange = toFloat(get("aimbot_range", "60"), 60.f);
    if (g_cfg.aimbotRange < 5.f) g_cfg.aimbotRange = 5.f;
    if (g_cfg.aimbotRange > 200.f) g_cfg.aimbotRange = 200.f;
    g_cfg.aimbotSmoothing = get("aimbot_smoothing", "1") == "1";
    g_cfg.aimbotUseFov = get("aimbot_usefov", "1") == "1";
    g_cfg.aimbotDrawFov = get("aimbot_drawfov", "0") == "1";
    g_cfg.aimbotRaycast = get("aimbot_raycast", "0") == "1";
    g_cfg.aimbotHuman = get("aimbot_human", "0") == "1";
    g_cfg.triggerAssist = get("trigger_assist", "0") == "1";
    g_cfg.triggerWall = get("trigger_wall", "0") == "1";
    g_cfg.aimbotFovColor = clampi(toInt(get("aimbot_fovcolor", "0"), 0), 0, 2);
    g_cfg.aimbotSmoothX = toFloat(get("aimbot_smooth_x", get("aimbot_smooth", "0.12").c_str()), 0.12f);
    g_cfg.aimbotSmoothY = toFloat(get("aimbot_smooth_y", get("aimbot_smooth", "0.12").c_str()), 0.12f);
    if (g_cfg.aimbotSmoothX < 0.f) g_cfg.aimbotSmoothX = 0.f;
    if (g_cfg.aimbotSmoothX > 1.f) g_cfg.aimbotSmoothX = 1.f;
    if (g_cfg.aimbotSmoothY < 0.f) g_cfg.aimbotSmoothY = 0.f;
    if (g_cfg.aimbotSmoothY > 1.f) g_cfg.aimbotSmoothY = 1.f;
    g_cfg.aimbotShake = get("aimbot_shake", "0") == "1";
    g_cfg.aimbotShakeX = toFloat(get("aimbot_shake_x", "1.8"), 1.8f);
    g_cfg.aimbotShakeY = toFloat(get("aimbot_shake_y", "1.8"), 1.8f);
    if (g_cfg.aimbotShakeX < 0.f) g_cfg.aimbotShakeX = 0.f;
    if (g_cfg.aimbotShakeX > 10.f) g_cfg.aimbotShakeX = 10.f;
    if (g_cfg.aimbotShakeY < 0.f) g_cfg.aimbotShakeY = 0.f;
    if (g_cfg.aimbotShakeY > 10.f) g_cfg.aimbotShakeY = 10.f;
    g_cfg.aimbotPrediction = get("aimbot_prediction", "0") == "1";
    g_cfg.aimbotPredMs = toFloat(get("aimbot_pred_ms", "150"), 150.f);
    if (g_cfg.aimbotPredMs < 0.f) g_cfg.aimbotPredMs = 0.f;
    if (g_cfg.aimbotPredMs > 400.f) g_cfg.aimbotPredMs = 400.f;
    g_cfg.aimbotSmoothMode = clampi(toInt(get("aimbot_smoothmode", "0"), 0), 0, 2);
    g_cfg.aimbotMaxStep = toFloat(get("aimbot_maxstep", "25"), 25.f);
    if (g_cfg.aimbotMaxStep < 2.f) g_cfg.aimbotMaxStep = 2.f;
    if (g_cfg.aimbotMaxStep > 120.f) g_cfg.aimbotMaxStep = 120.f;
    g_cfg.aimbotDeadzone = toFloat(get("aimbot_deadzone", "0"), 0.f);
    if (g_cfg.aimbotDeadzone < 0.f) g_cfg.aimbotDeadzone = 0.f;
    if (g_cfg.aimbotDeadzone > 15.f) g_cfg.aimbotDeadzone = 15.f;
    g_cfg.aimbotShakeMode = clampi(toInt(get("aimbot_shakemode", "0"), 0), 0, 2);
    g_cfg.aimbotShakeSpeed = toFloat(get("aimbot_shakespeed", "1"), 1.f);
    if (g_cfg.aimbotShakeSpeed < 0.1f) g_cfg.aimbotShakeSpeed = 0.1f;
    if (g_cfg.aimbotShakeSpeed > 4.f) g_cfg.aimbotShakeSpeed = 4.f;
    g_cfg.aimbotShakeSmooth = toFloat(get("aimbot_shakesmooth", "0"), 0.f);
    if (g_cfg.aimbotShakeSmooth < 0.f) g_cfg.aimbotShakeSmooth = 0.f;
    if (g_cfg.aimbotShakeSmooth > 0.95f) g_cfg.aimbotShakeSmooth = 0.95f;
    g_cfg.aimbotWallCheck = get("aimbot_wallcheck", "0") == "1";
    g_cfg.aimbotTeamCheck = get("aimbot_teamcheck", "1") == "1";
    g_cfg.aimbotKnockCheck = get("aimbot_knockcheck", "1") == "1";
    g_cfg.aimbotHealthCheck = get("aimbot_healthcheck", "1") == "1";
    g_cfg.aimbotRangeCheck = get("aimbot_rangecheck", "1") == "1";
    g_cfg.hitboxEnabled = get("hitbox_enabled", "1") == "1";
    g_cfg.hitboxKey = toInt(get("hitbox_key", "67"), 67);
    g_cfg.hitboxMode = clampi(toInt(get("hitbox_mode", "2"), 2), 0, 2);
    g_cfg.hitboxMult = toFloat(get("hitbox_mult", "2.5"), 2.5f);
    if (g_cfg.hitboxMult < 1.f) g_cfg.hitboxMult = 1.f;
    if (g_cfg.hitboxMult > 10.f) g_cfg.hitboxMult = 10.f;
    g_cfg.hitboxMaxStuds = toFloat(get("hitbox_max", "14.4"), 14.4f);
    if (g_cfg.hitboxMaxStuds < 0.f) g_cfg.hitboxMaxStuds = 0.f;
    if (g_cfg.hitboxMaxStuds > 50.f) g_cfg.hitboxMaxStuds = 50.f;
    g_cfg.hitfixEnabled = get("hitfix_enabled", "0") == "1";
    g_cfg.hitfixMs = toFloat(get("hitfix_ms", "100"), 100.f);
    if (g_cfg.hitfixMs < 40.f) g_cfg.hitfixMs = 40.f;
    if (g_cfg.hitfixMs > 250.f) g_cfg.hitfixMs = 250.f;
    g_cfg.hitfixMult = toFloat(get("hitfix_mult", "2"), 2.f);
    if (g_cfg.hitfixMult < 1.f) g_cfg.hitfixMult = 1.f;
    if (g_cfg.hitfixMult > 5.f) g_cfg.hitfixMult = 5.f;
    g_cfg.killauraEnabled = get("killaura_enabled", "0") == "1";
    g_cfg.killauraKey = toInt(get("killaura_key", "75"), 75);
    g_cfg.killauraMode = clampi(toInt(get("killaura_mode", "1"), 1), 0, 2);
    g_cfg.killauraRange = toFloat(get("killaura_range", "36"), 36.f);
    if (g_cfg.killauraRange < 5.f) g_cfg.killauraRange = 5.f;
    if (g_cfg.killauraRange > 60.f) g_cfg.killauraRange = 60.f;
    g_cfg.killauraFov = toFloat(get("killaura_fov", "260"), 260.f);
    if (g_cfg.killauraFov < 20.f) g_cfg.killauraFov = 20.f;
    if (g_cfg.killauraFov > 900.f) g_cfg.killauraFov = 900.f;
    g_cfg.killauraCps = toFloat(get("killaura_cps", "12"), 12.f);
    if (g_cfg.killauraCps < 1.f) g_cfg.killauraCps = 1.f;
    if (g_cfg.killauraCps > 30.f) g_cfg.killauraCps = 30.f;
    g_cfg.killauraTeamCheck = get("killaura_teamcheck", "1") == "1";
    g_cfg.killauraHealthCheck = get("killaura_healthcheck", "1") == "1";
    g_cfg.killauraWallCheck = get("killaura_wallcheck", "0") == "1";
    g_cfg.killauraAutoAim = get("killaura_autoaim", "1") == "1";
    g_cfg.aimbotSort = clampi(toInt(get("aimbot_sort", "0"), 0), 0, 3);
    g_cfg.bedwarsOnly = get("bedwars_only", "1") == "1";
    g_cfg.antiVoid = get("anti_void", "0") == "1";
    g_cfg.antiVoidDist = toFloat(get("anti_void_dist", "40"), 40.f);
    if (g_cfg.antiVoidDist < 5.f) g_cfg.antiVoidDist = 5.f;
    if (g_cfg.antiVoidDist > 200.f) g_cfg.antiVoidDist = 200.f;
    g_cfg.streamproof = get("streamproof", "1") == "1";
    g_cfg.menuKey = toInt(get("menu_key", "161"), 161);
    g_cfg.uiTheme = clampi(toInt(get("ui_theme", "5"), 5), 0, 7);
    g_cfg.uiAnimations = get("ui_animations", "1") == "1";
    g_cfg.uiOpacity = toFloat(get("ui_opacity", "0.97"), 0.97f);
    if (g_cfg.uiOpacity < 0.4f) g_cfg.uiOpacity = 0.4f;
    if (g_cfg.uiOpacity > 1.f) g_cfg.uiOpacity = 1.f;
    g_cfg.uiLayout = clampi(toInt(get("ui_layout", "1"), 1), 0, 1);
    g_cfg.uiScale = toFloat(get("ui_scale", "1"), 1.f);
    if (g_cfg.uiScale < 0.85f) g_cfg.uiScale = 0.85f;
    if (g_cfg.uiScale > 1.3f) g_cfg.uiScale = 1.3f;
    g_cfg.moveSpeedOn = get("move_speed_on", "0") == "1";
    g_cfg.moveSpeed = toFloat(get("move_speed", "24"), 24.f);
    if (g_cfg.moveSpeed < 16.f) g_cfg.moveSpeed = 16.f;
    if (g_cfg.moveSpeed > 100.f) g_cfg.moveSpeed = 100.f;
    g_cfg.jumpPowerOn = get("jump_on", "0") == "1";
    g_cfg.jumpPower = toFloat(get("jump_power", "50"), 50.f);
    if (g_cfg.jumpPower < 0.f) g_cfg.jumpPower = 0.f;
    if (g_cfg.jumpPower > 300.f) g_cfg.jumpPower = 300.f;
    g_cfg.flyOn = get("fly_on", "0") == "1";
    g_cfg.flyKey = toInt(get("fly_key", "86"), 86);
    g_cfg.flySpeed = toFloat(get("fly_speed", "40"), 40.f);
    if (g_cfg.flySpeed < 5.f) g_cfg.flySpeed = 5.f;
    if (g_cfg.flySpeed > 200.f) g_cfg.flySpeed = 200.f;
    g_cfg.spinOn = get("spin_on", "0") == "1";
    g_cfg.spinKey = toInt(get("spin_key", "66"), 66);
    g_cfg.spinSpeed = toFloat(get("spin_speed", "720"), 720.f);
    if (g_cfg.spinSpeed < 0.f) g_cfg.spinSpeed = 0.f;
    if (g_cfg.spinSpeed > 2000.f) g_cfg.spinSpeed = 2000.f;
    g_cfg.antiAfk = get("anti_afk", "0") == "1";
    g_cfg.aimbotSpeed = toFloat(get("aimbot_speed", "1"), 1.f);
    if (g_cfg.aimbotSpeed < 0.1f) g_cfg.aimbotSpeed = 0.1f;
    if (g_cfg.aimbotSpeed > 5.f) g_cfg.aimbotSpeed = 5.f;
    g_cfg.accentOverride = get("accent_override", "0") == "1";
    g_cfg.hudEnabled = get("hud_enabled", "1") == "1";
    g_cfg.watermark = get("watermark", "1") == "1";
    g_cfg.keybindList = get("keybind_list", "1") == "1";
    g_cfg.accent[0] = toFloat(get("accent_r", "0.55"), 0.55f);
    g_cfg.accent[1] = toFloat(get("accent_g", "0.30"), 0.30f);
    g_cfg.accent[2] = toFloat(get("accent_b", "0.95"), 0.95f);
    return true;
}

bool config::Save(const char* path)
{
    CreateDirectoryA("config", nullptr);
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << "esp_box=" << g_cfg.espBox << "\n";
    f << "esp_name=" << g_cfg.espName << "\n";
    f << "esp_distance=" << g_cfg.espDistance << "\n";
    f << "esp_health=" << g_cfg.espHealth << "\n";
    f << "esp_snaplines=" << g_cfg.espSnaplines << "\n";
    f << "esp_teamcheck=" << g_cfg.espTeamCheck << "\n";
    f << "esp_teammates=" << g_cfg.espShowTeammates << "\n";
    f << "esp_kit=" << g_cfg.espKit << "\n";
    f << "esp_vischeck=" << g_cfg.espVisCheck << "\n";
    f << "esp_visray=" << g_cfg.espVisRay << "\n";
    f << "esp_chams=" << g_cfg.espChams << "\n";
    f << "esp_skeleton=" << g_cfg.espSkeleton << "\n";
    f << "obj_esp=" << g_cfg.objEsp << "\n";
    f << "obj_esp_dist=" << g_cfg.objEspDist << "\n";
    f << "esp_hitbox=" << g_cfg.espHitbox << "\n";
    f << "esp_hitbox_dist=" << g_cfg.espHitboxDist << "\n";
    f << "esp_hitbox_color=" << g_cfg.espHitboxColor << "\n";
    f << "aimbot_enabled=" << g_cfg.aimbotEnabled << "\n";
    f << "aimbot_key=" << g_cfg.aimbotKey << "\n";
    f << "aimbot_mode=" << g_cfg.aimbotMode << "\n";
    f << "aimbot_fov=" << g_cfg.aimbotFov << "\n";
    f << "aimbot_range=" << g_cfg.aimbotRange << "\n";
    f << "aimbot_smoothing=" << g_cfg.aimbotSmoothing << "\n";
    f << "aimbot_usefov=" << g_cfg.aimbotUseFov << "\n";
    f << "aimbot_drawfov=" << g_cfg.aimbotDrawFov << "\n";
    f << "aimbot_raycast=" << g_cfg.aimbotRaycast << "\n";
    f << "aimbot_human=" << g_cfg.aimbotHuman << "\n";
    f << "trigger_assist=" << g_cfg.triggerAssist << "\n";
    f << "trigger_wall=" << g_cfg.triggerWall << "\n";
    f << "aimbot_fovcolor=" << g_cfg.aimbotFovColor << "\n";
    f << "aimbot_smooth_x=" << g_cfg.aimbotSmoothX << "\n";
    f << "aimbot_smooth_y=" << g_cfg.aimbotSmoothY << "\n";
    f << "aimbot_shake=" << g_cfg.aimbotShake << "\n";
    f << "aimbot_shake_x=" << g_cfg.aimbotShakeX << "\n";
    f << "aimbot_shake_y=" << g_cfg.aimbotShakeY << "\n";
    f << "aimbot_smoothmode=" << g_cfg.aimbotSmoothMode << "\n";
    f << "aimbot_maxstep=" << g_cfg.aimbotMaxStep << "\n";
    f << "aimbot_deadzone=" << g_cfg.aimbotDeadzone << "\n";
    f << "aimbot_shakemode=" << g_cfg.aimbotShakeMode << "\n";
    f << "aimbot_shakespeed=" << g_cfg.aimbotShakeSpeed << "\n";
    f << "aimbot_shakesmooth=" << g_cfg.aimbotShakeSmooth << "\n";
    f << "aimbot_wallcheck=" << g_cfg.aimbotWallCheck << "\n";
    f << "aimbot_prediction=" << g_cfg.aimbotPrediction << "\n";
    f << "aimbot_pred_ms=" << g_cfg.aimbotPredMs << "\n";
    f << "aimbot_teamcheck=" << g_cfg.aimbotTeamCheck << "\n";
    f << "aimbot_knockcheck=" << g_cfg.aimbotKnockCheck << "\n";
    f << "aimbot_healthcheck=" << g_cfg.aimbotHealthCheck << "\n";
    f << "aimbot_rangecheck=" << g_cfg.aimbotRangeCheck << "\n";
    f << "hitbox_enabled=" << g_cfg.hitboxEnabled << "\n";
    f << "hitbox_key=" << g_cfg.hitboxKey << "\n";
    f << "hitbox_mode=" << g_cfg.hitboxMode << "\n";
    f << "hitbox_mult=" << g_cfg.hitboxMult << "\n";
    f << "hitbox_max=" << g_cfg.hitboxMaxStuds << "\n";
    f << "hitfix_enabled=" << g_cfg.hitfixEnabled << "\n";
    f << "hitfix_ms=" << g_cfg.hitfixMs << "\n";
    f << "hitfix_mult=" << g_cfg.hitfixMult << "\n";
    f << "killaura_enabled=" << g_cfg.killauraEnabled << "\n";
    f << "killaura_key=" << g_cfg.killauraKey << "\n";
    f << "killaura_mode=" << g_cfg.killauraMode << "\n";
    f << "killaura_range=" << g_cfg.killauraRange << "\n";
    f << "killaura_fov=" << g_cfg.killauraFov << "\n";
    f << "killaura_cps=" << g_cfg.killauraCps << "\n";
    f << "killaura_teamcheck=" << g_cfg.killauraTeamCheck << "\n";
    f << "killaura_healthcheck=" << g_cfg.killauraHealthCheck << "\n";
    f << "killaura_wallcheck=" << g_cfg.killauraWallCheck << "\n";
    f << "killaura_autoaim=" << g_cfg.killauraAutoAim << "\n";
    f << "aimbot_sort=" << g_cfg.aimbotSort << "\n";
    f << "bedwars_only=" << g_cfg.bedwarsOnly << "\n";
    f << "anti_void=" << g_cfg.antiVoid << "\n";
    f << "anti_void_dist=" << g_cfg.antiVoidDist << "\n";
    f << "streamproof=" << g_cfg.streamproof << "\n";
    f << "menu_key=" << g_cfg.menuKey << "\n";
    f << "ui_theme=" << g_cfg.uiTheme << "\n";
    f << "ui_animations=" << g_cfg.uiAnimations << "\n";
    f << "ui_opacity=" << g_cfg.uiOpacity << "\n";
    f << "ui_layout=" << g_cfg.uiLayout << "\n";
    f << "ui_scale=" << g_cfg.uiScale << "\n";
    f << "move_speed_on=" << g_cfg.moveSpeedOn << "\n";
    f << "move_speed=" << g_cfg.moveSpeed << "\n";
    f << "jump_on=" << g_cfg.jumpPowerOn << "\n";
    f << "jump_power=" << g_cfg.jumpPower << "\n";
    f << "fly_on=" << g_cfg.flyOn << "\n";
    f << "fly_key=" << g_cfg.flyKey << "\n";
    f << "fly_speed=" << g_cfg.flySpeed << "\n";
    f << "spin_on=" << g_cfg.spinOn << "\n";
    f << "spin_key=" << g_cfg.spinKey << "\n";
    f << "spin_speed=" << g_cfg.spinSpeed << "\n";
    f << "anti_afk=" << g_cfg.antiAfk << "\n";
    f << "aimbot_speed=" << g_cfg.aimbotSpeed << "\n";
    f << "accent_r=" << g_cfg.accent[0] << "\n";
    f << "accent_g=" << g_cfg.accent[1] << "\n";
    f << "accent_b=" << g_cfg.accent[2] << "\n";
    f << "accent_override=" << g_cfg.accentOverride << "\n";
    f << "hud_enabled=" << g_cfg.hudEnabled << "\n";
    f << "watermark=" << g_cfg.watermark << "\n";
    f << "keybind_list=" << g_cfg.keybindList << "\n";
    return f.good();
}
