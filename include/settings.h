#pragma once
#include <Windows.h>
#include <string>

struct Settings
{
    // visuals
    bool espBox = true;
    bool espName = true;
    bool espDistance = true;
    bool espHealth = true;
    bool espSnaplines = false;
    bool espTeamCheck = true;
    bool espShowTeammates = false;
    bool espKit = true;
    bool espVisCheck = false;   // hide ESP on players behind walls (raycast)
    bool espVisRay = false;     // draw raycast line crosshair->player (green/red)
    bool espChams = false;      // filled translucent box under ESP
    bool espSkeleton = false;   // limb connection lines
    // kit-specific object esp (hidden metal, orbs, bees, traps...)
    bool objEsp = true;
    float objEspDist = 250.f;   // studs
    // hitbox esp: draws each body part's real bounds (pos+size+rotation
    // projected to screen) - visual only, separate from the expander
    bool espHitbox = false;
    float espHitboxDist = 200.f; // studs
    int espHitboxColor = 0;      // 0=red 1=accent 2=white

    // aimbot (hold key)
    bool aimbotEnabled = true;
    int aimbotKey = 0x58;        // X
    float aimbotFov = 120.f;     // px radius
    // vape-style: independent X/Y smoothing + shake, use/draw FOV toggles
    bool aimbotUseFov = true;
    bool aimbotDrawFov = false;
    bool aimbotRaycast = false;  // draw ray to target, green=clear red=blocked
    bool aimbotHuman = false;    // humanized movement: arc + jitter + rhythm
    bool triggerAssist = false;  // click when crosshair is over an enemy
    bool triggerWall = false;    // don't trigger through walls (raycast)
    int aimbotFovColor = 0;      // 0 = accent, 1 = white, 2 = black
    // 0.0 = no pull, 1.0 = instant snap (frame-rate independent)
    float aimbotSmoothX = 0.12f;
    float aimbotSmoothY = 0.12f;
    float aimbotShakeX = 1.8f;  // px oscillator amplitude per axis
    float aimbotShakeY = 1.8f;
    float aimbotRange = 60.f;    // studs
    bool aimbotSmoothing = true;
    bool aimbotShake = false;
    bool aimbotPrediction = false;
    float aimbotPredMs = 150.f;
    // smoothing modes: 0 = exponential (frame-rate independent lerp),
    // 1 = linear with a capped step (MaxStep px per 60fps frame),
    // 2 = ease-out (exponential that gentles as you get close)
    int aimbotSmoothMode = 0;
    float aimbotMaxStep = 25.f;     // px per 60fps frame, linear mode
    float aimbotDeadzone = 0.f;     // px: don't move when this close to target
    // shake modes: 0 = figure-8 (Lissajous), 1 = random jitter,
    // 2 = slow drift; speed scales the oscillator, smoothing low-pass
    // filters the shake offset so random mode wanders instead of snapping
    int aimbotShakeMode = 0;
    float aimbotShakeSpeed = 1.f;   // 0.1-4x oscillator speed
    float aimbotShakeSmooth = 0.f;  // 0 = raw, 0.95 = heavily smoothed
    bool aimbotWallCheck = false; // occlusion test vs cached map geometry
    // activation modes: 0 = hold key, 1 = toggle key, 2 = always on
    int aimbotMode = 1;
    bool aimbotTeamCheck = true;
    bool aimbotKnockCheck = true;
    bool aimbotHealthCheck = true;
    bool aimbotRangeCheck = true;

    // hitbox expander
    bool hitboxEnabled = true;
    int hitboxKey = 0x43;        // C
    int hitboxMode = 2;          // scripts-style: on while enabled
    float hitboxMult = 2.5f;
    float hitboxMaxStuds = 14.4f; // per-axis cap (bedwars-safe default)

    // hit fix: plants your character while swinging and gives the closest
    // target's BedWars hitbox parts a short burst so the swing ray lands
    bool hitfixEnabled = false;
    float hitfixMs = 100.f;     // ms to hold the freeze + burst after click
    float hitfixMult = 2.0f;    // burst multiplier applied to target hitboxes

    // killaura: snap to the nearest valid target and click for you
    bool killauraEnabled = false;
    int killauraKey = 0x4B;      // K
    int killauraMode = 1;        // toggle
    float killauraRange = 36.f;  // studs: hitreg distance (36 = tuned vs 34 manual)
    float killauraFov = 260.f;   // px radius around crosshair
    float killauraCps = 12.f;    // clicks per second
    bool killauraTeamCheck = true;
    bool killauraHealthCheck = true;
    bool killauraWallCheck = false;
    bool killauraAutoAim = true; // snap to the target before clicking

    // target priority: 0 = crosshair, 1 = nearest, 2 = lowest hp, 3 = none
    int aimbotSort = 0;
    // gate all combat features to bedwars place ids only
    bool bedwarsOnly = true;

    // anti-void: teleport back up if you fall too far below your peak
    bool antiVoid = false;
    float antiVoidDist = 40.f;  // studs below peak before rescue

    // misc
    bool streamproof = true;
    bool menuVisible = false;
    int menuKey = 0xA1;         // VK_RSHIFT

    // ui
    // 0=midnight 1=incognito 2=neon 3=light 4=vape 5=nyx 6=cherry 7=ocean
    int uiTheme = 5;
    bool uiAnimations = true;   // fade-in on menu open, pulse on status indicators
    float uiOpacity = 0.97f;    // overall window background alpha 0.5-1.0
    int uiLayout = 1;           // sidebar is the only layout now
    float accent[3] = { 0.55f, 0.30f, 0.95f }; // nyx purple
    bool accentOverride = false; // false = use the selected theme's own accent
    // master switch for everything drawn on screen outside the menu
    // (watermark, keybind list, FOV circle, debug ray). Individual
    // toggles below still gate each piece.
    bool hudEnabled = true;
    bool watermark = true;       // top-right HUD pill
    bool keybindList = true;     // top-left active-binds HUD
    float uiScale = 1.f;        // imgui font/global scale
    // movement suite (humanoid writes - originals restored on disable)
    bool moveSpeedOn = false; float moveSpeed = 24.f;  // walkspeed 16-100
    bool jumpPowerOn = false; float jumpPower = 50.f;  // 0-300
    bool flyOn = false; int flyKey = 0x56; float flySpeed = 40.f;   // V, experimental
    bool spinOn = false; int spinKey = 0x42; float spinSpeed = 720.f; // B deg/s, experimental
    bool antiAfk = false;
    float aimbotSpeed = 1.f;    // mouse movement multiplier 0.1-3.0
};

extern Settings g_cfg;

inline const char* NYX_VERSION = "55";

namespace config
{
    // Load returns false (leaving g_cfg untouched) when the file can't be opened,
    // so loading a missing/typo'd config can never wipe current settings to defaults.
    bool Load(const char* path = "config\\nyx.cfg");
    bool Save(const char* path = "config\\nyx.cfg");
}
