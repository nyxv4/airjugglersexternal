#pragma once
#include <Windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>
#include <map>
#include "ui_preferences.h"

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
    // 0=midnight 1=incognito 2=neon 3=light 4=vape 5=nyx 6=cherry 7=ocean 8=matcha 9=matcha v2
    int uiTheme = 10;
    bool uiAnimations = true;   // allow menu motion and status pulses
    bool uiFade = true;
    bool uiParticles = false;
    nyx::ui::Colors uiColors{};
    float uiOpacity = 0.97f;    // overall window background alpha 0.5-1.0
    int uiLayout = 1;           // 0 = classic, 1 = floating panels
    float accent[3] = { 0.55f, 0.30f, 0.95f }; // nyx purple
    bool accentOverride = false; // false = use the selected theme's own accent
    // master switch for everything drawn on screen outside the menu
    // (watermark, keybind list, FOV circle, debug ray). Individual
    // toggles below still gate each piece.
    bool hudEnabled = true;
    bool watermark = true;       // top-right HUD pill
    bool keybindList = true;
    bool keybindLocked = true;
    bool keybindActiveOnly = false;
    bool moduleList = true;         // right-edge list of active modules (vape)
    float keybindX = 0.f, keybindY = 0.f; // fraction of available travel
    float uiScale = 1.f;        // imgui font/global scale
    // movement suite (humanoid writes - originals restored on disable)
    bool moveSpeedOn = false; float moveSpeed = 24.f;  // walkspeed 16-100
    bool jumpPowerOn = false; float jumpPower = 50.f;  // 0-300
    bool flyOn = false; int flyKey = 0x56; float flySpeed = 40.f;   // V, experimental
    bool spinOn = false; int spinKey = 0x42; float spinSpeed = 720.f; // B deg/s, experimental
    int spinAxis = 1;             // 0=X 1=Y 2=Z
    bool antiAfk = false;
    float aimbotSpeed = 1.f;    // mouse movement multiplier 0.1-3.0

    // ---------------- valex parity additions ----------------
    // aimbot extras
    bool aimbotSticky = false;   // sticky aim: keep same target while held
    int  aimbotPart = 0;         // 0=head 1=upper torso 2=root 3=closest limb
    bool aimbotMinDistOn = false; float aimbotMinDist = 0.f; // studs
    bool aimbotInvisCheck = false; // skip invisible players
    bool aimbotFfCheck = true;     // skip forcefield-protected players
    float aimbotShakeAmt = 1.f;    // amplitude multiplier on shake X/Y
    bool aimbotStab = false;  float aimbotStabStr = 0.5f;    // step-size cap
    bool aimbotSpeedStab = false; float aimbotStabSpeed = 1.f; // dist-scaled cap
    bool aimbotDropComp = false; float aimbotDropAmt = 2.f;  // px lift per 10 studs
    int  aimbotMethod = 0;         // 0=mouse move 1=camera write (needs cam rot offset)
    int  aimbotCurve = 0;          // 0=linear 1=bezier ease-out 2=ease-in
    int  aimbotPath = 0;           // 0=straight 1=arc 2=sine wave
    float aimbotPathInt = 0.5f;    // path strength 0-1
    bool aimbotDpiRestrict = false; float aimbotDpiValue = 800.f;
    bool antiAimOn = false;        // jitter own rotation so enemies whiff

    // kill all / unfair / mass tp (position writes on our + their HRPs)
    bool killAllOn = false; int killAllKey = 0; int killAllPos = 0; // 0 behind 1 above 2 below
    float killAllDist = 3.f; float killAllCycle = 0.5f; float killAllDur = 1.0f;
    bool killAllLook = true; bool killAllRand = false;
    bool killAllSkipTeam = true; bool killAllSkipWl = true;
    bool unfairOn = false;         // loop-teleport behind the current aimbot target
    bool massTpOn = false; int massTpKey = 0; int massTpMode = 0;
    float massTpDist = 6.f; float massTpHeight = 0.f; float massTpCooldown = 0.8f;
    bool massTpSkipTeam = true; bool massTpSkipWl = true;

    // physics exploits
    bool noclipOn = false; int noclipKey = 0; int noclipMode = 0; float noclipSpeed = 1.f;
    bool infJumpOn = false; int infJumpKey = VK_SPACE; int infJumpMode = 0; float infJumpHeight = 50.f;
    bool clickTpOn = false; float clickTpDist = 500.f;
    bool antiFlingOn = false; int antiFlingMode = 0; float antiFlingVel = 90.f;
    bool antiFlingStab = true; bool antiFlingResetVel = true; bool antiFlingResetTp = false;
    bool hipHeightOn = false; float hipHeight = 2.f;
    bool highTpOn = false; int highTpKey = 0; int highTpMode = 0;
    float highTpHeight = 60.f; float highTpIntensity = 1.f;
    bool highTpSmooth = true; bool highTpReset = true;
    bool cframeSpeedOn = false; float cframeSpeed = 1.5f;
    bool autoStrafeOn = false; float autoStrafeSpeed = 30.f;
    bool floatOn = false; int floatKey = 0; int floatPattern = 0;
    float floatSpeed = 3.f; float floatIntensity = 1.f; float floatMaxSpeed = 50.f;
    int floatKeyMode = 0;

    // visuals extras
    int  espBoxMethod = 0;            // 0=2D box 1=3D box
    float espBoxColor[3] = { 1.f, 0.31f, 0.31f };
    bool espBeacons = false;          // vertical beam markers
    bool espVelocity = false;         // movement direction line
    bool espLocalCircle = false;      // circle around own player
    bool espTrails = false;           // position trail
    bool espChest3d = false; int espChestShape = 0;  // 0=box 1=sphere
    bool espHead3d = false; int espHeadShape = 0;
    bool espRadar = false;
    bool espLookLine = false; float espLookColor[3] = { 1.f, 1.f, 1.f };
    bool espDirArrow = false;
    bool espOffscreen = false;
    bool espPingWave = false;
    bool espTeamEsp = false; int espTeamPos = 0;      // 0=above name 1=below box
    float espTeamCol[3] = { 0.31f, 0.78f, 0.47f };
    float espEnemyCol[3] = { 1.f, 0.31f, 0.31f };
    bool espTool = false;             // held-tool label
    bool espHighlightLocal = false;   // outline around own character
    bool espDick = false;             // joke shape from the valex feature list

    // crosshair overlay
    bool xhOn = false; int xhType = 0;          // 0=cross 1=dot 2=circle 3=cross+dot
    float xhSize = 12.f; float xhThick = 2.f; float xhGap = 5.f; float xhRot = 0.f;
    float xhAlpha = 1.f; float xhOutThick = 1.f; float xhShadow = 1.5f; float xhShadowA = 0.55f;
    bool xhDot = true;
    float xhColor[3] = { 1.f, 1.f, 1.f }; float xhOutColor[3] = { 0.f, 0.f, 0.f };
    float xhShadowColor[3] = { 0.f, 0.f, 0.f };
    bool xhUseGrad = false; float xhGradA[3] = { 1.f, 0.f, 0.f }; float xhGradB[3] = { 0.f, 0.f, 1.f };
    bool xhDynGap = false; bool xhDynThick = false; bool xhDynColor = false;
    bool xhPulse = false; float xhPulseSpeed = 1.f;
    bool xhSpin = false; float xhSpinSpeed = 45.f;   // deg/s
    bool xhRainbow = false; float xhRainbowSpeed = 1.f;

    // game-based
    bool gameDetect = true;           // auto place-id detection
    bool gameAutoLoad = false;        // load config\<placeid>.cfg on join
    bool gameNotify = true;           // toast on game change
    bool coordsHud = false;           // world coords readout (bottom-left)
    std::vector<uint64_t> gameFavs;   // favorite place ids

    // settings tab extras
    bool customFov = false; float fovValue = 70.f;
    bool vsync = false;               // swapchain present interval
    float watermarkColor[3] = { 0.55f, 0.30f, 0.95f };
    bool watermarkUseCustom = false;

    // explorer (instance teleport)
    float tpHeight = 3.f;
    bool tpFace = true;

    // player list (whitelist=skip in combat, blacklist=priority mark)
    float orbitSpeed = 4.f;
    std::string autoload;             // config name to auto-load at boot

    // ---------------- catvape parity additions ----------------
    // killaura: ported to the leaked CatV5 algorithm (games/universal.lua)
    float kaSwingRange = 13.f;   // studs (1-30) - detection radius
    float kaAttackRange = 13.f;  // studs (1-30) - click range
    float kaMaxAngle = 90.f;     // facing cone degrees (1-360)
    int   kaMaxTargets = 10;     // candidate cap (1-10)
    float kaCpsMin = 12.f;       // attacks/sec two-slider (1-20)
    float kaCpsMax = 12.f;
    bool  kaRequireMouse = false; // Require mouse down
    bool  kaFaceTarget = false;   // rotate own root toward target[1]
    bool  kaHitreg = false;       // pace swings at the acceptance edge (lua SwordTiming)
    float kaHitPeriodMs = 296.f;  // ms between swings (lua SafeSpacing 295 / floor 292)
    bool  kaBlink = true;         // step local root toward target around each swing
    float kaBlinkStep = 2.f;      // studs per blink (0.5-4)
    float kaBlinkMs = 60.f;       // hold window before restoring (30-150)

    // velocity / anti-knockback (bedwars Velocity: hooks applyKnockback
    // there - here it scales anomalous velocity by the same % values)
    bool  cvVelOn = false;
    float cvVelH = 0.f;          // horizontal % kept (0-100)
    float cvVelV = 0.f;          // vertical % kept (0-100)
    float cvVelChance = 100.f;   // % roll per knockback event
    bool  cvVelTargeting = false; // only when an enemy is within 50 st

    // speed (bedwars Speed, CFrame mode)
    bool  cvSpeedOn = false;
    float cvSpeedVal = 23.f;     // 1-23 studs
    bool  cvSpeedWall = true;
    bool  cvSpeedBoost = true;   // damage boost
    bool  cvSpeedAutoJump = false;
    bool  cvSpeedAlwaysJump = false;

    // fly (bedwars Fly)
    bool  cvFlyOn = false;
    float cvFlySpeed = 23.f;     // 1-23
    float cvFlyVert = 50.f;      // 1-150
    bool  cvFlyWall = true;
    bool  cvFlyTpDown = true;

    // jumps (universal catvape)
    bool  cvHighJumpOn = false;
    int   cvHighJumpMode = 0;    // 0 Velocity 1 CFrame 2 Instant
    float cvHighJumpVel = 50.f;  // 1-150
    bool  cvHighJumpAutoDisable = true;
    bool  cvLongJumpOn = false;
    int   cvLongJumpMode = 0;    // 0 Velocity 1 CFrame
    float cvLongJumpSpeed = 50.f;// 1-150
    bool  cvLongJumpAutoDisable = true;

    // auto clicker (bedwars AutoClicker)
    bool  cvAcOn = false;
    float cvAcCpsMin = 7.f, cvAcCpsMax = 7.f;       // 1-9
    bool  cvAcBlocks = true;                        // place blocks (RMB)
    float cvAcBlockMin = 12.f, cvAcBlockMax = 12.f; // 1-20

    int   antiVoidMode = 0;      // 0 = teleport to peak, 1 = velocity (vel.y=100)
    bool  cvHealthHud = false;   // centered health readout (catvape Health)

    // esp additions
    bool  cvBedEsp = false;      // beds (models containing a Blanket part)
    bool  cvStorageEsp = false;  // chests
    bool  cvItemAmount = true;   // "x{Amount}" suffix on item drops

    // hitboxes: catvape 'Player' formula - welded box (3+E/5,6+E/5,3+E/5)
    bool  hitboxCv = false;
    float hitboxCvExpand = 14.4f; // 0-14.4 studs

    // ---------------- minexe parity additions ----------------
    // killaura extras (minexe KillAura module)
    int   kaTargetMode = 0;        // 0 Distance (nearest), 1 Health (lowest)
    float kaAirHitChance = 100.f;  // % chance to hit airborne targets
    int   kaSwingMode = 0;         // 0 normal, 1 swing only, 2 no swing (aim only)
    bool  kaLimitToItems = true;   // only swing while holding a sword
    bool  kaTargetNpcs = false;    // include g_npcs candidates
    float hitboxCvX = 2.f, hitboxCvY = 2.f, hitboxCvZ = 1.f; // minexe native sizes 2x2x1

    // Floating menu options. kaSwingRange remains the legacy target radius.
    bool kaTargetPlayers = true;
    float kaSwingLimit = 0.f;
    float kaAttackDelay = 0.f;
    bool kaFreshAim = false;
    bool kaRateLimit = false;
    int kaClicksPerTen = 35;
    bool aimSwordOnly = false;
    bool projectileAim = false;
    int projectilePart = 1;
    float projectileFov = 400.f;
    float projectileMs = 100.f;
    bool projectileTeam = true;
    bool projectileWall = false;
    bool triggerSword = false;
    float triggerAngle = 360.f;
    float triggerRange = 0.f;
    float triggerCps = 8.33f;
    bool fastPlace = false;
    bool collectMetal = true;
    bool collectBees = true;
    bool collectStars = true;
    int collectKey = 69;
    bool espKitRender = false;
    bool espHitFlash = false;
    bool espDrops = true;
    bool espCrops = true;
    bool espGenerators = true;
    bool uiUncap = false;
    std::map<std::string, bool> uiPreviewOn;
    std::map<std::string, float> uiPreviewFloats;
    std::map<std::string, int> uiPreviewInts;
    float minPanelPos[8][2] = {
        { 11.f, 93.f }, { 237.f, 88.f }, { 1131.f, 95.f }, { 908.f, 95.f },
        { 460.f, 93.f }, { 684.f, 93.f }, { 461.f, 611.f }, { 685.f, 455.f }
    };
    unsigned char minPanelFlags[8] = { 0, 1, 1, 1, 1, 1, 1, 1 };
    unsigned minLayoutRevision = 0;

    // overlay/app (minexe Settings tab) - streamproof already exists as g_cfg.streamproof
    bool  mxHideConsole = false;   // hide our console window (reset each launch)
    bool  mxInfoBar = false;       // top bar: fps + session time + roblox name
    int   mxOverlayFps = 144;      // overlay fps cap while menu closed (30-500)
    bool  mxMenuRefresh = true;    // menu runs at refresh rate while open

    // intel (minexe Intel tab)
    bool  mxBedAlarm = false;      // toast when enemy nears YOUR bed
    float mxBedAlarmRadius = 30.f;
    bool  mxPearlAlert = false;    // icon above enemies holding a telepearl
    bool  mxShowAffects = false;   // status-effect icons above enemies
    bool  mxRecallSpy = false;     // "Recalling" label above recalling players
    bool  mxCounter = false;       // counts of scanned esp objects in a panel
    bool  mxBedDefense = false;    // defense blocks + count above beds
    bool  mxInventoryEsp = false;  // enemy armor + held item beside box
    bool  mxCyclerNotify = false;  // toast N sec before gen drop
    float mxCyclerEarly = 2.f;

    // blatant (minexe Blatant tab)
    bool  mxFling = false;         // spin root into nearest enemy
    float mxFlingPower = 150.f;    // spin rad/s while flinging
    bool  mxFreecam = false;
    int   mxFreecamKey = 0; int mxFreecamMode = 0;
    float mxFreecamSpeed = 60.f;
    bool  mxHeadless = false;      // shrink own head to 0
    bool  mxAutoCollect = false;   // press E near prompt objects
    int   mxSpectate = -1;         // player index to spectate (-1 off)

    // world visuals (minexe World section)
    bool  mxNoFog = false;
    bool  mxBrightnessOn = false; float mxBrightness = 1.f;
    bool  mxExposureOn = false;   float mxExposure = 0.f;
    bool  mxViewmodel = false;
    float mxVmForward = 0.f, mxVmRight = 0.f, mxVmUp = 0.f; // tool grip offsets
    bool  mxHybrid = false;        // inject the in-process payload (minexe 'Hybrid Mode')
    bool  mxHybridWrites = false;  // route hitbox/speed writes through the payload (requires Hybrid)
};

extern Settings g_cfg;

inline const char* NYX_VERSION = "58";

namespace config
{
    // Keep profiles beside this installation even if a shortcut or launcher
    // supplies a different working directory.
    const std::filesystem::path& Directory();
    std::filesystem::path ProfilePath(const std::string& name);

    // Load returns false (leaving g_cfg untouched) when the file can't be opened,
    // so loading a missing/typo'd config can never wipe current settings to defaults.
    bool Load(const std::filesystem::path& path = ProfilePath("nyx"));
    bool Save(const std::filesystem::path& path = ProfilePath("nyx"));
}
