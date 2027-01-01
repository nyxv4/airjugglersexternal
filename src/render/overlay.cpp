// NYX External v53 - clean rebuild.
//
// Previous builds accreted ~3,700 lines in this one file plus a pile of
// workarounds for bugs that turned out to be single wrong lines (hitbox map
// keyed by primitive but checked as a part, attribute component id 11 that
// no longer exists, a Bedwars gate that trusted a possibly-zero PlaceId
// offset). This rebuild keeps the proven traversal/projection core and
// rewrites everything above it in sections:
//
//   input helpers -> player cache -> bedwars gate -> occluders ->
//   ESP (players, hitbox bounds, skeleton, objects) -> aimbot/killaura ->
//   hitbox expander -> hitfix -> movement/trigger/anti-* ->
//   HUD (master-toggleable) -> menu -> DX11 host + main loop
//
// External killaura note: an external process cannot call the game's sword
// remote (that needs in-process Knit/Client access). What externals *can*
// do - and what this does - is snap the crosshair onto a valid target in
// range and send a real mouse click via SendInput at the configured CPS,
// only once the crosshair is actually on the target. Same for the aimbot:
// relative mouse movement, levelled by clamped smoothing.

#include "overlay.h"
#include "imgui.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"
#include "memory.h"
#include "hybrid.h"
#include "hybrid_proto.h"
#include "offsets.h"
#include "sdk.h"
#include "settings.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_input.h"
#include "ui_panels.h"
#include "ui_bind_panel.h"
#include "ui_min_menu.h"
#include <dwmapi.h>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <iterator>
#include <regex>
#include <cmath>
#include <cstdarg>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <map>
#include <deque>
#include <unordered_map>
#include <unordered_set>

#define OFF(cls, field) offsets::Get(cls, field)
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

Overlay g_overlay;
ImFont* g_nyxFontBold = nullptr; // segoeuib, set in Create() (declared in ui_widgets.h)
static std::atomic<bool> g_running{ true };
static int g_width = 0, g_height = 0;
static DWORD g_resolveFailSince = 0; // attach ok but Resolve keeps failing

// set by the deferred update check in main.cpp once a new exe is staged -
// exit cleanly so the bat can swap + relaunch (update check runs off the
// startup path now, so a slow GitHub no longer delays the window)
extern std::atomic<bool> g_nyxUpdatePending;

// ── centralized hybrid gate ────────────────────────────────────────────────
// One place decides whether in-process functionality is available: the user
// enabled it AND the payload is heartbeating. Dependent features call this;
// when it flips off they are force-disabled and their resources cleaned up.
static bool HybridReady() { return g_cfg.mxHybrid && hybrid::Active(); }

// hybrid write path: mxHybridWrites routes Primitive.Size writes through the
// injected payload (kOpWriteF32 x3) so they never touch WriteProcessMemory.
// Falls back to WPM automatically while the payload is still coming up.
static void WriteSize(uintptr_t primAddr, const Vec3& v)
{
    if (g_cfg.mxHybridWrites && HybridReady())
    {
        uintptr_t out;
        hybrid::Call(kOpWriteF32, primAddr, 0, v.x, 0, 0, out) &&
        hybrid::Call(kOpWriteF32, primAddr + 4, 0, v.y, 0, 0, out) &&
        hybrid::Call(kOpWriteF32, primAddr + 8, 0, v.z, 0, 0, out);
        return;
    }
    g_mem.Write<Vec3>(primAddr, v);
}

// ------------------------------------------------------------------ log ---
static void Log(const char* fmt, ...)
{
    static std::mutex logMtx;
    std::lock_guard<std::mutex> lk(logMtx);
    std::ofstream f("nyx_debug.log", std::ios::app);
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now);
    tm lt{}; localtime_s(&lt, &t);
    char tb[32]; strftime(tb, sizeof(tb), "%H:%M:%S", &lt);
    f << "[" << tb << "] ";
    va_list ap; va_start(ap, fmt);
    char buf[512]; vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    f << buf << "\n";
}

// called from sdk.cpp attribute diagnostics
void NyxAttrDebug(const char* fmt, ...)
{
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    std::ofstream f("nyx_debug.log", std::ios::app);
    va_list ap; va_start(ap, fmt);
    char buf[512]; vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    f << "[attr] " << buf << "\n";
}

// ------------------------------------------------------------- frame dt ---
static float g_frameDt = 0.016f;
static double g_shakeTimer = 0.0;
static Vec3 g_moveVel{}, g_moveAngVel{}; // local root velocity (crosshair dynamic flags)

static uint32_t g_rngState = 0x9E3779B9u;
static float Rand01()
{
    uint32_t x = g_rngState;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g_rngState = x;
    return (x >> 8) * (1.f / 16777216.f);
}

static std::string ToLower(std::string s)
{
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static float VecLen(const Vec3& v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
static Vec3 VecSane(const Vec3& v)
{
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return {};
    if (VecLen(v) > 500.f) return {};
    return v;
}

// ---------------------------------------------------------- input utils ---
static bool key_down(int vk) { return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

static void mouse_move(int dx, int dy)
{
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = dx; in.mi.dy = dy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &in, sizeof(in));
}

static bool mouse_click()
{
    INPUT in[2]{};
    in[0].type = INPUT_MOUSE; in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    const UINT sent = SendInput(2, in, sizeof(in[0]));
    if (sent == 1) SendInput(1, &in[1], sizeof(in[1]));
    return sent == 2;
}

static void mouse_rclick()
{
    INPUT in[2]{};
    in[0].type = INPUT_MOUSE; in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    SendInput(2, in, sizeof(in[0]));
}

// subpixel accumulation - fractional pixels carry over between frames
// instead of truncating into a permanent aim deadzone
static float g_aimAccX = 0.f, g_aimAccY = 0.f;
static void AimMove(float dxPx, float dyPx)
{
    g_aimAccX += dxPx; g_aimAccY += dyPx;
    int mx = (int)g_aimAccX, my = (int)g_aimAccY;
    g_aimAccX -= mx; g_aimAccY -= my;
    if (mx || my) mouse_move(mx, my);
}

// activation: 0 = hold key, 1 = press key to toggle, 2 = always on
static bool ActKey(int key, int mode, bool& toggled, bool& wasDown)
{
    bool down = key_down(key);
    if (mode == 1 && down && !wasDown) toggled = !toggled;
    wasDown = down;
    if (mode == 2) return true;
    return mode == 1 ? toggled : down;
}
static const char* const kActModes[] = { "Hold key", "Toggle key", "Always on" };

// true when Roblox (or our own overlay, so the menu stays usable) is foreground
static bool GameFocused()
{
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == g_overlay.hwnd) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid != 0 && pid == g_mem.pid;
}

static const char* VkName(int vk)
{
    switch (vk)
    {
    case VK_LSHIFT: return "LSHIFT"; case VK_RSHIFT: return "RSHIFT";
    case VK_LCONTROL: return "LCTRL"; case VK_RCONTROL: return "RCTRL";
    case VK_LMENU: return "LALT"; case VK_RMENU: return "RALT";
    case VK_INSERT: return "INSERT"; case VK_DELETE: return "DELETE";
    case VK_HOME: return "HOME"; case VK_END: return "END";
    case VK_PRIOR: return "PGUP"; case VK_NEXT: return "PGDN";
    case VK_F1: return "F1"; case VK_F2: return "F2"; case VK_F3: return "F3";
    case VK_F4: return "F4"; case VK_F5: return "F5"; case VK_F6: return "F6";
    case VK_F7: return "F7"; case VK_F8: return "F8"; case VK_F9: return "F9";
    case VK_F10: return "F10"; case VK_F11: return "F11"; case VK_F12: return "F12";
    case VK_SPACE: return "SPACE"; case VK_TAB: return "TAB";
    case VK_RETURN: return "ENTER"; case VK_BACK: return "BACKSPACE";
    case VK_ESCAPE: return "ESC"; case VK_CAPITAL: return "CAPS";
    }
    if (vk >= 'A' && vk <= 'Z') { static char b[2]; b[0] = (char)vk; b[1] = 0; return b; }
    if (vk >= '0' && vk <= '9') { static char b[2]; b[0] = (char)vk; b[1] = 0; return b; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { static char b[8]; snprintf(b, 8, "NUM%d", vk - VK_NUMPAD0); return b; }
    if (vk >= VK_F13 && vk <= VK_F24) { static char b[8]; snprintf(b, 8, "F%d", vk - VK_F13 + 13); return b; }
    static char b[16]; snprintf(b, 16, "VK%02X", vk); return b;
}

// -------------------------------------------------------------- kit esp ---
// Bedwars kit ids arrive in replicated attributes (PlayingAsKit /
// PlayingAsKits on the Player instance - the same source the internal
// script reads). Labels/colours keyed by those ids, specific first.
struct KitEntry { const char* key; const char* label; ImU32 col; };
static const KitEntry kKits[] = {
    { "spirit_assassin", "SPIRIT ASSASSIN", IM_COL32(90, 70, 120, 255) },
    { "void_regent", "VOID REGENT", IM_COL32(140, 100, 240, 255) },
    { "void_knight", "VOID KNIGHT", IM_COL32(120, 90, 220, 255) },
    { "voidknight", "VOID KNIGHT", IM_COL32(120, 90, 220, 255) },
    { "void_hunter", "VOID HUNTER", IM_COL32(110, 80, 200, 255) },
    { "block_kicker", "BLOCK KICKER", IM_COL32(200, 160, 60, 255) },
    { "blockkicker", "BLOCK KICKER", IM_COL32(200, 160, 60, 255) },
    { "elk_master", "ELK MASTER", IM_COL32(160, 110, 60, 255) },
    { "elkmaster", "ELK MASTER", IM_COL32(160, 110, 60, 255) },
    { "black_market", "BLACK MARKET", IM_COL32(60, 50, 70, 255) },
    { "ghost_catcher", "GHOST CATCHER", IM_COL32(160, 200, 230, 255) },
    { "sheep_herder", "SHEEP HERDER", IM_COL32(220, 220, 240, 255) },
    { "star_collector", "STAR COLLECTOR", IM_COL32(240, 220, 90, 255) },
    { "metal_detector", "METAL DETECTOR", IM_COL32(170, 170, 180, 255) },
    { "farmer_cletus", "FARMER", IM_COL32(140, 190, 80, 255) },
    { "winter_lady", "WINTER LADY", IM_COL32(160, 210, 240, 255) },
    { "kitslinger", "KITSLINGER", IM_COL32(200, 60, 140, 255) },
    { "eldertree", "ELDERTREE", IM_COL32(90, 160, 70, 255) },
    { "gingerbread", "GINGERBREAD", IM_COL32(200, 120, 60, 255) },
    { "earthshaper", "EARTHSHAPER", IM_COL32(150, 110, 70, 255) },
    { "venomancer", "VENOMANCER", IM_COL32(90, 160, 60, 255) },
    { "battlemage", "BATTLEMAGE", IM_COL32(120, 100, 220, 255) },
    { "necromancer", "NECROMANCER", IM_COL32(70, 50, 90, 255) },
    { "summoner", "SUMMONER", IM_COL32(90, 200, 120, 255) },
    { "tinker", "TINKER", IM_COL32(200, 160, 80, 255) },
    { "hannah", "HANNAH", IM_COL32(230, 150, 200, 255) },
    { "dasher", "DASHER", IM_COL32(120, 200, 230, 255) },
    { "regent", "REGENT", IM_COL32(170, 130, 230, 255) },
    { "jade", "JADE", IM_COL32(60, 190, 110, 255) },
    { "aery", "AERY", IM_COL32(140, 200, 230, 255) },
    { "berserker", "BERSERKER", IM_COL32(200, 60, 50, 255) },
    { "disruptor", "DISRUPTOR", IM_COL32(200, 80, 160, 255) },
    { "mimic", "MIMIC", IM_COL32(160, 140, 110, 255) },
    { "yeti", "YETI", IM_COL32(190, 220, 240, 255) },
    { "kaliyah", "KALIYAH", IM_COL32(220, 90, 200, 255) },
    { "phoenix", "PHOENIX", IM_COL32(240, 120, 50, 255) },
    { "raven", "RAVEN", IM_COL32(60, 60, 80, 255) },
    { "ninja", "NINJA", IM_COL32(50, 50, 60, 255) },
    { "pyro", "PYRO", IM_COL32(230, 90, 40, 255) },
    { "tank", "TANK", IM_COL32(140, 140, 150, 255) },
    { "golem", "GOLEM", IM_COL32(130, 120, 110, 255) },
    { "pirate", "PIRATE", IM_COL32(80, 110, 160, 255) },
    { "crypt", "CRYPT", IM_COL32(90, 70, 60, 255) },
    { "sorcerer", "SORCERER", IM_COL32(140, 100, 230, 255) },
    { "engineer", "ENGINEER", IM_COL32(200, 150, 80, 255) },
    { "lancer", "LANCER", IM_COL32(170, 170, 190, 255) },
    { "tracking", "TRACKING", IM_COL32(100, 160, 220, 255) },
    { "artificer", "ARTIFICER", IM_COL32(200, 140, 90, 255) },
    { "demon", "DEMON", IM_COL32(180, 40, 40, 255) },
    { "guardian", "GUARDIAN", IM_COL32(160, 170, 200, 255) },
    { "rogue", "ROGUE", IM_COL32(80, 80, 90, 255) },
    { "paladin", "PALADIN", IM_COL32(230, 200, 80, 255) },
    { "davey", "DAVEY", IM_COL32(90, 140, 220, 255) },
    { "airbender", "AIRBENDER", IM_COL32(120, 200, 230, 255) },
    { "hatter", "HATTER", IM_COL32(140, 100, 160, 255) },
    { "mage", "MAGE", IM_COL32(90, 120, 230, 255) },
    { "archer", "ARCHER", IM_COL32(90, 170, 90, 255) },
    { "assassin", "ASSASSIN", IM_COL32(60, 60, 70, 255) },
    { "warrior", "WARRIOR", IM_COL32(140, 100, 230, 255) },
    { "wizard", "WIZARD", IM_COL32(140, 100, 230, 255) },
    { "knight", "KNIGHT", IM_COL32(170, 170, 190, 255) },
    { "lucky", "LUCKY", IM_COL32(240, 210, 60, 255) },
    { "mason", "MASON", IM_COL32(160, 160, 170, 255) },
    { "barbarian", "BARBARIAN", IM_COL32(180, 90, 50, 255) },
    { "yuzi", "YUZI", IM_COL32(240, 180, 60, 255) },
    { "vulcan", "VULCAN", IM_COL32(220, 80, 40, 255) },
    { "shadow", "SHADOW", IM_COL32(70, 70, 90, 255) },
    { "phantom", "PHANTOM", IM_COL32(160, 170, 210, 255) },
    { "reaper", "REAPER", IM_COL32(60, 50, 70, 255) },
    { "beast", "BEAST", IM_COL32(140, 110, 70, 255) },
    { "skeleton", "SKELETON", IM_COL32(220, 220, 210, 255) },
    { "zombie", "ZOMBIE", IM_COL32(110, 160, 60, 255) },
    { "alchemist", "ALCHEMIST", IM_COL32(120, 200, 90, 255) },
    { "beekeeper", "BEEKEEPER", IM_COL32(240, 200, 60, 255) },
    { "bigman", "BIGMAN", IM_COL32(140, 100, 70, 255) },
    { "miner", "MINER", IM_COL32(160, 120, 80, 255) },
    { "trapper", "TRAPPER", IM_COL32(150, 110, 70, 255) },
    { "battery", "BATTERY", IM_COL32(240, 200, 60, 255) },
    { "ghost", "GHOST", IM_COL32(170, 190, 220, 255) },
    { "snowman", "SNOWMAN", IM_COL32(200, 220, 240, 255) },
};

static const KitEntry* MatchKit(const std::string& lower)
{
    if (lower.empty() || lower == "none" || lower == "0") return nullptr;
    for (auto& k : kKits)
        if (lower.find(k.key) != std::string::npos) return &k;
    if (lower.size() >= 4)
        for (auto& k : kKits)
            if (strlen(k.key) > lower.size() && std::string(k.key).find(lower) != std::string::npos)
                return &k;
    return nullptr;
}

// ---------------------------------------------------------- player cache --
enum SkelIdx
{
    SK_UPPERT, SK_LOWERT,
    SK_LUA, SK_LLA, SK_LH,
    SK_RUA, SK_RLA, SK_RH,
    SK_LUL, SK_LLL, SK_LF,
    SK_RUL, SK_RLL, SK_RF,
    SK_COUNT
};

struct PlayerBox
{
    float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    float headX = 0, headY = 0;
    Vec3 headWorld{}, headVel{}, rootWorld{};
    std::string name;
    float health = 0, maxHealth = 0;
    float dist = 0;
    bool teammate = false;
    uintptr_t headAddr = 0;
    std::string kit;
    ImU32 kitCol = 0;
    bool kitAttr = false; // kit came from a replicated attribute (reliable)
    bool isNpc = false;
    Vec3 skelPos[SK_COUNT]{};
    bool skelOk = false;
    std::vector<uintptr_t> hitPrims; // prims of the game's Hitbox* parts (fallback Head/HRP)
    std::vector<uintptr_t> espPrims; // all body-part prims (hitbox ESP bounds)
    // valex parity fields
    uintptr_t playerAddr = 0;     // Player instance (0 for npcs)
    uintptr_t hrpAddr = 0;        // root part instance
    uintptr_t humanoid = 0;
    Vec3 upperWorld;              // upper torso world pos (aim-part select)
    Vec3 lookDir;                 // unit forward from hrp rotation (look lines)
    bool invisible = false;       // head transparency > .9 - esp extras skip, aimbot filters
    bool forcefield = false;      // ForceField child on the character
    std::string tool;             // held Tool name (tool esp)
    // minexe intel fields (populated by the per-player attr/child scan)
    std::string affects;          // 'StatusEffect_*' attrs -> ' + ' separated tags
    std::string recall;           // recall-channel attr value (seconds if numeric)
    std::string armor;            // armor-related attr value / accessory names
};

static std::vector<PlayerBox> g_players;
static bool g_localKnocked = false;
static bool g_aimbotActive = false;
static bool g_killauraActive = false;
static bool g_aimbotHadTarget = false;
static float g_localX = 0, g_localY = 0; // roblox client centre (screen px)
static uintptr_t g_localHrpAddr = 0;

static bool IsPartClass(const std::string& c)
{
    return c == "Part" || c == "MeshPart" || c == "UnionOperation" ||
           c == "WedgePart" || c == "CornerWedgePart" || c == "TrussPart" ||
           c == "SpawnLocation" || c == "Seat" || c == "VehicleSeat";
}

struct CachedPlayer
{
    uintptr_t player = 0, character = 0;
    uintptr_t head = 0, hrp = 0, humanoid = 0;
    uintptr_t team = 0;
    int teamId = -1;
    std::string name;
    std::string kit;
    ImU32 kitCol = 0;
    bool kitAttr = false;
    DWORD refreshAt = 0;
    std::vector<uintptr_t> hitPrims;
    std::vector<uintptr_t> espPrims;
    uintptr_t skel[SK_COUNT] = {};
    uintptr_t attrChar = 0;
    DWORD attrScanAt = 0;
    // valex parity: forcefield detection + held-tool name, refreshed
    // with the character scan
    bool forcefield = false;
    std::string tool;
    // minexe intel: status affects, recall channel, armor names
    std::string affects, recall, armor;
};
static std::unordered_map<uintptr_t, CachedPlayer> g_cache;

static Vec3 CachedLocalPos();
static uintptr_t LocalHumanoid();
static uintptr_t LocalHrpPrimitive();

static void RefreshPlayer(CachedPlayer& cp, const Instance& p)
{
    cp.player = p.addr;
    cp.character = p.GetCharacter().addr;
    cp.head = cp.hrp = cp.humanoid = 0;
    cp.hitPrims.clear();
    cp.espPrims.clear();
    memset(cp.skel, 0, sizeof(cp.skel));
    cp.team = g_mem.ReadPtr(p.addr + OFF("Player", "Team"));
    cp.teamId = -1;
    cp.kit.clear();
    cp.kitAttr = false;
    cp.name = p.GetName();
    cp.forcefield = false;
    cp.tool.clear();
    cp.armor.clear();
    cp.refreshAt = GetTickCount() + 500 + (DWORD)((p.addr >> 4) % 200);

    Instance ch(cp.character);
    if (!ch) return;

    // kit tools in backpack/character as a weak fallback only - attribute
    // values (below) override these, and names are never guessed.
    auto tryKitName = [&](const std::string& n) {
        if (!cp.kit.empty()) return;
        std::string ln = ToLower(n);
        if (ln.find("_kit") == std::string::npos) return;
        if (auto* k = MatchKit(ln)) { cp.kit = k->label; cp.kitCol = k->col; }
    };
    for (auto& c : p.GetChildren())
    {
        tryKitName(c.GetName());
        if (ToLower(c.GetName()).find("backpack") != std::string::npos)
            for (auto& b : c.GetChildren()) tryKitName(b.GetName());
    }

    std::vector<uintptr_t> hbOnly;
    uintptr_t headPrim = 0, hrpPrim = 0;
    static const struct { const char* n; int i; } skMap[] = {
        { "UpperTorso", SK_UPPERT }, { "LowerTorso", SK_LOWERT },
        { "LeftUpperArm", SK_LUA }, { "LeftLowerArm", SK_LLA }, { "LeftHand", SK_LH },
        { "RightUpperArm", SK_RUA }, { "RightLowerArm", SK_RLA }, { "RightHand", SK_RH },
        { "LeftUpperLeg", SK_LUL }, { "LeftLowerLeg", SK_LLL }, { "LeftFoot", SK_LF },
        { "RightUpperLeg", SK_RUL }, { "RightLowerLeg", SK_RLL }, { "RightFoot", SK_RF },
    };
    for (auto& c : ch.GetChildren())
    {
        std::string cn = c.GetName();
        tryKitName(cn);
        std::string cls = c.GetClassName();
        if (cn == "Head") cp.head = c.addr;
        else if (cn == "HumanoidRootPart") cp.hrp = c.addr;
        else if (cn == "Torso" && !cp.hrp) cp.hrp = c.addr;
        for (auto& s : skMap) if (cn == s.n) { cp.skel[s.i] = c.addr; break; }
        if (!cp.humanoid && cls == "Humanoid") cp.humanoid = c.addr;
        if (cls == "ForceField") cp.forcefield = true;
        if (cls == "Tool") cp.tool = c.GetName();
        if (cls == "Accessory" || cls == "Hat")
        {
            std::string la = ToLower(cn);
            if (la.find("armor") != std::string::npos ||
                la.find("helmet") != std::string::npos ||
                la.find("chestplate") != std::string::npos ||
                la.find("boots") != std::string::npos ||
                la.find("gauntlet") != std::string::npos)
            {
                if (!cp.armor.empty()) cp.armor += " / ";
                cp.armor += cn;
            }
        }
        if (IsPartClass(cls))
        {
            uintptr_t prim = g_mem.ReadPtr(c.addr + OFF("BasePart", "Primitive"));
            if (!prim) continue;
            if (cp.espPrims.size() < 24) cp.espPrims.push_back(prim);
            // Bedwars ships hidden HitboxHead/HitboxBody parts - those are
            // what the game's own swing ray tests, so they're what the
            // expander/hitfix write. Fall back to Head/HRP prims only when
            // a game has no Hitbox* parts at all.
            if (cn.find("Hitbox") != std::string::npos) hbOnly.push_back(prim);
            else if (cn == "Head") headPrim = prim;
            else if (cn == "HumanoidRootPart") hrpPrim = prim;
        }
    }
    if (!hbOnly.empty()) cp.hitPrims = std::move(hbOnly);
    else { if (headPrim) cp.hitPrims.push_back(headPrim); if (hrpPrim) cp.hitPrims.push_back(hrpPrim); }

    // replicated attributes: TeamID + kit (PlayingAsKit(s) etc). These are
    // the reliable sources - scanned at most every 4s per player.
    {
        DWORD now = GetTickCount();
        bool charChanged = (cp.attrChar != cp.character);
        if ((now >= cp.attrScanAt) || charChanged)
        {
            cp.attrChar = cp.character;
            cp.attrScanAt = now + 4000;
            cp.affects.clear();
            cp.recall.clear();
            std::string dump;
            auto scanAttrs = [&](const Instance& inst, const char* tag) {
                for (auto& [k, v] : inst.GetAttributes(false))
                {
                    std::string lk = ToLower(k);
                    if (lk == "teamid")
                    {
                        try { cp.teamId = std::stoi(v); } catch (...) { cp.teamId = -1; }
                    }
                    if (lk.find("kit") != std::string::npos)
                    {
                        if (auto* kk = MatchKit(ToLower(v)))
                        {
                            cp.kit = kk->label; cp.kitCol = kk->col; cp.kitAttr = true;
                        }
                        else if (!v.empty() && v.size() <= 24 && v != "0")
                        {
                            cp.kit = "KIT " + v;
                            for (auto& c : cp.kit) c = (char)toupper((unsigned char)c);
                            cp.kitCol = IM_COL32(190, 170, 235, 255);
                            cp.kitAttr = true;
                        }
                    }
                    // minexe intel: 'StatusEffect_*' -> readable tags,
                    // 'recall*' -> channel seconds, 'armor*' -> armor tier
                    if (lk.find("statuseffect") != std::string::npos)
                    {
                        std::string t = k;
                        if (auto u = t.find('_'); u != std::string::npos) t = t.substr(u + 1);
                        for (auto& ch : t) if (ch == '_') ch = ' ';
                        if (!cp.affects.empty()) cp.affects += " + ";
                        cp.affects += t;
                    }
                    if (lk.find("recall") != std::string::npos) cp.recall = v;
                    if (lk.find("armor") != std::string::npos && v != "0" && v != "none" &&
                        cp.armor.empty()) cp.armor = v;
                    if (dump.size() < 300) { dump += tag; dump += ":"; dump += k; dump += "="; dump += v; dump += " "; }
                }
            };
            scanAttrs(p, "p");
            if (cp.kit.empty() && ch.valid()) scanAttrs(ch, "c");
            static std::unordered_set<uintptr_t> attrLogged;
            if (!dump.empty() && attrLogged.insert(p.addr).second)
                Log("[nyx] attrs p='%s' %s", cp.name.c_str(), dump.c_str());
        }
    }
}

// ---- NPCs/dummies: Workspace models with Head + HRP + Humanoid -----------
struct NpcCache
{
    uintptr_t model = 0;
    std::string name;
    uintptr_t head = 0, hrp = 0, humanoid = 0;
    std::vector<uintptr_t> hitPrims, espPrims;
};
static std::vector<NpcCache> g_npcs;
static DWORD g_npcScanAt = 0;

static void ScanNpcs()
{
    g_npcs.clear();
    auto& w = sdk::Get();
    if (!w.workspace) return;

    std::unordered_set<uintptr_t> playerChars;
    for (auto& [a, cp] : g_cache) if (cp.character) playerChars.insert(cp.character);
    if (w.localPlayer)
    {
        uintptr_t lc = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
        if (lc) playerChars.insert(lc); // never target yourself
    }

    auto scanModel = [&](uintptr_t maddr, const std::string& mname) {
        if (playerChars.count(maddr)) return;
        Instance m(maddr);
        NpcCache n; n.model = maddr; n.name = mname;
        std::vector<uintptr_t> hbOnly;
        uintptr_t headPrim = 0, hrpPrim = 0;
        for (auto& c : m.GetChildren())
        {
            std::string cn = c.GetName();
            std::string cls = c.GetClassName();
            if (cn == "Head") n.head = c.addr;
            else if (cn == "HumanoidRootPart") n.hrp = c.addr;
            else if (cn == "Torso" && !n.hrp) n.hrp = c.addr;
            if (!n.humanoid && cls == "Humanoid") n.humanoid = c.addr;
            if (IsPartClass(cls))
            {
                uintptr_t prim = g_mem.ReadPtr(c.addr + OFF("BasePart", "Primitive"));
                if (!prim) continue;
                if (n.espPrims.size() < 24) n.espPrims.push_back(prim);
                if (cn.find("Hitbox") != std::string::npos) hbOnly.push_back(prim);
                else if (cn == "Head") headPrim = prim;
                else if (cn == "HumanoidRootPart") hrpPrim = prim;
            }
        }
        if (!hbOnly.empty()) n.hitPrims = std::move(hbOnly);
        else { if (headPrim) n.hitPrims.push_back(headPrim); if (hrpPrim) n.hitPrims.push_back(hrpPrim); }
        if (n.head && n.hrp && n.humanoid) g_npcs.push_back(n);
    };

    for (auto& c : Instance(w.workspace).GetChildren())
    {
        std::string cls = c.GetClassName();
        if (cls == "Model") scanModel(c.addr, c.GetName());
        else if (cls == "Folder")
            for (auto& g : c.GetChildren())
                if (g.GetClassName() == "Model") scanModel(g.addr, g.GetName());
    }
}

// ------------------------------------------------------------- local pos --
static Vec3 CachedLocalPos()
{
    static uintptr_t cachedChar = 0, cachedHrp = 0;
    static DWORD refreshAt = 0;
    DWORD now = GetTickCount();
    auto& w = sdk::Get();
    if (!w.localPlayer) return {};

    uintptr_t curChar = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
    if (curChar != cachedChar || now >= refreshAt || !cachedHrp)
    {
        cachedChar = curChar; refreshAt = now + 500; cachedHrp = 0;
        if (curChar)
            for (auto& c : Instance(curChar).GetChildren())
            {
                std::string cn = c.GetName();
                if (cn == "HumanoidRootPart") { cachedHrp = c.addr; break; }
                if (cn == "Torso") cachedHrp = c.addr;
            }
    }
    g_localHrpAddr = cachedHrp;
    return cachedHrp ? Instance::PartPosition(cachedHrp) : Vec3{};
}

static uintptr_t LocalHrpPrimitive()
{
    if (!g_localHrpAddr) return 0;
    return g_mem.ReadPtr(g_localHrpAddr + OFF("BasePart", "Primitive"));
}

static uintptr_t g_moveHum = 0, g_moveChar = 0;
static DWORD g_moveRefresh = 0;

static uintptr_t LocalHumanoid()
{
    auto& w = sdk::Get();
    if (!w.localPlayer) return 0;
    DWORD now = GetTickCount();
    uintptr_t charAddr = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
    if (charAddr != g_moveChar) { g_moveChar = charAddr; g_moveHum = 0; }
    if (now >= g_moveRefresh || !g_moveHum)
    {
        g_moveRefresh = now + 1000;
        g_moveHum = 0;
        if (charAddr)
            for (auto& c : Instance(charAddr).GetChildren())
                if (c.GetClassName() == "Humanoid") { g_moveHum = c.addr; break; }
    }
    return g_moveHum;
}

// The inventory can change on a hotbar swap or a respawn.
static nyx::ka::Item LocalEquipment()
{
    static nyx::ka::Item item = nyx::ka::Item::None;
    static uintptr_t previous = 0;
    static uint64_t refreshAt = 0;
    const auto now = GetTickCount64();
    const auto& w = sdk::Get();
    const uintptr_t character = w.localPlayer
        ? g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance")) : 0;
    if (character != previous || now >= refreshAt)
    {
        nyx::ka::Equipment equipment;
        if (character)
            for (auto& child : Instance(character).GetChildren())
            {
                const auto cls = child.GetClassName();
                if (cls == "Tool" || cls == "Accessory")
                    equipment.observe(cls, ToLower(child.GetName()));
            }
        item = equipment.held();
        previous = character;
        refreshAt = now + 75;
    }
    return item;
}

static bool LocalToolIsBow() { return LocalEquipment() == nyx::ka::Item::Ranged; }
static bool LocalToolIsSword() { return LocalEquipment() == nyx::ka::Item::Melee; }

// ------------------------------------------------------------ team logic --
static int LocalTeamId()
{
    static int cached = -1;
    static DWORD scanAt = 0;
    DWORD now = GetTickCount();
    auto& w = sdk::Get();
    if (!w.localPlayer) return -1;
    if (now >= scanAt)
    {
        scanAt = now + 4000;
        cached = -1;
        for (auto& [k, v] : Instance(w.localPlayer).GetAttributes(false))
        {
            if (ToLower(k) != "teamid") continue;
            try { cached = std::stoi(v); } catch (...) {}
            break;
        }
    }
    return cached;
}

// --------------------------------------------------------- bedwars gate ---
// Lobby place 6872265039 and in-game place 6872274481 share GameId
// 2619619496, so GameId matching also covers private/custom servers of
// the same universe. Unknown place (offset read failed) must NOT block:
// v52 trusted any non-zero garbage read as "not bedwars" and silently
// disabled every combat feature.
static int g_isBedWars = -1; // -1 unknown, 0 no, 1 yes
static DWORD g_placeCheckAt = 0;
static uint64_t g_lastPlaceId = 0, g_lastGameId = 0;

static bool IsBedWars()
{
    if (!g_cfg.bedwarsOnly) return true;
    DWORD now = GetTickCount();
    if (now >= g_placeCheckAt)
    {
        g_placeCheckAt = now + 3000;
        auto& w = sdk::Get();
        if (w.dataModel)
        {
            uint64_t pid = 0, gid = 0;
            uintptr_t pidOff = OFF("DataModel", "PlaceId");
            uintptr_t gidOff = OFF("DataModel", "GameId");
            if (pidOff) pid = g_mem.Read<uint64_t>(w.dataModel + pidOff);
            if (gidOff) gid = g_mem.Read<uint64_t>(w.dataModel + gidOff);
            g_lastPlaceId = pid;
            g_lastGameId = gid;

            // offsets are fetched for the exact attached client build, so a
            // zero here means the read/offset failed - treat as unknown.
            // (PlaceIds now exceed 10^14; magnitude caps misfire.)
            const bool sane = pid != 0;
            bool yes = (gid == 2619619496ULL) || (gid == 6035872082ULL) || // + ranked lobby universe
                       pid == 6872265039ULL || pid == 6872274481ULL ||
                       pid == 6872282384ULL || pid == 6872283856ULL ||
                       pid == 11627040162ULL;
            if (yes) g_isBedWars = 1;
            else if (!sane) g_isBedWars = -1; // read failed: allow, don't gate
            else g_isBedWars = 0;

            if (g_isBedWars == 0)
            {
                // custom place ids inside the bedwars universe report the
                // same GameId (handled above); content is the last resort
                static DWORD contentAt = 0;
                static bool contentYes = false;
                if (now >= contentAt)
                {
                    contentAt = now + 10000;
                    contentYes = false;
                    if (w.localPlayer)
                        for (auto& [k, v] : Instance(w.localPlayer).GetAttributes(false))
                        {
                            std::string lk = ToLower(k);
                            // kit attrs in matches, DisplayELO in ranked lobbies
                            if (lk.find("kit") != std::string::npos || lk == "displayelo") { contentYes = true; break; }
                        }
                    if (!contentYes && w.workspace)
                        for (auto& c : Instance(w.workspace).GetChildren())
                        {
                            std::string cn = ToLower(c.GetName());
                            if (cn.find("bed") != std::string::npos ||
                                cn.find("generator") != std::string::npos ||
                                cn.find("itempedestal") != std::string::npos ||
                                cn.find("buyzone") != std::string::npos ||
                                cn.find("teambase") != std::string::npos) { contentYes = true; break; }
                        }
                    if (contentYes)
                        Log("[nyx] place=%llu game=%llu not listed but bedwars content detected", pid, gid);
                }
                if (contentYes) g_isBedWars = 1;
            }

            static uint64_t lastLoggedKey = 0;
            uint64_t key = pid * 1000003ULL ^ gid;
            if (key != lastLoggedKey)
            {
                lastLoggedKey = key;
                Log("[nyx] place=%llu game=%llu bedwars=%d", pid, gid, g_isBedWars);
            }
        }
    }
    return g_isBedWars != 0;
}

// ------------------------------------------------------------ collect -----
static void CollectPlayers()
{
    g_players.clear();
    auto& w = sdk::Get();
    if (!w.localPlayer) { g_cache.clear(); return; }

    uintptr_t localTeam = g_mem.ReadPtr(w.localPlayer + OFF("Player", "Team"));
    int localTeamId = LocalTeamId();
    Vec3 localPos = CachedLocalPos();

    // local knock state (HumanoidStateID: FallingDown=0, Ragdoll=1, GettingUp=2)
    g_localKnocked = false;
    if (g_cfg.aimbotKnockCheck)
    {
        uintptr_t hum = LocalHumanoid();
        if (hum)
        {
            int st = -1;
            if (g_mem.Read(hum + OFF("Humanoid", "HumanoidStateID"), &st, sizeof st))
                g_localKnocked = st >= 0 && st <= 2;
        }
    }

    HWND rbx = sdk::RobloxWindow();
    if (!rbx) return;
    RECT rc{}; POINT pt{};
    GetClientRect(rbx, &rc); ClientToScreen(rbx, &pt);
    float rw = (float)(rc.right - rc.left), rh = (float)(rc.bottom - rc.top);
    g_localX = pt.x + rw / 2.f; g_localY = pt.y + rh / 2.f;

    DWORD now = GetTickCount();
    std::unordered_set<uintptr_t> alive;

    auto pushBox = [&](const std::string& name, uintptr_t head, uintptr_t hrp, uintptr_t hum,
                       bool teammate, bool isNpc, const std::string& kit, ImU32 kitCol, bool kitAttr,
                       const std::vector<uintptr_t>& hitPrims, const std::vector<uintptr_t>& espPrims,
                       const uintptr_t* skel, uintptr_t playerAddr, uintptr_t upperAddr,
                       bool forcefield, const std::string& tool,
                       const std::string& affects, const std::string& recall,
                       const std::string& armor) {
        if (!head || !hrp) return;
        // skip only when BOTH anchors are invisible (dead/respawn ghosts) -
        // v52 skipped on head transparency alone, which hid live players
        // whose head part was temporarily transparent.
        float headTr = Instance::PartTransparency(head);
        if (headTr > 0.9f && Instance::PartTransparency(hrp) > 0.9f) return;

        Vec3 hp = Instance::PartPosition(head); hp.y += 0.4f;
        Vec3 fp = Instance::PartPosition(hrp); fp.y -= 3.f;
        Vec3 root = Instance::PartPosition(hrp);
        if ((root.x == 0.f && root.y == 0.f && root.z == 0.f)) return;

        Vec2 hs, fs, rs;
        bool hok = sdk::WorldToScreen(hp, hs);
        bool fok = sdk::WorldToScreen(fp, fs);
        bool rok = sdk::WorldToScreen(root, rs);
        if (!hok && !fok && !rok) return;

        float dist = sqrtf((localPos.x - root.x) * (localPos.x - root.x) +
                           (localPos.z - root.z) * (localPos.z - root.z));
        if (dist > 2000.f) return;

        PlayerBox pb{};
        pb.name = name;
        pb.headAddr = head;
        pb.headWorld = hp;
        pb.rootWorld = root;
        uintptr_t hprim = g_mem.ReadPtr(head + OFF("BasePart", "Primitive"));
        pb.headVel = hprim ? VecSane(g_mem.Read<Vec3>(hprim + OFF("Primitive", "AssemblyLinearVelocity"))) : Vec3{};
        pb.dist = dist;
        pb.teammate = teammate;
        pb.isNpc = isNpc;
        pb.kit = kit; pb.kitCol = kitCol; pb.kitAttr = kitAttr;
        pb.hitPrims = hitPrims;
        pb.espPrims = espPrims;
        // valex parity fields
        pb.playerAddr = playerAddr;
        pb.hrpAddr = hrp;
        pb.humanoid = hum;
        pb.invisible = headTr > 0.9f;
        pb.forcefield = forcefield;
        pb.tool = tool;
        pb.affects = affects;
        pb.recall = recall;
        pb.armor = armor;
        if (upperAddr && upperAddr != hrp &&
            (g_cfg.aimbotPart == 1 || g_cfg.aimbotPart == 3 || g_cfg.projectileAim || g_cfg.espChest3d))
            pb.upperWorld = Instance::PartPosition(upperAddr);
        else pb.upperWorld = root;
        // look dir only needed by look-lines/dir-arrows/teleports - read
        // the hrp rotation only while one of those is enabled
        if (g_cfg.espLookLine || g_cfg.espDirArrow || g_cfg.killAllOn ||
            g_cfg.unfairOn || g_cfg.espVelocity || g_cfg.espDick)
        {
            uintptr_t rprim = g_mem.ReadPtr(hrp + OFF("BasePart", "Primitive"));
            if (rprim)
            {
                float rot[9]{};
                g_mem.Read(rprim + OFF("Primitive", "Rotation"), rot, 36);
                pb.lookDir = { -rot[2], -rot[5], -rot[8] };
            }
        }
        if (hum)
        {
            pb.health = g_mem.Read<float>(hum + OFF("Humanoid", "Health"));
            pb.maxHealth = g_mem.Read<float>(hum + OFF("Humanoid", "MaxHealth"));
        }
        if (skel)
        {
            for (int i = 0; i < SK_COUNT; i++)
                if (skel[i]) pb.skelPos[i] = Instance::PartPosition(skel[i]);
            pb.skelOk = true;
        }
        if (hok && fok)
        {
            float h = fs.y - hs.y;
            float bw = h * 0.55f;
            pb.x1 = hs.x - bw / 2; pb.x2 = hs.x + bw / 2;
            pb.y1 = hs.y - h * 0.08f; pb.y2 = fs.y;
            pb.headX = hs.x; pb.headY = hs.y;
        }
        else if (rok)
        {
            float s = std::clamp(3000.f / (dist + 1.f), 10.f, 80.f);
            pb.x1 = rs.x - s / 2; pb.x2 = rs.x + s / 2;
            pb.y1 = rs.y - s; pb.y2 = rs.y;
            pb.headX = rs.x; pb.headY = pb.y1;
        }
        g_players.push_back(std::move(pb));
    };

    for (auto& p : sdk::GetPlayers())
    {
        if (p.addr == w.localPlayer) continue;
        alive.insert(p.addr);

        auto it = g_cache.find(p.addr);
        if (it == g_cache.end()) { g_cache[p.addr] = CachedPlayer{}; it = g_cache.find(p.addr); }
        CachedPlayer& cp = it->second;

        uintptr_t curChar = g_mem.ReadPtr(p.addr + OFF("Player", "ModelInstance"));
        if (cp.character != curChar || now >= cp.refreshAt || !cp.head || !cp.hrp)
            RefreshPlayer(cp, p);
        if (!cp.head || !cp.hrp) continue;

        bool teammate = false;
        if (localTeam && cp.team) teammate = (cp.team == localTeam);
        else if (localTeamId >= 0 && cp.teamId >= 0) teammate = (cp.teamId == localTeamId);
        // ESP hides teammates only when team check is on for ESP; combat
        // features filter with their own toggles.
        if (teammate && g_cfg.espTeamCheck && !g_cfg.espShowTeammates) continue;

        pushBox(cp.name, cp.head, cp.hrp, cp.humanoid, teammate, false,
                cp.kit, cp.kitCol, cp.kitAttr, cp.hitPrims, cp.espPrims, cp.skel,
                p.addr, cp.skel[SK_UPPERT] ? cp.skel[SK_UPPERT] : cp.hrp,
                cp.forcefield, cp.tool, cp.affects, cp.recall, cp.armor);
    }

    if (now >= g_npcScanAt) { g_npcScanAt = now + 3000; ScanNpcs(); }
    for (auto& n : g_npcs)
        pushBox(n.name, n.head, n.hrp, n.humanoid, false, true, "", 0, false,
                n.hitPrims, n.espPrims, nullptr, 0, n.hrp, false, "", "", "", "");

    for (auto it = g_cache.begin(); it != g_cache.end();)
        it = alive.count(it->first) ? std::next(it) : g_cache.erase(it);
}

// ----------------------------------------------------------- occluders ----
// Externals can't run an engine raycast, so wall checks slab-test against
// cached nearby opaque part AABBs. Character subtrees are excluded.
struct Occluder { uintptr_t prim = 0; Vec3 pos{}, size{}; };
static std::vector<uintptr_t> g_occluderParts;
static std::unordered_map<uintptr_t, Occluder> g_occluders;
static DWORD g_occlScanAt = 0;

static bool OccluderCacheReady() { return !g_occluders.empty(); }

static void ScanOccluders()
{
    g_occluderParts.clear();
    g_occluders.clear();
    auto& w = sdk::Get();
    if (!w.workspace) return;

    std::unordered_set<uintptr_t> chars;
    for (auto& [a, cp] : g_cache) if (cp.character) chars.insert(cp.character);
    for (auto& n : g_npcs) chars.insert(n.model);
    if (w.localPlayer)
    {
        uintptr_t c = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
        if (c) chars.insert(c);
    }

    struct Frame { uintptr_t inst; int depth; };
    std::vector<Frame> stack{ { w.workspace, 0 } };
    int budget = 5000;
    while (!stack.empty() && budget-- > 0)
    {
        Frame f = stack.back(); stack.pop_back();
        if (chars.count(f.inst)) continue;
        Instance in(f.inst);
        if (IsPartClass(in.GetClassName()) && g_occluderParts.size() < 1500)
            g_occluderParts.push_back(f.inst);
        if (f.depth < 6)
            for (auto& c : in.GetChildren()) stack.push_back({ c.addr, f.depth + 1 });
    }
}

static void WarmOccluders(int maxN)
{
    static uintptr_t pO = OFF("Primitive", "Position");
    static uintptr_t sO = OFF("Primitive", "Size");
    if (!pO) pO = OFF("Primitive", "Position");
    if (!sO) sO = OFF("Primitive", "Size");
    int n = 0;
    for (uintptr_t part : g_occluderParts)
    {
        if (g_occluders.count(part)) continue;
        uintptr_t prim = g_mem.ReadPtr(part + OFF("BasePart", "Primitive"));
        Occluder o{}; o.prim = prim;
        if (prim)
        {
            uintptr_t lo = pO < sO ? pO : sO, hi = (pO > sO ? pO : sO) + 16;
            if (hi - lo <= 0x400)
            {
                unsigned char buf[0x400];
                if (g_mem.Read(prim + lo, buf, hi - lo))
                {
                    memcpy(&o.pos, buf + (pO - lo), 12);
                    memcpy(&o.size, buf + (sO - lo), 12);
                }
            }
        }
        g_occluders[part] = o;
        if (++n >= maxN) break;
    }
}

static void PruneOccluders()
{
    for (auto it = g_occluders.begin(); it != g_occluders.end();)
    {
        Occluder& o = it->second;
        if (!o.prim || o.size.x < 0.3f || o.size.y < 0.3f || o.size.z < 0.3f ||
            o.size.x > 4000.f || o.size.y > 4000.f || o.size.z > 4000.f)
            it = g_occluders.erase(it);
        else ++it;
    }
}

// slab test eye->tgt against one AABB
static bool RayHitAabb(const Vec3& eye, const Vec3& d, const Occluder& o)
{
    float mn[3] = { o.pos.x - o.size.x / 2, o.pos.y - o.size.y / 2, o.pos.z - o.size.z / 2 };
    float mx[3] = { o.pos.x + o.size.x / 2, o.pos.y + o.size.y / 2, o.pos.z + o.size.z / 2 };
    float o3[3] = { eye.x, eye.y, eye.z }, d3[3] = { d.x, d.y, d.z };
    float tmin = 0.f, tmax = 1.f;
    for (int i = 0; i < 3; i++)
    {
        if (fabsf(d3[i]) < 1e-6f)
        {
            if (o3[i] < mn[i] || o3[i] > mx[i]) return false;
        }
        else
        {
            float inv = 1.f / d3[i];
            float t1 = (mn[i] - o3[i]) * inv, t2 = (mx[i] - o3[i]) * inv;
            if (t1 > t2) std::swap(t1, t2);
            if (t1 > tmin) tmin = t1;
            if (t2 < tmax) tmax = t2;
            if (tmin > tmax) return false;
        }
    }
    return tmin < 1.f && tmax > 0.f;
}

static bool RayBlocked(const Vec3& eye, const Vec3& tgt)
{
    Vec3 d{ tgt.x - eye.x, tgt.y - eye.y, tgt.z - eye.z };
    float smn[3] = { std::min(eye.x, tgt.x), std::min(eye.y, tgt.y), std::min(eye.z, tgt.z) };
    float smx[3] = { std::max(eye.x, tgt.x), std::max(eye.y, tgt.y), std::max(eye.z, tgt.z) };
    for (auto& [addr, o] : g_occluders)
    {
        if (!o.prim) continue;
        float op[3] = { o.pos.x, o.pos.y, o.pos.z };
        float os[3] = { o.size.x, o.size.y, o.size.z };
        bool overlap = true;
        for (int i = 0; i < 3; i++)
        {
            float h = os[i] * 0.5f + 0.5f;
            if (op[i] + h < smn[i] || op[i] - h > smx[i]) { overlap = false; break; }
        }
        if (overlap && RayHitAabb(eye, d, o)) return true;
    }
    return false;
}

// 3-sample ray: counts as blocked when >=2 samples hit geometry, so a
// single AABB corner clip doesn't false-block.
static int RayBlockedSamples(const Vec3& eye, const Vec3& tgt)
{
    Vec3 d{ tgt.x - eye.x, tgt.y - eye.y, tgt.z - eye.z };
    float len = VecLen(d);
    if (len < 0.01f) return 0;
    Vec3 up{ 0.f, 1.f, 0.f };
    if (fabsf(d.y / len) > 0.9f) up = { 1.f, 0.f, 0.f };
    Vec3 px{ d.y * up.z - d.z * up.y, d.z * up.x - d.x * up.z, d.x * up.y - d.y * up.x };
    float pl = VecLen(px);
    if (pl < 1e-4f) return RayBlocked(eye, tgt) ? 3 : 0;
    px.x /= pl; px.y /= pl; px.z /= pl;
    // second perpendicular = d x px
    Vec3 pz{ d.y * px.z - d.z * px.y, d.z * px.x - d.x * px.z, d.x * px.y - d.y * px.x };
    float zl = VecLen(pz);
    if (zl < 1e-4f) return RayBlocked(eye, tgt) ? 3 : 0;
    pz.x /= zl; pz.y /= zl; pz.z /= zl;

    const float off = 0.4f;
    int blocked = 0;
    if (RayBlocked(eye, tgt)) ++blocked;
    if (RayBlocked({ eye.x + px.x * off, eye.y + px.y * off, eye.z + px.z * off },
                   { tgt.x + px.x * off, tgt.y + px.y * off, tgt.z + px.z * off })) ++blocked;
    if (RayBlocked({ eye.x - pz.x * off, eye.y - pz.y * off, eye.z - pz.z * off },
                   { tgt.x - pz.x * off, tgt.y - pz.y * off, tgt.z - pz.z * off })) ++blocked;
    return blocked;
}

static void UpdateOccluders()
{
    DWORD now = GetTickCount();
    if (now >= g_occlScanAt) { g_occlScanAt = now + 8000; ScanOccluders(); }
    WarmOccluders(120);
    static DWORD lastPrune = 0;
    if (now - lastPrune > 5000) { lastPrune = now; PruneOccluders(); }
}

// --------------------------------------------------------------- ESP ------
// A null draw list measures the same stack for intel labels above it.
static float EspLabelStack(const PlayerBox& p, ImDrawList* dl = nullptr, ImU32 color = 0)
{
    const float cx = (p.x1 + p.x2) * .5f, line = ImGui::GetTextLineHeight();
    float y = p.y1 - 2.f;
    const bool name = g_cfg.espName && !p.name.empty();
    const bool inlineKit = !p.isNpc && g_cfg.espKit && !g_cfg.espKitRender;
    if (name || inlineKit)
    {
        y -= line;
        if (dl)
        {
            char kit[64]{};
            if (inlineKit) snprintf(kit, sizeof kit, "%s[%s]", name ? " " : "",
                                    p.kit.empty() ? "UNKNOWN" : p.kit.c_str());
            const float nw = name ? ImGui::CalcTextSize(p.name.c_str()).x : 0.f;
            const float x = cx - (nw + ImGui::CalcTextSize(kit).x) * .5f;
            if (name) dl->AddText({ x, y }, color, p.name.c_str());
            if (inlineKit) dl->AddText({ x + nw, y }, p.kitAttr && p.kitCol
                ? p.kitCol : IM_COL32(130, 130, 145, 255), kit);
        }
        y -= 2.f;
    }
    if (!p.isNpc && g_cfg.espKitRender && !p.kit.empty() && p.kit != "UNKNOWN")
    {
        y -= line + 4.f;
        if (dl)
        {
            const float half = ImGui::CalcTextSize(p.kit.c_str()).x * .5f;
            const ImU32 ink = p.kitCol ? p.kitCol : IM_COL32(195, 202, 248, 255);
            dl->AddRectFilled({ cx - half - 7.f, y }, { cx + half + 7.f, y + line + 4.f },
                              IM_COL32(13, 15, 30, 224), (line + 4.f) * .5f);
            dl->AddText({ cx - half, y + 2.f }, ink, p.kit.c_str());
        }
        y -= 2.f;
    }
    if (!p.isNpc && g_cfg.espTeamEsp)
    {
        const char* tag = p.teammate ? "TEAM" : "ENEMY";
        const bool above = g_cfg.espTeamPos == 0;
        if (dl) dl->AddText({ cx - ImGui::CalcTextSize(tag).x * .5f, above ? y - line : p.y2 + 14.f },
                            color, tag);
        if (above) y -= line + 2.f;
    }
    return y;
}

static void DrawEsp(ImDrawList* dl)
{
    // This shows an observed health decrease, regardless of its source.
    struct Flash { float health = 0.f; ULONGLONG seen = 0, until = 0; };
    static std::unordered_map<uintptr_t, Flash> flashes;
    const auto now = GetTickCount64();
    if (g_cfg.espHitFlash) std::erase_if(flashes, [now](const auto& e) { return now - e.second.seen > 500; });
    else if (!flashes.empty()) flashes.clear();

    bool visOn = g_cfg.espVisCheck, visRayOn = g_cfg.espVisRay;
    Vec3 visEye{};
    if (visOn || visRayOn)
    {
        Vec3 lp = CachedLocalPos();
        visEye = { lp.x, lp.y + 1.5f, lp.z };
    }
    ImU32 boxCol = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.espBoxColor[0], g_cfg.espBoxColor[1], g_cfg.espBoxColor[2], 1.f });
    ImU32 teamTextCol = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.espTeamCol[0], g_cfg.espTeamCol[1], g_cfg.espTeamCol[2], 1.f });
    ImU32 enemyTextCol = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.espEnemyCol[0], g_cfg.espEnemyCol[1], g_cfg.espEnemyCol[2], 1.f });

    // 3d box needs the shared projection context once per frame
    sdk::Projector pj;
    bool haveProj = g_cfg.espBoxMethod == 1 && pj.Init();

    for (auto& p : g_players)
    {
        Vec3 chest{ p.rootWorld.x, p.rootWorld.y + 1.f, p.rootWorld.z };
        bool blocked = (visOn || visRayOn) && OccluderCacheReady() &&
                       RayBlockedSamples(visEye, chest) >= 2;
        if (visRayOn)
            dl->AddLine({ g_localX, g_localY },
                        { (p.x1 + p.x2) / 2.f, (p.y1 + p.y2) / 2.f },
                        blocked ? IM_COL32(255, 80, 80, 140) : IM_COL32(80, 255, 130, 140), 1.f);
        if (visOn && blocked) continue;

        ImU32 c = p.teammate ? IM_COL32(80, 200, 120, 255) : IM_COL32(255, 80, 80, 255);
        ImU32 cLabel = p.teammate ? teamTextCol : enemyTextCol;
        float cx = (p.x1 + p.x2) / 2.f;

        if (g_cfg.espHitFlash && p.humanoid && p.maxHealth > 0.f &&
            std::isfinite(p.health) && p.health >= 0.f)
        {
            auto& sample = flashes[p.humanoid];
            if (p.health < sample.health) sample.until = now + 200;
            sample.seen = now;
            sample.health = p.health;
            if (sample.until > now)
                dl->AddRectFilled({ p.x1, p.y1 }, { p.x2, p.y2 },
                                  IM_COL32(255, 42, 55, int((sample.until - now) * 90 / 200)));
        }
        if (g_cfg.espChams)
            dl->AddRectFilled({ p.x1, p.y1 }, { p.x2, p.y2 },
                              p.teammate ? IM_COL32(60, 200, 100, 35) : IM_COL32(255, 70, 70, 35));
        if (g_cfg.espBox)
        {
            if (g_cfg.espBoxMethod == 1 && haveProj)
            {
                // 3d box: 4x6x4 stud cuboid around the root part
                Vec3 mn{ p.rootWorld.x - 2.2f, p.rootWorld.y - 2.6f, p.rootWorld.z - 2.2f };
                Vec3 mx{ p.rootWorld.x + 2.2f, p.rootWorld.y + 3.4f, p.rootWorld.z + 2.2f };
                Vec2 sp[8]; int nok = 0;
                for (int i = 0; i < 8; i++)
                {
                    Vec3 w{ (i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y, (i & 4) ? mx.z : mn.z };
                    if (pj.Project(w, sp[i])) nok++;
                }
                if (nok >= 6)
                {
                    static const int edges[][2] = {
                        {0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},
                        {0,4},{1,5},{2,6},{3,7} };
                    for (auto& e : edges)
                        dl->AddLine({ sp[e[0]].x, sp[e[0]].y }, { sp[e[1]].x, sp[e[1]].y },
                            p.teammate ? teamTextCol : boxCol, 1.5f);
                }
                else dl->AddRect({ p.x1, p.y1 }, { p.x2, p.y2 }, p.teammate ? teamTextCol : boxCol, 0.f, 0, 1.5f);
            }
            else
                dl->AddRect({ p.x1, p.y1 }, { p.x2, p.y2 }, p.teammate ? teamTextCol : boxCol, 0.f, 0, 1.5f);
        }

        EspLabelStack(p, dl, cLabel);
        float belowY = p.y2 + 2.f;
        if (g_cfg.espDistance)
        {
            char buf[32]; snprintf(buf, sizeof(buf), "%.0fm", p.dist);
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({ cx - ts.x / 2, belowY }, IM_COL32(200, 200, 200, 255), buf);
            belowY += ImGui::GetTextLineHeight() + 1.f;
        }
        // tool esp: held tool name under the distance line
        if (g_cfg.espTool && !p.tool.empty())
        {
            std::string tn = p.tool;
            if (tn.size() > 24) tn.resize(24);
            ImVec2 ts = ImGui::CalcTextSize(tn.c_str());
            dl->AddText({ cx - ts.x / 2, belowY }, IM_COL32(240, 210, 90, 255), tn.c_str());
            belowY += ImGui::GetTextLineHeight() + 1.f;
        }
        if (g_cfg.espHealth && p.maxHealth > 0)
        {
            float frac = std::clamp(p.health / p.maxHealth, 0.f, 1.f);
            dl->AddRectFilled({ p.x1 - 5, p.y1 }, { p.x1 - 3, p.y2 }, IM_COL32(40, 40, 40, 255));
            dl->AddRectFilled({ p.x1 - 5, p.y2 - (p.y2 - p.y1) * frac }, { p.x1 - 3, p.y2 },
                              IM_COL32((int)(255 * (1 - frac)), (int)(255 * frac), 0, 255));
        }
        if (g_cfg.espSnaplines)
            dl->AddLine({ g_localX, (float)g_height }, { cx, p.y2 }, c, 1.f);
    }
}

struct PrimSnapshot { Vec3 pos{}, size{}; float rot[9]{}; };

static bool ReadPrimBox(uintptr_t prim, PrimSnapshot& s)
{
    // not const: offsets load after Create(), a zero cached here would stick
    static uintptr_t rO = OFF("Primitive", "Rotation");
    static uintptr_t pO = OFF("Primitive", "Position");
    static uintptr_t sO = OFF("Primitive", "Size");
    if (!rO) rO = OFF("Primitive", "Rotation");
    if (!pO) pO = OFF("Primitive", "Position");
    if (!sO) sO = OFF("Primitive", "Size");
    if (!rO || !pO || !sO) return false;
    uintptr_t lo = rO, hi = sO + 16;
    if (pO < lo) lo = pO;
    if (hi - lo > 0x400) return false;
    unsigned char buf[0x400];
    if (!g_mem.Read(prim + lo, buf, hi - lo)) return false;
    memcpy(s.rot, buf + (rO - lo), sizeof(s.rot));
    memcpy(&s.pos, buf + (pO - lo), sizeof(s.pos));
    memcpy(&s.size, buf + (sO - lo), sizeof(s.size));
    return true;
}

static ImU32 HitboxEspColor()
{
    if (g_cfg.espHitboxColor == 1) return ImGui::GetColorU32(ImGuiCol_CheckMark);
    if (g_cfg.espHitboxColor == 2) return IM_COL32(255, 255, 255, 255);
    return IM_COL32(255, 80, 80, 255);
}

static void DrawHitboxEsp(ImDrawList* dl)
{
    if (!g_cfg.espHitbox) return;
    sdk::Projector pj;
    if (!pj.Init()) return;

    for (auto& p : g_players)
    {
        if (p.espPrims.empty()) continue;
        if (p.dist > g_cfg.espHitboxDist) continue;
        if (!g_cfg.espShowTeammates && p.teammate) continue;
        if (p.maxHealth > 0.f && p.health <= 0.f) continue;
        ImU32 c = p.teammate ? IM_COL32(80, 200, 120, 255) : HitboxEspColor();

        for (uintptr_t prim : p.espPrims)
        {
            PrimSnapshot s;
            if (!ReadPrimBox(prim, s)) continue;
            if (s.size.x < 0.05f || s.size.y < 0.05f || s.size.z < 0.05f) continue;
            bool ident = true;
            for (int i = 0; i < 9; i++) if (s.rot[i] != 0.f) { ident = false; break; }
            if (ident) { memset(s.rot, 0, sizeof(s.rot)); s.rot[0] = s.rot[4] = s.rot[8] = 1.f; }

            float hx = s.size.x / 2.f, hy = s.size.y / 2.f, hz = s.size.z / 2.f;
            float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
            int n = 0;
            for (int i = 0; i < 8; i++)
            {
                float lx = (i & 1) ? hx : -hx;
                float ly = (i & 2) ? hy : -hy;
                float lz = (i & 4) ? hz : -hz;
                Vec3 w{
                    s.pos.x + s.rot[0] * lx + s.rot[1] * ly + s.rot[2] * lz,
                    s.pos.y + s.rot[3] * lx + s.rot[4] * ly + s.rot[5] * lz,
                    s.pos.z + s.rot[6] * lx + s.rot[7] * ly + s.rot[8] * lz };
                Vec2 sc;
                if (!pj.Project(w, sc)) continue;
                mnx = std::min(mnx, sc.x); mxx = std::max(mxx, sc.x);
                mny = std::min(mny, sc.y); mxy = std::max(mxy, sc.y);
                ++n;
            }
            if (n >= 4 && mxx - mnx > 1.f && mxy - mny > 1.f)
                dl->AddRect({ mnx, mny }, { mxx, mxy }, c, 0.f, 0, 1.f);
        }
    }
}

static void DrawSkeletonEsp(ImDrawList* dl)
{
    if (!g_cfg.espSkeleton || g_players.empty()) return;
    sdk::Projector pj;
    if (!pj.Init()) return;

    static const int pairs[][2] = {
        { -1, SK_UPPERT }, { SK_UPPERT, SK_LOWERT }, { SK_LOWERT, -2 },
        { SK_UPPERT, SK_LUA }, { SK_LUA, SK_LLA }, { SK_LLA, SK_LH },
        { SK_UPPERT, SK_RUA }, { SK_RUA, SK_RLA }, { SK_RLA, SK_RH },
        { SK_LOWERT, SK_LUL }, { SK_LUL, SK_LLL }, { SK_LLL, SK_LF },
        { SK_LOWERT, SK_RUL }, { SK_RUL, SK_RLL }, { SK_RLL, SK_RF },
    };

    for (auto& p : g_players)
    {
        if (p.teammate && !g_cfg.espShowTeammates) continue;
        if (p.dist > 400.f) continue;
        ImU32 c = p.teammate ? IM_COL32(80, 200, 120, 200) : IM_COL32(255, 120, 120, 200);

        Vec2 sp[SK_COUNT]; bool ok[SK_COUNT] = {};
        for (int i = 0; i < SK_COUNT; i++)
            if (p.skelPos[i].x != 0.f || p.skelPos[i].y != 0.f || p.skelPos[i].z != 0.f)
                ok[i] = pj.Project(p.skelPos[i], sp[i]);
        Vec2 sh, sr;
        bool hok = pj.Project(p.headWorld, sh);
        bool rok = pj.Project(p.rootWorld, sr);

        for (auto& pr : pairs)
        {
            int a = pr[0], b = pr[1];
            Vec2 pa, pb; bool aok, bok;
            if (a == -1) { pa = sh; aok = hok; } else if (a == -2) { pa = sr; aok = rok; } else { pa = sp[a]; aok = ok[a]; }
            if (b == -1) { pb = sh; bok = hok; } else if (b == -2) { pb = sr; bok = rok; } else { pb = sp[b]; bok = ok[b]; }
            if (aok && bok) dl->AddLine({ pa.x, pa.y }, { pb.x, pb.y }, c, 1.2f);
        }
    }
}

// ------------------------------------------------------------ object esp --
struct ObjEspDef { const char* key; const char* label; ImU32 col; };
static const ObjEspDef kObjEsp[] = {
    { "diamond_oregenerator", "DIAMOND GEN", IM_COL32(85, 200, 255, 255) },
    { "emerald_oregenerator", "EMERALD GEN", IM_COL32(0, 255, 100, 255) },
    { "iron_oregenerator", "IRON GEN", IM_COL32(200, 200, 200, 255) },
    { "oregenerator", "ORE GEN", IM_COL32(200, 200, 200, 255) },
    { "teamgen", "TEAM GEN", IM_COL32(255, 255, 255, 255) },
    { "hidden-metal", "METAL", IM_COL32(240, 200, 80, 255) },
    { "hidden_metal", "METAL", IM_COL32(240, 200, 80, 255) },
    { "treeorb", "ELDER ORB", IM_COL32(90, 220, 120, 255) },
    { "natures_essence", "ESSENCE", IM_COL32(120, 230, 140, 255) },
    { "beehive", "BEEHIVE", IM_COL32(240, 210, 60, 255) },
    { "tamedbee", "BEE", IM_COL32(240, 210, 60, 255) },
    { "ghost_orb", "GHOST ORB", IM_COL32(170, 200, 240, 255) },
    { "alchemy_crystal", "CRYSTAL", IM_COL32(150, 110, 230, 255) },
    { "critstar", "CRIT STAR", IM_COL32(240, 220, 90, 255) },
    { "crit_star", "CRIT STAR", IM_COL32(240, 220, 90, 255) },
    { "vitalitystar", "VITALITY", IM_COL32(240, 220, 90, 255) },
    { "shadow_coin", "COIN", IM_COL32(200, 190, 90, 255) },
    { "petrified-player", "FOSSIL", IM_COL32(200, 200, 190, 255) },
    { "snap_trap", "TRAP", IM_COL32(230, 90, 60, 255) },
    { "landmine", "MINE", IM_COL32(160, 160, 60, 255) },
    { "desert_pot", "POT", IM_COL32(200, 140, 90, 255) },
    { "enchant-table", "ENCHANT", IM_COL32(120, 200, 240, 255) },
    { "enchanttable", "ENCHANT", IM_COL32(120, 200, 240, 255) },
    { "mushroom", "SHROOM", IM_COL32(200, 120, 200, 255) },
    { "carrot", "CARROT", IM_COL32(240, 140, 40, 255) },
    { "melon", "MELON", IM_COL32(120, 220, 80, 255) },
    { "pumpkin", "PUMPKIN", IM_COL32(240, 140, 30, 255) },
    // minexe world ESP icons
    { "satellite", "SATELLITE", IM_COL32(140, 200, 255, 255) },
    { "wren", "WREN COIN", IM_COL32(230, 200, 120, 255) },
    { "chicken", "CHICKEN", IM_COL32(255, 220, 160, 255) },
    { "taliyah_egg", "CHICKEN EGG", IM_COL32(255, 220, 160, 255) },
    { "iron_ore", "IRON ORE", IM_COL32(200, 200, 200, 255) },
    { "coal_ore", "COAL ORE", IM_COL32(110, 110, 110, 255) },
    { "gold_ore", "GOLD ORE", IM_COL32(240, 200, 90, 255) },
    { "diamond_ore", "DIAMOND ORE", IM_COL32(85, 200, 255, 255) },
    { "emerald_ore", "EMERALD ORE", IM_COL32(0, 255, 100, 255) },
    { "obsidian_ore", "OBSIDIAN", IM_COL32(120, 90, 180, 255) },
    { "resource_drill", "DRILL", IM_COL32(255, 160, 80, 255) },
};

struct ObjEspEntry { uintptr_t part = 0; char label[32] = {}; ImU32 col = 0; };
static std::vector<ObjEspEntry> g_objEsp;
static std::vector<ObjEspEntry> g_itemDrops;
// minexe intel: beds + defense blocks + gen countdowns
struct BedSpot { uintptr_t part = 0; Vec3 pos{}; };
static std::vector<BedSpot> g_beds;
static std::unordered_map<uintptr_t, std::vector<uintptr_t>> g_bedDef;
static std::unordered_map<uintptr_t, float> g_genEta;
static std::unordered_map<uintptr_t, DWORD> g_genLastToast;
static uintptr_t g_myBed = 0;
static uintptr_t g_alarmChar = 0;
static DWORD g_alarmAt = 0;

static uintptr_t ResolveObjPart(uintptr_t inst, int depth = 0)
{
    Instance in(inst);
    std::string cls = in.GetClassName();
    if (IsPartClass(cls)) return inst;
    if (cls != "Model" || depth > 3) return 0;
    uintptr_t ppOff = OFF("Model", "PrimaryPart");
    if (ppOff)
    {
        uintptr_t pp = g_mem.ReadPtr(inst + ppOff);
        if (pp) return pp;
    }
    for (auto& c : in.GetChildren())
    {
        uintptr_t r = ResolveObjPart(c.addr, depth + 1);
        if (r) return r;
    }
    return 0;
}

static void ScanObjectEsp()
{
    g_objEsp.clear();
    g_beds.clear();
    g_bedDef.clear();
    g_genEta.clear();
    auto& w = sdk::Get();
    if (!w.workspace) return;

    struct Frame { uintptr_t inst; int depth; };
    std::vector<Frame> stack{ { w.workspace, 0 } };
    std::unordered_set<uintptr_t> seenParts, seenModels;
    int budget = 9000;

    while (!stack.empty() && budget-- > 0)
    {
        Frame f = stack.back(); stack.pop_back();
        Instance in(f.inst);
        std::string cls = in.GetClassName();
        std::string name = in.GetName();
        bool matched = false;

        if (!name.empty())
        {
            std::string ln = ToLower(name);
            for (auto& d : kObjEsp)
            {
                if (ln.find(d.key) != std::string::npos)
                {
                    uintptr_t part = ResolveObjPart(f.inst);
                    if (part && seenParts.insert(part).second)
                    {
                        ObjEspEntry e{ part, "", d.col };
                        snprintf(e.label, sizeof(e.label), "%s", d.label);
                        // catvape: generators carry their upgrade level in
                        // the GeneratorLevel attribute - show it (T1/T2/T3).
                        // minexe cycler: any countdown-ish attr feeds the
                        // 'notify before drop' toaster
                        if (strstr(d.label, "GEN") || strstr(d.label, "ORE"))
                            for (auto& [k, v] : in.GetAttributes(false))
                            {
                                if (k == "GeneratorLevel")
                                    try { snprintf(e.label, sizeof(e.label), "%s T%d",
                                            d.label, std::stoi(v)); } catch (...) {}
                                std::string lk = ToLower(k);
                                if (lk.find("time") != std::string::npos ||
                                    lk.find("remain") != std::string::npos ||
                                    lk.find("countdown") != std::string::npos ||
                                    lk.find("next") != std::string::npos)
                                    try { g_genEta[part] = std::stof(v); } catch (...) {}
                            }
                        g_objEsp.push_back(e);
                    }
                    matched = true;
                    break;
                }
            }
            // catvape BedESP: beds are models containing a 'Blanket' part
            if (!matched && (g_cfg.cvBedEsp || g_cfg.mxBedAlarm || g_cfg.mxBedDefense) &&
                cls == "Model")
            {
                for (auto& c : in.GetChildren())
                {
                    if (ToLower(c.GetName()) != "blanket") continue;
                    if (!IsPartClass(c.GetClassName())) continue;
                    if (seenParts.insert(c.addr).second)
                    {
                        ObjEspEntry e{ c.addr, "BED", IM_COL32(255, 90, 90, 255) };
                        g_objEsp.push_back(e);
                        g_beds.push_back({ c.addr, Instance::PartPosition(c.addr) });
                    }
                    matched = true;
                    break;
                }
            }
            // catvape StorageESP: chest models
            if (!matched && g_cfg.cvStorageEsp && cls == "Model" &&
                ln.find("chest") != std::string::npos &&
                ln.find("chestplate") == std::string::npos)
            {
                uintptr_t part = ResolveObjPart(f.inst);
                if (part && seenParts.insert(part).second)
                {
                    ObjEspEntry e{ part, "CHEST", IM_COL32(220, 180, 80, 255) };
                    g_objEsp.push_back(e);
                }
                matched = true;
            }
        }

        // kit collectables are tagged, not named - the models carry an
        // 'Id'/'BeeId' replicated attribute + a PrimaryPart
        if (!matched && cls == "Model" && seenModels.insert(f.inst).second)
        {
            uintptr_t ppOff = OFF("Model", "PrimaryPart");
            if (ppOff && g_mem.ReadPtr(f.inst + ppOff))
            {
                bool hasId = false, isBee = false;
                for (auto& [k, v] : in.GetAttributes(false))
                {
                    if (k == "Id") hasId = true;
                    if (k == "BeeId") isBee = true;
                }
                if (hasId || isBee)
                {
                    uintptr_t part = ResolveObjPart(f.inst);
                    if (part && seenParts.insert(part).second)
                    {
                        ObjEspEntry e{ part, "", isBee ? IM_COL32(240, 210, 60, 255) : IM_COL32(255, 214, 120, 255) };
                        snprintf(e.label, sizeof(e.label), "%s", isBee ? "BEE" : ToLower(name).c_str());
                        for (auto& ch : e.label) ch = (char)toupper((unsigned char)ch);
                        g_objEsp.push_back(e);
                    }
                }
            }
        }
        if (f.depth < 7)
            for (auto& c : in.GetChildren()) stack.push_back({ c.addr, f.depth + 1 });
    }

    // minexe Bed Defense: count the small blocks placed within 16 studs of
    // each bed (the bed's own parts + generators are filtered out)
    if (g_cfg.mxBedDefense && !g_beds.empty())
    {
        std::unordered_set<uintptr_t> bedParts;
        for (auto& b : g_beds) bedParts.insert(b.part);
        std::vector<Frame> st2{ { w.workspace, 0 } };
        int budget2 = 9000;
        while (!st2.empty() && budget2-- > 0)
        {
            Frame f = st2.back(); st2.pop_back();
            Instance in(f.inst);
            if (IsPartClass(in.GetClassName()) && !bedParts.count(f.inst))
            {
                std::string ln = ToLower(in.GetName());
                if (ln.find("blanket") == std::string::npos &&
                    ln.find("mattress") == std::string::npos &&
                    ln.find("pillow") == std::string::npos &&
                    ln.find("generator") == std::string::npos &&
                    ln.find("bed") == std::string::npos)
                {
                    Vec3 sz = Instance::PartSize(f.inst);
                    if (sz.x <= 8.f && sz.y <= 8.f && sz.z <= 8.f && sz.x > 0.1f)
                    {
                        Vec3 p = Instance::PartPosition(f.inst);
                        for (auto& b : g_beds)
                        {
                            float dx = p.x - b.pos.x, dy = p.y - b.pos.y, dz = p.z - b.pos.z;
                            if (dx * dx + dy * dy + dz * dz < 256.f &&
                                g_bedDef[b.part].size() < 24)
                            {
                                g_bedDef[b.part].push_back(f.inst);
                                break;
                            }
                        }
                    }
                }
            }
            if (f.depth < 7)
                for (auto& c : in.GetChildren()) st2.push_back({ c.addr, f.depth + 1 });
        }
    }
}

static void ScanItemDrops()
{
    g_itemDrops.clear();
    auto& w = sdk::Get();
    if (!w.workspace) return;

    uintptr_t folder = 0;
    for (auto& c : Instance(w.workspace).GetChildren())
        if (ToLower(c.GetName()) == "itemdrops") { folder = c.addr; break; }
    if (!folder) return;

    static const char* kRes[] = { "diamond", "emerald", "iron", "gold", "wood", "stone", "fiber" };
    for (auto& c : Instance(folder).GetChildren())
    {
        std::string cn = ToLower(c.GetName());
        bool match = false;
        for (auto rn : kRes) if (cn == rn) { match = true; break; }
        if (!match && cn.find("ore") != std::string::npos) match = true;
        if (!match) continue;

        uintptr_t part = ResolveObjPart(c.addr);
        if (!part) continue;
        ImU32 col = IM_COL32(200, 200, 200, 255);
        if (cn.find("diamond") != std::string::npos) col = IM_COL32(85, 200, 255, 255);
        else if (cn.find("emerald") != std::string::npos) col = IM_COL32(0, 255, 100, 255);
        else if (cn.find("gold") != std::string::npos) col = IM_COL32(240, 200, 80, 255);
        ObjEspEntry e{ part, "", col };
        snprintf(e.label, sizeof(e.label), "%s", cn.c_str());
        for (auto& ch : e.label) ch = (char)toupper((unsigned char)ch);
        // catvape ItemESP appends the stack count from the Amount attribute
        if (g_cfg.cvItemAmount)
            for (auto& [k, v] : c.GetAttributes(false))
                if (k == "Amount")
                {
                    try { char tail[16]; snprintf(tail, sizeof(tail), " X%d", std::stoi(v));
                          strncat(e.label, tail, sizeof(e.label) - strlen(e.label) - 1); }
                    catch (...) {}
                    break;
                }
        g_itemDrops.push_back(e);
    }
}

static void DrawObjEntries(ImDrawList* dl, const std::vector<ObjEspEntry>& list)
{
    Vec3 lpos = CachedLocalPos();
    for (auto& e : list)
    {
        if (!g_cfg.cvBedEsp && !strcmp(e.label, "BED")) continue;
        if (!g_cfg.cvStorageEsp && !strcmp(e.label, "CHEST")) continue;
        if (!g_cfg.espGenerators && strstr(e.label, " GEN")) continue; // includes upgraded GEN T<n>
        if (!g_cfg.espCrops && (!strcmp(e.label, "CARROT") || !strcmp(e.label, "MELON") ||
            !strcmp(e.label, "PUMPKIN") || !strcmp(e.label, "SHROOM"))) continue;
        if (Instance::PartTransparency(e.part) > 0.9f) continue;
        Vec3 pos = Instance::PartPosition(e.part);
        if (pos.x == 0.f && pos.y == 0.f && pos.z == 0.f) continue;
        float dx = pos.x - lpos.x, dy = pos.y - lpos.y, dz = pos.z - lpos.z;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist > g_cfg.objEspDist || dist < 1.f) continue;
        Vec2 s;
        if (!sdk::WorldToScreen(pos, s) || s.x < 0.f) continue;
        // minexe bed esp: 'green = yours, red = enemy'
        ImU32 col = (e.part && e.part == g_myBed) ? IM_COL32(90, 255, 110, 255) : e.col;
        dl->AddQuad({ s.x, s.y - 6.f }, { s.x + 6.f, s.y }, { s.x, s.y + 6.f }, { s.x - 6.f, s.y }, col, 1.5f);
        char buf[64];
        snprintf(buf, sizeof(buf), "%s %.0fm", e.label, dist);
        ImVec2 ts = ImGui::CalcTextSize(buf);
        dl->AddText({ s.x - ts.x / 2.f, s.y + 8.f }, col, buf);
    }
}

static void DrawObjEsp(ImDrawList* dl)
{
    if (!g_cfg.objEsp) return;
    DrawObjEntries(dl, g_objEsp);
    if (g_cfg.espDrops) DrawObjEntries(dl, g_itemDrops);
}

// ==================================================================
// valex parity: extra visuals + shared combat helpers
// ==================================================================

// notifications - vapev4 cards: right edge, bottom-up stack, slide-in,
// title + text + colored 2px progress bar. type 0 info / 1 warning / 2 alert.
struct NyxNotif { std::string title, text; int type = 0; double start = 0, end = 0; };
static std::vector<NyxNotif> g_notifs;
static void NotifyV(const std::string& title, const std::string& text, int type, double dur)
{
    double now = ImGui::GetTime();
    g_notifs.push_back({ title, text, type, now, now + dur });
    if (g_notifs.size() > 6) g_notifs.erase(g_notifs.begin());
}
static void Notify(const std::string& s)
{
    if (!g_cfg.gameNotify) return;
    NotifyV("nyx", s, 0, 3.5);
    Log("[nyx] notif: %s", s.c_str());
}

// player-list marks - whitelist is skipped by every combat feature,
// blacklist gets target priority + a red name in the player list
static std::unordered_set<uintptr_t> g_whitelist, g_blacklist;
static bool IsWhitelisted(uintptr_t pa) { return pa && g_whitelist.count(pa); }

// shared combat-target filter (aimbot/killaura/killall/masstp)
static bool TargetFiltered(const PlayerBox& p, bool skipTeam, bool skipWl)
{
    if (skipTeam && p.teammate) return true;
    if (skipWl && IsWhitelisted(p.playerAddr)) return true;
    if (g_cfg.aimbotHealthCheck && p.health <= 0.f) return true;
    if (p.invisible && g_cfg.aimbotInvisCheck) return true;
    if (p.forcefield && g_cfg.aimbotFfCheck) return true;
    return false;
}

// player lookup by Players-service address (player list actions)
static const PlayerBox* FindPb(uintptr_t playerAddr)
{
    for (auto& p : g_players) if (p.playerAddr == playerAddr) return &p;
    return nullptr;
}

// camera basis vectors out of the projector snapshot - needed by
// offscreen arrows, radar orientation and ctrl+click teleport.
// roblox camera CFrame: columns are right/up/-forward
static void CamBasis(const sdk::Projector& pj, Vec3& fwd, Vec3& right, Vec3& up)
{
    right = { pj.rot[0], pj.rot[3], pj.rot[6] };
    up    = { pj.rot[1], pj.rot[4], pj.rot[7] };
    fwd   = { -pj.rot[2], -pj.rot[5], -pj.rot[8] };
}

// project a 3d wire box (or sphere approximation) at a world point
static void Draw3dShape(ImDrawList* dl, const sdk::Projector& pj, const Vec3& c, float r,
                        ImU32 col, int shape)
{
    if (shape == 1)
    {
        // sphere: 3 axis circles (12 pts each on xz, xy, yz planes)
        Vec2 prev[3]; bool started[3] = {};
        for (int ax = 0; ax < 3; ax++)
        {
            for (int i = 0; i <= 12; i++)
            {
                float a = i * 6.2832f / 12.f;
                Vec3 w = c;
                if (ax == 0) { w.x += cosf(a) * r; w.z += sinf(a) * r; }
                else if (ax == 1) { w.x += cosf(a) * r; w.y += sinf(a) * r; }
                else { w.y += cosf(a) * r; w.z += sinf(a) * r; }
                Vec2 s;
                if (pj.Project(w, s))
                {
                    if (started[ax]) dl->AddLine({ prev[ax].x, prev[ax].y }, { s.x, s.y }, col, 1.f);
                    prev[ax] = s; started[ax] = true;
                }
                else started[ax] = false;
            }
        }
        return;
    }
    Vec2 sp[8]; int nok = 0;
    for (int i = 0; i < 8; i++)
    {
        Vec3 w{ c.x + ((i & 1) ? r : -r), c.y + ((i & 2) ? r : -r), c.z + ((i & 4) ? r : -r) };
        if (pj.Project(w, sp[i])) nok++;
    }
    if (nok < 4) return;
    static const int edges[][2] = {
        {0,1},{1,3},{3,2},{2,0},{4,5},{5,7},{7,6},{6,4},{0,4},{1,5},{2,6},{3,7} };
    for (auto& e : edges)
        dl->AddLine({ sp[e[0]].x, sp[e[0]].y }, { sp[e[1]].x, sp[e[1]].y }, col, 1.f);
}

// per-player screen-space trail history
static std::unordered_map<uintptr_t, std::deque<ImVec2>> g_trailMap;

static void DrawValexEsp(ImDrawList* dl)
{
    bool any = g_cfg.espBeacons || g_cfg.espVelocity || g_cfg.espLookLine ||
               g_cfg.espDirArrow || g_cfg.espOffscreen || g_cfg.espPingWave ||
               g_cfg.espChest3d || g_cfg.espHead3d || g_cfg.espTrails || g_cfg.espDick;
    if (!any || g_players.empty()) return;
    sdk::Projector pj;
    bool haveProj = pj.Init();
    ImU32 lookCol = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.espLookColor[0], g_cfg.espLookColor[1], g_cfg.espLookColor[2], 1.f });
    float t = (float)ImGui::GetTime();

    std::unordered_set<uintptr_t> seen;
    for (auto& p : g_players)
    {
        if (p.invisible) continue;
        seen.insert(p.playerAddr ? p.playerAddr : p.headAddr);
        float cx = (p.x1 + p.x2) / 2.f;
        ImU32 c = p.teammate ? IM_COL32(80, 200, 120, 255) : IM_COL32(255, 80, 80, 255);

        // trail: remember the last ~24 screen positions of this player
        if (g_cfg.espTrails)
        {
            auto key = p.playerAddr ? p.playerAddr : p.headAddr;
            auto& tr = g_trailMap[key];
            ImVec2 cur{ cx, p.y2 };
            if (tr.empty() || fabsf(tr.back().x - cur.x) + fabsf(tr.back().y - cur.y) > 4.f)
            {
                tr.push_back(cur);
                if (tr.size() > 24) tr.pop_front();
            }
            if (tr.size() > 2)
            {
                for (size_t i = 1; i < tr.size(); i++)
                {
                    int a = (int)(30 + 190.f * i / tr.size());
                    dl->AddLine(tr[i - 1], tr[i], IM_COL32(255, 120, 120, a), 1.5f);
                }
            }
        }

        // beacons: tall beam at the player's screen x
        if (g_cfg.espBeacons)
            dl->AddLine({ cx, 0.f }, { cx, p.y1 }, (c & 0x00FFFFFF) | ((ImU32)90 << 24), 2.f);

        // ping waves: two expanding rings cycling at the box bottom
        if (g_cfg.espPingWave)
        {
            for (int k = 0; k < 2; k++)
            {
                float ph = fmodf(t * 0.8f + k * 0.5f, 1.f);
                float r = 6.f + ph * 46.f;
                int a = (int)(200.f * (1.f - ph));
                dl->AddCircle({ cx, p.y2 }, r, IM_COL32(255, 130, 130, a), 24, 1.5f);
            }
        }

        // velocity: line showing actual movement direction
        if (g_cfg.espVelocity && haveProj)
        {
            float vm = sqrtf(p.headVel.x * p.headVel.x + p.headVel.z * p.headVel.z);
            if (vm > 1.5f)
            {
                Vec3 tip{ p.rootWorld.x + p.headVel.x * 0.35f,
                          p.rootWorld.y + p.headVel.y * 0.35f,
                          p.rootWorld.z + p.headVel.z * 0.35f };
                Vec2 a, b;
                if (pj.Project(p.rootWorld, a) && pj.Project(tip, b))
                {
                    dl->AddLine({ a.x, a.y }, { b.x, b.y }, IM_COL32(120, 200, 255, 220), 1.5f);
                    dl->AddCircleFilled({ b.x, b.y }, 2.5f, IM_COL32(120, 200, 255, 220));
                }
            }
        }

        // look line + direction arrow: where the player's root faces
        if ((g_cfg.espLookLine || g_cfg.espDirArrow) && haveProj &&
            (p.lookDir.x != 0.f || p.lookDir.z != 0.f))
        {
            Vec3 tip{ p.headWorld.x + p.lookDir.x * 8.f,
                      p.headWorld.y + p.lookDir.y * 8.f,
                      p.headWorld.z + p.lookDir.z * 8.f };
            Vec2 a, b;
            if (pj.Project(p.headWorld, a) && pj.Project(tip, b))
            {
                if (g_cfg.espLookLine)
                    dl->AddLine({ a.x, a.y }, { b.x, b.y }, lookCol, 1.f);
                if (g_cfg.espDirArrow)
                {
                    float dx = b.x - a.x, dy = b.y - a.y;
                    float dl2 = sqrtf(dx * dx + dy * dy);
                    if (dl2 > 4.f)
                    {
                        dx /= dl2; dy /= dl2;
                        ImVec2 tipP{ b.x, b.y };
                        ImVec2 l{ b.x - dx * 9.f - dy * 4.5f, b.y - dy * 9.f + dx * 4.5f };
                        ImVec2 r{ b.x - dx * 9.f + dy * 4.5f, b.y - dy * 9.f - dx * 4.5f };
                        dl->AddTriangleFilled(tipP, l, r, lookCol);
                    }
                }
            }
        }

        // chest / head 3d shapes
        if (g_cfg.espChest3d && haveProj)
            Draw3dShape(dl, pj, p.upperWorld, 1.4f,
                IM_COL32(255, 160, 60, 200), g_cfg.espChestShape);
        if (g_cfg.espHead3d && haveProj)
            Draw3dShape(dl, pj, p.headWorld, 0.9f,
                IM_COL32(255, 230, 90, 200), g_cfg.espHeadShape);

        // joke esp from the valex list - minimal shape at groin height
        if (g_cfg.espDick && haveProj)
        {
            Vec3 g{ p.rootWorld.x, p.rootWorld.y - 1.4f, p.rootWorld.z };
            Vec3 tip{ g.x + p.lookDir.x * 1.1f, g.y - 0.15f, g.z + p.lookDir.z * 1.1f };
            Vec2 a, b;
            if (pj.Project(g, a) && pj.Project(tip, b))
            {
                dl->AddLine({ a.x, a.y }, { b.x, b.y }, IM_COL32(255, 140, 200, 220), 3.f);
                dl->AddCircleFilled({ b.x, b.y }, 3.5f, IM_COL32(255, 140, 200, 220));
            }
        }
    }

    // drop trails for players that left
    for (auto it = g_trailMap.begin(); it != g_trailMap.end();)
        it = seen.count(it->first) ? std::next(it) : g_trailMap.erase(it);

    // offscreen arrows: direction to players that didn't project on-screen
    if (g_cfg.espOffscreen && haveProj)
    {
        Vec3 fwd, right, up;
        CamBasis(pj, fwd, right, up);
        for (auto& p : g_players)
        {
            if (p.invisible) continue;
            Vec2 s;
            bool on = pj.Project(p.rootWorld, s);
            bool inside = on && s.x > 20 && s.y > 20 && s.x < g_width - 20 && s.y < g_height - 20;
            if (inside) continue;
            // view-space direction: behind-camera points mirror to edge dir
            Vec3 d{ p.rootWorld.x - pj.camPos.x, p.rootWorld.y - pj.camPos.y, p.rootWorld.z - pj.camPos.z };
            float vx = d.x * right.x + d.y * right.y + d.z * right.z;
            float vy = d.x * up.x + d.y * up.y + d.z * up.z;
            float vz = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
            if (vz < 0.f) { vx = -vx; vy = -vy; }
            float ang = atan2f(vy, vx);
            float rad = 180.f;
            float ax = g_localX + cosf(ang) * rad;
            float ay = g_localY - sinf(ang) * rad;
            // triangle pointing outward
            ImVec2 tip{ ax + cosf(ang) * 12.f, ay - sinf(ang) * 12.f };
            ImVec2 l{ ax - cosf(ang - 0.5f) * 10.f, ay + sinf(ang - 0.5f) * 10.f };
            ImVec2 r{ ax - cosf(ang + 0.5f) * 10.f, ay + sinf(ang + 0.5f) * 10.f };
            ImU32 c = p.teammate ? IM_COL32(80, 200, 120, 230) : IM_COL32(255, 80, 80, 230);
            dl->AddTriangleFilled(tip, l, r, c);
        }
    }
}

// local-player circle + highlight: drawn around our own character
static void DrawLocalEsp(ImDrawList* dl)
{
    if (!g_cfg.espLocalCircle && !g_cfg.espHighlightLocal) return;
    if (!g_localHrpAddr) return;
    sdk::Projector pj;
    if (!pj.Init()) return;
    Vec3 root = Instance::PartPosition(g_localHrpAddr);
    Vec2 s;
    if (!pj.Project(root, s)) return;
    if (g_cfg.espLocalCircle)
        dl->AddCircle({ s.x, s.y }, 36.f, IM_COL32(140, 120, 255, 200), 40, 1.5f);
    if (g_cfg.espHighlightLocal)
    {
        float hw = 28.f, hh = 52.f;
        dl->AddRect({ s.x - hw, s.y - hh }, { s.x + hw, s.y + hh * 0.3f },
            IM_COL32(140, 120, 255, 220), 3.f, 0, 1.5f);
    }
}

// radar: bottom-right minimap of nearby players, rotated by camera yaw
static void DrawRadar(ImDrawList* dl)
{
    if (!g_cfg.espRadar) return;
    sdk::Projector pj;
    if (!pj.Init()) return;
    Vec3 fwd, right, up;
    CamBasis(pj, fwd, right, up);
    float yaw = atan2f(fwd.x, fwd.z); // 0 = +Z north
    Vec3 lp = CachedLocalPos();

    const float rad = 86.f;
    const ImVec2 c{ (float)g_width - rad - 24.f, (float)g_height - rad - 24.f };
    const float range = 160.f; // studs shown at full radius
    dl->AddCircleFilled(c, rad, IM_COL32(10, 10, 14, 170), 48);
    dl->AddCircle(c, rad, IM_COL32(255, 255, 255, 60), 48, 1.f);
    dl->AddCircle(c, rad * 0.5f, IM_COL32(255, 255, 255, 30), 48, 1.f);
    dl->AddLine({ c.x - rad, c.y }, { c.x + rad, c.y }, IM_COL32(255, 255, 255, 30));
    dl->AddLine({ c.x, c.y - rad }, { c.x, c.y + rad }, IM_COL32(255, 255, 255, 30));
    dl->AddCircleFilled(c, 2.5f, IM_COL32(140, 120, 255, 255));
    // north tick rotated into view
    {
        float na = -yaw;
        dl->AddLine({ c.x + sinf(na) * rad, c.y - cosf(na) * rad },
                    { c.x + sinf(na) * (rad - 8.f), c.y - cosf(na) * (rad - 8.f) },
                    IM_COL32(140, 120, 255, 200), 2.f);
    }
    for (auto& p : g_players)
    {
        if (p.invisible) continue;
        float dx = p.rootWorld.x - lp.x, dz = p.rootWorld.z - lp.z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d > range) continue;
        // rotate so "up" on the radar = camera forward
        float a = atan2f(dx, dz) - yaw;
        float rr = (d / range) * rad;
        float dxs = sinf(a) * rr, dys = -cosf(a) * rr;
        ImU32 dc = p.teammate ? IM_COL32(80, 200, 120, 255)
                 : (p.isNpc ? IM_COL32(220, 190, 90, 255) : IM_COL32(255, 80, 80, 255));
        dl->AddCircleFilled({ c.x + dxs, c.y + dys }, 3.f, dc);
    }
}

// ---------------- custom crosshair ----------------
// full valex crosshair: types, size/thickness/gap/rotation, outline +
// shadow, gradient, dynamic flags, pulsate/spin/rainbow

static ImU32 HsvRainbow(float t)
{
    float h = fmodf(t, 1.f) * 6.f;
    int i = (int)h;
    float f = h - i;
    float q = 1.f - f;
    switch (i % 6)
    {
    case 0: return IM_COL32(255, (int)(255 * f), 0, 255);
    case 1: return IM_COL32((int)(255 * q), 255, 0, 255);
    case 2: return IM_COL32(0, 255, (int)(255 * f), 255);
    case 3: return IM_COL32(0, (int)(255 * q), 255, 255);
    case 4: return IM_COL32((int)(255 * f), 0, 255, 255);
    default: return IM_COL32(255, 0, (int)(255 * q), 255);
    }
}

static void DrawCrosshair(ImDrawList* dl)
{
    if (!g_cfg.xhOn) return;
    float cx = g_localX, cy = g_localY;
    if (cx <= 0.f || cy <= 0.f) return;
    float t = (float)ImGui::GetTime();

    // local velocity for the dynamic flags
    float vel = 0.f;
    if (g_cfg.xhDynGap || g_cfg.xhDynThick || g_cfg.xhDynColor)
        vel = sqrtf(g_moveVel.x * g_moveVel.x + g_moveVel.z * g_moveVel.z);

    float size = g_cfg.xhSize, thick = g_cfg.xhThick, gap = g_cfg.xhGap;
    if (g_cfg.xhDynGap) gap += std::min(vel * 0.4f, 24.f);
    if (g_cfg.xhDynThick) thick *= 1.f + 0.3f * sinf(t * 6.f);
    if (g_cfg.xhPulse) size *= 1.f + 0.25f * sinf(t * g_cfg.xhPulseSpeed * 4.f);
    float rot = g_cfg.xhRot * 0.0174533f;
    if (g_cfg.xhSpin) rot += t * g_cfg.xhSpinSpeed * 0.0174533f;

    ImU32 col = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.xhColor[0], g_cfg.xhColor[1], g_cfg.xhColor[2], g_cfg.xhAlpha });
    if (g_cfg.xhRainbow)
    {
        ImU32 rb = HsvRainbow(t * g_cfg.xhRainbowSpeed);
        col = (rb & 0xFFFFFF) | ((ImU32)(g_cfg.xhAlpha * 255.f) << 24);
    }
    if (g_cfg.xhDynColor && vel > 4.f)
    {
        ImU32 rb = HsvRainbow(vel * 0.02f);
        col = (rb & 0xFFFFFF) | ((ImU32)(g_cfg.xhAlpha * 255.f) << 24);
    }
    ImU32 outC = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.xhOutColor[0], g_cfg.xhOutColor[1], g_cfg.xhOutColor[2], g_cfg.xhAlpha });
    ImU32 shC = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.xhShadowColor[0], g_cfg.xhShadowColor[1], g_cfg.xhShadowColor[2], g_cfg.xhShadowA });
    ImU32 gradB = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.xhGradB[0], g_cfg.xhGradB[1], g_cfg.xhGradB[2], g_cfg.xhAlpha });
    ImU32 gradA = ImGui::ColorConvertFloat4ToU32(
        { g_cfg.xhGradA[0], g_cfg.xhGradA[1], g_cfg.xhGradA[2], g_cfg.xhAlpha });

    auto line = [&](ImVec2 a, ImVec2 b, ImU32 cc, float th) {
        if (g_cfg.xhShadow > 0.f)
            dl->AddLine({ a.x + g_cfg.xhShadow, a.y + g_cfg.xhShadow },
                        { b.x + g_cfg.xhShadow, b.y + g_cfg.xhShadow }, shC, th);
        if (g_cfg.xhOutThick > 0.f)
            dl->AddLine(a, b, outC, th + g_cfg.xhOutThick * 2.f);
        dl->AddLine(a, b, cc, th);
    };

    int type = g_cfg.xhType;
    if (type == 0 || type == 3) // cross
    {
        for (int i = 0; i < 4; i++)
        {
            float a = rot + i * 1.5708f;
            float dx = cosf(a), dy = sinf(a);
            ImVec2 a0{ cx + dx * gap, cy + dy * gap };
            ImVec2 a1{ cx + dx * (gap + size), cy + dy * (gap + size) };
            if (g_cfg.xhUseGrad)
            {
                // fake gradient: outer half in gradient end color
                ImVec2 mid{ cx + dx * (gap + size * 0.5f), cy + dy * (gap + size * 0.5f) };
                line(a0, mid, gradA, thick);
                line(mid, a1, gradB, thick);
            }
            else line(a0, a1, col, thick);
        }
    }
    if (type == 1 || type == 3 || g_cfg.xhDot) // dot
        dl->AddCircleFilled({ cx, cy }, std::max(1.f, thick), col);
    if (type == 2) // circle
    {
        if (g_cfg.xhOutThick > 0.f)
            dl->AddCircle({ cx, cy }, size, outC, 48, thick + g_cfg.xhOutThick * 2.f);
        dl->AddCircle({ cx, cy }, size, col, 48, thick);
    }
}

// notification toasts, top-center
static void DrawNotifications(ImDrawList* dl)
{
    if (g_notifs.empty()) return;
    double now = ImGui::GetTime();
    const float cardH = 52.f, gap = 6.f;
    float y = (float)g_height - 40.f; // bottom-up stack at the right edge (vape)
    for (int i = (int)g_notifs.size() - 1; i >= 0; --i)
    {
        NyxNotif& n = g_notifs[i];
        if (now > n.end) { g_notifs.erase(g_notifs.begin() + i); continue; }
        double age = now - n.start;
        float in = (float)std::min(1.0, age / 0.4);     // slide-in over 0.4s
        float outA = (float)std::min(1.0, n.end - now); // fade-out last 1s
        float alpha = in * outA;
        float ease = 1.f - (1.f - in) * (1.f - in) * (1.f - in); // ease-out cubic

        ImVec2 ts = ImGui::CalcTextSize(n.text.c_str());
        ImVec2 tt = ImGui::CalcTextSize(n.title.c_str());
        float w = std::max(200.f, std::max(ts.x, tt.x) + 58.f);
        float x = (float)g_width - w - 16.f + (1.f - ease) * (w + 20.f);
        float cy = y - cardH;
        ImU32 a = (ImU32)(alpha * 255.f) << 24;

        // card body (vape: dark, 5px-ish corners)
        dl->AddRectFilled({ x, cy }, { x + w, cy + cardH },
            IM_COL32(21, 20, 21, 0) | ((a / 255 * 235) << 24), 6.f);
        dl->AddRect({ x, cy }, { x + w, cy + cardH }, IM_COL32(255, 255, 255, 0) | (a / 255 * 30 << 24), 6.f, 0, 1.f);
        // icon dot by type (vape: info=white, warning=orange, alert=red)
        ImU32 icol = n.type == 2 ? IM_COL32(250, 50, 56, 0) | a
                 : n.type == 1 ? IM_COL32(236, 129, 43, 0) | a
                 : IM_COL32(220, 220, 220, 0) | a;
        dl->AddCircleFilled({ x + 16.f, cy + cardH * 0.5f }, 5.f, icol);
        // title (semibold-ish) + text
        if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
        dl->AddText({ x + 30.f, cy + 8.f }, IM_COL32(209, 209, 209, 0) | a, n.title.c_str());
        if (g_nyxFontBold) ImGui::PopFont();
        dl->AddText({ x + 30.f, cy + 8.f + ImGui::GetTextLineHeight() + 2.f },
                    IM_COL32(170, 170, 170, 0) | a, n.text.c_str());
        // 2px progress bar draining over the duration
        float rem = (float)((n.end - now) / (n.end - n.start));
        dl->AddRectFilled({ x + 3.f, cy + cardH - 4.f },
                          { x + 3.f + (w - 6.f) * rem, cy + cardH - 2.f }, icol, 1.f);
        y = cy - gap;
    }
}

// -------------------------------------------------------------- aimbot ----
static bool g_aimRayValid = false;
static Vec2 g_aimRayScreen{};
static bool g_aimRayBlocked = false;

static void RunAimbot()
{
    g_aimbotActive = false;
    if (!g_mem.IsAttached() || (!g_cfg.aimbotEnabled && !g_cfg.projectileAim)) return;
    const bool ranged = g_cfg.projectileAim && LocalToolIsBow();
    if (!ranged && (!g_cfg.aimbotEnabled || (g_cfg.aimSwordOnly && !LocalToolIsSword()))) return;
    const bool checkTeam = ranged ? g_cfg.projectileTeam : g_cfg.aimbotTeamCheck;
    const bool checkWall = ranged ? g_cfg.projectileWall : g_cfg.aimbotWallCheck;
    const int part = ranged ? g_cfg.projectilePart : g_cfg.aimbotPart;
    if (!IsBedWars()) return;
    static bool toggled = false, wasDown = false;
    if (!ActKey(g_cfg.aimbotKey, g_cfg.aimbotMode, toggled, wasDown)) return;
    g_aimbotActive = true;
    if (g_cfg.aimbotKnockCheck && g_localKnocked) return;
    if (g_players.empty()) return;

    float cx = g_localX, cy = g_localY;
    const PlayerBox* best = nullptr;
    float bestMetric = 1e9f, bestD = 0.f, tx = 0, ty = 0;

    Vec3 eye{};
    if (checkWall || g_cfg.aimbotRaycast)
    {
        UpdateOccluders();
        Vec3 lp = CachedLocalPos();
        eye = { lp.x, lp.y + 1.5f, lp.z };
    }

    // sticky aim: once a target is acquired keep it while it stays valid
    // instead of re-scanning every frame
    static uintptr_t stickyAddr = 0;
    const PlayerBox* stickyPb = nullptr;
    if (!ranged && g_cfg.aimbotSticky && stickyAddr)
        stickyPb = FindPb(stickyAddr);

    for (auto& p : g_players)
    {
        if (TargetFiltered(p, checkTeam, true)) continue;
        if (g_cfg.aimbotRangeCheck && p.dist > g_cfg.aimbotRange) continue;
        if (g_cfg.aimbotMinDistOn && p.dist < g_cfg.aimbotMinDist) continue;
        if (checkWall && !g_occluders.empty() &&
            RayBlockedSamples(eye, { p.rootWorld.x, p.rootWorld.y + 1.f, p.rootWorld.z }) >= 2)
            continue;

        // aim part: head / upper torso / root / closest-to-crosshair limb
        Vec3 aimWorld = p.headWorld;
        if (part == 1) aimWorld = p.upperWorld;
        else if (part == 2) aimWorld = p.rootWorld;
        else if (part == 3)
        {
            Vec2 hs0;
            float bd0 = 1e9f;
            const Vec3* parts[3] = { &p.headWorld, &p.upperWorld, &p.rootWorld };
            for (auto* pp : parts)
            {
                if (sdk::WorldToScreen(*pp, hs0) && hs0.x != -1)
                {
                    float dd = (hs0.x - cx) * (hs0.x - cx) + (hs0.y - cy) * (hs0.y - cy);
                    if (dd < bd0) { bd0 = dd; aimWorld = *pp; }
                }
            }
        }
        if (ranged || g_cfg.aimbotPrediction)
        {
            float t = (ranged ? g_cfg.projectileMs : g_cfg.aimbotPredMs) / 1000.f;
            aimWorld.x += p.headVel.x * t;
            aimWorld.y += p.headVel.y * t;
            aimWorld.z += p.headVel.z * t;
        }
        Vec2 hs;
        if (!sdk::WorldToScreen(aimWorld, hs) || hs.x == -1.f) continue;
        float px = hs.x, py = hs.y;
        // drop compensation: lift the aim point by amt px per 10 studs
        if (g_cfg.aimbotDropComp)
            py -= g_cfg.aimbotDropAmt * (p.dist / 10.f);
        float dx = px - cx, dy = py - cy;
        float d = sqrtf(dx * dx + dy * dy);
        if (ranged ? d >= g_cfg.projectileFov : (g_cfg.aimbotUseFov && d >= g_cfg.aimbotFov)) continue;
        float metric = (g_cfg.aimbotSort == 1) ? p.dist :
                       (g_cfg.aimbotSort == 2) ? p.health :
                       (g_cfg.aimbotSort == 3) ? 0.f : d;
        // blacklisted players always win target selection
        if (g_blacklist.count(p.playerAddr)) metric = -1.f;
        if (metric < bestMetric) { bestMetric = metric; bestD = d; best = &p; tx = px; ty = py; }
    }

    // sticky: if the marked target is still valid it overrides selection
    if (stickyPb && !TargetFiltered(*stickyPb, checkTeam, true))
    {
        Vec3 aimWorld = stickyPb->headWorld;
        if (part == 1) aimWorld = stickyPb->upperWorld;
        else if (part == 2) aimWorld = stickyPb->rootWorld;
        Vec2 hs;
        if (sdk::WorldToScreen(aimWorld, hs) && hs.x != -1)
        {
            best = stickyPb;
            tx = hs.x; ty = hs.y;
            if (g_cfg.aimbotDropComp)
                ty -= g_cfg.aimbotDropAmt * (stickyPb->dist / 10.f);
        }
        else stickyPb = nullptr;
    }
    if (!best) { g_aimbotHadTarget = false; g_aimRayValid = false; stickyAddr = 0; return; }
    if (g_cfg.aimbotSticky) stickyAddr = best->playerAddr;
    else stickyAddr = 0;

    static DWORD lastLog = 0;
    if (GetTickCount() - lastLog > 2000)
    {
        lastLog = GetTickCount();
        Log("[nyx] aimbot target='%s' dist=%.0fpx players=%zu", best->name.c_str(), bestD, g_players.size());
    }
    g_aimbotHadTarget = true;
    if (g_cfg.aimbotRaycast)
    {
        g_aimRayValid = true;
        g_aimRayScreen = { tx, ty };
        g_aimRayBlocked = !g_occluders.empty() &&
            RayBlocked(eye, { best->rootWorld.x, best->rootWorld.y + 1.f, best->rootWorld.z });
    }

    float dt = std::clamp(g_frameDt, 0.001f, 0.05f);

    // shake offset: figure-8 oscillator / random jitter / slow drift,
    // with an optional low-pass ("shake smoothing") so random mode
    // wanders smoothly instead of snapping pixel-to-pixel
    static float shX = 0.f, shY = 0.f;
    float rawShX = 0.f, rawShY = 0.f;
    if (g_cfg.aimbotShake)
    {
        float t = (float)g_shakeTimer * g_cfg.aimbotShakeSpeed;
        switch (g_cfg.aimbotShakeMode)
        {
        case 1: // random
            rawShX = (Rand01() * 2.f - 1.f) * g_cfg.aimbotShakeX;
            rawShY = (Rand01() * 2.f - 1.f) * g_cfg.aimbotShakeY;
            break;
        case 2: // drift (slow ellipse)
            rawShX = std::sin(t * 0.9f) * g_cfg.aimbotShakeX;
            rawShY = std::sin(t * 0.9f + 1.3f) * g_cfg.aimbotShakeY;
            break;
        default: // figure-8 (Lissajous)
            rawShX = std::sin(t * 7.3f) * g_cfg.aimbotShakeX;
            rawShY = std::cos(t * 11.1f) * g_cfg.aimbotShakeY;
            break;
        }
        rawShX *= g_cfg.aimbotShakeAmt;
        rawShY *= g_cfg.aimbotShakeAmt;
        float k = g_cfg.aimbotShakeSmooth;
        if (k > 0.01f)
        {
            float a = 1.f - std::pow(k, dt * 60.f);
            shX += (rawShX - shX) * a;
            shY += (rawShY - shY) * a;
        }
        else { shX = rawShX; shY = rawShY; }
    }
    else { shX = 0.f; shY = 0.f; }

    // path shaping: perpendicular displacement of the aim point.
    // 0=straight 1=arc (quadratic bezier below) 2=sine wave
    float ax = tx + shX, ay = ty + shY;
    if (g_cfg.aimbotPath == 2)
    {
        float pdx = tx - cx, pdy = ty - cy;
        float pl = sqrtf(pdx * pdx + pdy * pdy);
        if (pl > 1.f)
        {
            float off = sinf((float)g_shakeTimer * 3.1f) * g_cfg.aimbotPathInt * pl * 0.35f;
            ax += (-pdy / pl) * off;
            ay += (pdx / pl) * off;
        }
    }

    float dx = ax - cx, dy = ay - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist <= g_cfg.aimbotDeadzone) return; // close enough: don't jitter/spiral

    float mx, my, fx = 1.f, fy = 1.f;
    if (g_cfg.aimbotSmoothMode == 1 && g_cfg.aimbotSmoothing)
    {
        // linear: constant capped step toward the target (px per 60fps frame)
        float maxMove = g_cfg.aimbotMaxStep * (dt * 60.f) * g_cfg.aimbotSpeed;
        float step = std::min(dist, maxMove);
        mx = dx / dist * step;
        my = dy / dist * step;
    }
    else
    {
        // exponential (and ease-out variant): frame-rate independent pull,
        // smoothing = fraction pulled per 60fps frame. Ease-out scales the
        // fraction down as you close in, killing near-target oscillation.
        float sX = g_cfg.aimbotSmoothing ? g_cfg.aimbotSmoothX : 1.f;
        float sY = g_cfg.aimbotSmoothing ? g_cfg.aimbotSmoothY : 1.f;
        fx = 1.f - std::pow(1.f - sX, dt * 60.f);
        fy = 1.f - std::pow(1.f - sY, dt * 60.f);
        if (g_cfg.aimbotSmoothMode == 2 && g_cfg.aimbotSmoothing)
        {
            float scale = 0.35f + 0.65f * (dist / (dist + 120.f));
            fx *= scale;
            fy *= scale;
        }
        mx = dx * fx * g_cfg.aimbotSpeed;
        my = dy * fy * g_cfg.aimbotSpeed;
    }

    // curve easing on the pull itself: 0=linear 1=ease-out (fast start,
    // settles on target) 2=ease-in (slow start, accelerates in)
    if (g_cfg.aimbotCurve == 1)
    {
        float dn = std::min(1.f, sqrtf(mx * mx + my * my) / 90.f);
        mx *= 0.4f + 0.6f * dn; my *= 0.4f + 0.6f * dn;
    }
    else if (g_cfg.aimbotCurve == 2)
    {
        float dn = std::min(1.f, sqrtf(mx * mx + my * my) / 90.f);
        mx *= 0.2f + 0.8f * (1.f - dn); my *= 0.2f + 0.8f * (1.f - dn);
    }

    // arc path: route the pull through a quadratic bezier whose control
    // point sits perpendicular to the straight line - visibly curved
    static uintptr_t bezTarget = 0;
    static float bezU = 0.f;
    static Vec2 bezPrev{};
    if (g_cfg.aimbotPath == 1)
    {
        if (bezTarget != best->playerAddr)
        {
            bezTarget = best->playerAddr;
            bezU = 0.f;
            bezPrev = { cx, cy };
        }
        bezU += g_cfg.aimbotSpeed * dt * 1.2f;
        if (bezU > 1.f) bezU = 1.f;
        float mxp = (cx + tx) * 0.5f, myp = (cy + ty) * 0.5f;
        float pdx = tx - cx, pdy = ty - cy;
        float pl = sqrtf(pdx * pdx + pdy * pdy);
        if (pl > 1.f)
        {
            unsigned h = 0;
            for (char ch : best->name) h = h * 31u + (unsigned char)ch;
            float sgn = (h & 1u) ? 1.f : -1.f;
            mxp += (-pdy / pl) * pl * g_cfg.aimbotPathInt * sgn;
            myp += (pdx / pl) * pl * g_cfg.aimbotPathInt * sgn;
        }
        float u = bezU, v = 1.f - u;
        Vec2 bp{ v * v * cx + 2 * v * u * mxp + u * u * tx,
                 v * v * cy + 2 * v * u * myp + u * u * ty };
        float bx = (bp.x - bezPrev.x) * fx;
        float by = (bp.y - bezPrev.y) * fy;
        bezPrev = bp;
        if (bezU < 1.f) { mx = bx; my = by; }
    }
    else bezTarget = 0;

    if (g_cfg.aimbotHuman)
    {
        if (Rand01() < 0.12f) return; // irregular rhythm
        float ddx = tx - cx, ddy = ty - cy;
        float dd = sqrtf(ddx * ddx + ddy * ddy);
        if (dd > 1.f)
        {
            float nx = -ddy / dd, ny = ddx / dd;
            float arc = std::min(dd * 0.10f, 14.f);
            unsigned h = 0;
            for (char ch : best->name) h = h * 31u + (unsigned char)ch;
            float sgn = (h & 1u) ? 1.f : -1.f;
            mx += nx * arc * sgn * 0.12f;
            my += ny * arc * sgn * 0.12f;
        }
        mx += (Rand01() * 2.f - 1.f) * 0.6f;
        my += (Rand01() * 2.f - 1.f) * 0.6f;
    }

    // stabilization: hard step cap so the last stretch doesn't jitter
    // around the point (stabStr = fraction of a 30px max step)
    if (g_cfg.aimbotStab)
    {
        float cap = g_cfg.aimbotStabStr * 30.f;
        float mm = sqrtf(mx * mx + my * my);
        if (mm > cap && mm > 0.f) { mx *= cap / mm; my *= cap / mm; }
    }

    // speed stabilization: distance-scaled ceiling - far snaps can move
    // faster, close-range holds stay smooth
    if (g_cfg.aimbotSpeedStab)
    {
        float d = sqrtf((tx - cx) * (tx - cx) + (ty - cy) * (ty - cy));
        float cap = g_cfg.aimbotStabSpeed * std::max(d * 0.15f, 5.f);
        float mm = sqrtf(mx * mx + my * my);
        if (mm > cap && mm > 0.f) { mx *= cap / mm; my *= cap / mm; }
    }

    // dpi restrictor: clamps the effective pull to a low-sensitivity
    // ceiling (valex exposes a dpi value - we treat it as px/frame scale)
    if (g_cfg.aimbotDpiRestrict)
    {
        float cap = g_cfg.aimbotDpiValue * 0.025f;
        float mm = sqrtf(mx * mx + my * my);
        if (mm > cap && mm > 0.f) { mx *= cap / mm; my *= cap / mm; }
    }

    // camera aim method: the dumper has no usable Camera.Rotation offset
    // in the checked-in table (0x0) - fall back to mouse deltas which
    // drive the camera through the normal input path
    if (g_cfg.aimbotMethod == 1)
    {
        static bool warned = false;
        if (!warned)
        {
            warned = true;
            Log("[nyx] aimbot method=camera has no Camera.Rotation offset - using mouse deltas");
        }
    }
    AimMove(mx, my);
}

// ------------------------------------------------------------- killaura ---
// External killaura: pick the best valid enemy in range + FOV, pull the
// crosshair onto them, and real-click via SendInput at the set CPS - but
// only once the crosshair is actually near the target, and never while a
// bow is drawn. (An external cannot fire the game's sword remote; the
// click travels through the exact same input path as your own mouse.)
// ------------------------------------------------------- catvape helpers ---
// shared with the teleport/exploit helpers below (definitions live here so
// the killaura + catvape sections can use them too)
struct Rot9 { float m[9]; };

static bool PrimSane(uintptr_t prim)
{
    return prim >= 0x10000 && prim <= 0x7FFFFFFFFFFF && (prim & 0xF) == 0;
}

// rotation matrix facing `dir` (roblox columns are right/up/-forward)
static Rot9 RotFaceDir(const Vec3& dir)
{
    Vec3 f = dir;
    float fl = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z);
    if (fl < 1e-4f) f = { 0.f, 0.f, -1.f };
    else { f.x /= fl; f.y /= fl; f.z /= fl; }
    Vec3 up{ 0.f, 1.f, 0.f };
    Vec3 r{ up.y * f.z - up.z * f.y, up.z * f.x - up.x * f.z, up.x * f.y - up.y * f.x };
    float rl = sqrtf(r.x * r.x + r.y * r.y + r.z * r.z);
    if (rl < 1e-4f) r = { 1.f, 0.f, 0.f };
    else { r.x /= rl; r.y /= rl; r.z /= rl; }
    Vec3 u{ f.y * r.z - f.z * r.y, f.z * r.x - f.x * r.z, f.x * r.y - f.y * r.x };
    Rot9 m{};
    m.m[0] = r.x; m.m[1] = u.x; m.m[2] = -f.x;
    m.m[3] = r.y; m.m[4] = u.y; m.m[5] = -f.y;
    m.m[6] = r.z; m.m[7] = u.z; m.m[8] = -f.z;
    return m;
}

// milliseconds until the next click for a CatVape 'two slider' CPS pair
// (uniform roll inside [min,max], like CPS.GetRandomValue())
static DWORD CpsIntervalMs(float cpsMin, float cpsMax)
{
    float cps = cpsMin + (cpsMax - cpsMin) * Rand01();
    if (cps < 1.f) cps = 1.f;
    return (DWORD)(1000.f / cps);
}

// WASD keys -> flattened world-space move direction from camera yaw.
// An external can't read Humanoid.MoveDirection, so CatVape modules that
// use it (Speed / Fly / LongJump) get the same direction this way.
static Vec3 InputMoveDir()
{
    float fx = 0.f, fz = 0.f;
    if (key_down('W')) fz += 1.f;
    if (key_down('S')) fz -= 1.f;
    if (key_down('A')) fx -= 1.f;
    if (key_down('D')) fx += 1.f;
    if (fx == 0.f && fz == 0.f) return {};
    auto& w = sdk::Get();
    if (!w.camera) return {};
    float rot[9]{};
    g_mem.Read(w.camera + OFF("Camera", "Rotation"), rot, sizeof(rot));
    Vec3 fwd{ -rot[2], 0.f, -rot[8] }, rgt{ rot[0], 0.f, rot[6] };
    Vec3 d{ fwd.x * fz + rgt.x * fx, 0.f, fwd.z * fz + rgt.z * fx };
    float l = sqrtf(d.x * d.x + d.z * d.z);
    if (l < 1e-4f) return {};
    d.x /= l; d.z /= l;
    return d;
}

// own root part's flattened look vector (the cone origin CatVape kills for MaxAngle)
static Vec3 LocalFacing()
{
    Vec3 f{ 0.f, 0.f, -1.f };
    uintptr_t prim = LocalHrpPrimitive();
    if (prim)
    {
        float rot[9]{};
        g_mem.Read(prim + OFF("Primitive", "Rotation"), rot, sizeof(rot));
        f = { -rot[2], 0.f, -rot[8] };
        float l = sqrtf(f.x * f.x + f.z * f.z);
        if (l > 1e-4f) { f.x /= l; f.z /= l; } else f = { 0.f, 0.f, -1.f };
    }
    return f;
}

// CatVape 'Face target': rotate our own HRP toward the target on the XZ
// plane (RootPart.CFrame = lookAt) while preserving position + velocity.
static void FaceLocalToward(const Vec3& target)
{
    uintptr_t prim = LocalHrpPrimitive();
    if (!PrimSane(prim)) return;
    Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
    Vec3 d{ target.x - pos.x, 0.f, target.z - pos.z };
    if (d.x * d.x + d.z * d.z < 1e-6f) return;
    Rot9 m = RotFaceDir(d);
    g_mem.Write<Rot9>(prim + OFF("Primitive", "Rotation"), m);
}

// ------------------------------------------------------------- killaura ---
// The activation edge must be sampled even with empty hands. An enabled
// profile and an active key bind are separate states.
static std::string g_kaWhy;
static nyx::ka::Clicks g_kaStats;
static nyx::ka::Activation g_kaBind;
static uint64_t g_collectedAt = 0;

// 'blink' reach assist: nudge the local root a couple studs toward the
// target around each scheduled swing, then restore. The client owns its
// character position, so the write replicates and the server-side reach
// check sees us inside range. It cannot bypass the swing timer - it only
// raises how often edge-of-range swings actually land.
static uintptr_t g_blinkPrim = 0;
static Vec3 g_blinkOrig{}, g_blinkFwd{};
static uint64_t g_blinkUntil = 0;

static void BlinkToward(const Vec3& target, uint64_t now, float holdMs)
{
    uintptr_t prim = LocalHrpPrimitive();
    if (!PrimSane(prim)) return;
    Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
    if (g_blinkPrim != prim) { g_blinkPrim = prim; g_blinkOrig = pos; }
    Vec3 d{ target.x - pos.x, 0.f, target.z - pos.z };
    float dist = sqrtf(d.x * d.x + d.z * d.z);
    if (dist > 12.f)
    {
        float step = (std::min)(g_cfg.kaBlinkStep, dist - 12.f);
        g_blinkFwd = { pos.x + d.x / dist * step, pos.y, pos.z + d.z / dist * step };
    }
    else g_blinkFwd = pos;
    g_blinkUntil = now + (uint64_t)holdMs;
}

static void BlinkTick(uint64_t now)
{
    if (!g_blinkPrim) return;
    if (now < g_blinkUntil)
    {
        // the client rewrites position every physics frame - hold the step
        // for the window so the write is what the server sees at swing time
        if (g_mem.IsAttached())
            g_mem.Write<Vec3>(g_blinkPrim + OFF("Primitive", "Position"), g_blinkFwd);
        return;
    }
    if (g_mem.IsAttached() && PrimSane(g_blinkPrim))
        g_mem.Write<Vec3>(g_blinkPrim + OFF("Primitive", "Position"), g_blinkOrig);
    g_blinkPrim = 0;
}

static void RunKillaura()
{
    using namespace nyx::ka;
    g_killauraActive = false;
    if (!g_cfg.killauraEnabled || !g_mem.IsAttached())
    {
        g_kaBind = {};
        g_kaWhy.clear();
        return;
    }
    const int key = g_cfg.killauraKey;
    if (!g_kaBind.update(key, g_cfg.killauraMode, key_down(key)))
    {
        g_kaWhy = !key ? "No key bound. Choose Always on or set a key." :
            std::string(g_cfg.killauraMode ? "Press " : "Hold ") + VkName(key) + " to activate";
        return;
    }
    if (!IsBedWars()) { g_kaWhy = "Outside BedWars"; return; }
    if (LocalToolIsBow()) { g_kaWhy = "Ranged weapon equipped"; return; }
    if (g_cfg.kaLimitToItems && !LocalToolIsSword())
    {
        g_kaWhy = "No melee item detected"; return;
    }
    if (g_cfg.kaRequireMouse && !key_down(VK_LBUTTON))
    {
        g_kaWhy = "Hold left mouse"; return;
    }
    if (g_cfg.aimbotKnockCheck && g_localKnocked) { g_kaWhy = "Knocked"; return; }
    if (g_players.empty()) { g_kaWhy = "No targets visible"; return; }
    if (!g_cfg.kaTargetPlayers && !g_cfg.kaTargetNpcs)
    {
        g_kaWhy = "Select players or NPCs"; return;
    }
    const Vec3 local = CachedLocalPos();
    if (!g_localHrpAddr) { g_kaWhy = "Waiting for character"; return; }
    const Vec3 facing = g_cfg.kaMaxAngle < 360.f ? LocalFacing() : Vec3{};
    const bool aim = g_cfg.killauraAutoAim && g_cfg.kaSwingMode != 1;
    sdk::Projector view{};
    if (aim && !view.Init()) { g_kaWhy = "Camera unavailable"; return; }
    if (g_cfg.killauraWallCheck) UpdateOccluders();

    // Sort by true 3D distance. Reject unprojectable candidates before
    // applying the cap so a hidden target cannot starve visible ones.
    struct Candidate { const PlayerBox* p; float dist; Vec3 chest; Vec2 screen; };
    std::vector<Candidate> candidates;
    candidates.reserve(g_players.size());
    bool skippedNpc = false;
    for (const auto& p : g_players)
    {
        if (p.isNpc && !g_cfg.kaTargetNpcs) { skippedNpc = true; continue; }
        if (!p.isNpc && !g_cfg.kaTargetPlayers) continue;
        if (p.teammate && g_cfg.killauraTeamCheck) continue;
        if (g_cfg.killauraHealthCheck && !(p.health > 0.f)) continue;
        if (IsWhitelisted(p.playerAddr)) continue;
        if (p.invisible && g_cfg.aimbotInvisCheck) continue;
        if (p.forcefield && g_cfg.aimbotFfCheck) continue;
        const auto& r = p.rootWorld;
        const float dx = r.x - local.x, dz = r.z - local.z;
        const float dist = distance(dx, r.y - local.y, dz);
        if (!(dist <= g_cfg.kaSwingRange)) continue;
        if (!inCone(dx, dz, facing.x, facing.z, g_cfg.kaMaxAngle)) continue;
        const Vec3 chest{r.x, r.y + .65f, r.z};
        Vec2 screen{};
        if (aim && (!view.Project(chest, screen) ||
            !onScreen(screen.x - view.ox, screen.y - view.oy, view.rw, view.rh))) continue;
        if (g_cfg.killauraWallCheck && !g_occluders.empty() &&
            RayBlockedSamples({local.x, local.y + 1.5f, local.z}, chest) >= 2) continue;
        candidates.push_back({&p, dist, chest, screen});
    }
    if (candidates.empty())
    {
        g_kaWhy = skippedNpc ? "No eligible player. Target NPCs is off." :
            "No visible target within range and angle";
        return;
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.dist == b.dist ? a.p->hrpAddr < b.p->hrpAddr : a.dist < b.dist;
    });
    const float clickRange = g_cfg.kaSwingLimit > 0
        ? std::min(g_cfg.kaSwingLimit, g_cfg.kaAttackRange) : g_cfg.kaAttackRange;
    const auto count = std::min(candidates.size(), size_t(std::clamp(g_cfg.kaMaxTargets, 1, 10)));
    const Candidate* chosen = &candidates.front();
    if (g_cfg.kaTargetMode == 1)
    {
        for (size_t i = 1; i < count; ++i)
        {
            const auto& other = candidates[i];
            if (chosen->dist <= clickRange && other.dist > clickRange) break;
            if (other.p->health < chosen->p->health) chosen = &other;
        }
    }
    const PlayerBox& target = *chosen->p;
    g_killauraActive = true;
    if (g_cfg.kaFaceTarget) FaceLocalToward(target.rootWorld);
    if (aim)
    {
        const float x = view.ox + .5f * view.rw, y = view.oy + .5f * view.rh;
        const auto& center = chosen->screen;
        Vec2 goal = center;
        if (g_cfg.aimbotPrediction)
        {
            const auto& v = target.headVel;
            const float t = leadTime(VecLen(v), g_cfg.aimbotPredMs);
            const auto& b = chosen->chest;
            Vec2 projected;
            if (view.Project({b.x + v.x*t, b.y + v.y*t, b.z + v.z*t}, projected) &&
                onScreen(projected.x - view.ox, projected.y - view.oy, view.rw, view.rh))
                goal = projected;
        }
        const float factor = 1.f - std::exp(-26.f * std::clamp(g_frameDt, .001f, .05f));
        if (std::hypot(goal.x - x, goal.y - y) > 1.5f)
            AimMove((goal.x - x) * factor, (goal.y - y) * factor);
        if (std::hypot(center.x - x, center.y - y) > aimRadius(target.y2 - target.y1))
        {
            g_kaWhy = "Aligning with target"; return;
        }
    }
    if (g_cfg.kaSwingMode == 2) { g_kaWhy = "No swing enabled"; return; }
    if (chosen->dist > clickRange) { g_kaWhy = "Outside swing distance"; return; }
    const auto now = GetTickCount64();
    if (g_cfg.kaFreshAim && now - g_collectedAt > 32)
    {
        g_kaWhy = "Waiting for fresh positions"; return;
    }
    if (now < g_kaStats.next)
    {
        // step toward the target just before the click so the replicated
        // position is inside reach when the swing remote is processed
        if (g_cfg.kaBlink && (float)g_kaStats.next - (float)now <= g_cfg.kaBlinkMs)
            BlinkToward(target.rootWorld, now, g_cfg.kaBlinkMs);
        g_kaWhy = "Waiting for next swing"; return;
    }
    if (g_cfg.kaRateLimit && g_kaStats.capped(g_cfg.kaClicksPerTen))
    {
        g_kaWhy = "Ten-second click limit"; return;
    }
    const DWORD swingMs = g_cfg.kaHitreg ? (DWORD)g_cfg.kaHitPeriodMs
                                         : CpsIntervalMs(g_cfg.kaCpsMin, g_cfg.kaCpsMax);
    g_kaStats.schedule(now, swingMs, g_cfg.kaAttackDelay);
    // Roll once per scheduled swing. Re-rolling every render frame makes
    // the configured chance depend on FPS and interrupts tracking.
    if (g_cfg.kaAirHitChance < 100.f && std::abs(target.headVel.y) > 30.f &&
        Rand01() * 100.f >= g_cfg.kaAirHitChance)
    {
        g_kaWhy = "Air hit chance skipped swing"; return;
    }
    const bool sent = mouse_click();
    if (sent && g_cfg.kaBlink) g_blinkUntil = now + (uint64_t)g_cfg.kaBlinkMs;
    g_kaStats.record(now, sent);
    g_kaWhy = sent ? "Click sent" : "Mouse input failed";
    static uint64_t lastLog = 0;
    if (now - lastLog > 3000)
    {
        lastLog = now;
        Log("[nyx] killaura %s dist=%.1f candidates=%zu clicks10s=%zu failed=%llu",
            g_kaWhy.c_str(), chosen->dist, count, g_kaStats.recent.size(), g_kaStats.failed);
    }
}

// ------------------------------------------------------ hitbox expander ---
// Writes Primitive.Size on the game's own Hitbox* parts (fallback Head/HRP
// prims) so swing rays land more often. v53 fix: the map is keyed by PART
// address (v52 keyed by primitive, then ownership-checked the primitive as
// if it were a part - the check always failed, entries were erased, and
// the expander literally never wrote). Originals are captured exactly once
// per activation, writes are throttled to ~12Hz/part, and everything is
// restored on toggle-off / detach / unload.
struct HitboxEntry { uintptr_t prim = 0; Vec3 orig{}, expected{}; DWORD lastWrite = 0; };
static std::unordered_map<uintptr_t, HitboxEntry> g_hitboxMap; // part -> entry
static bool g_hitboxActive = false;

static Vec3 HitboxExpected(const Vec3& orig)
{
    // catvape HitBoxes 'Player' mode: a (3,6,3)+expand/5 box welded to the
    // target's root - same effect written straight onto their HRP prim.
    // minexe per-axis X/Y/Z (native 2x2x1): any axis dragged off native
    // switches to direct sizes instead.
    if (g_cfg.hitboxCv)
    {
        bool direct = g_cfg.hitboxCvX != 2.f || g_cfg.hitboxCvY != 2.f ||
                      g_cfg.hitboxCvZ != 1.f;
        if (direct) return { g_cfg.hitboxCvX, g_cfg.hitboxCvY, g_cfg.hitboxCvZ };
        float e = g_cfg.hitboxCvExpand / 5.f;
        return { 3.f + e, 6.f + e, 3.f + e };
    }
    Vec3 ns{ orig.x * g_cfg.hitboxMult, orig.y * g_cfg.hitboxMult, orig.z * g_cfg.hitboxMult };
    if (g_cfg.hitboxMaxStuds > 0.f)
    {
        ns.x = std::min(ns.x, g_cfg.hitboxMaxStuds);
        ns.y = std::min(ns.y, g_cfg.hitboxMaxStuds);
        ns.z = std::min(ns.z, g_cfg.hitboxMaxStuds);
    }
    return ns;
}

static void RestoreHitboxes()
{
    if (g_mem.IsAttached())
        for (auto& [part, e] : g_hitboxMap)
            if (e.prim && PrimSane(e.prim) &&
                g_mem.ReadPtr(part + OFF("BasePart", "Primitive")) == e.prim)
                WriteSize(e.prim + OFF("Primitive", "Size"), e.orig);
    g_hitboxMap.clear();
}

struct HitboxBurst { Vec3 orig{}, expected{}, restore{}; DWORD restoreAt = 0, lastWrite = 0; };
static std::unordered_map<uintptr_t, HitboxBurst> g_hbBursts; // prim -> burst

static void RestoreHitboxBursts()
{
    if (g_mem.IsAttached())
        for (auto& [prim, b] : g_hbBursts)
            if (PrimSane(prim)) WriteSize(prim + OFF("Primitive", "Size"), b.restore);
    g_hbBursts.clear();
}

static void TickHitboxBursts(bool restoreAll)
{
    if (g_hbBursts.empty()) return;
    DWORD now = GetTickCount();
    for (auto it = g_hbBursts.begin(); it != g_hbBursts.end();)
    {
        HitboxBurst& b = it->second;
        uintptr_t prim = it->first;
        if (!restoreAll && now < b.restoreAt)
        {
            if (PrimSane(prim) && now - b.lastWrite >= 50)
            {
                Vec3 cur = g_mem.Read<Vec3>(prim + OFF("Primitive", "Size"));
                if (cur.x != b.expected.x || cur.y != b.expected.y || cur.z != b.expected.z)
                {
                    WriteSize(prim + OFF("Primitive", "Size"), b.expected);
                    b.lastWrite = now;
                }
            }
            ++it;
            continue;
        }
        if (g_mem.IsAttached() && PrimSane(prim))
            WriteSize(prim + OFF("Primitive", "Size"), b.restore);
        it = g_hbBursts.erase(it);
    }
}

static void ScanHitboxParts()
{
    if (!g_hitboxMap.empty()) return; // never re-capture (would compound the multiplier)
    auto& w = sdk::Get();
    if (!w.localPlayer) return;

    uintptr_t localTeam = g_mem.ReadPtr(w.localPlayer + OFF("Player", "Team"));
    int localTeamId = LocalTeamId();
    auto isTeammate = [&](const CachedPlayer& cp) {
        if (localTeam && cp.team) return cp.team == localTeam;
        if (localTeamId >= 0 && cp.teamId >= 0) return cp.teamId == localTeamId;
        return false;
    };

    // parts are resolved from the live character children, not from cached
    // prim lists, so the owning part of every primitive is known exactly -
    // the ownership re-check before each write depends on it.
    std::unordered_set<uintptr_t> seenPrim;
    auto scanChar = [&](uintptr_t charAddr) {
        if (!charAddr) return;
        std::vector<uintptr_t> hbParts, fallbackParts;
        for (auto& c : Instance(charAddr).GetChildren())
        {
            std::string cn = c.GetName();
            if (!IsPartClass(c.GetClassName())) continue;
            // catvape mode expands the root only; classic mode prefers the
            // game's own Hitbox* parts and falls back to Head/HRP
            if (cn.find("Hitbox") != std::string::npos) hbParts.push_back(c.addr);
            else if (cn == "HumanoidRootPart" || (!g_cfg.hitboxCv && cn == "Head"))
                fallbackParts.push_back(c.addr);
        }
        auto& use = (hbParts.empty() || g_cfg.hitboxCv) ? fallbackParts : hbParts;
        for (uintptr_t part : use)
        {
            uintptr_t prim = g_mem.ReadPtr(part + OFF("BasePart", "Primitive"));
            if (!PrimSane(prim) || !seenPrim.insert(prim).second) continue;
            if (g_hbBursts.count(prim)) continue; // hitfix burst owns it right now
            Vec3 orig = g_mem.Read<Vec3>(prim + OFF("Primitive", "Size"));
            if (orig.x < 0.05f || orig.y < 0.05f || orig.z < 0.05f) continue;
            if (orig.x > 50.f || orig.y > 50.f || orig.z > 50.f) continue;
            HitboxEntry e{};
            e.prim = prim;
            e.orig = orig;
            e.expected = HitboxExpected(orig);
            g_hitboxMap[part] = e;
        }
    };

    for (auto& [paddr, cp] : g_cache)
    {
        if (!cp.character || isTeammate(cp)) continue;
        scanChar(cp.character);
    }
    for (auto& n : g_npcs) scanChar(n.model);

    static size_t lastCount = 0;
    if (g_hitboxMap.size() != lastCount)
    {
        lastCount = g_hitboxMap.size();
        Log("[nyx] hitbox: captured %zu parts (mult=%.1f cap=%.1f st)", lastCount,
            g_cfg.hitboxMult, g_cfg.hitboxMaxStuds);
    }
}

static void RunHitbox()
{
    static bool wasHeld = false;
    static bool toggled = false, wasDown = false;
    bool held = g_cfg.hitboxEnabled && g_mem.IsAttached() && GameFocused() &&
                IsBedWars() && ActKey(g_cfg.hitboxKey, g_cfg.hitboxMode, toggled, wasDown);
    if (!held)
    {
        if (wasHeld) RestoreHitboxes();
        wasHeld = false;
        g_hitboxActive = false;
        return;
    }
    wasHeld = true;
    g_hitboxActive = true;

    DWORD now = GetTickCount();
    if (g_hitboxMap.empty())
    {
        ScanHitboxParts();
        static DWORD lastEmptyLog = 0;
        if (g_hitboxMap.empty() && now - lastEmptyLog > 5000)
        {
            lastEmptyLog = now;
            Log("[nyx] hitbox: active but 0 parts captured (players=%zu npcs=%zu) - toggle off/on in a match",
                g_cache.size(), g_npcs.size());
        }
    }

    for (auto it = g_hitboxMap.begin(); it != g_hitboxMap.end();)
    {
        HitboxEntry& e = it->second;
        uintptr_t part = it->first;
        if (!PrimSane(e.prim)) { it = g_hitboxMap.erase(it); continue; }
        if (now - e.lastWrite < 80) { ++it; continue; }
        Vec3 cur = g_mem.Read<Vec3>(e.prim + OFF("Primitive", "Size"));
        bool drifted = (cur.x != e.expected.x || cur.y != e.expected.y || cur.z != e.expected.z);
        if (drifted)
        {
            // verify the part still owns this primitive - a freed/realloc'd
            // prim address would corrupt whatever reused it
            if (g_mem.ReadPtr(part + OFF("BasePart", "Primitive")) != e.prim)
            { it = g_hitboxMap.erase(it); continue; }
            WriteSize(e.prim + OFF("Primitive", "Size"), e.expected);
            e.lastWrite = now;
        }
        ++it;
    }
}

// ---------------------------------------------------------------- hitfix --
// On each fresh LMB click: plant the local HRP (linear velocity zeroed
// every frame for hitfixMs - v55, replacing v54's position+rotation pin
// which broke swing direction while turning) and burst-expand the closest
// enemy's Hitbox* parts for the same window, composing over the expander.
// Writes are ownership-checked.
static void BurstTargetHitboxes()
{
    if (g_cfg.hitfixMult <= 1.01f || g_players.empty()) return;

    const PlayerBox* best = nullptr;
    float bestD = 1e9f;
    for (auto& p : g_players)
    {
        if (p.teammate || p.health <= 0.f || p.hitPrims.empty()) continue;
        if (p.dist > 45.f) continue;
        if (p.dist < bestD) { bestD = p.dist; best = &p; }
    }
    if (!best) return;

    DWORD now = GetTickCount();
    DWORD until = now + (DWORD)g_cfg.hitfixMs;
    int n = 0;
    for (uintptr_t prim : best->hitPrims)
    {
        if (!PrimSane(prim) || g_hbBursts.count(prim)) continue;
        // Compose with the expander instead of skipping its parts (v54
        // skipped them, so with the expander on hitfix's burst did nothing
        // and only its freeze - which hurt registration - actually ran).
        // Base = the size the part will have after the window (expanded
        // size if the expander owns it, else the live size); the burst
        // multiplies THAT, and restore goes back to that base.
        Vec3 base{};
        bool haveBase = false;
        for (auto& [part, e] : g_hitboxMap)
            if (e.prim == prim) { base = e.expected; haveBase = true; break; }
        Vec3 cur = g_mem.Read<Vec3>(prim + OFF("Primitive", "Size"));
        if (!haveBase) base = cur;
        if (base.x < 0.05f || base.y < 0.05f || base.z < 0.05f) continue;
        if (base.x > 50.f || base.y > 50.f || base.z > 50.f) continue;
        if (cur.x < 0.05f || cur.x > 50.f) continue;
        Vec3 exp{
            std::min(base.x * g_cfg.hitfixMult, std::max(12.f, base.x)),
            std::min(base.y * g_cfg.hitfixMult, std::max(12.f, base.y)),
            std::min(base.z * g_cfg.hitfixMult, std::max(12.f, base.z)) };
        if (exp.x <= base.x && exp.y <= base.y && exp.z <= base.z) continue; // nothing to gain
        g_hbBursts[prim] = HitboxBurst{ cur, exp, base, until, now };
        WriteSize(prim + OFF("Primitive", "Size"), exp);
        if (++n >= 8) break;
    }
    if (n)
    {
        static DWORD lastLog = 0;
        if (now - lastLog > 2000)
        {
            lastLog = now;
            Log("[nyx] hitfix: burst %d hitbox parts on '%s' (%.1f st)", n, best->name.c_str(), bestD);
        }
    }
}

static void RunHitfix()
{
    TickHitboxBursts(false);
    bool want = g_cfg.hitfixEnabled && g_mem.IsAttached() && GameFocused() && IsBedWars();
    static bool s_lmbPrev = false;
    static bool s_freezing = false;
    static DWORD s_freezeUntil = 0;

    if (!want)
    {
        TickHitboxBursts(true);
        s_freezing = false; s_lmbPrev = false;
        return;
    }
    if (LocalToolIsBow()) return; // never plant while drawing a bow

    DWORD now = GetTickCount();
    auto& w = sdk::Get();
    if (!w.localPlayer) { s_freezing = false; return; }
    if (g_localKnocked) { s_freezing = false; return; }

    uintptr_t hum = LocalHumanoid();
    if (hum && g_mem.Read<float>(hum + OFF("Humanoid", "Health")) <= 0.f)
    { s_freezing = false; return; }

    if (!g_localHrpAddr) CachedLocalPos();
    uintptr_t hrp = g_localHrpAddr;
    uintptr_t prim = hrp ? g_mem.ReadPtr(hrp + OFF("BasePart", "Primitive")) : 0;
    if (!PrimSane(prim)) { s_freezing = false; return; }

    bool lmbNow = key_down(VK_LBUTTON);
    bool rising = lmbNow && !s_lmbPrev;
    s_lmbPrev = lmbNow;

    if (rising)
    {
        s_freezing = true;
        s_freezeUntil = now + (DWORD)g_cfg.hitfixMs;
        BurstTargetHitboxes();
    }

    if (s_freezing)
    {
        if (now >= s_freezeUntil) { s_freezing = false; return; }
        if (g_mem.ReadPtr(hrp + OFF("BasePart", "Primitive")) != prim)
        { s_freezing = false; return; }
        // v55 plant: zero linear velocity instead of writing position +
        // rotation back every frame. The v54 freeze pinned your facing to
        // the click instant while the camera kept turning, so swing rays
        // launched along a stale direction and hits stopped registering;
        // position writes also fought replication (rubber-band on release).
        // Zeroing velocity kills momentum for the window, leaves facing
        // and position to the game, and movement resumes naturally after.
        uintptr_t velOff = OFF("Primitive", "AssemblyLinearVelocity");
        if (velOff) g_mem.Write<Vec3>(prim + velOff, { 0.f, 0.f, 0.f });
    }
}

// -------------------------------------------------------------- movement --
// WalkSpeed and Fly live in RunCvMove now - the property/velocity writes
// they used before are exactly what the bedwars anti-cheat watches.
static float g_origJump = -1.f;
static bool g_moveWasOn = false;

static void RunMovement()
{
    bool want = (g_cfg.jumpPowerOn || g_cfg.spinOn)
                && g_mem.IsAttached() && GameFocused();
    uintptr_t jpO = offsets::Get("Humanoid", "JumpPower");

    if (!want)
    {
        if (g_moveWasOn && g_moveHum && g_moveChar)
        {
            bool alive = g_mem.ReadPtr(g_moveHum + OFF("Instance", "Parent")) == g_moveChar;
            if (alive && g_origJump >= 0.f && jpO)
                g_mem.Write<float>(g_moveHum + jpO, g_origJump);
        }
        g_moveWasOn = false;
        g_origJump = -1.f;
        return;
    }
    g_moveWasOn = true;
    uintptr_t hum = LocalHumanoid();
    if (!hum || !g_moveChar) return;
    if (g_mem.ReadPtr(hum + OFF("Instance", "Parent")) != g_moveChar)
    { g_moveHum = 0; return; }

    if (g_cfg.jumpPowerOn && jpO)
    {
        if (g_origJump < 0.f) g_origJump = g_mem.Read<float>(hum + jpO);
        g_mem.Write<float>(hum + jpO, g_cfg.jumpPower);
    }
    else if (g_origJump >= 0.f && jpO)
    {
        g_mem.Write<float>(hum + jpO, g_origJump);
        g_origJump = -1.f;
    }

    // spin: hold key -> angular velocity around the chosen axis
    static bool spinWas = false;
    bool spinHeld = g_cfg.spinOn && key_down(g_cfg.spinKey);
    uintptr_t sprim = (spinHeld || spinWas) ? LocalHrpPrimitive() : 0;
    if (spinHeld && sprim)
    {
        float sp = g_cfg.spinSpeed / 57.2958f;
        Vec3 av = g_cfg.spinAxis == 0 ? Vec3{ sp, 0.f, 0.f }
                : g_cfg.spinAxis == 2 ? Vec3{ 0.f, 0.f, sp }
                : Vec3{ 0.f, sp, 0.f };
        g_mem.Write<Vec3>(sprim + OFF("Primitive", "AssemblyAngularVelocity"), av);
    }
    else if (spinWas && sprim)
        g_mem.Write<Vec3>(sprim + OFF("Primitive", "AssemblyAngularVelocity"), { 0.f, 0.f, 0.f });
    spinWas = spinHeld;
}

// --------------------------------------------------------------- trigger --
static void RunTrigger()
{
    if (!g_cfg.triggerAssist || !g_mem.IsAttached() || !GameFocused()) return;
    static DWORD lastClick = 0;
    DWORD now = GetTickCount();
    if (now - lastClick < DWORD(1000.f / g_cfg.triggerCps)) return;
    if (g_cfg.triggerSword && !LocalToolIsSword()) return;
    const auto local = CachedLocalPos();
    const auto facing = g_cfg.triggerAngle < 360.f ? LocalFacing() : Vec3{};
    float cx = g_localX, cy = g_localY;

    Vec3 eye{};
    bool wallOn = g_cfg.triggerWall && !g_occluders.empty();
    if (wallOn)
    {
        UpdateOccluders();
        Vec3 lp = CachedLocalPos();
        eye = { lp.x, lp.y + 1.5f, lp.z };
    }
    for (auto& p : g_players)
    {
        if (p.teammate || IsWhitelisted(p.playerAddr)) continue;
        float dx = p.rootWorld.x - local.x, dz = p.rootWorld.z - local.z;
        if (g_cfg.triggerRange > 0.f &&
            nyx::ka::distance(dx, p.rootWorld.y - local.y, dz) > g_cfg.triggerRange) continue;
        if (!nyx::ka::inCone(dx, dz, facing.x, facing.z, g_cfg.triggerAngle)) continue;
        if (cx < p.x1 || cx > p.x2 || cy < p.y1 || cy > p.y2) continue;
        if (wallOn && RayBlockedSamples(eye, { p.rootWorld.x, p.rootWorld.y + 1.f, p.rootWorld.z }) >= 2)
            continue;
        lastClick = now;
        mouse_click();
        break;
    }
}

static void RunAntiAfk()
{
    if (!g_cfg.antiAfk || !g_mem.IsAttached()) return;
    static DWORD lastNudge = 0;
    static int dir = 1;
    DWORD now = GetTickCount();
    if (now - lastNudge < 70000) return;
    lastNudge = now;
    dir = -dir;
    mouse_move(dir, 0);
}

static float g_voidPeakY = -1e9f;
static DWORD g_voidPeakAt = 0;

static void RunAntiVoid()
{
    if (!g_cfg.antiVoid || !g_mem.IsAttached() || !GameFocused())
    {
        g_voidPeakY = -1e9f;
        return;
    }
    if (!g_localHrpAddr) return;
    uintptr_t prim = LocalHrpPrimitive();
    if (!prim) return;

    DWORD now = GetTickCount();
    Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
    if (pos.y > g_voidPeakY || now - g_voidPeakAt > 8000)
    {
        g_voidPeakY = pos.y;
        g_voidPeakAt = now;
    }
    if (pos.y < g_voidPeakY - g_cfg.antiVoidDist)
    {
        if (g_cfg.antiVoidMode == 1)
        {
            // CatVape AntiFall 'Velocity' mode: touching the rescue part
            // sets Velocity.y = 100 - emulate by launching once on the fall
            Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
            v.y = 100.f;
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), v);
            g_voidPeakY = pos.y; g_voidPeakAt = now;
        }
        else
        {
            Vec3 np{ pos.x, g_voidPeakY - 2.f, pos.z };
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), np);
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), { 0.f, 0.f, 0.f });
        }
        static DWORD lastLog = 0;
        if (now - lastLog > 2000)
        {
            lastLog = now;
            Log("[nyx] anti-void rescue y=%.1f mode=%d", pos.y, g_cfg.antiVoidMode);
        }
    }
}

// ==================================================================
// catvape parity - ported modules. Values/behaviour follow the leaked
// CatV5 source; executor-only mechanics are noted per-function.
// ==================================================================

static float RayHitT(const Vec3& eye, const Vec3& tgt); // defined below

// ---------------- velocity (anti-knockback) ----------------
// CatVape hooks bedwars.KnockbackUtil.applyKnockback and multiplies the
// knockback vector by H%/V% (Chance roll, optional targeting check vs an
// enemy within 50 studs). An external can't hook the function, so this
// watches our root's velocity and scales knockback-like spikes by the
// same percentages - identical end result on the knockback itself.
static void RunCvVelocity()
{
    static bool kbArmed = false, kbAllowed = false;
    bool on = g_cfg.cvVelOn && g_mem.IsAttached() && GameFocused();
    if (!on || !g_localHrpAddr) { kbArmed = false; return; }
    uintptr_t prim = LocalHrpPrimitive();
    if (!PrimSane(prim)) return;

    Vec3 vel = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
    float hs = sqrtf(vel.x * vel.x + vel.z * vel.z);
    // normal walk/sprint tops out ~23-30 st/s; knockback spikes past this
    bool spike = hs > 30.f || fabsf(vel.y) > 38.f;
    if (!spike) { kbArmed = false; return; }

    if (!kbArmed)
    {
        kbArmed = true;
        kbAllowed = Rand01() * 100.f <= g_cfg.cvVelChance;
        if (kbAllowed && g_cfg.cvVelTargeting)
        {
            bool tgt = false;
            for (auto& p : g_players)
                if (!p.teammate && p.dist <= 50.f) { tgt = true; break; }
            if (!tgt) kbAllowed = false;
        }
    }
    if (!kbAllowed) return;
    Vec3 nv{ vel.x * g_cfg.cvVelH / 100.f, vel.y * g_cfg.cvVelV / 100.f,
             vel.z * g_cfg.cvVelH / 100.f };
    g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), nv);
}

// ---------------- speed / fly / jumps ----------------
static float g_cvBoostSpeed = 0.f;
static DWORD g_cvBoostEnd = 0;
static float g_cvPrevHp = -1.f;
static float g_cvHjArc = 0.f;      // cframe high-jump arc velocity
static DWORD g_cvHjLast = 0;
static DWORD g_cvLipExempt = 0;    // longjump auto-disable grace
static DWORD g_cvAirFrom = 0;      // last time airborne detected
static DWORD g_cvFlyAir = 0;       // airborne tracking for TP Down
static int   g_cvTpState = 0;      // 0 none, 1 teleported down
static float g_cvTpOldY = 0.f;
static DWORD g_cvTpTick = 0;

// grounded = a collider within 4.5 studs below; falls back to |vel.y|<0.5
static bool GroundedNow(const Vec3& pos, const Vec3& vel)
{
    if (!g_occluders.empty())
        return RayHitT(pos, { pos.x, pos.y - 4.5f, pos.z }) >= 0.f;
    return fabsf(vel.y) < 0.5f;
}

static void CvHighJumpOnce(uintptr_t prim, const Vec3& pos, const Vec3& vel)
{
    float jumpHeight = 7.2f;
    if (g_cfg.cvHighJumpMode == 0)          // Velocity: vel.y = Value
    {
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
                          { vel.x, g_cfg.cvHighJumpVel, vel.z });
    }
    else
    {
        float start = std::max(g_cfg.cvHighJumpVel - jumpHeight, 0.f);
        if (g_cfg.cvHighJumpMode == 1)      // CFrame: stepped arc
            g_cvHjArc = start;
        else                                // Instant: full arc at once
        {
            float peak = start * start / (2.f * 196.2f); // roblox gravity
            Vec3 np{ pos.x, pos.y + peak, pos.z };
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), np);
        }
    }
}

static void RunCvMove()
{
    // WalkSpeed + Fly route through the same CatVape paths: a raw
    // Humanoid.WalkSpeed write is reverted every frame by the bedwars
    // sprint controller (and is the classic detected write), and a
    // look-vector velocity fly trips both the ~23 st/s horizontal check
    // and the ~2.4s air timer. CFrame stepping keeps the replicated
    // velocity at the game's own speed while position absorbs the rest.
    bool speedOn = g_cfg.cvSpeedOn || g_cfg.moveSpeedOn;
    bool flyOn = g_cfg.cvFlyOn || (g_cfg.flyOn && key_down(g_cfg.flyKey));
    bool want = speedOn || flyOn || g_cfg.cvHighJumpOn || g_cfg.cvLongJumpOn;
    static bool wasOn = false;
    if (!want || !g_mem.IsAttached() || !GameFocused() || g_cfg.menuVisible)
    {
        if (wasOn) { g_cvBoostEnd = 0; g_cvPrevHp = -1.f; g_cvHjArc = 0.f;
                     g_cvAirFrom = 0; g_cvTpState = 0; }
        wasOn = false;
        return;
    }
    uintptr_t prim = LocalHrpPrimitive();
    if (!prim || !g_localHrpAddr) { wasOn = false; return; }

    DWORD now = GetTickCount();
    float dt = std::clamp(g_frameDt, 0.001f, 0.05f);
    Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
    Vec3 vel = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
    float velo = sqrtf(vel.x * vel.x + vel.z * vel.z); // current horizontal speed
    Vec3 dir = InputMoveDir();
    bool moving = (dir.x != 0.f || dir.z != 0.f);
    bool bw = IsBedWars();
    if (!wasOn) { g_cvLipExempt = now + 100; wasOn = true; }

    // bedwars flags horizontal speed past ~23 st/s - cap the effective
    // targets only while attached there (full range stays on other games)
    float speedVal = g_cfg.cvSpeedOn ? g_cfg.cvSpeedVal : g_cfg.moveSpeed;
    float flyVal = g_cfg.cvFlyOn ? g_cfg.cvFlySpeed : g_cfg.flySpeed;
    if (bw) { speedVal = std::min(speedVal, 23.f); flyVal = std::min(flyVal, 23.f); }

    // damage boost: a health drop means we took knockback - CatVape converts
    // it to a speed boost for 0.3s (0.7s when the impulse was >= 20)
    uintptr_t hum = LocalHumanoid();
    if (hum && speedOn && g_cfg.cvSpeedBoost)
    {
        float hp = g_mem.Read<float>(hum + OFF("Humanoid", "Health"));
        if (g_cvPrevHp >= 0.f && hp < g_cvPrevHp && hp > 0.f && velo > 0.f)
        {
            float kb = velo * 1.1f;
            g_cvBoostEnd = now + (DWORD)((kb >= 20.f ? 700.f : 300.f));
            g_cvBoostSpeed = kb;
        }
        g_cvPrevHp = hp;
    }

    // ---------- Speed (CFrame mode; 'Bedwars' mode edits a module
    // constant, impossible externally - CFrame is the default anyway) ----
    if (speedOn && moving && !flyOn)
    {
        float boost = (now < g_cvBoostEnd) ? g_cvBoostSpeed : 0.f;
        float step = std::max(speedVal - velo + boost, 0.f) * dt;
        Vec3 dest{ dir.x * step, 0.f, dir.z * step };
        if (g_cfg.cvSpeedWall && !g_occluders.empty() && (dest.x || dest.z))
        {
            float t = RayHitT(pos, { pos.x + dest.x, pos.y, pos.z + dest.z });
            if (t >= 0.f) { dest.x *= t * 0.9f; dest.z *= t * 0.9f; }
        }
        if (dest.x || dest.z)
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                              { pos.x + dest.x, pos.y, pos.z + dest.z });
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
                          { dir.x * velo, vel.y, dir.z * velo });

        static DWORD lastAj = 0;
        if (g_cfg.cvSpeedAutoJump && (g_killauraActive || g_cfg.cvSpeedAlwaysJump) &&
            now - lastAj > 240)
        {
            lastAj = now;
            INPUT in[2]{};
            in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_SPACE;
            in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_SPACE;
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(in[0]));
        }
    }

    // ---------- Fly ----------
    if (flyOn)
    {
        int up = key_down(VK_SPACE) ? 1 : 0;
        int down = key_down(VK_LSHIFT) ? -1 : 0;
        // CatVape: mass = 1.5 + (flyAllowed and 6 or 0)*osc + (up+down)*vert
        // flyAllowed = balloons or matchState==2 - in a match we oscillate
        // velY (gravity-cancel trick); outside we hold the flat 1.5 lift.
        double sec = now / 1000.0;
        float osc = fmod(sec, 0.4) < 0.2 ? -1.f : 1.f;
        float mass = 1.5f + (bw ? 6.f : 0.f) * osc + (up + down) * g_cfg.cvFlyVert;

        float step = std::max(flyVal - velo, 0.f) * dt;
        Vec3 dest{ dir.x * step, 0.f, dir.z * step };
        if (g_cfg.cvFlyWall && !g_occluders.empty() && (dest.x || dest.z))
        {
            float t = RayHitT(pos, { pos.x + dest.x, pos.y, pos.z + dest.z });
            if (t >= 0.f) { dest.x *= t * 0.9f; dest.z *= t * 0.9f; }
        }
        if (dest.x || dest.z)
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                              { pos.x + dest.x, pos.y, pos.z + dest.z });
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
                          { dir.x * velo, mass, dir.z * velo });

        // TP Down (CatVape's non-allowed fallback): after >2s airborne, TP
        // to the ground briefly then restore - reads as a landing.
        if (g_cfg.cvFlyTpDown && !bw && !g_occluders.empty())
        {
            if (g_cvTpState == 0)
            {
                if (GroundedNow(pos, vel)) g_cvFlyAir = now;
                else if (g_cvFlyAir && now - g_cvFlyAir > 2000)
                {
                    float t = RayHitT(pos, { pos.x, pos.y - 1000.f, pos.z });
                    if (t >= 0.f)
                    {
                        g_cvTpOldY = pos.y;
                        g_cvTpTick = now + 110;
                        float gy = pos.y - t * 1000.f + 3.f; // hit + hipheight
                        g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                                          { pos.x, gy, pos.z });
                        g_cvTpState = 1;
                    }
                }
            }
            else if (now > g_cvTpTick)
            {
                g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                                  { pos.x, g_cvTpOldY, pos.z });
                g_cvTpState = 0; g_cvFlyAir = now;
            }
        }
        else g_cvTpState = 0;
    }
    else g_cvTpState = 0;

    // ---------- High Jump ----------
    if (g_cfg.cvHighJumpOn)
    {
        if (g_cfg.cvHighJumpAutoDisable)   // catvape: jump() then Toggle()
        {
            CvHighJumpOnce(prim, pos, vel);
            g_cfg.cvHighJumpOn = false;
        }
        else if (key_down(VK_SPACE) && now - g_cvHjLast > 150)
        {
            g_cvHjLast = now;
            CvHighJumpOnce(prim, pos, vel);
        }
    }
    else g_cvHjArc = 0.f;
    if (g_cvHjArc > 0.f)                   // CFrame-mode arc continuation
    {
        g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                          { pos.x, pos.y + g_cvHjArc * dt, pos.z });
        g_cvHjArc -= 196.2f * dt;
        if (g_cvHjArc < 0.f) g_cvHjArc = 0.f;
    }

    // ---------- Long Jump ----------
    if (g_cfg.cvLongJumpOn && moving)
    {
        if (g_cfg.cvLongJumpMode == 0)
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
                              { dir.x * g_cfg.cvLongJumpSpeed, vel.y,
                                dir.z * g_cfg.cvLongJumpSpeed });
        else
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"),
                              { pos.x + dir.x * g_cfg.cvLongJumpSpeed * dt, pos.y,
                                pos.z + dir.z * g_cfg.cvLongJumpSpeed * dt });
    }
    // Auto Disable: once the exempt window passed, landing toggles it off
    if (g_cfg.cvLongJumpOn && g_cfg.cvLongJumpAutoDisable && now > g_cvLipExempt)
    {
        if (GroundedNow(pos, vel))
        {
            if (g_cvAirFrom) g_cfg.cvLongJumpOn = false;
        }
        else g_cvAirFrom = now;
    }
}

// ---------------- auto clicker ----------------
// CatVape AutoClicker: while LMB is held, attack at CPS [min,max]
// (place blocks does the same on RMB at Block CPS).
static void RunAutoClicker()
{
    if ((!g_cfg.cvAcOn && !g_cfg.fastPlace) || !g_mem.IsAttached() || !GameFocused() || g_cfg.menuVisible)
        return;
    static DWORD nextL = 0, nextR = 0;
    DWORD now = GetTickCount();
    if (g_cfg.cvAcOn && !g_killauraActive && key_down(VK_LBUTTON))
    {
        if (now >= nextL)
        {
            nextL = now + CpsIntervalMs(g_cfg.cvAcCpsMin, g_cfg.cvAcCpsMax);
            mouse_click();
        }
    }
    else nextL = 0;
    if ((g_cfg.fastPlace || (g_cfg.cvAcOn && g_cfg.cvAcBlocks)) && key_down(VK_RBUTTON))
    {
        if (now >= nextR)
        {
            nextR = now + CpsIntervalMs(g_cfg.cvAcBlockMin, g_cfg.cvAcBlockMax);
            mouse_rclick();
        }
    }
    else nextR = 0;
}

// ---------------- health hud (catvape 'Health') ----------------
// Centered "hp ❤" under the crosshair, colour = HSV(hp/max/2.8, .86, 1)
static void DrawCvHealth(ImDrawList* dl)
{
    if (!g_cfg.cvHealthHud || !g_mem.IsAttached()) return;
    uintptr_t hum = LocalHumanoid();
    if (!hum) return;
    float hp = g_mem.Read<float>(hum + OFF("Humanoid", "Health"));
    float maxHp = g_mem.Read<float>(hum + OFF("Humanoid", "MaxHealth"));
    if (maxHp <= 0.f) return;
    float hr, hg, hb;
    ImGui::ColorConvertHSVtoRGB(std::clamp(hp / maxHp, 0.f, 1.f) / 2.8f, 0.86f, 1.f, hr, hg, hb);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d \xe2\x9d\xa4", (int)roundf(hp)); // "hp ❤"
    ImFont* font = g_nyxFontBold ? g_nyxFontBold : ImGui::GetFont();
    ImVec2 ts = font->CalcTextSizeA(18.f * g_cfg.uiScale, FLT_MAX, 0.f, buf);
    dl->AddText(font, 18.f * g_cfg.uiScale,
        { g_localX + 6.f - ts.x / 2.f, g_localY + 30.f },
        ImGui::ColorConvertFloat4ToU32({ hr, hg, hb, 1.f }), buf);
}

// ==================================================================
// valex parity features - everything below implements the documented
// feature set of the valex external on top of our existing primitives
// ==================================================================

// ---------------- teleport/primitive helpers ----------------
// Rot9 / RotFaceDir / PrimSane live with the catvape helpers above.

// write the local HRP primitive's transform - every teleport-style
// exploit funnels through here so position/rotation/velocity stay
// consistent (zeroing velocity keeps physics from re-integrating a tp)
static bool WriteLocalTransform(const Vec3& pos, const Rot9* rot = nullptr)
{
    if (!g_localHrpAddr) return false;
    uintptr_t prim = LocalHrpPrimitive();
    if (!PrimSane(prim)) return false;
    if (g_mem.ReadPtr(g_localHrpAddr + OFF("BasePart", "Primitive")) != prim)
        return false; // prim died - never write into reused memory
    g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), pos);
    if (rot) g_mem.Write<Rot9>(prim + OFF("Primitive", "Rotation"), *rot);
    Vec3 zero{};
    g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), zero);
    return true;
}

// own character's part instances (noclip + highlight-local), recached
// on respawn and at 1hz
static std::vector<uintptr_t> g_localParts;
static uintptr_t g_localPartsChar = 0;
static DWORD g_localPartsAt = 0;
static void RefreshLocalParts()
{
    auto& w = sdk::Get();
    if (!w.localPlayer) { g_localParts.clear(); g_localPartsChar = 0; return; }
    uintptr_t ch = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
    DWORD now = GetTickCount();
    if (ch != g_localPartsChar || now >= g_localPartsAt)
    {
        g_localPartsChar = ch; g_localPartsAt = now + 1000;
        g_localParts.clear();
        if (ch)
            for (auto& c : Instance(ch).GetChildren())
                if (IsPartClass(c.GetClassName()) && g_localParts.size() < 64)
                    g_localParts.push_back(c.addr);
    }
}

// ray variant that returns the earliest hit distance (fraction 0..1
// along eye->tgt) instead of a bool - click-tp needs the landing point
static float RayHitT(const Vec3& eye, const Vec3& tgt)
{
    Vec3 d{ tgt.x - eye.x, tgt.y - eye.y, tgt.z - eye.z };
    float best = -1.f;
    for (auto& [addr, o] : g_occluders)
    {
        if (!o.prim) continue;
        float mn[3] = { o.pos.x - o.size.x / 2, o.pos.y - o.size.y / 2, o.pos.z - o.size.z / 2 };
        float mx[3] = { o.pos.x + o.size.x / 2, o.pos.y + o.size.y / 2, o.pos.z + o.size.z / 2 };
        float o3[3] = { eye.x, eye.y, eye.z }, d3[3] = { d.x, d.y, d.z };
        float tmin = 0.f, tmax = 1.f;
        bool hit = true;
        for (int i = 0; i < 3 && hit; i++)
        {
            if (fabsf(d3[i]) < 1e-6f)
            {
                if (o3[i] < mn[i] || o3[i] > mx[i]) hit = false;
            }
            else
            {
                float inv = 1.f / d3[i];
                float t1 = (mn[i] - o3[i]) * inv, t2 = (mx[i] - o3[i]) * inv;
                if (t1 > t2) { float t = t1; t1 = t2; t2 = t; }
                if (t1 > tmin) tmin = t1;
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) hit = false;
            }
        }
        if (hit && tmin <= tmax && tmin < 1.f && tmax > 0.f && tmin > 0.02f)
            if (best < 0.f || tmin < best) best = tmin;
    }
    return best;
}

// ---------------- exploit suite ----------------
// noclip / infinite jump / ctrl+click tp / anti-fling / float /
// cframe speed / auto strafe / hip height / high-tp loop /
// kill all / unfair / mass tp / anti-aim

static void RunExploits()
{
    if (!g_mem.IsAttached() || !GameFocused() || g_cfg.menuVisible) return;
    bool bw = IsBedWars();
    DWORD now = GetTickCount();
    uintptr_t prim = g_localHrpAddr ? LocalHrpPrimitive() : 0;

    // ---- noclip: clear CanCollide on our own parts' prim flags ----
    {
        static bool was = false;
        static bool toggled = false, wasDown = false;
        static std::unordered_map<uintptr_t, uint32_t> origFlags;
        bool held = g_cfg.noclipOn && bw &&
            ActKey(g_cfg.noclipKey, g_cfg.noclipMode, toggled, wasDown);
        uintptr_t flO = OFF("Primitive", "Flags");
        uintptr_t ccBit = OFF("PrimitiveFlags", "CanCollide");
        if (!ccBit) ccBit = 0x8;
        if (held && flO)
        {
            RefreshLocalParts();
            for (uintptr_t part : g_localParts)
            {
                uintptr_t p2 = g_mem.ReadPtr(part + OFF("BasePart", "Primitive"));
                if (!PrimSane(p2)) continue;
                if (!origFlags.count(part))
                    origFlags[part] = g_mem.Read<uint32_t>(p2 + flO);
                uint32_t f = g_mem.Read<uint32_t>(p2 + flO);
                if (f & ccBit) g_mem.Write<uint32_t>(p2 + flO, f & ~ccBit);
            }
            // noclip speed: scale the existing velocity by the factor
            if (g_cfg.noclipSpeed != 1.f && prim)
            {
                Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
                g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
                    { v.x * g_cfg.noclipSpeed, v.y, v.z * g_cfg.noclipSpeed });
            }
        }
        else if (was || !origFlags.empty())
        {
            for (auto& [part, f] : origFlags)
            {
                uintptr_t p2 = g_mem.ReadPtr(part + OFF("BasePart", "Primitive"));
                if (PrimSane(p2)) g_mem.Write<uint32_t>(p2 + flO, f);
            }
            origFlags.clear();
        }
        was = held;
    }

    // ---- infinite jump: key edge while airborne -> upward velocity ----
    {
        static bool toggled = false, wasDown = false, prevKey = false;
        bool active = g_cfg.infJumpOn && bw &&
            ActKey(g_cfg.infJumpKey, g_cfg.infJumpMode, toggled, wasDown);
        bool down = key_down(g_cfg.infJumpKey);
        bool edge = down && !prevKey;
        prevKey = down;
        if (active && (g_cfg.infJumpMode == 1 ? edge : down) && prim)
        {
            Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
            v.y = g_cfg.infJumpHeight;
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), v);
        }
    }

    // ---- ctrl+click tp: teleport along the camera ray to the first
    // solid hit (or max distance) ----
    {
        static bool prevClick = false;
        bool click = g_cfg.clickTpOn && key_down(VK_CONTROL) && key_down(VK_LBUTTON);
        bool edge = click && !prevClick;
        prevClick = click;
        if (g_cfg.clickTpOn && edge && bw)
        {
            sdk::Projector pj;
            if (pj.Init())
            {
                Vec3 fwd, right, up;
                CamBasis(pj, fwd, right, up);
                Vec3 camPos = pj.camPos;
                Vec3 farPt{ camPos.x + fwd.x * g_cfg.clickTpDist,
                            camPos.y + fwd.y * g_cfg.clickTpDist,
                            camPos.z + fwd.z * g_cfg.clickTpDist };
                UpdateOccluders();
                float t = RayHitT(camPos, farPt);
                float frac = (t > 0.f) ? t - 0.02f : 1.f;
                Vec3 dst{ camPos.x + (farPt.x - camPos.x) * frac,
                          camPos.y + (farPt.y - camPos.y) * frac + 3.f,
                          camPos.z + (farPt.z - camPos.z) * frac };
                if (g_cfg.antiFlingResetTp)
                {
                    Vec3 zero{};
                    if (prim) g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), zero);
                }
                WriteLocalTransform(dst);
            }
        }
    }

    // ---- anti-fling: clamp crazy velocity / restore stable position ----
    {
        static Vec3 stablePos{};
        static DWORD stableAt = 0;
        if (g_cfg.antiFlingOn && prim)
        {
            Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
            float mag = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
            Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
            if (mag < g_cfg.antiFlingVel * 0.7f && now - stableAt > 250)
            { stablePos = pos; stableAt = now; }
            if (mag > g_cfg.antiFlingVel)
            {
                if (g_cfg.antiFlingResetVel)
                {
                    Vec3 zero{};
                    g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), zero);
                    g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyAngularVelocity"), zero);
                }
                if (g_cfg.antiFlingMode == 1 && g_cfg.antiFlingStab && stableAt)
                    g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), stablePos);
            }
        }
        else stableAt = 0;
    }

    // ---- float: hold/toggle key -> hover/bob while airborne ----
    {
        static bool toggled = false, wasDown = false;
        bool down = key_down(g_cfg.floatKey);
        if (g_cfg.floatKeyMode == 1 && down && !wasDown) toggled = !toggled;
        bool active = g_cfg.floatOn && bw && (g_cfg.floatKeyMode == 1 ? toggled : down);
        wasDown = down;
        if (active && prim)
        {
            double t = (double)now / 1000.0;
            float vy = 0.f;
            switch (g_cfg.floatPattern)
            {
            case 0: vy = sinf((float)(t * 2.0) * g_cfg.floatSpeed) * 2.f * g_cfg.floatIntensity; break; // hover bob
            case 1: vy = sinf((float)(t * 3.1) * g_cfg.floatSpeed) * 8.f * g_cfg.floatIntensity; break; // wave
            case 2: vy = (fmod(t * g_cfg.floatSpeed, 1.0) < 0.5 ? 10.f : -10.f) * g_cfg.floatIntensity; break; // bounce
            }
            Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
            v.y = vy;
            float hs = sqrtf(v.x * v.x + v.z * v.z);
            if (hs > g_cfg.floatMaxSpeed)
            {
                float s = g_cfg.floatMaxSpeed / hs;
                v.x *= s; v.z *= s;
            }
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), v);
        }
    }

    // ---- cframe speed: position nudge along current move direction ----
    if (g_cfg.cframeSpeedOn && bw && prim)
    {
        Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
        float hs = sqrtf(v.x * v.x + v.z * v.z);
        if (hs > 4.f)
        {
            Vec3 pos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
            float step = g_cfg.cframeSpeed * g_frameDt;
            pos.x += v.x / hs * step * 60.f;
            pos.z += v.z / hs * step * 60.f;
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), pos);
        }
    }

    // ---- auto strafe: alternating lateral velocity while moving ----
    {
        static float s_phase = 0.f;
        if (g_cfg.autoStrafeOn && bw && prim)
        {
            Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
            float hs = sqrtf(v.x * v.x + v.z * v.z);
            if (hs > 4.f)
            {
                s_phase += g_frameDt * 8.f;
                float sgn = sinf(s_phase) > 0.f ? 1.f : -1.f;
                Vec3 side{ -v.z / hs * sgn * g_cfg.autoStrafeSpeed,
                           v.y, v.x / hs * sgn * g_cfg.autoStrafeSpeed };
                g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), side);
            }
        }
        else s_phase = 0.f;
    }

    // ---- hip height ----
    {
        uintptr_t hhO = OFF("Humanoid", "HipHeight");
        if (hhO)
        {
            uintptr_t hum = LocalHumanoid();
            if (hum)
            {
                static float origHip = -1.f;
                if (g_cfg.hipHeightOn)
                {
                    if (origHip < 0.f) origHip = g_mem.Read<float>(hum + hhO);
                    g_mem.Write<float>(hum + hhO, g_cfg.hipHeight);
                }
                else if (origHip >= 0.f)
                {
                    g_mem.Write<float>(hum + hhO, origHip);
                    origHip = -1.f;
                }
            }
        }
    }

    // ---- high tp loop: repeated vertical teleports while active ----
    {
        static bool toggled = false, wasDown = false;
        static Vec3 basePos{};
        static bool haveBase = false, upPhase = false;
        static DWORD lastStep = 0;
        bool active = g_cfg.highTpOn && bw &&
            ActKey(g_cfg.highTpKey, g_cfg.highTpMode, toggled, wasDown);
        if (active && prim)
        {
            if (!haveBase)
            {
                basePos = g_mem.Read<Vec3>(prim + OFF("Primitive", "Position"));
                haveBase = true;
            }
            DWORD stepMs = (DWORD)(400.f / g_cfg.highTpIntensity);
            if (now - lastStep >= stepMs)
            {
                lastStep = now;
                upPhase = !upPhase;
                Vec3 dst = upPhase
                    ? Vec3{ basePos.x, basePos.y + g_cfg.highTpHeight, basePos.z }
                    : basePos;
                WriteLocalTransform(dst);
            }
        }
        else if (haveBase)
        {
            if (g_cfg.highTpReset) WriteLocalTransform(basePos);
            haveBase = false; upPhase = false;
        }
    }

    // ---- unfair: loop-teleport behind the current aimbot target ----
    if (g_cfg.unfairOn && bw && g_aimbotHadTarget && prim)
    {
        static DWORD lastTp = 0;
        if (now - lastTp > 400)
        {
            const PlayerBox* tb = nullptr;
            float bd = 1e9f;
            for (auto& p : g_players)
            {
                if (TargetFiltered(p, g_cfg.aimbotTeamCheck, true)) continue;
                if (p.dist < bd) { bd = p.dist; tb = &p; }
            }
            if (tb && tb->hrpAddr)
            {
                lastTp = now;
                Vec3 lk = tb->lookDir;
                if (lk.x == 0 && lk.z == 0) lk = { 0, 0, 1 };
                Vec3 dst{ tb->rootWorld.x - lk.x * 3.f,
                          tb->rootWorld.y + 1.f,
                          tb->rootWorld.z - lk.z * 3.f };
                Rot9 rot = RotFaceDir({ tb->rootWorld.x - dst.x, 0.f, tb->rootWorld.z - dst.z });
                WriteLocalTransform(dst, &rot);
            }
        }
    }

    // ---- kill all: cycle-teleport to each enemy in sequence ----
    {
        static bool was = false;
        static size_t idx = 0;
        static DWORD enterAt = 0, cycleWait = 0;
        if (g_cfg.killAllOn && bw && prim)
        {
            std::vector<const PlayerBox*> targets;
            for (auto& p : g_players)
            {
                if (TargetFiltered(p, g_cfg.killAllSkipTeam, g_cfg.killAllSkipWl)) continue;
                targets.push_back(&p);
            }
            if (!targets.empty())
            {
                if (!was) { idx = 0; enterAt = now; }
                if (idx >= targets.size()) idx = 0;
                const PlayerBox* tb = targets[idx];
                // stay at each target for player-duration, then next
                if (now - enterAt >= (DWORD)(g_cfg.killAllDur * 1000.f))
                {
                    idx++;
                    enterAt = now;
                    if (idx >= targets.size())
                    {
                        idx = 0;
                        cycleWait = now + (DWORD)(g_cfg.killAllCycle * 1000.f);
                    }
                }
                else if (now >= cycleWait && tb->hrpAddr)
                {
                    Vec3 lk = tb->lookDir;
                    if (lk.x == 0.f && lk.z == 0.f) lk = { 0, 0, 1 };
                    Vec3 dst;
                    switch (g_cfg.killAllPos)
                    {
                    case 1: dst = { tb->rootWorld.x, tb->rootWorld.y + g_cfg.killAllDist, tb->rootWorld.z }; break;
                    case 2: dst = { tb->rootWorld.x, tb->rootWorld.y - g_cfg.killAllDist, tb->rootWorld.z }; break;
                    default: dst = { tb->rootWorld.x - lk.x * g_cfg.killAllDist,
                                     tb->rootWorld.y + 0.5f,
                                     tb->rootWorld.z - lk.z * g_cfg.killAllDist }; break;
                    }
                    if (g_cfg.killAllRand)
                    {
                        dst.x += (Rand01() - 0.5f) * 4.f;
                        dst.z += (Rand01() - 0.5f) * 4.f;
                    }
                    Rot9 rot = RotFaceDir({ tb->rootWorld.x - dst.x, 0.f, tb->rootWorld.z - dst.z });
                    WriteLocalTransform(dst, g_cfg.killAllLook ? &rot : nullptr);
                }
            }
            was = true;
        }
        else if (was) { was = false; idx = 0; }
    }

    // ---- mass tp: pull every valid enemy toward our position (local
    // effect only - writes their prim positions, flagged buggy upstream)
    {
        static bool toggled = false, wasDown = false;
        static DWORD lastWave = 0;
        bool active = g_cfg.massTpOn && bw &&
            ActKey(g_cfg.massTpKey, g_cfg.massTpMode, toggled, wasDown);
        if (active && now - lastWave >= (DWORD)(g_cfg.massTpCooldown * 1000.f))
        {
            lastWave = now;
            Vec3 lp = CachedLocalPos();
            for (auto& p : g_players)
            {
                if (TargetFiltered(p, g_cfg.massTpSkipTeam, g_cfg.massTpSkipWl)) continue;
                if (!p.hrpAddr) continue;
                uintptr_t pprim = g_mem.ReadPtr(p.hrpAddr + OFF("BasePart", "Primitive"));
                if (!PrimSane(pprim)) continue;
                g_mem.Write<Vec3>(pprim + OFF("Primitive", "Position"),
                    { lp.x + (Rand01() - 0.5f) * g_cfg.massTpDist,
                      lp.y + g_cfg.massTpHeight,
                      lp.z + (Rand01() - 0.5f) * g_cfg.massTpDist });
            }
        }
    }

    // ---- anti-aim: jittered angular velocity on our own root so enemy
    // aim assistance can't hold a stable lock ----
    if (g_cfg.antiAimOn && bw && prim)
    {
        static DWORD lastJit = 0;
        if (now - lastJit > 90)
        {
            lastJit = now;
            g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyAngularVelocity"),
                { (Rand01() - 0.5f) * 30.f, (Rand01() - 0.5f) * 60.f, (Rand01() - 0.5f) * 30.f });
        }
    }
}

// ---------------- player list actions ----------------
// continuous actions on a chosen player: spectate / orbit / auto hump /
// head top. teleport is a one-shot applied immediately in the menu.

static uintptr_t g_spectateTarget = 0, g_orbitTarget = 0, g_humpTarget = 0, g_headTopTarget = 0;

static void RunPlayerActions()
{
    if (!g_mem.IsAttached() || !GameFocused() || g_cfg.menuVisible) return;
    auto& w = sdk::Get();

    // spectate: write the enemy humanoid into CameraSubject, restore ours
    // when turned off. CameraType is left alone - Custom keeps working.
    {
        static uintptr_t prevSubj = 0;
        uintptr_t subjO = OFF("Camera", "CameraSubject");
        if (w.camera && subjO)
        {
            if (g_spectateTarget)
            {
                uintptr_t hum = 0;
                auto it = g_cache.find(g_spectateTarget);
                if (it != g_cache.end()) hum = it->second.humanoid;
                if (hum)
                {
                    if (!prevSubj) prevSubj = g_mem.ReadPtr(w.camera + subjO);
                    g_mem.Write<uintptr_t>(w.camera + subjO, hum);
                }
            }
            else if (prevSubj)
            {
                g_mem.Write<uintptr_t>(w.camera + subjO, prevSubj);
                prevSubj = 0;
            }
        }
        else g_spectateTarget = 0;
    }

    // orbit / auto hump / head top share the teleport writer
    if (g_orbitTarget)
    {
        if (const PlayerBox* tb = FindPb(g_orbitTarget))
        {
            double t = (double)GetTickCount() / 1000.0 * g_cfg.orbitSpeed;
            Vec3 dst{ tb->rootWorld.x + cosf((float)t) * 3.5f,
                      tb->rootWorld.y + 0.5f,
                      tb->rootWorld.z + sinf((float)t) * 3.5f };
            Rot9 rot = RotFaceDir({ tb->rootWorld.x - dst.x, 0.f, tb->rootWorld.z - dst.z });
            WriteLocalTransform(dst, &rot);
        }
        else g_orbitTarget = 0;
    }
    if (g_humpTarget)
    {
        if (const PlayerBox* tb = FindPb(g_humpTarget))
        {
            double t = (double)GetTickCount() / 1000.0;
            Vec3 lk = tb->lookDir;
            if (lk.x == 0.f && lk.z == 0.f) lk = { 0, 0, 1 };
            float bob = sinf((float)(t * 9.0)) * 0.5f;
            Vec3 dst{ tb->rootWorld.x - lk.x * (1.3f + bob),
                      tb->rootWorld.y + 0.2f,
                      tb->rootWorld.z - lk.z * (1.3f + bob) };
            WriteLocalTransform(dst);
        }
        else g_humpTarget = 0;
    }
    if (g_headTopTarget)
    {
        if (const PlayerBox* tb = FindPb(g_headTopTarget))
            WriteLocalTransform({ tb->headWorld.x, tb->headWorld.y + 2.2f, tb->headWorld.z });
        else g_headTopTarget = 0;
    }
}

// one-shot teleport to a player (player list button)
static void TeleportToPlayer(uintptr_t playerAddr)
{
    if (const PlayerBox* tb = FindPb(playerAddr))
        WriteLocalTransform({ tb->rootWorld.x, tb->rootWorld.y + 2.f, tb->rootWorld.z });
}

// ---------------- game features ----------------
// custom fov write (camera + replicated player fov), game detection
// notifications handled in the frame loop

static DWORD g_lastFovWrite = 0;
static void RunGameFeatures()
{
    auto& w = sdk::Get();
    DWORD now = GetTickCount();
    if (g_cfg.customFov && now - g_lastFovWrite > 500)
    {
        g_lastFovWrite = now;
        uintptr_t fovO = OFF("Camera", "FieldOfView");
        if (fovO && w.camera) g_mem.Write<float>(w.camera + fovO, g_cfg.fovValue);
        uintptr_t pfO = OFF("Player", "CameraFieldOfView");
        if (pfO && w.localPlayer) g_mem.Write<float>(w.localPlayer + pfO, g_cfg.fovValue);
    }
}

// ==================================================================
// minexe-parity features (pure-external tier)
// ==================================================================

// ---- world visuals: Lighting.FogEnd/FogStart/Brightness/Exposure writes.
// Originals are captured the first time anything turns on and restored the
// moment every option is off again.
static uintptr_t g_lighting = 0;
static DWORD g_lightingAt = 0;
static uintptr_t LightingService()
{
    DWORD now = GetTickCount();
    if (g_lighting && now < g_lightingAt) return g_lighting;
    g_lightingAt = now + 5000;
    g_lighting = 0;
    auto& w = sdk::Get();
    if (w.dataModel) g_lighting = Instance(w.dataModel).FindFirstChild("Lighting").addr;
    return g_lighting;
}

static struct { bool cap = false; float fogEnd = 0, fogStart = 0, bright = 0, expo = 0; } g_litOrig;
static DWORD g_litWriteAt = 0;
static void ApplyWorldVisuals()
{
    uintptr_t li = LightingService();
    if (!li) return;
    uintptr_t fogEndO = OFF("Lighting", "FogEnd");
    uintptr_t fogStartO = OFF("Lighting", "FogStart");
    uintptr_t brightO = OFF("Lighting", "Brightness");
    uintptr_t expoO = OFF("Lighting", "ExposureCompensation");
    if (!fogEndO && !brightO && !expoO) return;
    bool any = g_cfg.mxNoFog || g_cfg.mxBrightnessOn || g_cfg.mxExposureOn;
    if (!any && !g_litOrig.cap) return;
    DWORD now = GetTickCount();
    if (!g_litOrig.cap)
    {
        g_litOrig.cap = true;
        if (fogEndO) g_litOrig.fogEnd = g_mem.Read<float>(li + fogEndO);
        if (fogStartO) g_litOrig.fogStart = g_mem.Read<float>(li + fogStartO);
        if (brightO) g_litOrig.bright = g_mem.Read<float>(li + brightO);
        if (expoO) g_litOrig.expo = g_mem.Read<float>(li + expoO);
    }
    if (now - g_litWriteAt < 150) return;
    g_litWriteAt = now;
    if (fogEndO && fogStartO)
    {
        if (g_cfg.mxNoFog)
        {
            g_mem.Write<float>(li + fogStartO, 999998.f);
            g_mem.Write<float>(li + fogEndO, 1000000.f);
        }
        else
        {
            g_mem.Write<float>(li + fogStartO, g_litOrig.fogStart);
            g_mem.Write<float>(li + fogEndO, g_litOrig.fogEnd);
        }
    }
    if (brightO)
        g_mem.Write<float>(li + brightO, g_cfg.mxBrightnessOn ? g_cfg.mxBrightness : g_litOrig.bright);
    if (expoO)
        g_mem.Write<float>(li + expoO, g_cfg.mxExposureOn ? g_cfg.mxExposure : g_litOrig.expo);
}

// ---- fling: spin our root at 'Spin speed' rad/s and drive it into the
// nearest enemy so the physics shove launches them (minexe Blatant tab)
static void RunFling()
{
    static bool spinning = false;
    auto stopSpin = [&] {
        if (!spinning) return;
        spinning = false;
        uintptr_t p = LocalHrpPrimitive();
        if (PrimSane(p))
            g_mem.Write<Vec3>(p + OFF("Primitive", "AssemblyAngularVelocity"), {});
    };
    if (!g_cfg.mxFling || !g_mem.IsAttached() || !IsBedWars() || g_cfg.menuVisible)
    {
        stopSpin();
        return;
    }
    uintptr_t prim = LocalHrpPrimitive();
    if (!PrimSane(prim)) return;

    const PlayerBox* best = nullptr;
    Vec3 lpos = CachedLocalPos();
    for (auto& p : g_players)
    {
        if (p.teammate || p.isNpc) continue;
        if (p.dist > 60.f) continue;
        if (!best || p.dist < best->dist) best = &p;
    }
    if (!best) { stopSpin(); return; }

    spinning = true;
    g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyAngularVelocity"),
        { 0.f, g_cfg.mxFlingPower, 0.f });
    Vec3 d{ best->rootWorld.x - lpos.x, 0.f, best->rootWorld.z - lpos.z };
    float l = sqrtf(d.x * d.x + d.z * d.z);
    if (l > 1e-3f)
    {
        Vec3 v = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
        const float drive = 80.f;
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"),
            { d.x / l * drive, v.y, d.z / l * drive });
    }
}

// ---- freecam: WASD moves the camera itself (client keeps re-anchoring it,
// so we rewrite Position every frame). Character velocity is zeroed while
// it runs - 'your character stays frozen'.
static void RunFreecam()
{
    static bool toggled = false, wasDown = false;
    bool on = g_cfg.mxFreecam && g_mem.IsAttached() &&
        ActKey(g_cfg.mxFreecamKey, g_cfg.mxFreecamMode, toggled, wasDown);
    auto& w = sdk::Get();
    if (!on || !w.camera) return;
    uintptr_t posO = OFF("Camera", "Position");
    if (!posO) return;

    uintptr_t prim = LocalHrpPrimitive();
    if (PrimSane(prim))
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), {});

    Vec3 move = InputMoveDir();
    float up = 0.f;
    if (key_down(VK_SPACE)) up += 1.f;
    if (key_down(VK_CONTROL)) up -= 1.f;
    float sp = g_cfg.mxFreecamSpeed * (key_down(VK_SHIFT) ? 0.25f : 1.f);
    float dt = std::clamp(g_frameDt, 0.001f, 0.05f);

    Vec3 pos = g_mem.Read<Vec3>(w.camera + posO);
    pos.x += move.x * sp * dt;
    pos.y += up * sp * dt;
    pos.z += move.z * sp * dt;
    g_mem.Write<Vec3>(w.camera + posO, pos);
}

// ---- spectate: park the camera behind the selected player, facing where
// they face. g_cfg.mxSpectate is the index into g_players (-1 = off).
static void RunSpectate()
{
    if (g_cfg.mxSpectate < 0 || !g_mem.IsAttached()) return;
    auto& w = sdk::Get();
    uintptr_t posO = OFF("Camera", "Position"), rotO = OFF("Camera", "Rotation");
    if (!w.camera || !posO || !rotO) return;
    if (g_cfg.mxSpectate >= (int)g_players.size()) return;
    const PlayerBox& t = g_players[g_cfg.mxSpectate];

    Vec3 fwd = t.lookDir;
    if (fwd.x == 0.f && fwd.z == 0.f) fwd = { 0.f, 0.f, -1.f };
    Vec3 cam{ t.headWorld.x - fwd.x * 9.f, t.headWorld.y + 3.5f, t.headWorld.z - fwd.z * 9.f };
    g_mem.Write<Vec3>(w.camera + posO, cam);
    Rot9 m = RotFaceDir({ t.headWorld.x - cam.x, t.headWorld.y - cam.y, t.headWorld.z - cam.z });
    g_mem.Write<Rot9>(w.camera + rotO, m);
}

// ---- headless: shrink own Head prim (cosmetic headless look)
static void RunHeadless()
{
    static uintptr_t headPart = 0, headPrim = 0;
    static Vec3 origSize{ 1.2f, 1.f, 1.1f };
    static bool applied = false;
    static DWORD scanAt = 0;

    if (!g_cfg.mxHeadless || !g_mem.IsAttached())
    {
        if (applied && headPrim && PrimSane(headPrim))
            g_mem.Write<Vec3>(headPrim + OFF("Primitive", "Size"), origSize);
        applied = false; headPart = headPrim = 0;
        return;
    }
    DWORD now = GetTickCount();
    auto& w = sdk::Get();
    if (!w.localPlayer) return;
    if (now >= scanAt || !headPart)
    {
        scanAt = now + 2000;
        uintptr_t ch = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
        uintptr_t newHead = 0;
        if (ch)
            for (auto& c : Instance(ch).GetChildren())
                if (c.GetName() == "Head") { newHead = c.addr; break; }
        if (newHead != headPart)
        {
            headPart = newHead;
            headPrim = headPart ? g_mem.ReadPtr(headPart + OFF("BasePart", "Primitive")) : 0;
            applied = false;
        }
    }
    if (!headPrim || !PrimSane(headPrim)) return;
    if (!applied)
    {
        origSize = g_mem.Read<Vec3>(headPrim + OFF("Primitive", "Size"));
        if (origSize.x > 0.01f) applied = true;
    }
    if (applied)
        g_mem.Write<Vec3>(headPrim + OFF("Primitive", "Size"), { 0.001f, 0.001f, 0.001f });
}

// ---- auto collect: presses the prompt key near metals / bees / stars
// (minexe Auto Collect - Roblox must be focused)
static void RunAutoCollect()
{
    if (!g_cfg.mxAutoCollect || !g_mem.IsAttached() || !IsBedWars() ||
        g_cfg.menuVisible || !GameFocused()) return;
    static DWORD nextPress = 0;
    DWORD now = GetTickCount();
    if (now < nextPress) return;
    Vec3 lp = CachedLocalPos();
    for (auto& e : g_objEsp)
    {
        const bool wanted = (g_cfg.collectMetal && !strcmp(e.label, "METAL")) ||
            (g_cfg.collectBees && !strcmp(e.label, "BEE")) ||
            (g_cfg.collectStars && (!strcmp(e.label, "CRIT STAR") || !strcmp(e.label, "VITALITY")));
        if (!wanted) continue;
        Vec3 p = Instance::PartPosition(e.part);
        float dx = p.x - lp.x, dy = p.y - lp.y, dz = p.z - lp.z;
        if (dx * dx + dy * dy + dz * dz > 64.f) continue; // 8 studs
        const BYTE prompt = static_cast<BYTE>(g_cfg.collectKey);
        keybd_event(prompt, 0, 0, 0);
        keybd_event(prompt, 0, KEYEVENTF_KEYUP, 0);
        nextPress = now + 350;
        break;
    }
}

// ---- bed alarm + bed defense bookkeeping. g_beds/g_myBed live next to
// g_objEsp above; your bed is whichever bed you respawn closest to.
static void Alert(const std::string& s)
{
    NotifyV("alert", s, 2, 4.5);
    Log("[nyx] alert: %s", s.c_str());
}

static void RunBedAlarm()
{
    if (!g_cfg.mxBedAlarm || !g_mem.IsAttached() || g_beds.empty()) return;
    auto& w = sdk::Get();
    if (!w.localPlayer) return;
    DWORD now = GetTickCount();

    uintptr_t ch = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
    if (ch != g_alarmChar)
    {
        g_alarmChar = ch;
        // respawn: nearest bed to our spawn point is ours
        Vec3 lp = CachedLocalPos();
        float bestD = 1e9f;
        g_myBed = 0;
        for (auto& b : g_beds)
        {
            float dx = b.pos.x - lp.x, dz = b.pos.z - lp.z;
            float d = dx * dx + dz * dz;
            if (d < bestD) { bestD = d; g_myBed = b.part; }
        }
    }
    if (!g_myBed || now < g_alarmAt) return;

    Vec3 bp{};
    for (auto& b : g_beds) if (b.part == g_myBed) bp = b.pos;
    if (bp.x == 0.f && bp.z == 0.f) return;

    for (auto& p : g_players)
    {
        if (p.teammate || p.isNpc) continue;
        float dx = p.rootWorld.x - bp.x, dz = p.rootWorld.z - bp.z;
        if (dx * dx + dz * dz > g_cfg.mxBedAlarmRadius * g_cfg.mxBedAlarmRadius) continue;
        char buf[96];
        std::snprintf(buf, sizeof(buf), "!! %s is near YOUR bed !!", p.name.c_str());
        Alert(buf);
        g_alarmAt = now + 8000;
        break;
    }
}

// ---- cycler notifier: generator models may expose a respawn-countdown
// attribute; when one is found we toast 'Notify before drop' seconds early.

static void RunCyclerNotify()
{
    if (!g_cfg.mxCyclerNotify || g_genEta.empty()) return;
    DWORD now = GetTickCount();
    for (auto& [part, eta] : g_genEta)
    {
        if (eta <= 0.f || eta > g_cfg.mxCyclerEarly) continue;
        if (now - g_genLastToast[part] < 30000) continue;
        g_genLastToast[part] = now;
        char buf[80];
        std::snprintf(buf, sizeof(buf), "generator drops in %.0fs", eta);
        Alert(buf);
    }
}

// ---- intel overlay: bed defense labels, pearl alert, recall spy,
// status affects, inventory-lite (armor + held tool beside the box)
static void DrawIntel(ImDrawList* dl)
{
    if (!g_mem.IsAttached()) return;

    if (g_cfg.mxBedDefense)
        for (auto& b : g_beds)
        {
            if (b.part == g_myBed && g_cfg.espTeamCheck) continue; // 'BD team check'
            Vec2 s;
            if (!sdk::WorldToScreen({ b.pos.x, b.pos.y + 3.f, b.pos.z }, s) || s.x < 0.f) continue;
            size_t n = 0;
            if (auto it = g_bedDef.find(b.part); it != g_bedDef.end()) n = it->second.size();
            char buf[48];
            std::snprintf(buf, sizeof(buf), "DEF %zu", n);
            ImU32 c = n >= 6 ? IM_COL32(120, 255, 130, 230) : IM_COL32(255, 110, 110, 230);
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({ s.x - ts.x / 2.f, s.y }, c, buf);
            for (auto& bp : g_bedDef[b.part])
            {
                Vec2 bs;
                if (sdk::WorldToScreen(Instance::PartPosition(bp), bs) && bs.x >= 0.f)
                    dl->AddRect({ bs.x - 3.f, bs.y - 3.f }, { bs.x + 3.f, bs.y + 3.f },
                        IM_COL32(200, 200, 255, 180), 0.f, 0, 1.f);
            }
        }

    if (!g_cfg.mxPearlAlert && !g_cfg.mxShowAffects && !g_cfg.mxRecallSpy &&
        !g_cfg.mxInventoryEsp) return;
    float lh = ImGui::GetTextLineHeight();
    for (auto& p : g_players)
    {
        if (p.isNpc) continue;
        float y = EspLabelStack(p);
        if (g_cfg.mxPearlAlert && ToLower(p.tool).find("pearl") != std::string::npos)
        {
            const char* t = "PEARL";
            ImVec2 ts = ImGui::CalcTextSize(t);
            dl->AddText({ p.headX - ts.x / 2.f, y - ts.y }, IM_COL32(180, 130, 255, 255), t);
            y -= lh + 2.f;
        }
        if (g_cfg.mxRecallSpy && !p.recall.empty() && !(p.teammate && g_cfg.espTeamCheck))
        {
            char buf[64];
            float sec = -1.f;
            try { sec = std::stof(p.recall); } catch (...) {}
            if (sec >= 0.f) std::snprintf(buf, sizeof(buf), "RECALLING %.1fs", sec);
            else std::snprintf(buf, sizeof(buf), "RECALLING");
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({ p.headX - ts.x / 2.f, y - ts.y }, IM_COL32(255, 220, 90, 255), buf);
            y -= lh + 2.f;
        }
        if (g_cfg.mxShowAffects && !p.affects.empty())
        {
            std::string t = p.affects;
            for (auto& c : t) c = (char)toupper((unsigned char)c);
            ImVec2 ts = ImGui::CalcTextSize(t.c_str());
            dl->AddText({ p.headX - ts.x / 2.f, y - ts.y }, IM_COL32(255, 150, 235, 240), t.c_str());
            y -= lh + 2.f;
        }
        if (g_cfg.mxInventoryEsp && !(p.teammate && g_cfg.espTeamCheck))
        {
            float ix = p.x2 + 6.f, iy = p.y1 + 2.f;
            if (!p.armor.empty())
            {
                std::string a = "AR " + p.armor;
                dl->AddText({ ix, iy }, IM_COL32(160, 200, 255, 235), a.c_str());
                iy += lh + 1.f;
            }
            if (!p.tool.empty())
            {
                std::string t2 = "T: " + p.tool;
                dl->AddText({ ix, iy }, IM_COL32(220, 220, 160, 235), t2.c_str());
            }
        }
    }
}

// ---- counter panel: live counts of the scanned esp objects
static void DrawMxCounter(ImDrawList* dl)
{
    if (!g_cfg.mxCounter) return;
    int orbs = 0, bees = 0, stars = 0, metals = 0, beds = 0, gens = 0;
    for (auto& e : g_objEsp)
    {
        if (!strncmp(e.label, "BEE", 3)) bees++;
        else if (!strncmp(e.label, "METAL", 5)) metals++;
        else if (strstr(e.label, "STAR") || strstr(e.label, "VITALITY")) stars++;
        else if (strstr(e.label, "ORB")) orbs++;
        else if (!strncmp(e.label, "BED", 3)) beds++;
        else if (strstr(e.label, "GEN") || strstr(e.label, "ORE")) gens++;
    }
    char buf[128];
    std::snprintf(buf, sizeof(buf),
        "ORBS %d   BEES %d   STARS %d   METALS %d   GENS %d   BEDS %d",
        orbs, bees, stars, metals, gens, beds);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    float x = ((float)g_width - ts.x) * 0.5f, y = 34.f;
    dl->AddRectFilled({ x - 8.f, y - 4.f }, { x + ts.x + 8.f, y + ts.y + 4.f },
        IM_COL32(12, 14, 18, 170), 6.f);
    dl->AddText({ x, y }, IM_COL32(220, 225, 235, 255), buf);
}

// ---- info bar: fps + session time + roblox name, top-center, menu open only
static void DrawInfoBar(ImDrawList* dl)
{
    if (!g_cfg.mxInfoBar || !g_cfg.menuVisible) return;
    static DWORD bootAt = GetTickCount();
    static std::string who;
    static DWORD whoAt = 0;
    DWORD now = GetTickCount();
    if (now >= whoAt)
    {
        whoAt = now + 5000;
        who.clear();
        if (auto& w = sdk::Get(); w.localPlayer) who = Instance(w.localPlayer).GetName();
    }
    int fps = g_frameDt > 1e-5f ? (int)(1.f / g_frameDt + 0.5f) : 0;
    DWORD sec = (now - bootAt) / 1000;
    // minexe status language - the user should never have to guess why
    // nothing is happening
    const char* status;
    if (!g_mem.IsAttached())           status = "Waiting for Roblox...";
    else if (!g_mem.Alive())           status = "Roblox closed -- waiting to reattach...";
    else if (!sdk::Get().dataModel)    status = "Attached - waiting for game...";
    else if (GameFocused() || g_cfg.menuVisible) status = "Attached.";
    else                               status = "Paused: Roblox is not focused";
    char buf[200];
    std::snprintf(buf, sizeof(buf), "%s   |   %d FPS   |   %02d:%02d:%02d   |   %s",
        status, fps, (int)(sec / 3600), (int)((sec / 60) % 60), (int)(sec % 60),
        who.empty() ? "roblox" : who.c_str());
    ImVec2 ts = ImGui::CalcTextSize(buf);
    float x = ((float)g_width - ts.x) * 0.5f, y = 8.f;
    dl->AddRectFilled({ x - 10.f, y - 4.f }, { x + ts.x + 10.f, y + ts.y + 4.f },
        IM_COL32(10, 12, 16, 190), 6.f);
    dl->AddText({ x, y }, IM_COL32(200, 255, 210, 255), buf);
}

// ------------------------------------------------------------------ HUD ---
// Everything drawn on screen outside the menu is gated by the master
// hudEnabled switch (Config tab -> ON-SCREEN HUD), then by its own toggle.
static NyxPalette CurrentPalette()
{
    NyxPalette pal = GetPalette(g_cfg.uiTheme);
    nyx::ui::ApplyColors(pal, g_cfg.uiColors);
    if (g_cfg.accentOverride)
    {
        pal.accent = { g_cfg.accent[0], g_cfg.accent[1], g_cfg.accent[2], 1.f };
        DeriveAccent(pal.accent, pal.accentHov, pal.accentAct);
    }
    return pal;
}

static void DrawWatermark(const NyxPalette& p)
{
    if (!g_cfg.hudEnabled || !g_cfg.watermark) return;
    bool att = g_mem.IsAttached();
    bool aimOn = g_cfg.aimbotEnabled && g_aimbotActive;
    bool hbxOn = g_cfg.hitboxEnabled && g_hitboxActive;
    bool kaOn = g_cfg.killauraEnabled && g_killauraActive;

    char msBuf[32];
    std::snprintf(msBuf, sizeof(msBuf), "%.1f ms", g_frameDt * 1000.f);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImU32 dim = ImGui::ColorConvertFloat4ToU32(p.textDim);
    ImU32 pri = ImGui::ColorConvertFloat4ToU32(p.text);
    ImU32 acc = g_cfg.watermarkUseCustom
        ? ImGui::ColorConvertFloat4ToU32(
              { g_cfg.watermarkColor[0], g_cfg.watermarkColor[1], g_cfg.watermarkColor[2], 1.f })
        : ImGui::ColorConvertFloat4ToU32(p.accent);
    float pulse = g_cfg.uiAnimations ? 0.75f + 0.25f * sinf((float)ImGui::GetTime() * 4.f) : 1.f;
    ImU32 grn = ImGui::ColorConvertFloat4ToU32({ p.green.x, p.green.y, p.green.z, pulse });
    ImU32 red = ImGui::ColorConvertFloat4ToU32(p.red);

    struct Seg { const char* s; ImU32 c; };
    Seg segs[] = {
        { "NYX ", acc }, { NYX_VERSION, pri }, { "  |  ", dim },
        { att ? "ATTACHED" : "DETACHED", att ? grn : red }, { "  |  ", dim },
        { msBuf, dim }, { "  |  ", dim },
        { "AIMBOT ", dim }, { aimOn ? "ON" : "OFF", aimOn ? grn : dim }, { "  |  ", dim },
        { "HITBOX ", dim }, { hbxOn ? "ON" : "OFF", hbxOn ? grn : dim }, { "  |  ", dim },
        { "KA ", dim }, { kaOn ? "ON" : "OFF", kaOn ? grn : dim }, { "  |  ", dim },
        { "HYBRID ", dim }, { hybrid::Active() ? "ON" : "OFF", hybrid::Active() ? grn : dim },
    };
    const float lh = ImGui::GetTextLineHeight();
    float tw = 0.f;
    for (auto& sg : segs) tw += ImGui::CalcTextSize(sg.s).x;
    const float padX = 14.f;
    const float bh = lh + 16.f, by = 10.f; // font-relative height: no clipped descenders
    float bw = tw + padX * 2.f;
    float bx = (float)g_width - bw - 10.f;
    float ty = by + (bh - lh) * 0.5f;

    ImVec4 bgc = p.bg2; bgc.w = 0.88f;
    dl->AddRectFilled({ bx, by }, { bx + bw, by + bh }, ImGui::ColorConvertFloat4ToU32(bgc), 7.f);
    dl->AddRect({ bx, by }, { bx + bw, by + bh }, ImGui::ColorConvertFloat4ToU32(p.border), 7.f, 0, 1.f);
    dl->AddRectFilled({ bx, by + 4.f }, { bx + 3.f, by + bh - 4.f }, acc, 1.5f);

    float tx = bx + padX;
    for (auto& sg : segs)
    {
        dl->AddText({ tx, ty }, sg.c, sg.s);
        tx += ImGui::CalcTextSize(sg.s).x;
    }
}

static void DrawKeybindList(const NyxPalette& p)
{
    if (!g_cfg.hudEnabled || !g_cfg.keybindList) return;
    if (g_cfg.menuVisible && g_cfg.keybindLocked) return;

    static nyx::ui::BindPanel panel;
    const nyx::ui::Shortcut rows[] = {
        { "Aimbot", g_cfg.aimbotKey, kActModes[g_cfg.aimbotMode], g_aimbotActive, g_cfg.aimbotEnabled },
        { "Killaura", g_cfg.killauraKey, kActModes[g_cfg.killauraMode], g_killauraActive, g_cfg.killauraEnabled },
        { "Hitbox", g_cfg.hitboxKey, kActModes[g_cfg.hitboxMode], g_hitboxActive, g_cfg.hitboxEnabled },
        { "Noclip", g_cfg.noclipKey, kActModes[g_cfg.noclipMode], g_cfg.noclipOn && key_down(g_cfg.noclipKey), g_cfg.noclipOn },
        { "Fly",    g_cfg.flyKey,    "Hold", g_cfg.flyOn && key_down(g_cfg.flyKey), g_cfg.flyOn },
        { "Spin",   g_cfg.spinKey,   "Hold", g_cfg.spinOn && key_down(g_cfg.spinKey), g_cfg.spinOn },
        { "Float",  g_cfg.floatKey,  g_cfg.floatKeyMode == 1 ? "Toggle" : "Hold", g_cfg.floatOn && key_down(g_cfg.floatKey), g_cfg.floatOn },
        { "Menu", g_cfg.menuKey, "Toggle", g_cfg.menuVisible, true },
    };
    panel.Draw(p, rows, VkName, g_cfg.menuVisible, g_cfg.keybindActiveOnly,
               g_cfg.keybindLocked, g_cfg.keybindX, g_cfg.keybindY);
}

// seraph/vape HUD: right-edge column listing every module that's currently
// enabled. text only, dim, newest modules keep stable positions (a module
// toggling off must not reshuffle the column mid-fight).
static void DrawModuleList(ImDrawList* dl, const NyxPalette& p)
{
    if (!g_cfg.hudEnabled || !g_cfg.moduleList) return;
    struct Row { const char* name; bool on; };
    const Row rows[] = {
        { "aim assist",    g_cfg.aimbotEnabled },
        { "kill aura",     g_cfg.killauraEnabled },
        { "hitbox expander", g_cfg.hitboxEnabled },
        { "hitreg adjuster", g_cfg.hitfixEnabled },
        { "trigger assist", g_cfg.triggerAssist },
        { "velocity",      g_cfg.cvVelOn },
        { "speed",         g_cfg.moveSpeedOn || g_cfg.cvSpeedOn },
        { "fly",           g_cfg.flyOn || g_cfg.cvFlyOn },
        { "spin",          g_cfg.spinOn },
        { "noclip",        g_cfg.noclipOn },
        { "infinite jump", g_cfg.infJumpOn },
        { "float",         g_cfg.floatOn },
        { "high jump",     g_cfg.cvHighJumpOn },
        { "long jump",     g_cfg.cvLongJumpOn },
        { "high tp",       g_cfg.highTpOn },
        { "mass tp",       g_cfg.massTpOn },
        { "click tp",      g_cfg.clickTpOn },
        { "auto clicker",  g_cfg.cvAcOn },
        { "auto strafe",   g_cfg.autoStrafeOn },
        { "anti fling",    g_cfg.antiFlingOn },
        { "anti aim",      g_cfg.antiAimOn },
        { "kill all",      g_cfg.killAllOn },
        { "fling",         g_cfg.mxFling },
        { "freecam",       g_cfg.mxFreecam },
        { "esp",           g_cfg.espBox || g_cfg.espChams || g_cfg.espSkeleton },
        { "kit esp",       g_cfg.espKit },
        { "radar",         g_cfg.espRadar },
        { "bed esp",       g_cfg.cvBedEsp },
        { "storage esp",   g_cfg.cvStorageEsp },
        { "object esp",    g_cfg.objEsp },
        { "crosshair",     g_cfg.xhOn },
        { "bed alarm",     g_cfg.mxBedAlarm },
        { "pearl alert",   g_cfg.mxPearlAlert },
        { "bed defense",   g_cfg.mxBedDefense },
        { "inventory esp", g_cfg.mxInventoryEsp },
        { "anti void",     g_cfg.antiVoid },
        { "anti afk",      g_cfg.antiAfk },
        { "auto collect",  g_cfg.mxAutoCollect },
        { "no fog",        g_cfg.mxNoFog },
        { "viewmodel",     g_cfg.mxViewmodel },
        { "fov changer",   g_cfg.customFov },
        { "streamproof",   g_cfg.streamproof },
        { "hybrid",        g_cfg.mxHybrid },
    };
    float x = (float)g_width - 6.f;
    float y = g_cfg.mxInfoBar ? 26.f : 8.f;
    const float lh = ImGui::GetTextLineHeight() + 2.f;
    ImU32 dim = ImGui::ColorConvertFloat4ToU32(
        { p.textDim.x, p.textDim.y, p.textDim.z, 0.85f });
    for (const Row& r : rows)
    {
        if (!r.on) continue;
        ImVec2 ts = ImGui::CalcTextSize(r.name);
        dl->AddText({ x - ts.x, y }, dim, r.name);
        y += lh;
    }
}

// ----------------------------------------------------------------- menu ---
static void DrawEspPreview(const NyxPalette& p)
{
    const float childH = 176.f;
    ImGui::BeginChild("##esp_preview", { 0.f, childH }, true);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    float ww = ImGui::GetWindowWidth();
    float wh = ImGui::GetWindowHeight();
    ImU32 enemy = IM_COL32(255, 80, 80, 255);
    ImU32 dim = ImGui::ColorConvertFloat4ToU32(p.textDim);

    float cx = wp.x + ww * 0.5f;
    float bw = 46.f, bh = 92.f;
    float x1 = cx - bw * 0.5f, x2 = cx + bw * 0.5f;
    float y1 = wp.y + 36.f, y2 = y1 + bh;

    if (g_cfg.espChams)
        dl->AddRectFilled({ x1, y1 }, { x2, y2 }, IM_COL32(255, 70, 70, 35));
    if (g_cfg.espBox)
        dl->AddRect({ x1, y1 }, { x2, y2 }, enemy, 0.f, 0, 1.5f);
    if (g_cfg.espHitbox)
    {
        dl->AddRect({ x1, y1 }, { x2, y1 + bh * 0.18f }, enemy, 0.f, 0, 1.f);
        dl->AddRect({ x1, y1 + bh * 0.18f }, { x2, y1 + bh * 0.58f }, enemy, 0.f, 0, 1.f);
        dl->AddRect({ x1, y1 + bh * 0.58f }, { x2, y2 }, enemy, 0.f, 0, 1.f);
    }
    if (g_cfg.espSkeleton)
    {
        const float jx[12] = { 0, 0, -0.34f, 0.34f, -0.38f, 0.38f, -0.14f, 0.14f, -0.16f, 0.16f, -0.16f, 0.16f };
        const float jy[12] = { 0.06f, 0.22f, 0.28f, 0.28f, 0.52f, 0.52f, 0.62f, 0.62f, 0.95f, 0.95f, 0.98f, 0.98f };
        auto J = [&](int i) { return ImVec2(cx + jx[i] * bw, y1 + jy[i] * bh); };
        dl->AddLine(J(0), J(1), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(1), J(2), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(2), J(4), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(3), J(5), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(1), J(6), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(6), J(8), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(J(7), J(9), IM_COL32(255, 255, 255, 220), 1.5f);
    }
    if (g_cfg.espHealth)
    {
        float frac = 0.72f;
        dl->AddRectFilled({ x1 - 6, y1 }, { x1 - 2, y2 }, IM_COL32(40, 40, 40, 255));
        dl->AddRectFilled({ x1 - 6, y2 - bh * frac }, { x1 - 2, y2 },
                          IM_COL32((int)(255 * (1 - frac)), (int)(255 * frac), 0, 255));
    }
    if (g_cfg.espName || g_cfg.espKit)
    {
        float ty = y1 - ImGui::GetTextLineHeight() - 3.f;
        float tx = cx;
        if (g_cfg.espName)
        {
            ImVec2 ts = ImGui::CalcTextSize("Player");
            tx -= ts.x * 0.5f;
            dl->AddText({ tx, ty }, enemy, "Player");
            tx += ts.x;
        }
        if (g_cfg.espKit)
        {
            ImVec2 ts = ImGui::CalcTextSize(" [UNKNOWN]");
            if (!g_cfg.espName) tx -= ts.x * 0.5f;
            dl->AddText({ tx, ty }, IM_COL32(130, 130, 145, 255), " [UNKNOWN]");
        }
    }
    if (g_cfg.espDistance)
    {
        ImVec2 ts = ImGui::CalcTextSize("42m");
        dl->AddText({ cx - ts.x * 0.5f, y2 + 3.f }, IM_COL32(200, 200, 200, 255), "42m");
    }
    if (g_cfg.espSnaplines)
        dl->AddLine({ wp.x + 2.f, wp.y + wh - 2.f }, { cx, y2 }, enemy, 1.f);

    // footnote: ellipsized to the child width so it can never bleed past
    // the right edge / get sliced by the window border
    const char* foot = "Preview - dummy target, colours match live ESP";
    char efoot[96];
    NyxEllipsize(foot, std::max(40.f, ww - 20.f), efoot, sizeof(efoot));
    ImVec2 fs = ImGui::CalcTextSize(efoot);
    dl->AddText({ wp.x + ww - fs.x - 10.f, wp.y + wh - fs.y - 6.f }, dim, efoot);

    ImGui::EndChild();
}
// -------------------------------------------------- module palette (min.exe)
// min.exe layout: a slim dock on the left opens one floating window per
// category. Each window is a column of module rows - click toggles the
// module, the :: grip (or a click on option-less headers) expands the
// module's options inline, and bound keys show as chips on the row.
// Status text ('tracking', 'swinging at x') rides the row like min.exe's
// 'found' / 'finding' markers.

static const char* const kCats[] = { "Combat", "Blatant", "Render", "World",
                                     "Utility", "Players", "Settings" };
constexpr int kNumCats = 7;
static bool s_catOpen[kNumCats] = { true, false, false, false, false, false, false };
static bool s_catPosed[kNumCats] = {};

// periwinkle blue min.exe paints enabled module rows with
static inline ImU32 MinRowOn() { return IM_COL32(0x74, 0x78, 0xd6, 255); }

static const char* AimStatus()
{
    if (!g_cfg.aimbotEnabled) return nullptr;
    if (g_aimbotHadTarget) return "tracking";
    if (g_aimbotActive) return "scanning";
    return nullptr;
}
static const char* KaStatus()
{
    if (!g_cfg.killauraEnabled || g_kaWhy.empty()) return nullptr;
    return g_kaWhy.c_str();
}
static const char* HbxStatus()
{
    if (!g_cfg.hitboxEnabled) return nullptr;
    return g_hitboxActive ? "expanding" : nullptr;
}

// ---------------------------------------------------------------- combat --
static void CatCombat(const NyxPalette& p)
{
    if (NyxModuleRow("AimAssist", &g_cfg.aimbotEnabled, p,
            { &g_cfg.aimbotKey, VkName, AimStatus(),
              "Smooth-aims your crosshair at the best target while the key is held." }))
    {
        NyxCombo("Bind mode##aimmode", &g_cfg.aimbotMode, kActModes, 3);
        if (g_cfg.aimbotMode == 1)
            ImGui::TextDisabled("Press %s to toggle aimbot", VkName(g_cfg.aimbotKey));
        NyxOptToggle("Use FOV", &g_cfg.aimbotUseFov, p);
        ImGui::BeginDisabled(!g_cfg.aimbotUseFov);
        NyxSliderFloat("FOV##aim", &g_cfg.aimbotFov, 10.f, 500.f, "%.0f px");
        ImGui::EndDisabled();
        NyxOptToggle("Draw FOV circle", &g_cfg.aimbotDrawFov, p);
        ImGui::BeginDisabled(!g_cfg.aimbotDrawFov);
        const char* fcols[] = { "Accent", "White", "Black" };
        NyxCombo("FOV color##fc", &g_cfg.aimbotFovColor, fcols, 3);
        ImGui::EndDisabled();
        NyxSliderFloat("Range##aim", &g_cfg.aimbotRange, 5.f, 200.f, "%.0f st");
        const char* sortModes[] = { "Crosshair FOV", "Nearest", "Lowest HP", "None" };
        NyxCombo("Priority##sort", &g_cfg.aimbotSort, sortModes, 4);
        const char* aimParts[] = { "Head", "Upper Torso", "Root Part", "Closest limb" };
        NyxCombo("Aim part##aimp", &g_cfg.aimbotPart, aimParts, 4);
        const char* aimMethods[] = { "Mouse move", "Camera write" };
        NyxCombo("Method##aimmeth", &g_cfg.aimbotMethod, aimMethods, 2);
        const char* aimCurves[] = { "Linear", "Ease-out", "Ease-in" };
        NyxCombo("Curve##aimc", &g_cfg.aimbotCurve, aimCurves, 3);
        const char* aimPaths[] = { "Straight", "Arc", "Sine wave" };
        NyxCombo("Path##aimpa", &g_cfg.aimbotPath, aimPaths, 3);
        ImGui::BeginDisabled(g_cfg.aimbotPath == 0);
        NyxSliderFloat("Path strength", &g_cfg.aimbotPathInt, 0.f, 1.f, "%.2f");
        ImGui::EndDisabled();
        NyxOptToggle("Sticky aim", &g_cfg.aimbotSticky, p);
        NyxOptToggle("Min distance", &g_cfg.aimbotMinDistOn, p);
        ImGui::BeginDisabled(!g_cfg.aimbotMinDistOn);
        NyxSliderFloat("Min studs##aimd", &g_cfg.aimbotMinDist, 0.f, 50.f, "%.0f st");
        ImGui::EndDisabled();
        NyxOptToggle("Smoothing", &g_cfg.aimbotSmoothing, p);
        const char* smoothModes[] = { "Exponential", "Linear step", "Ease-out" };
        NyxCombo("Smooth mode##smode", &g_cfg.aimbotSmoothMode, smoothModes, 3);
        ImGui::BeginDisabled(!g_cfg.aimbotSmoothing || g_cfg.aimbotSmoothMode == 1);
        NyxSliderFloat("Smooth X", &g_cfg.aimbotSmoothX, 0.01f, 1.f, "%.2f");
        NyxSliderFloat("Smooth Y", &g_cfg.aimbotSmoothY, 0.01f, 1.f, "%.2f");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(g_cfg.aimbotSmoothMode != 1);
        NyxSliderFloat("Max step##maxstep", &g_cfg.aimbotMaxStep, 2.f, 120.f, "%.0f px");
        ImGui::EndDisabled();
        if (g_cfg.aimbotSmoothMode == 1)
            ImGui::TextDisabled("Linear: moves at most Max step px/frame toward target.");
        else if (g_cfg.aimbotSmoothMode == 2)
            ImGui::TextDisabled("Ease-out: full pull far away, gentler up close.");
        else
            ImGui::TextDisabled("Exponential: frame-rate independent pull.");
        NyxSliderFloat("Aim speed", &g_cfg.aimbotSpeed, 0.1f, 5.f, "%.1fx");
        NyxSliderFloat("Deadzone##dz", &g_cfg.aimbotDeadzone, 0.f, 15.f, "%.0f px");
        NyxOptToggle("Stabilization", &g_cfg.aimbotStab, p);
        ImGui::BeginDisabled(!g_cfg.aimbotStab);
        NyxSliderFloat("Strength##stab", &g_cfg.aimbotStabStr, 0.05f, 1.f, "%.2f");
        ImGui::EndDisabled();
        NyxOptToggle("Speed stabilization", &g_cfg.aimbotSpeedStab, p);
        ImGui::BeginDisabled(!g_cfg.aimbotSpeedStab);
        NyxSliderFloat("Amount##sstab", &g_cfg.aimbotStabSpeed, 0.1f, 5.f, "%.1f");
        ImGui::EndDisabled();
        NyxOptToggle("DPI restrictor", &g_cfg.aimbotDpiRestrict, p);
        ImGui::BeginDisabled(!g_cfg.aimbotDpiRestrict);
        NyxSliderFloat("DPI##aimdpi", &g_cfg.aimbotDpiValue, 100.f, 3200.f, "%.0f");
        ImGui::EndDisabled();
        NyxOptToggle("Humanized aim", &g_cfg.aimbotHuman, p);
        NyxOptToggle("Shake", &g_cfg.aimbotShake, p);
        ImGui::BeginDisabled(!g_cfg.aimbotShake);
        const char* shakeModes[] = { "Figure-8", "Random", "Drift" };
        NyxCombo("Shake mode##shmode", &g_cfg.aimbotShakeMode, shakeModes, 3);
        NyxSliderFloat("Shake X", &g_cfg.aimbotShakeX, 0.f, 10.f, "%.1f");
        NyxSliderFloat("Shake Y", &g_cfg.aimbotShakeY, 0.f, 10.f, "%.1f");
        NyxSliderFloat("Shake speed##shspeed", &g_cfg.aimbotShakeSpeed, 0.1f, 4.f, "%.1fx");
        NyxSliderFloat("Shake smoothing##shsmooth", &g_cfg.aimbotShakeSmooth, 0.f, 0.95f, "%.2f");
        NyxSliderFloat("Shake amount##shamt", &g_cfg.aimbotShakeAmt, 0.1f, 3.f, "%.2fx");
        ImGui::EndDisabled();
        NyxOptToggle("Prediction", &g_cfg.aimbotPrediction, p);
        ImGui::BeginDisabled(!g_cfg.aimbotPrediction);
        NyxSliderFloat("Lead ms", &g_cfg.aimbotPredMs, 0.f, 400.f, "%.0f ms");
        NyxOptToggle("Drop compensation", &g_cfg.aimbotDropComp, p);
        ImGui::EndDisabled();
        NyxOptToggle("Raycast debug ray", &g_cfg.aimbotRaycast, p);
        ImGui::Separator();
        NyxOptToggle("Team check (aim)", &g_cfg.aimbotTeamCheck, p);
        NyxOptToggle("Knock check", &g_cfg.aimbotKnockCheck, p);
        NyxOptToggle("Health check", &g_cfg.aimbotHealthCheck, p);
        NyxOptToggle("Range check", &g_cfg.aimbotRangeCheck, p);
        NyxOptToggle("Wall check", &g_cfg.aimbotWallCheck, p);
        NyxOptToggle("Ignore invisible", &g_cfg.aimbotInvisCheck, p);
        NyxOptToggle("Ignore forcefield", &g_cfg.aimbotFfCheck, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("Triggerbot", &g_cfg.triggerAssist, p,
            { nullptr, nullptr, g_cfg.triggerAssist ? "armed" : nullptr,
              "Clicks for you while the crosshair is over an enemy." }))
    {
        NyxOptToggle("Trigger wall check", &g_cfg.triggerWall, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("HitFix", &g_cfg.hitfixEnabled, p,
            { nullptr, nullptr, nullptr, "Configure manual swing correction." }))
    {
        NyxSliderFloat("Freeze ms", &g_cfg.hitfixMs, 40.f, 250.f, "%.0f ms");
        NyxSliderFloat("Target burst", &g_cfg.hitfixMult, 1.f, 5.f, "%.1fx");
        ImGui::TextDisabled("On each click: plants your character and");
        ImGui::TextDisabled("briefly expands the closest enemy's hitbox.");
        ImGui::Spacing();
    }

    if (NyxModuleRow("Hitboxes", &g_cfg.hitboxEnabled, p,
            { &g_cfg.hitboxKey, VkName, HbxStatus(),
              "Expands the game's own Hitbox parts; originals restore on off." }))
    {
        NyxCombo("Mode##hbxmode", &g_cfg.hitboxMode, kActModes, 3);
        NyxSliderFloat("Multiplier", &g_cfg.hitboxMult, 1.f, 10.f, "%.1fx");
        NyxSliderFloat("Max studs", &g_cfg.hitboxMaxStuds, 0.f, 50.f, "%.1f st");
        ImGui::TextDisabled("Expands HitboxHead / HitboxBody parts;");
        ImGui::TextDisabled("originals restore on toggle-off.");
        NyxOptToggle("CatVape welded box", &g_cfg.hitboxCv, p);
        ImGui::BeginDisabled(!g_cfg.hitboxCv);
        NyxSliderFloat("Expand##cv", &g_cfg.hitboxCvExpand, 0.f, 14.4f, "%.1f st");
        NyxSliderFloat("Size X##cv", &g_cfg.hitboxCvX, 0.f, 20.f, "%.1f st");
        NyxSliderFloat("Size Y##cv", &g_cfg.hitboxCvY, 0.f, 20.f, "%.1f st");
        NyxSliderFloat("Size Z##cv", &g_cfg.hitboxCvZ, 0.f, 20.f, "%.1f st");
        ImGui::EndDisabled();
        ImGui::TextDisabled("Expand uses (3+E/5, 6+E/5, 3+E/5); dragging X/Y/Z");
        ImGui::TextDisabled("off native 2x2x1 switches to direct per-axis sizes.");
        ImGui::Spacing();
    }

    if (NyxModuleRow("Velocity", &g_cfg.cvVelOn, p,
            { nullptr, nullptr, nullptr,
              "Scales knockback-like velocity spikes." }))
    {
        NyxSliderFloat("Horizontal %##cvv", &g_cfg.cvVelH, 0.f, 100.f, "%.0f%%");
        NyxSliderFloat("Vertical %##cvv", &g_cfg.cvVelV, 0.f, 100.f, "%.0f%%");
        NyxSliderFloat("Chance %##cvv", &g_cfg.cvVelChance, 0.f, 100.f, "%.0f%%");
        NyxOptToggle("Targeting", &g_cfg.cvVelTargeting, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("AutoClicker", &g_cfg.cvAcOn, p,
            { nullptr, nullptr, nullptr,
              "LMB while held; RMB places blocks when enabled." }))
    {
        NyxSliderFloat("CPS min##ac", &g_cfg.cvAcCpsMin, 1.f, 9.f, "%.0f");
        NyxSliderFloat("CPS max##ac", &g_cfg.cvAcCpsMax, 1.f, 9.f, "%.0f");
        NyxOptToggle("Block placing##ac", &g_cfg.cvAcBlocks, p);
        ImGui::BeginDisabled(!g_cfg.cvAcBlocks);
        NyxSliderFloat("Block min##ac", &g_cfg.cvAcBlockMin, 1.f, 20.f, "%.0f");
        NyxSliderFloat("Block max##ac", &g_cfg.cvAcBlockMax, 1.f, 20.f, "%.0f");
        ImGui::EndDisabled();
        ImGui::Spacing();
    }
}

// ---------------------------------------------------------------- blatant --
static void CatBlatant(const NyxPalette& p)
{
    if (NyxModuleRow("KillAura", &g_cfg.killauraEnabled, p,
            { &g_cfg.killauraKey, VkName, KaStatus(),
              "Snaps to the best target in range and clicks only once the "
              "crosshair is actually on them." }))
    {
        NyxCombo("Bind mode##kamode", &g_cfg.killauraMode, kActModes, 3);
        // min.exe KillAura card order: ranges -> angle -> speed -> targets
        NyxSliderFloat("Attack range##ka", &g_cfg.kaAttackRange, 5.f, 30.f, "%.2f st");
        NyxSliderFloat("Target range##ka", &g_cfg.kaSwingRange, 5.f, 30.f, "%.2f st");
        NyxSliderFloat("Angle##ka", &g_cfg.kaMaxAngle, 30.f, 360.f, "%.0f deg");
        NyxSliderFloat("CPS min##ka", &g_cfg.kaCpsMin, 1.f, 20.f, "%.0f");
        NyxSliderFloat("CPS max##ka", &g_cfg.kaCpsMax, 1.f, 20.f, "%.0f");
        {
            float mt = (float)g_cfg.kaMaxTargets;
            if (NyxSliderFloat("Max targets##ka", &mt, 1.f, 10.f, "%.0f"))
                g_cfg.kaMaxTargets = (int)mt;
        }
        NyxSliderFloat("Air hit chance##ka", &g_cfg.kaAirHitChance, 0.f, 100.f, "%.0f%%");
        const char* kaTargets[] = { "Distance", "Health" };
        NyxCombo("Target mode##ka", &g_cfg.kaTargetMode, kaTargets, 2);
        const char* kaSwings[] = { "Normal", "Swing only", "No swing" };
        NyxCombo("Swing mode##ka", &g_cfg.kaSwingMode, kaSwings, 3);
        NyxOptToggle("Require left mouse", &g_cfg.kaRequireMouse, p);
        NyxOptToggle("Auto aim", &g_cfg.killauraAutoAim, p);
        NyxOptToggle("Face target", &g_cfg.kaFaceTarget, p);
        NyxOptToggle("Hitreg pacing", &g_cfg.kaHitreg, p);
        if (g_cfg.kaHitreg)
            NyxSliderFloat("Hit period##ka", &g_cfg.kaHitPeriodMs, 270.f, 400.f, "%.0f ms");
        NyxOptToggle("Swing blink", &g_cfg.kaBlink, p);
        if (g_cfg.kaBlink)
        {
            NyxSliderFloat("Blink step##ka", &g_cfg.kaBlinkStep, 0.5f, 4.f, "%.1f st");
            NyxSliderFloat("Blink hold##ka", &g_cfg.kaBlinkMs, 30.f, 150.f, "%.0f ms");
        }
        NyxOptToggle("Limit to items", &g_cfg.kaLimitToItems, p);
        NyxOptToggle("Target NPCs", &g_cfg.kaTargetNpcs, p);
        NyxOptToggle("Team check", &g_cfg.killauraTeamCheck, p);
        NyxOptToggle("Health check", &g_cfg.killauraHealthCheck, p);
        NyxOptToggle("Wall check", &g_cfg.killauraWallCheck, p);
        if (g_cfg.killauraEnabled)
        {
            ImGui::TextDisabled("[i] killaura: %llu sent, %d clicks (last 10s), delay %.0f ms",
                (unsigned long long)g_kaStats.sent, (int)g_kaStats.recent.size(), (double)g_kaStats.delay);
            if (!g_kaWhy.empty()) ImGui::TextDisabled("killaura: %s", g_kaWhy.c_str());
        }
        ImGui::Spacing();
    }

    if (NyxModuleRow("Fly", &g_cfg.flyOn, p,
            { &g_cfg.flyKey, VkName, nullptr,
              "CatVape fly - hold the key, WASD + Space/Shift to move." }))
    {
        NyxSliderFloat("Fly speed", &g_cfg.flySpeed, 5.f, 200.f, "%.0f");
        ImGui::TextDisabled("Anti-cheat safe: capped at 23 st/s in BedWars;");
        ImGui::TextDisabled("gravity-cancel mass trick + TP down fallback.");
        ImGui::Spacing();
    }

    if (NyxModuleRow("CVFly", &g_cfg.cvFlyOn, p,
            { nullptr, nullptr, nullptr, "CatVape-style fly." }))
    {
        NyxSliderFloat("Fly speed##cvf", &g_cfg.cvFlySpeed, 5.f, 23.f, "%.0f");
        NyxSliderFloat("Vertical##cvf", &g_cfg.cvFlyVert, 1.f, 150.f, "%.0f");
        NyxOptToggle("Wall check##cvf", &g_cfg.cvFlyWall, p);
        NyxOptToggle("TP down##cvf", &g_cfg.cvFlyTpDown, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("Spinbot", &g_cfg.spinOn, p,
            { &g_cfg.spinKey, VkName, nullptr, "Spins your character." }))
    {
        NyxSliderFloat("Spin deg/s", &g_cfg.spinSpeed, 0.f, 2000.f, "%.0f");
        const char* axes[] = { "X", "Y", "Z" };
        NyxCombo("Axis##spax", &g_cfg.spinAxis, axes, 3);
        ImGui::Spacing();
    }

    if (NyxModuleRow("WalkSpeed", &g_cfg.moveSpeedOn, p,
            { nullptr, nullptr, nullptr,
              "CFrame-stepped speed - a raw WalkSpeed write is what the "
              "anti-cheat watches for." }))
    {
        NyxSliderFloat("Walkspeed", &g_cfg.moveSpeed, 16.f, 100.f, "%.0f");
        ImGui::TextDisabled("Anti-cheat safe: capped at 23 st/s in BedWars.");
        ImGui::Spacing();
    }

    if (NyxModuleRow("JumpPower", &g_cfg.jumpPowerOn, p))
    {
        NyxSliderFloat("Jump power", &g_cfg.jumpPower, 0.f, 300.f, "%.0f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("CFrameSpeed", &g_cfg.cframeSpeedOn, p))
    {
        NyxSliderFloat("Studs/s##cf", &g_cfg.cframeSpeed, 0.5f, 20.f, "%.1f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("AutoStrafe", &g_cfg.autoStrafeOn, p))
    {
        NyxSliderFloat("Speed##as", &g_cfg.autoStrafeSpeed, 10.f, 100.f, "%.0f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("HighJump", &g_cfg.cvHighJumpOn, p))
    {
        const char* hjModes[] = { "Velocity", "CFrame", "Instant" };
        NyxCombo("Mode##hj", &g_cfg.cvHighJumpMode, hjModes, 3);
        NyxSliderFloat("Velocity##hj", &g_cfg.cvHighJumpVel, 1.f, 150.f, "%.0f");
        NyxOptToggle("Auto disable##hj", &g_cfg.cvHighJumpAutoDisable, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("LongJump", &g_cfg.cvLongJumpOn, p))
    {
        const char* ljModes[] = { "Velocity", "CFrame" };
        NyxCombo("Mode##lj", &g_cfg.cvLongJumpMode, ljModes, 2);
        NyxSliderFloat("Speed##lj", &g_cfg.cvLongJumpSpeed, 1.f, 150.f, "%.0f");
        NyxOptToggle("Auto disable##lj", &g_cfg.cvLongJumpAutoDisable, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("HipHeight", &g_cfg.hipHeightOn, p))
    {
        NyxSliderFloat("Studs##hh", &g_cfg.hipHeight, 0.f, 20.f, "%.1f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("Noclip", &g_cfg.noclipOn, p,
            { &g_cfg.noclipKey, VkName }))
    {
        NyxCombo("Mode##ncm", &g_cfg.noclipMode, kActModes, 3);
        NyxSliderFloat("Speed mult##nc", &g_cfg.noclipSpeed, 0.5f, 5.f, "%.1fx");
        ImGui::Spacing();
    }

    if (NyxModuleRow("InfiniteJump", &g_cfg.infJumpOn, p,
            { &g_cfg.infJumpKey, VkName }))
    {
        NyxCombo("Mode##ijm", &g_cfg.infJumpMode, kActModes, 3);
        NyxSliderFloat("Height##ij", &g_cfg.infJumpHeight, 20.f, 200.f, "%.0f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("Float", &g_cfg.floatOn, p,
            { &g_cfg.floatKey, VkName }))
    {
        const char* flModes[] = { "Hold", "Toggle" };
        NyxCombo("Key mode##fl", &g_cfg.floatKeyMode, flModes, 2);
        const char* flPat[] = { "Hover", "Wave", "Bounce" };
        NyxCombo("Pattern##fl", &g_cfg.floatPattern, flPat, 3);
        NyxSliderFloat("Rate##fl", &g_cfg.floatSpeed, 0.5f, 10.f, "%.1f");
        NyxSliderFloat("Intensity##fl", &g_cfg.floatIntensity, 0.1f, 3.f, "%.1f");
        NyxSliderFloat("Max speed##fl", &g_cfg.floatMaxSpeed, 16.f, 200.f, "%.0f");
        ImGui::Spacing();
    }

    if (NyxModuleRow("HighTP", &g_cfg.highTpOn, p,
            { &g_cfg.highTpKey, VkName }))
    {
        NyxCombo("Mode##htpm", &g_cfg.highTpMode, kActModes, 3);
        NyxSliderFloat("Height##htp", &g_cfg.highTpHeight, 10.f, 500.f, "%.0f st");
        NyxSliderFloat("Rate##htp", &g_cfg.highTpIntensity, 0.5f, 8.f, "%.1f");
        NyxOptToggle("Return on release", &g_cfg.highTpReset, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("MassTP", &g_cfg.massTpOn, p,
            { &g_cfg.massTpKey, VkName, nullptr,
              "Pulls enemies toward you." }))
    {
        NyxCombo("Mode##mtpm", &g_cfg.massTpMode, kActModes, 3);
        NyxSliderFloat("Dist##mtp", &g_cfg.massTpDist, 1.f, 30.f, "%.0f st");
        NyxSliderFloat("Height##mtp", &g_cfg.massTpHeight, -10.f, 30.f, "%.0f st");
        NyxSliderFloat("Cooldown##mtp", &g_cfg.massTpCooldown, 0.2f, 5.f, "%.1f s");
        NyxOptToggle("Skip team##mtp", &g_cfg.massTpSkipTeam, p);
        NyxOptToggle("Skip whitelist##mtp", &g_cfg.massTpSkipWl, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("ClickTP", &g_cfg.clickTpOn, p,
            { nullptr, nullptr, nullptr, "CTRL + Click teleports you." }))
    {
        NyxSliderFloat("Max dist##ctp", &g_cfg.clickTpDist, 50.f, 2000.f, "%.0f st");
        ImGui::Spacing();
    }

    if (NyxModuleRow("KillAll", &g_cfg.killAllOn, p,
            { nullptr, nullptr, nullptr,
              "Loop-teleports behind each enemy in range." }))
    {
        const char* kaPos[] = { "Behind", "Above", "Below" };
        NyxCombo("Position##kapos", &g_cfg.killAllPos, kaPos, 3);
        NyxSliderFloat("Dist##kad", &g_cfg.killAllDist, 1.f, 20.f, "%.1f st");
        NyxSliderFloat("Cycle##kacy", &g_cfg.killAllCycle, 0.1f, 10.f, "%.1f s");
        NyxSliderFloat("Per-player", &g_cfg.killAllDur, 0.1f, 5.f, "%.1f s");
        NyxOptToggle("Face target", &g_cfg.killAllLook, p);
        NyxOptToggle("Randomize", &g_cfg.killAllRand, p);
        NyxOptToggle("Skip team", &g_cfg.killAllSkipTeam, p);
        NyxOptToggle("Skip whitelist", &g_cfg.killAllSkipWl, p);
        ImGui::Spacing();
    }

    NyxModuleRow("Unfair", &g_cfg.unfairOn, p,
        { nullptr, nullptr, nullptr,
          "Loop-teleports behind the current aimbot target.", false });

    if (NyxModuleRow("AntiFling", &g_cfg.antiFlingOn, p))
    {
        const char* afModes[] = { "Clamp velocity", "Restore position" };
        NyxCombo("Mode##af", &g_cfg.antiFlingMode, afModes, 2);
        NyxSliderFloat("Threshold##af", &g_cfg.antiFlingVel, 50.f, 500.f, "%.0f");
        NyxOptToggle("Zero velocity", &g_cfg.antiFlingResetVel, p);
        NyxOptToggle("Stabilize", &g_cfg.antiFlingStab, p);
        NyxOptToggle("Reset vel on TP", &g_cfg.antiFlingResetTp, p);
        ImGui::Spacing();
    }

    if (NyxModuleRow("Fling", &g_cfg.mxFling, p,
            { nullptr, nullptr, nullptr,
              "Spins your root into the nearest enemy." }))
    {
        NyxSliderFloat("Spin power##fl", &g_cfg.mxFlingPower, 10.f, 500.f, "%.0f rad/s");
        ImGui::Spacing();
    }

    NyxModuleRow("AntiAim", &g_cfg.antiAimOn, p,
        { nullptr, nullptr, nullptr,
          "Jitters your own rotation so enemies whiff.", false });

    if (NyxModuleRow("AntiVoid", &g_cfg.antiVoid, p))
    {
        NyxSliderFloat("Dist##av", &g_cfg.antiVoidDist, 5.f, 200.f, "%.0f st");
        const char* avModes[] = { "Teleport to peak", "Velocity rescue" };
        NyxCombo("Mode##avm", &g_cfg.antiVoidMode, avModes, 2);
        ImGui::Spacing();
    }

    NyxModuleRow("AntiAFK", &g_cfg.antiAfk, p, { nullptr, nullptr, nullptr, nullptr, false });

    if (NyxModuleRow("Freecam", &g_cfg.mxFreecam, p,
            { &g_cfg.mxFreecamKey, VkName }))
    {
        NyxCombo("Mode##fcm", &g_cfg.mxFreecamMode, kActModes, 3);
        NyxSliderFloat("Speed##fc", &g_cfg.mxFreecamSpeed, 5.f, 300.f, "%.0f st/s");
        ImGui::TextDisabled("WASD + Space/Ctrl; hold Shift to go slower.");
        ImGui::Spacing();
    }

    NyxModuleRow("Headless", &g_cfg.mxHeadless, p,
        { nullptr, nullptr, nullptr, "Shrinks your head to 0.", false });
}

static void NyxColorRow(const char* label, float col[3])
{
    if (!NyxMatches(label)) return;
    char disp[64];
    NyxStripId(label, disp, sizeof(disp));
    ImGui::ColorEdit3(disp, col,
        ImGuiColorEditFlags_NoInputs);
}

// ----------------------------------------------------------------- render --
static void CatRender(const NyxPalette& p)
{
    if (NyxModuleRow("Preview", nullptr, p,
            { nullptr, nullptr, nullptr, "ESP legend drawn on a dummy box." }))
        DrawEspPreview(p);

    if (NyxModuleRow("BoxESP", &g_cfg.espBox, p))
    {
        const char* boxMeths[] = { "2D", "3D" };
        NyxCombo("Method##boxm", &g_cfg.espBoxMethod, boxMeths, 2);
        NyxColorRow("Box color##bcol", g_cfg.espBoxColor);
        NyxColorRow("Team##tcol", g_cfg.espTeamCol);
        NyxColorRow("Enemy##ecol", g_cfg.espEnemyCol);
        ImGui::Spacing();
    }
    NyxModuleRow("NameESP", &g_cfg.espName, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Distance", &g_cfg.espDistance, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("HealthBar", &g_cfg.espHealth, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Snaplines", &g_cfg.espSnaplines, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("TeamCheck", &g_cfg.espTeamCheck, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("ShowTeammates", &g_cfg.espShowTeammates, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("ToolESP", &g_cfg.espTool, p,
        { nullptr, nullptr, nullptr, "Held-tool label above enemies.", false });
    if (NyxModuleRow("TeamTag", &g_cfg.espTeamEsp, p))
    {
        const char* teamPos[] = { "Above name", "Below box" };
        NyxCombo("Position##tpos", &g_cfg.espTeamPos, teamPos, 2);
        ImGui::Spacing();
    }
    if (NyxModuleRow("HeadShape", &g_cfg.espHead3d, p))
    {
        const char* shapeKinds[] = { "Box", "Sphere" };
        NyxCombo("Head##hshape", &g_cfg.espHeadShape, shapeKinds, 2);
        ImGui::Spacing();
    }
    if (NyxModuleRow("ChestShape", &g_cfg.espChest3d, p))
    {
        const char* shapeKinds[] = { "Box", "Sphere" };
        NyxCombo("Chest##cshape", &g_cfg.espChestShape, shapeKinds, 2);
        ImGui::Spacing();
    }
    NyxModuleRow("Radar", &g_cfg.espRadar, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("KitESP", &g_cfg.espKit, p,
        { nullptr, nullptr, nullptr,
          "Kit names come from each player's PlayingAsKit(s) attribute.", false });
    if (NyxModuleRow("HitboxESP", &g_cfg.espHitbox, p))
    {
        NyxSliderFloat("Dist##hb", &g_cfg.espHitboxDist, 10.f, 500.f, "%.0f st");
        const char* hbCols[] = { "Red", "Accent", "White" };
        NyxCombo("Color##hbcol", &g_cfg.espHitboxColor, hbCols, 3);
        ImGui::Spacing();
    }
    if (NyxModuleRow("ObjectESP", &g_cfg.objEsp, p))
    {
        NyxSliderFloat("Dist##obj", &g_cfg.objEspDist, 10.f, 1000.f, "%.0f st");
        ImGui::Spacing();
    }
    NyxModuleRow("VisibleOnly", &g_cfg.espVisCheck, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("VisRays", &g_cfg.espVisRay, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Chams", &g_cfg.espChams, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Skeleton", &g_cfg.espSkeleton, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("VelocityTrails", &g_cfg.espVelocity, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Trails", &g_cfg.espTrails, p, { nullptr, nullptr, nullptr, nullptr, false });
    if (NyxModuleRow("LookLines", &g_cfg.espLookLine, p))
    {
        NyxColorRow("Look color##lkcol", g_cfg.espLookColor);
        ImGui::Spacing();
    }
    NyxModuleRow("DirArrows", &g_cfg.espDirArrow, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("Beacons", &g_cfg.espBeacons, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("PingWaves", &g_cfg.espPingWave, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("OffscreenArrows", &g_cfg.espOffscreen, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("DickESP", &g_cfg.espDick, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("LocalCircle", &g_cfg.espLocalCircle, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("LocalHighlight", &g_cfg.espHighlightLocal, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("BedESP", &g_cfg.cvBedEsp, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("ChestESP", &g_cfg.cvStorageEsp, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("ItemAmount", &g_cfg.cvItemAmount, p,
        { nullptr, nullptr, nullptr, "'x{Amount}' suffix on item drops.", false });
    NyxModuleRow("HealthHUD", &g_cfg.cvHealthHud, p,
        { nullptr, nullptr, nullptr, "Centered health readout.", false });

    if (NyxModuleRow("Crosshair", &g_cfg.xhOn, p))
    {
        const char* xhTypes[] = { "Cross", "Dot", "Circle", "Cross + Dot" };
        NyxCombo("Type##xh", &g_cfg.xhType, xhTypes, 4);
        NyxSliderFloat("Size##xh", &g_cfg.xhSize, 2.f, 60.f, "%.0f px");
        NyxSliderFloat("Thickness##xh", &g_cfg.xhThick, 0.5f, 10.f, "%.1f px");
        NyxSliderFloat("Gap##xh", &g_cfg.xhGap, 0.f, 40.f, "%.0f px");
        NyxSliderFloat("Rotation##xh", &g_cfg.xhRot, 0.f, 360.f, "%.0f deg");
        NyxSliderFloat("Opacity##xh", &g_cfg.xhAlpha, 0.1f, 1.f, "%.2f");
        NyxOptToggle("Center dot", &g_cfg.xhDot, p);
        NyxColorRow("Color##xhc", g_cfg.xhColor);
        NyxColorRow("Outline##xho", g_cfg.xhOutColor);
        NyxColorRow("Shadow##xhs", g_cfg.xhShadowColor);
        NyxSliderFloat("Outline thick##xh", &g_cfg.xhOutThick, 0.f, 5.f, "%.1f px");
        NyxSliderFloat("Shadow offset##xh", &g_cfg.xhShadow, 0.f, 8.f, "%.1f px");
        NyxSliderFloat("Shadow alpha##xh", &g_cfg.xhShadowA, 0.f, 1.f, "%.2f");
        NyxOptToggle("Gradient", &g_cfg.xhUseGrad, p);
        ImGui::BeginDisabled(!g_cfg.xhUseGrad);
        NyxColorRow("Grad A##xhga", g_cfg.xhGradA);
        NyxColorRow("Grad B##xhgb", g_cfg.xhGradB);
        ImGui::EndDisabled();
        NyxOptToggle("Dynamic gap", &g_cfg.xhDynGap, p);
        NyxOptToggle("Dynamic thickness", &g_cfg.xhDynThick, p);
        NyxOptToggle("Dynamic color", &g_cfg.xhDynColor, p);
        NyxOptToggle("Pulsate", &g_cfg.xhPulse, p);
        ImGui::BeginDisabled(!g_cfg.xhPulse);
        NyxSliderFloat("Pulse speed##xh", &g_cfg.xhPulseSpeed, 0.2f, 5.f, "%.1f");
        ImGui::EndDisabled();
        NyxOptToggle("Spin##xhspin", &g_cfg.xhSpin, p);
        ImGui::BeginDisabled(!g_cfg.xhSpin);
        NyxSliderFloat("Spin speed##xh", &g_cfg.xhSpinSpeed, 10.f, 720.f, "%.0f deg/s");
        ImGui::EndDisabled();
        NyxOptToggle("Rainbow##xhrain", &g_cfg.xhRainbow, p);
        ImGui::BeginDisabled(!g_cfg.xhRainbow);
        NyxSliderFloat("Rainbow speed##xh", &g_cfg.xhRainbowSpeed, 0.1f, 10.f, "%.1f");
        ImGui::EndDisabled();
        ImGui::Spacing();
    }
}

// ------------------------------------------------------------------ world --
static void CatWorld(const NyxPalette& p)
{
    NyxModuleRow("CoordsHUD", &g_cfg.coordsHud, p, { nullptr, nullptr, nullptr, nullptr, false });
    if (NyxModuleRow("FOVChanger", &g_cfg.customFov, p))
    {
        NyxSliderFloat("FOV##cam", &g_cfg.fovValue, 30.f, 120.f, "%.0f");
        ImGui::Spacing();
    }
    NyxModuleRow("VSync", &g_cfg.vsync, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("NoFog", &g_cfg.mxNoFog, p, { nullptr, nullptr, nullptr, nullptr, false });
    if (NyxModuleRow("InstantLumen", &g_cfg.mxBrightnessOn, p,
            { nullptr, nullptr, nullptr, "Brightness multiplier." }))
    {
        NyxSliderFloat("Amount##br", &g_cfg.mxBrightness, 0.f, 10.f, "%.1f");
        ImGui::Spacing();
    }
    if (NyxModuleRow("Exposure", &g_cfg.mxExposureOn, p))
    {
        NyxSliderFloat("Amount##ex", &g_cfg.mxExposure, -5.f, 5.f, "%.1f");
        ImGui::Spacing();
    }
    NyxModuleRow("Viewmodel", &g_cfg.mxViewmodel, p, { nullptr, nullptr, nullptr, nullptr, false });
    NyxModuleRow("WatermarkColor", &g_cfg.watermarkUseCustom, p, { nullptr, nullptr, nullptr, nullptr, false });
    if (g_cfg.watermarkUseCustom)
        ImGui::ColorEdit3("##wmcol", g_cfg.watermarkColor,
            ImGuiColorEditFlags_NoInputs);

    if (NyxModuleRow("GameDetect", &g_cfg.gameDetect, p))
    {
        NyxOptToggle("Auto-load config per game", &g_cfg.gameAutoLoad, p);
        NyxOptToggle("Notifications", &g_cfg.gameNotify, p);
        ImGui::TextDisabled("placeId: %llu   bedwars: %s",
            (unsigned long long)g_lastPlaceId,
            g_isBedWars == 1 ? "yes" : (g_isBedWars == 0 ? "no" : "unknown"));
        bool fav = g_lastPlaceId &&
            std::find(g_cfg.gameFavs.begin(), g_cfg.gameFavs.end(), g_lastPlaceId) != g_cfg.gameFavs.end();
        if (NyxButton(fav ? "Unfavorite place" : "Favorite place", { 0.f, 24.f }))
        {
            if (g_lastPlaceId)
            {
                if (fav) g_cfg.gameFavs.erase(
                    std::find(g_cfg.gameFavs.begin(), g_cfg.gameFavs.end(), g_lastPlaceId));
                else g_cfg.gameFavs.push_back(g_lastPlaceId);
                config::Save();
            }
        }
        if (NyxButton("Save config for this place", { 0.f, 24.f }))
        {
            if (g_lastPlaceId)
            {
                const auto path = config::ProfilePath(std::to_string(g_lastPlaceId));
                Notify(config::Save(path) ? "saved config for this place" : "config save failed");
            }
        }
        if (!g_cfg.gameFavs.empty())
        {
            ImGui::TextDisabled("favorites:");
            for (auto id : g_cfg.gameFavs)
                ImGui::TextDisabled("  %llu%s", (unsigned long long)id,
                    id == g_lastPlaceId ? "  (current)" : "");
        }
        ImGui::Spacing();
    }

    if (NyxModuleRow("Teleport", nullptr, p))
    {
        NyxSliderFloat("TP height", &g_cfg.tpHeight, 0.f, 50.f, "%.0f st");
        NyxOptToggle("Face destination", &g_cfg.tpFace, p);
        ImGui::Spacing();
    }
}

// ---------------------------------------------------------------- utility --
// explorer state - lazy instance tree inside the utility window
static std::map<uintptr_t, std::vector<Instance>> g_exKids;
static std::unordered_set<uintptr_t> g_exExpanded;
static uintptr_t g_exSel = 0;

static void ExplorerNode(Instance in, int depth, const NyxPalette& p)
{
    auto it = g_exKids.find(in.addr);
    bool fetched = it != g_exKids.end();
    bool expanded = g_exExpanded.count(in.addr) != 0;
    bool hasKids = fetched && !it->second.empty();

    ImGui::PushID((int)(intptr_t)in.addr);
    if (depth) ImGui::Indent(depth * 14.f);
    if (fetched && !hasKids)
    {
        // leaf node: keep the text column aligned without a button
        ImGui::Dummy({ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() });
    }
    else if (expanded)
    {
        if (ImGui::SmallButton("-")) g_exExpanded.erase(in.addr);
    }
    else
    {
        if (ImGui::SmallButton("+"))
        {
            if (!fetched)
            {
                g_exKids[in.addr] = in.GetChildren();
                it = g_exKids.find(in.addr);
                hasKids = !it->second.empty();
            }
            if (hasKids) g_exExpanded.insert(in.addr);
        }
    }
    ImGui::SameLine();
    std::string nm = in.GetName();
    if (nm.empty()) nm = "?";
    char lbl[160];
    std::snprintf(lbl, sizeof(lbl), "%s  (%s)", nm.c_str(), in.GetClassName().c_str());
    if (ImGui::Selectable(lbl, g_exSel == in.addr))
        g_exSel = in.addr;
    if (depth) ImGui::Unindent(depth * 14.f);

    if (expanded && it != g_exKids.end())
    {
        // copy: the map can grow inside recursion (children fetched lazily)
        std::vector<Instance> kids = it->second;
        for (auto& c : kids) ExplorerNode(c, depth + 1, p);
    }
    ImGui::PopID();
}

static void CatUtility(const NyxPalette& p)
{
    if (NyxModuleRow("BedAlarm", &g_cfg.mxBedAlarm, p,
            { nullptr, nullptr, nullptr,
              "Marks your bed as the one closest to where you respawn." }))
    {
        NyxSliderFloat("Alarm radius##ba", &g_cfg.mxBedAlarmRadius, 5.f, 100.f, "%.0f st");
        ImGui::Spacing();
    }
    NyxModuleRow("PearlAlert", &g_cfg.mxPearlAlert, p,
        { nullptr, nullptr, nullptr, "Icon above enemies holding a telepearl.", false });
    NyxModuleRow("ShowAffects", &g_cfg.mxShowAffects, p,
        { nullptr, nullptr, nullptr, "Status-effect icons above enemies.", false });
    NyxModuleRow("RecallSpy", &g_cfg.mxRecallSpy, p,
        { nullptr, nullptr, nullptr, "'Recalling' label above recalling players.", false });
    NyxModuleRow("InventoryESP", &g_cfg.mxInventoryEsp, p,
        { nullptr, nullptr, nullptr, "Enemy armor + held item beside the box.", false });
    NyxModuleRow("Counter", &g_cfg.mxCounter, p,
        { nullptr, nullptr, nullptr, "Counts of scanned esp objects in a panel.", false });
    NyxModuleRow("BedDefense", &g_cfg.mxBedDefense, p,
        { nullptr, nullptr, nullptr, "Defense blocks + count above beds.", false });
    if (NyxModuleRow("CyclerNotify", &g_cfg.mxCyclerNotify, p,
            { nullptr, nullptr, nullptr, "Toast N sec before a gen drops." }))
    {
        NyxSliderFloat("Notify early##cy", &g_cfg.mxCyclerEarly, 0.5f, 10.f, "%.1f s");
        ImGui::Spacing();
    }

    if (NyxModuleRow("Spectate", nullptr, p))
    {
        const char* preview = "Off";
        if (g_cfg.mxSpectate >= 0 && g_cfg.mxSpectate < (int)g_players.size())
            preview = g_players[g_cfg.mxSpectate].name.c_str();
        if (ImGui::BeginCombo("##spect", preview))
        {
            if (ImGui::Selectable("Off", g_cfg.mxSpectate < 0)) g_cfg.mxSpectate = -1;
            for (int i = 0; i < (int)g_players.size() && i < 24; i++)
            {
                if (g_players[i].isNpc) continue;
                if (ImGui::Selectable(g_players[i].name.c_str(), g_cfg.mxSpectate == i))
                    g_cfg.mxSpectate = i;
            }
            ImGui::EndCombo();
        }
        if (!g_mem.IsAttached())
            ImGui::TextDisabled("attach to Roblox to list players");
        ImGui::Spacing();
    }

    NyxModuleRow("AutoCollect", &g_cfg.mxAutoCollect, p,
        { nullptr, nullptr, nullptr,
          "Presses E near metals / bees / stars.", false });

    if (NyxModuleRow("Explorer", nullptr, p,
            { nullptr, nullptr, nullptr, "Lazy instance tree of the datamodel." }))
    {
        float avail = ImGui::GetContentRegionAvail().x;
        float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (NyxButton("Refresh tree", { half, 24.f }))
        {
            g_exKids.clear(); g_exExpanded.clear(); g_exSel = 0;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!g_exSel);
        if (NyxButton("Teleport to selected", { half, 24.f }))
        {
            uintptr_t part = ResolveObjPart(g_exSel);
            if (part)
            {
                Vec3 pos = Instance::PartPosition(part);
                pos.y += g_cfg.tpHeight;
                if (g_cfg.tpFace)
                {
                    Vec3 lp = CachedLocalPos();
                    Rot9 rot = RotFaceDir({ pos.x - lp.x, 0.f, pos.z - lp.z });
                    WriteLocalTransform(pos, &rot);
                }
                else WriteLocalTransform(pos);
            }
        }
        ImGui::EndDisabled();
        auto& w = sdk::Get();
        if (w.dataModel)
        {
            ImGui::BeginChild("##expl", { 0.f, 170.f }, true);
            for (auto& svc : Instance(w.dataModel).GetChildren())
                ExplorerNode(svc, 0, p);
            ImGui::EndChild();
        }
        else ImGui::TextDisabled("attach first");
        ImGui::Spacing();
    }

    if (NyxModuleRow("AntiCheatScan", nullptr, p,
            { nullptr, nullptr, nullptr,
              "Heuristic scan for known anti-cheat module names." }))
    {
        if (NyxButton("Analyze anti-cheat", { 0.f, 26.f }))
        {
            // heuristic scan of workspace + datamodel roots for known
            // anti-cheat module names (adonis, hd admin ac, kronos etc.)
            static const char* acNames[] = {
                "anticheat", "anti-cheat", "adonis", "kronos", "sentinel",
                "vanguard", "ac_", "_ac", "guard", "watchdog"
            };
            int hits = 0;
            std::string found;
            auto& w = sdk::Get();
            uintptr_t roots[2] = { w.workspace, w.dataModel };
            for (uintptr_t r : roots)
            {
                if (!r) continue;
                for (auto& c : Instance(r).GetChildren())
                {
                    std::string cn = c.GetName();
                    for (auto& ch : cn) ch = (char)tolower((unsigned char)ch);
                    for (auto* n : acNames)
                        if (cn.find(n) != std::string::npos)
                        { hits++; found = c.GetName(); break; }
                }
            }
            if (hits) Notify(std::string("anti-cheat likely present: ") + found);
            else Notify("no known anti-cheat modules found");
        }
        ImGui::Spacing();
    }
}

// ---------------------------------------------------------------- players --
static void CatPlayers(const NyxPalette& p)
{
    if (NyxModuleRow("PlayerList", nullptr, p,
            { nullptr, nullptr, nullptr,
              "Mark to whitelist (combat skips) or blacklist (priority).",
              true, true }))
    {
        ImGui::TextDisabled("%zu tracked", g_players.size());
        if (g_players.empty())
            ImGui::TextDisabled("No players tracked - attach + focus Roblox first");
        else
        {
            ImGui::BeginChild("##plist", { 0.f, 200.f }, true);
            for (auto& pb : g_players)
            {
                ImGui::PushID((int)(intptr_t)(pb.playerAddr ? pb.playerAddr : pb.headAddr));
                bool wl = g_whitelist.count(pb.playerAddr) != 0;
                bool bl = g_blacklist.count(pb.playerAddr) != 0;
                ImVec4 nameCol = bl ? ImVec4(1.f, 0.35f, 0.35f, 1.f)
                             : wl ? ImVec4(0.4f, 0.9f, 0.5f, 1.f)
                             : pb.teammate ? ImVec4(0.5f, 0.8f, 0.6f, 1.f)
                             : ImVec4(0.95f, 0.95f, 1.f, 1.f);
                ImGui::PushStyleColor(ImGuiCol_Text, nameCol);
                ImGui::AlignTextToFramePadding();
                char label[96];
                std::snprintf(label, sizeof(label), "%s%s (%.0fm)", pb.name.c_str(),
                              pb.isNpc ? " [NPC]" : "", pb.dist);
                ImGui::TextUnformatted(label);
                ImGui::PopStyleColor();
                if (ImGui::SmallButton("TP")) TeleportToPlayer(pb.playerAddr);
                ImGui::SameLine();
                if (ImGui::SmallButton("Spec"))
                    g_spectateTarget = (g_spectateTarget == pb.playerAddr) ? 0 : pb.playerAddr;
                ImGui::SameLine();
                if (ImGui::SmallButton("Orbit"))
                    g_orbitTarget = (g_orbitTarget == pb.playerAddr) ? 0 : pb.playerAddr;
                ImGui::SameLine();
                if (ImGui::SmallButton("Hump"))
                    g_humpTarget = (g_humpTarget == pb.playerAddr) ? 0 : pb.playerAddr;
                ImGui::SameLine();
                if (ImGui::SmallButton("Head"))
                    g_headTopTarget = (g_headTopTarget == pb.playerAddr) ? 0 : pb.playerAddr;
                ImGui::SameLine();
                if (ImGui::SmallButton(wl ? "WL-" : "WL"))
                {
                    if (wl) g_whitelist.erase(pb.playerAddr); else g_whitelist.insert(pb.playerAddr);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(bl ? "BL-" : "BL"))
                {
                    if (bl) g_blacklist.erase(pb.playerAddr); else g_blacklist.insert(pb.playerAddr);
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        NyxSliderFloat("Orbit speed", &g_cfg.orbitSpeed, 0.5f, 20.f, "%.1f");
        ImGui::Spacing();
    }
}

static nyx::ui::Changelog s_changes{ .marker = config::Directory() / L"ui-changelog-seen.txt" };

// --------------------------------------------------------------- settings --
static void CatSettings(const NyxPalette& p)
{
    static char s_msg[160] = {};
    static double s_msgUntil = 0.0;
    static bool s_msgErr = false;
    auto setMsg = [](const char* m, bool err) {
        std::snprintf(s_msg, sizeof(s_msg), "%s", m);
        s_msgUntil = ImGui::GetTime() + 4.0;
        s_msgErr = err;
    };

    if (s_changes.visible)
    {
        s_changes.Draw(p, g_nyxFontBold);
        return;
    }

    if (NyxModuleRow("Menu", nullptr, p))
    {
        if (NyxButton("Floating panel menu")) { g_cfg.uiLayout = 1; g_nyxSearch[0] = 0; }
        if (NyxMatches("View changelog") && NyxButton("View changelog"))
        {
            g_nyxSearch[0] = 0;
            s_changes.Show();
        }
        NyxOptToggle("Animations", &g_cfg.uiAnimations, p);
        ImGui::BeginDisabled(!g_cfg.uiAnimations);
        NyxOptToggle("Fade animation", &g_cfg.uiFade, p);
        NyxOptToggle("Particles", &g_cfg.uiParticles, p);
        ImGui::EndDisabled();
        NyxOptToggle("Hide console", &g_cfg.mxHideConsole, p);
        NyxOptToggle("Menu at refresh rate", &g_cfg.mxMenuRefresh, p);
        {
            float fps = (float)g_cfg.mxOverlayFps;
            if (NyxSliderFloat("Overlay FPS##mx", &fps, 30.f, 500.f, "%.0f"))
                g_cfg.mxOverlayFps = (int)fps;
        }
        ImGui::TextDisabled("Frame cap while the menu is closed.");
        ImGui::Spacing();
    }

    if (NyxModuleRow("On-screen HUD", &g_cfg.hudEnabled, p,
            { nullptr, nullptr, nullptr,
              "Master switch for the watermark, lists, FOV circle and debug ray." }))
    {
        NyxOptToggle("Watermark (top-right)", &g_cfg.watermark, p);
        NyxOptToggle("Active module list (right edge)", &g_cfg.moduleList, p);
        NyxOptToggle("Show keybind list", &g_cfg.keybindList, p);
        ImGui::BeginDisabled(!g_cfg.keybindList);
        NyxOptToggle("Show active binds only", &g_cfg.keybindActiveOnly, p);
        NyxOptToggle("Lock position", &g_cfg.keybindLocked, p);
        if (NyxMatches("Reset panel position") && NyxButton("Reset panel position"))
            g_cfg.keybindX = g_cfg.keybindY = 0.f;
        if (!g_cfg.keybindLocked)
            ImGui::TextWrapped("Drag the Keybinds header, then click Lock. Save config to keep your layout.");
        ImGui::EndDisabled();
        ImGui::Spacing();
    }

    if (NyxModuleRow("Appearance", nullptr, p))
    {
        static const char* themeNames[] = {
            "Midnight", "Incognito", "Neon", "Light", "Vape", "Nyx", "Cherry", "Ocean", "Matcha", "Matcha V2", "VapeV4"
        };
        if (NyxMatches("Theme"))
        {
            ImGui::TextUnformatted("Theme");
            float avail = ImGui::GetContentRegionAvail().x;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            float minimum = 1.f;
            for (auto name : themeNames)
                minimum = std::max(minimum, ImGui::CalcTextSize(name).x + 2 * ImGui::GetStyle().FramePadding.x);
            const int columns = std::clamp(int((avail + gap) / (minimum + gap)), 1, 2);
            float bw = (avail - gap * (columns - 1)) / columns;
            for (int i = 0; i < IM_ARRAYSIZE(themeNames); ++i)
            {
                NyxPalette tp = GetPalette(i);
                ImGui::PushStyleColor(ImGuiCol_Button, tp.bg2);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tp.headerHov);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, tp.headerHov);
                ImGui::PushStyleColor(ImGuiCol_Text, tp.text);
                ImGui::PushID(i);
                if (ImGui::Button(themeNames[i], { bw, 26.f }))
                {
                    g_cfg.uiTheme = i;
                    config::Save();
                }
                ImGui::PopID();
                ImGui::PopStyleColor(4);
                if (g_cfg.uiTheme == i)
                {
                    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRect(mn, mx,
                        ImGui::ColorConvertFloat4ToU32(p.accent), 5.f, 0, 2.f);
                }
                if ((i + 1) % columns && i + 1 < IM_ARRAYSIZE(themeNames)) ImGui::SameLine();
            }
        }
        if (NyxMatches("Interface colors")) nyx::ui::EditColors(p, g_cfg.uiColors);
        NyxSliderFloat("Opacity", &g_cfg.uiOpacity, 0.55f, 1.f, "%.2f");
        NyxSliderFloat("Scale##ui", &g_cfg.uiScale, 0.85f, 1.3f, "%.2f");
        NyxOptToggle("Custom accent", &g_cfg.accentOverride, p);
        ImGui::BeginDisabled(!g_cfg.accentOverride);
        {
            float labelW = NyxLabelW("Accent color");
            NyxRowLabel("Accent color", labelW);
            ImGui::ColorEdit3("##accent", g_cfg.accent,
                ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset##acc"))
            {
                NyxPalette def = GetPalette(g_cfg.uiTheme);
                g_cfg.accent[0] = def.accent.x;
                g_cfg.accent[1] = def.accent.y;
                g_cfg.accent[2] = def.accent.z;
            }
        }
        ImGui::EndDisabled();
        ImGui::Spacing();
    }

    if (NyxModuleRow("Interface", nullptr, p))
    {
        if (NyxOptToggle("Streamproof", &g_cfg.streamproof, p))
            g_overlay.ApplyStreamproof();
        NyxOptToggle("Bedwars only (gate combat)", &g_cfg.bedwarsOnly, p);
        if (NyxKeyRow("Menu key", "cfg_menu", &g_cfg.menuKey, VkName, p)) config::Save();
        ImGui::TextDisabled("INSERT still toggles this menu");
        ImGui::Spacing();
    }

#ifndef NYX_EXTERNAL_ONLY
    if (NyxModuleRow("Hybrid", &g_cfg.mxHybrid, p,
            { nullptr, nullptr, hybrid::Active() ? "ACTIVE" : nullptr,
              "Maps NyxInternal.dll into Roblox (manual map)." }))
    {
        ImGui::TextDisabled("%s", hybrid::Active() ? "payload: ACTIVE" :
            (g_cfg.mxHybrid ? "payload: waiting for attach..." : "payload: not running"));
        {
            // hybrid-dependent: disabled + auto-forced-off unless the payload is
            // live (min.exe gates its hybrid features the same way)
            bool hyb = HybridReady();
            ImGui::BeginDisabled(!hyb);
            bool hw = g_cfg.mxHybridWrites;
            if (NyxOptToggle("In-process writes##hyb", &hw, p)) { g_cfg.mxHybridWrites = hw; config::Save(); }
            ImGui::EndDisabled();
            ImGui::TextDisabled(hyb ? "(Hybrid) hitbox writes run inside the game process."
                                    : "(Hybrid) requires Hybrid mode + live payload.");
        }
        ImGui::Spacing();
    }

#endif
    if (NyxModuleRow("Save / Load", nullptr, p))
    {
        ImGui::TextDisabled("Profiles are stored in the config folder beside the app.");
        {
            float avail = ImGui::GetContentRegionAvail().x;
            float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            if (NyxButton("Save config", { half, 28.f }))
            {
                bool ok = config::Save();
                setMsg(ok ? "Saved config\\nyx.cfg" : "Save failed", !ok);
            }
            ImGui::SameLine();
            if (NyxButton("Load config", { half, 28.f }))
            {
                bool ok = config::Load();
                setMsg(ok ? "Loaded config\\nyx.cfg" : "Config not found - settings kept", !ok);
            }
        }
        static char cfgName[64] = "default";
        ImGui::InputTextWithHint("##cfgname", "Config name...", cfgName, sizeof(cfgName));
        auto sanitize = [](const char* in, char* out, size_t outSz) {
            size_t n = 0;
            for (const char* s = in; *s && n + 1 < outSz; ++s)
            {
                char c = *s;
                bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '_' || c == '-';
                if (ok) out[n++] = c;
                if (n >= 24) break;
            }
            out[n] = '\0';
            if (n == 0) std::snprintf(out, outSz, "default");
        };
        {
            float avail = ImGui::GetContentRegionAvail().x;
            float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            if (NyxButton("Save named", { half, 28.f }))
            {
                char clean[32]; sanitize(cfgName, clean, sizeof(clean));
                bool ok = config::Save(config::ProfilePath(clean));
                setMsg(ok ? "Saved named config" : "Save failed", !ok);
            }
            ImGui::SameLine();
            if (NyxButton("Load named", { half, 28.f }))
            {
                char clean[32]; sanitize(cfgName, clean, sizeof(clean));
                bool ok = config::Load(config::ProfilePath(clean));
                setMsg(ok ? "Loaded named config" : "Named config not found - settings kept", !ok);
            }
        }
        {
            // auto-load: the named config loads automatically at boot
            float avail = ImGui::GetContentRegionAvail().x;
            float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            if (NyxButton("Set as auto-load", { half, 28.f }))
            {
                char clean[32]; sanitize(cfgName, clean, sizeof(clean));
                g_cfg.autoload = clean;
                config::Save();
                setMsg("Auto-load set", false);
            }
            ImGui::SameLine();
            if (NyxButton("Clear auto-load", { half, 28.f }))
            {
                g_cfg.autoload.clear();
                config::Save();
                setMsg("Auto-load cleared", false);
            }
            if (!g_cfg.autoload.empty())
                ImGui::TextDisabled("auto-load: %s", g_cfg.autoload.c_str());
        }
        ImGui::Spacing();
    }

    if (NyxModuleRow("Existing configs", nullptr, p))
    {
        std::vector<std::string> files;
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator(config::Directory(), ec))
        {
            if (e.is_regular_file() && e.path().extension() == ".cfg")
                files.push_back(e.path().filename().string());
        }
        std::sort(files.begin(), files.end());
        if (files.empty())
            ImGui::TextDisabled("No saved configs yet");
        static std::string s_armedDelete;
        for (auto& fn : files)
        {
            ImGui::PushID(fn.c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(fn.c_str());
            float avail = ImGui::GetContentRegionAvail().x;
            float delW = 40.f, loadW = 46.f;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - delW - ImGui::GetStyle().ItemSpacing.x - loadW - ImGui::GetStyle().ItemSpacing.x);
            const auto pth = config::Directory() / fn;
            if (NyxButton("Load", { loadW, 22.f }))
            {
                bool ok = config::Load(pth);
                setMsg(ok ? "Loaded config" : "Load failed - settings kept", !ok);
            }
            ImGui::SameLine();
            bool armed = (s_armedDelete == fn);
            if (NyxButton(armed ? "Sure?" : "Del", { delW, 22.f }, armed, &p))
            {
                if (!armed) { s_armedDelete = fn; }
                else
                {
                    std::error_code rec;
                    bool removed = std::filesystem::remove(pth, rec);
                    s_armedDelete.clear();
                    setMsg(removed ? "Config deleted" : "Delete failed", !removed);
                }
            }
            ImGui::PopID();
        }
        if (ImGui::GetTime() < s_msgUntil)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, s_msgErr
                ? ImGui::ColorConvertFloat4ToU32(p.red)
                : ImGui::ColorConvertFloat4ToU32(p.green));
            ImGui::TextUnformatted(s_msg);
            ImGui::PopStyleColor();
        }
        ImGui::Spacing();
    }

    if (NyxModuleRow("Keybinds", nullptr, p))
    {
        if (NyxKeyRow("Aimbot", "binds_aim", &g_cfg.aimbotKey, VkName, p)) config::Save();
        NyxCombo("Aimbot mode##binds_aimmode", &g_cfg.aimbotMode, kActModes, 3);
        if (NyxKeyRow("Killaura", "binds_ka", &g_cfg.killauraKey, VkName, p)) config::Save();
        NyxCombo("Killaura mode##binds_kamode", &g_cfg.killauraMode, kActModes, 3);
        if (NyxKeyRow("Hitbox", "binds_hbx", &g_cfg.hitboxKey, VkName, p)) config::Save();
        NyxCombo("Hitbox mode##binds_hbxmode", &g_cfg.hitboxMode, kActModes, 3);
        if (NyxKeyRow("Fly", "binds_fly", &g_cfg.flyKey, VkName, p)) config::Save();
        if (NyxKeyRow("Spin", "binds_spin", &g_cfg.spinKey, VkName, p)) config::Save();
        if (NyxKeyRow("Noclip", "binds_nc", &g_cfg.noclipKey, VkName, p)) config::Save();
        if (NyxKeyRow("Inf jump", "binds_ij", &g_cfg.infJumpKey, VkName, p)) config::Save();
        if (NyxKeyRow("Float", "binds_fl", &g_cfg.floatKey, VkName, p)) config::Save();
        if (NyxKeyRow("High TP", "binds_htp", &g_cfg.highTpKey, VkName, p)) config::Save();
        if (NyxKeyRow("Mass TP", "binds_mtp", &g_cfg.massTpKey, VkName, p)) config::Save();
        if (NyxKeyRow("Freecam", "binds_fc", &g_cfg.mxFreecamKey, VkName, p)) config::Save();
        if (NyxKeyRow("Menu key", "binds_menu", &g_cfg.menuKey, VkName, p)) config::Save();
        ImGui::TextDisabled("Click a bind, then press a key. Esc cancels, Del clears.");

        const struct { const char* name; int vk; } binds[] = {
            { "Aimbot", g_cfg.aimbotKey }, { "Killaura", g_cfg.killauraKey },
            { "Hitbox", g_cfg.hitboxKey }, { "Fly", g_cfg.flyKey },
            { "Spin", g_cfg.spinKey }, { "Menu", g_cfg.menuKey },
            { "Noclip", g_cfg.noclipKey }, { "InfJump", g_cfg.infJumpKey },
            { "Float", g_cfg.floatKey }, { "HighTP", g_cfg.highTpKey },
            { "MassTP", g_cfg.massTpKey }, { "Freecam", g_cfg.mxFreecamKey },
        };
        for (int i = 0; i < 12; ++i)
        {
            if (binds[i].vk == 0) continue;
            for (int j = i + 1; j < 12; ++j)
            {
                if (binds[j].vk == binds[i].vk)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, p.red);
                    ImGui::Text("%s and %s share key [%s]", binds[i].name, binds[j].name, VkName(binds[i].vk));
                    ImGui::PopStyleColor();
                }
            }
        }
        ImGui::Spacing();
    }

    if (NyxModuleRow("Status", nullptr, p))
    {
        ImGui::TextDisabled("PID %lu   placeId %llu   gameId %llu", g_mem.pid,
                            (unsigned long long)g_lastPlaceId, (unsigned long long)g_lastGameId);
        ImGui::TextDisabled("Offsets: %s",
            offsets::Ready() ? offsets::ClientVersion().c_str() : "fetching...");
        ImGui::TextDisabled("BedWars: %s",
            g_isBedWars == 1 ? "yes" : (g_isBedWars == 0 ? "NO" : "unknown"));
        ImGui::TextDisabled("Players cached: %zu   ESP targets: %zu", g_cache.size(), g_players.size());
        ImGui::TextDisabled("NYX v%s  |  ImGui %s", NYX_VERSION, IMGUI_VERSION);
        ImGui::Spacing();
    }

    if (NyxModuleRow("Danger zone", nullptr, p))
    {
        static bool s_armedReset = false;
        static bool s_armedDestroy = false;
        static bool s_armedKill = false;
        if (NyxButton(s_armedReset ? "Click again to reset" : "Reset settings",
                      { 0.f, 26.f }, s_armedReset, &p))
        {
            if (!s_armedReset) { s_armedReset = true; s_armedDestroy = false; s_armedKill = false; }
            else
            {
                bool vis = g_cfg.menuVisible;
                g_cfg = Settings{};
                g_cfg.menuVisible = vis;
                g_overlay.ApplyStreamproof();
                config::Save();
                s_armedReset = false;
                setMsg("Settings reset to defaults", false);
            }
        }
        if (NyxButton(s_armedDestroy ? "Click again to unload" : "Destroy / Unload",
                      { 0.f, 26.f }, true, &p))
        {
            if (!s_armedDestroy) { s_armedDestroy = true; s_armedReset = false; s_armedKill = false; }
            else g_running = false;
        }
        if (NyxButton(s_armedKill ? "Click again to kill Roblox" : "Kill Roblox",
                      { 0.f, 26.f }, true, &p))
        {
            if (!s_armedKill) { s_armedKill = true; s_armedReset = false; s_armedDestroy = false; }
            else
            {
                s_armedKill = false;
                if (g_mem.pid)
                {
                    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, g_mem.pid);
                    if (h)
                    {
                        TerminateProcess(h, 0);
                        CloseHandle(h);
                        Notify("roblox terminated");
                    }
                }
            }
        }
        ImGui::Spacing();
    }
}

// ------------------------------------------------------------------- dock --
static void CatContent(int i, const NyxPalette& p)
{
    switch (i)
    {
    case 0: CatCombat(p); break;
    case 1: CatBlatant(p); break;
    case 2: CatRender(p); break;
    case 3: CatWorld(p); break;
    case 4: CatUtility(p); break;
    case 5: CatPlayers(p); break;
    case 6: CatSettings(p); break;
    }
}

static void DrawMinDock(const NyxPalette& p)
{
    const float lh = ImGui::GetTextLineHeight();
    static bool s_dockPosed = false;
    if (!s_dockPosed)
    {
        s_dockPosed = true;
        ImGui::SetNextWindowPos({ 10.f, 60.f }, ImGuiCond_Always);
    }
    ImGui::SetNextWindowSizeConstraints({ 148.f, 0.f }, { 148.f, (float)g_height - 20.f });
    ImGui::SetNextWindowBgAlpha(g_cfg.uiOpacity);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8.f, 8.f });
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::Begin("##nyx_dock", nullptr, wf);
    ImGui::PopStyleVar();
    ImVec2 wp = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // drag zone: the title strip
    {
        ImGui::SetCursorScreenPos(wp);
        ImGui::InvisibleButton("##dockdrag", { 148.f, lh + 8.f });
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            ImGui::SetWindowPos({ wp.x + d.x, wp.y + d.y });
        }
        ImGui::SetCursorScreenPos({ wp.x + 2.f, wp.y + 4.f });
    }

    // title row: brand + settings gear
    {
        if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
        ImGui::TextUnformatted("Nyx External");
        if (g_nyxFontBold) ImGui::PopFont();
        ImGui::SameLine();
        ImGui::SetCursorPosX(148.f - 24.f);
        bool gearSel = s_catOpen[kNumCats - 1];
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, gearSel
            ? p.text : ImVec4(p.textDim.x, p.textDim.y, p.textDim.z, 1.f));
        if (ImGui::SmallButton("*##gear"))
            s_catOpen[kNumCats - 1] = !s_catOpen[kNumCats - 1];
        ImGui::PopStyleColor(2);
    }

    // search
    {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 6.f, 4.f });
        ImGui::PushStyleColor(ImGuiCol_FrameBg, { 0.f, 0.f, 0.f, 0.35f });
        ImGui::SetNextItemWidth(-1.f);
        if (ImGui::InputTextWithHint("##search", "Search...", g_nyxSearch, sizeof(g_nyxSearch)))
            s_changes.Dismiss();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    // category rows: icon square + name; an open window shows an accent edge
    const ImU32 catCols[kNumCats] = {
        IM_COL32(0xE8, 0x5D, 0x75, 255),   // Combat   (red)
        IM_COL32(0xE8, 0x8A, 0x3A, 255),   // Blatant  (orange)
        IM_COL32(0x4F, 0xA8, 0xE8, 255),   // Render   (blue)
        IM_COL32(0x9A, 0x6D, 0xE8, 255),   // World    (purple)
        IM_COL32(0x8A, 0xC3, 0x5A, 255),   // Utility  (lime)
        IM_COL32(0xE8, 0xC4, 0x4F, 255),   // Players  (gold)
        IM_COL32(0xB8, 0xB8, 0xB8, 255),   // Settings (grey)
    };
    const float catH = lh + 10.f;
    for (int i = 0; i < kNumCats; ++i)
    {
        ImVec2 bp = ImGui::GetCursorScreenPos();
        ImVec2 bsz{ 132.f, catH };
        char id[32]; std::snprintf(id, sizeof(id), "##cat%d", i);
        bool clicked = ImGui::InvisibleButton(id, bsz);
        bool hov = ImGui::IsItemHovered();
        if (clicked) { s_changes.Dismiss(); s_catOpen[i] = !s_catOpen[i]; }

        if (s_catOpen[i])
        {
            dl->AddRectFilled(bp, { bp.x + bsz.x, bp.y + bsz.y },
                IM_COL32(255, 255, 255, 14), 3.f);
            dl->AddRectFilled(bp, { bp.x + 2.5f, bp.y + bsz.y }, MinRowOn(), 0.f);
        }
        else if (hov)
        {
            dl->AddRectFilled(bp, { bp.x + bsz.x, bp.y + bsz.y },
                IM_COL32(255, 255, 255, 10), 3.f);
        }
        float isz = lh - 2.f;
        float iy = bp.y + (bsz.y - isz) * 0.5f;
        dl->AddRectFilled({ bp.x + 4.f, iy }, { bp.x + 4.f + isz, iy + isz }, catCols[i], 3.f);
        ImU32 nameC = ImGui::ColorConvertFloat4ToU32(
            s_catOpen[i] || hov ? p.text : p.textDim);
        dl->AddText({ bp.x + 4.f + isz + 7.f, bp.y + (bsz.y - lh) * 0.5f }, nameC, kCats[i]);
        ImGui::Dummy({ bsz.x, 1.f });
    }

    // footer: attach status (min.exe status language)
    ImGui::Spacing();
    {
        const char* state;
        bool ok;
        if (!g_mem.IsAttached())          { state = "Waiting for Roblox...";       ok = false; }
        else if (!g_mem.Alive())          { state = "Roblox closed -- reattach..."; ok = false; }
        else if (!sdk::Get().dataModel)   { state = "Attached - waiting for game";  ok = false; }
        else                              { state = "Attached.";                    ok = true;  }
        ImU32 dot = ImGui::ColorConvertFloat4ToU32(ok ? p.green : p.red);
        ImVec2 fp = ImGui::GetCursorScreenPos();
        dl->AddCircleFilled({ fp.x + 6.f, fp.y + lh * 0.5f }, 3.5f, dot);
        dl->AddText({ fp.x + 14.f, fp.y },
                    ImGui::ColorConvertFloat4ToU32(p.textDim), state);
        ImGui::Dummy({ 0.f, lh + 2.f });
        ImGui::TextDisabled("%.0f FPS | %s", ImGui::GetIO().Framerate,
            offsets::Ready() ? offsets::ClientVersion().c_str() : "offsets: fetching");
    }
    ImGui::End();
}

// ------------------------------------------------------------------- menu --
static void DrawMenu(const NyxPalette& p)
{
    static nyx::ui::Fade fade;
    const bool open = g_cfg.menuVisible;
    const float alpha = fade.Step(open, g_cfg.uiAnimations && g_cfg.uiFade, ImGui::GetIO().DeltaTime);
    static float s_lastLogA = -1.f;
    if ((alpha > 0.f) != (s_lastLogA > 0.f) || (open && s_lastLogA < 0.f))
        Log("[nyx] menu draw open=%d alpha=%.3f", (int)open, alpha);
    s_lastLogA = alpha;
    if (alpha <= 0.f) return;
    if (g_cfg.uiLayout == 1)
    {
        auto& live = nyx::minui::live;
        live.connected = g_mem.IsAttached() && sdk::Get().localPlayer;
        live.reason = g_kaWhy.c_str();
        live.clicks = &g_kaStats;
        live.players.clear();
        for (const auto& player : g_players) live.players.push_back(player.name);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        if (!open) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
        nyx::minui::Draw();
        if (!open) ImGui::PopItemFlag();
        ImGui::PopStyleVar();
        return;
    }
    if (open) s_changes.OnOpen();

    const bool searching = NyxSearchActive();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    if (!open) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);

    DrawMinDock(p);

    const float lh = ImGui::GetTextLineHeight();
    const float headH = lh + 10.f;
    for (int i = 0; i < kNumCats; ++i)
    {
        if (!s_catOpen[i] && !searching) continue;
        if (!s_catPosed[i])
        {
            s_catPosed[i] = true;
            ImGui::SetNextWindowPos({ 168.f + i * 192.f, 84.f }, ImGuiCond_Always);
        }
        ImGui::SetNextWindowSizeConstraints({ 182.f, headH },
            { 250.f, (float)g_height - 24.f });
        ImGui::SetNextWindowBgAlpha(g_cfg.uiOpacity);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 4.f, 4.f });
        char wname[64];
        std::snprintf(wname, sizeof(wname), "##nyxcat_%s", kCats[i]);
        ImGui::Begin(wname, nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_AlwaysAutoResize |
            (open ? 0 : ImGuiWindowFlags_NoInputs));
        ImGui::PopStyleVar();
        ImVec2 wp = ImGui::GetWindowPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // header: drag strip + colored icon square + name + close X
        {
            ImGui::SetCursorScreenPos(wp);
            ImGui::InvisibleButton("##catdrag", { 182.f, headH });
            bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
            {
                ImVec2 d = ImGui::GetIO().MouseDelta;
                ImGui::SetWindowPos({ wp.x + d.x, wp.y + d.y });
            }
            const ImU32 catCols[kNumCats] = {
                IM_COL32(0xE8, 0x5D, 0x75, 255), IM_COL32(0xE8, 0x8A, 0x3A, 255),
                IM_COL32(0x4F, 0xA8, 0xE8, 255), IM_COL32(0x9A, 0x6D, 0xE8, 255),
                IM_COL32(0x8A, 0xC3, 0x5A, 255), IM_COL32(0xE8, 0xC4, 0x4F, 255),
                IM_COL32(0xB8, 0xB8, 0xB8, 255),
            };
            float isz = lh - 2.f;
            float iy = wp.y + 4.f + (headH - 8.f - isz) * 0.5f;
            dl->AddRectFilled({ wp.x + 6.f, iy }, { wp.x + 6.f + isz, iy + isz },
                              catCols[i], 3.f);
            ImU32 tc = ImGui::ColorConvertFloat4ToU32(hov ? p.text : p.textDim);
            if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
            dl->AddText({ wp.x + 6.f + isz + 7.f, wp.y + 4.f + (headH - 8.f - lh) * 0.5f },
                        tc, kCats[i]);
            if (g_nyxFontBold) ImGui::PopFont();
            ImGui::SetCursorScreenPos({ wp.x + 158.f, wp.y + 5.f });
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.62f, 0.66f, 1.f));
            if (ImGui::SmallButton("x##catx")) s_catOpen[i] = false;
            ImGui::PopStyleColor(2);
            dl->AddLine({ wp.x + 4.f, wp.y + headH }, { wp.x + 182.f, wp.y + headH },
                        IM_COL32(255, 255, 255, 18), 1.f);
            ImGui::SetCursorScreenPos({ wp.x + 4.f, wp.y + headH + 2.f });
        }

        std::snprintf(g_nyxSection, sizeof(g_nyxSection), "%s", kCats[i]);
        CatContent(i, p);
        ImGui::End();
    }

    if (!open) ImGui::PopItemFlag();
    ImGui::PopStyleVar();
}

// ------------------------------------------------------------- dx11 host --
static void ReleaseDeviceResources()
{
    if (g_overlay.rtv) { g_overlay.rtv->Release(); g_overlay.rtv = nullptr; }
    if (g_overlay.swapChain) { g_overlay.swapChain->Release(); g_overlay.swapChain = nullptr; }
    if (g_overlay.ctx) { g_overlay.ctx->Release(); g_overlay.ctx = nullptr; }
    if (g_overlay.device) { g_overlay.device->Release(); g_overlay.device = nullptr; }
}

static bool RecreateBackBuffer()
{
    if (!g_overlay.device || !g_overlay.swapChain) return false;
    if (g_overlay.rtv) { g_overlay.rtv->Release(); g_overlay.rtv = nullptr; }
    ID3D11Texture2D* back = nullptr;
    HRESULT hr = g_overlay.swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (FAILED(hr) || !back)
    {
        Log("[nyx] swapchain backbuffer failed hr=0x%lx", (unsigned long)hr);
        return false;
    }
    hr = g_overlay.device->CreateRenderTargetView(back, nullptr, &g_overlay.rtv);
    back->Release();
    if (FAILED(hr) || !g_overlay.rtv)
    {
        Log("[nyx] render target create failed hr=0x%lx", (unsigned long)hr);
        return false;
    }
    return true;
}

static LRESULT WINAPI WndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return true;
    switch (msg)
    {
    case WM_DESTROY: g_running = false; PostQuitMessage(0); return 0;
    case WM_SIZE:
        if (g_overlay.device && g_overlay.swapChain && w != SIZE_MINIMIZED && LOWORD(l) && HIWORD(l))
        {
            g_width = LOWORD(l);
            g_height = HIWORD(l);
            if (g_overlay.rtv) { g_overlay.rtv->Release(); g_overlay.rtv = nullptr; }
            HRESULT hr = g_overlay.swapChain->ResizeBuffers(0, g_width, g_height, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(hr) || !RecreateBackBuffer())
            {
                Log("[nyx] resize failed hr=0x%lx size=%ux%u", (unsigned long)hr, g_width, g_height);
                g_running = false;
            }
        }
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

bool Overlay::Create(HINSTANCE inst)
{
    srand((unsigned)GetTickCount() ^ GetCurrentProcessId());
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    g_width = sw; g_height = sh;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"AppOverlayWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        Log("[nyx] window class registration failed err=%lu", GetLastError());
        return false;
    }

    hwnd = CreateWindowExW(
        WS_EX_LAYERED | nyx::ui::passiveStyles | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        wc.lpszClassName, L"", WS_POPUP,
        0, 0, sw, sh, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;

    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    MARGINS m{ -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &m);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    ApplyStreamproof();

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = sw; sd.BufferDesc.Height = sh;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd, &swapChain, &device, &fl, &ctx);
    if (FAILED(hr))
    {
        Log("[nyx] d3d11 device/swapchain failed hr=0x%lx", (unsigned long)hr);
        DestroyWindow(hwnd);
        hwnd = nullptr;
        ReleaseDeviceResources();
        return false;
    }
    if (!RecreateBackBuffer())
    {
        DestroyWindow(hwnd);
        hwnd = nullptr;
        ReleaseDeviceResources();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    {
        ImGuiIO& io0 = ImGui::GetIO();
        ImFont* mainFont = io0.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.0f);
        if (!mainFont) io0.Fonts->AddFontDefault();
        else nyx::minui::menuFont = io0.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 19.0f);
        g_nyxFontBold = io0.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 16.0f);
        io0.Fonts->Build();
    }
    ApplyNyxTheme(CurrentPalette());
    if (!ImGui_ImplWin32_Init(hwnd))
    {
        Log("[nyx] imgui win32 init failed");
        ImGui::DestroyContext();
        DestroyWindow(hwnd);
        hwnd = nullptr;
        ReleaseDeviceResources();
        return false;
    }
    if (!ImGui_ImplDX11_Init(device, ctx))
    {
        Log("[nyx] imgui dx11 init failed");
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        DestroyWindow(hwnd);
        hwnd = nullptr;
        ReleaseDeviceResources();
        return false;
    }
    return true;
}

void Overlay::ApplyStreamproof()
{
    if (!hwnd) return;
    BOOL ok = g_cfg.streamproof
        ? SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)
        : SetWindowDisplayAffinity(hwnd, WDA_NONE);
    static bool logged = false;
    if (!logged)
    {
        logged = true;
        Log("[nyx] streamproof=%d affinity_ok=%d err=%lu", (int)g_cfg.streamproof, (int)ok, GetLastError());
    }
}

void Overlay::SetMenuVisible(bool visible)
{
    static nyx::ui::MenuInput input;
    if (input.SetOpen(hwnd, visible))
        g_cfg.menuVisible = visible;
    else
        Log("[nyx] menu input change failed (error %lu)", GetLastError());
    Log("[nyx] SetMenuVisible -> %d", (int)g_cfg.menuVisible);
}

void Overlay::Run()
{
    Log("[nyx] === v%s starting ===", NYX_VERSION);
    // boot auto-load: the config named in the settings tab loads once
    if (!g_cfg.autoload.empty())
    {
        const auto name = g_cfg.autoload;
        if (config::Load(config::ProfilePath(name)))
        {
            g_cfg.autoload = name;
            Log("[nyx] auto-loaded config '%s'", name.c_str());
        }
    }
    // cold boot shows the menu instead of an invisible overlay - otherwise a
    // fresh launch looks like the app opened but does nothing
    SetMenuVisible(true);

    MSG msg;
    while (g_running)
    {
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg); DispatchMessage(&msg);
            if (msg.message == WM_QUIT) { g_running = false; break; }
        }
        if (!g_running) break;
        if (key_down(VK_END)) { g_running = false; break; }
        if (g_nyxUpdatePending)
        {
            Log("[nyx] update staged - exiting for swap");
            g_running = false; break;
        }

        // frame dt for aimbot smoothing/shake
        {
            static LARGE_INTEGER prev{};
            LARGE_INTEGER now, freq;
            QueryPerformanceCounter(&now);
            QueryPerformanceFrequency(&freq);
            if (prev.QuadPart == 0) prev = now;
            g_frameDt = (float)((now.QuadPart - prev.QuadPart) / (double)freq.QuadPart);
            prev = now;
            g_shakeTimer += g_frameDt;
        }

        static DWORD lastAffinity = 0;
        if (g_cfg.streamproof && GetTickCount() - lastAffinity > 2000)
        {
            lastAffinity = GetTickCount();
            SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
        }

        // minexe 'Hide console' - resets to visible every launch
        {
            static bool consoleHidden = false;
            if (g_cfg.mxHideConsole != consoleHidden)
            {
                consoleHidden = g_cfg.mxHideConsole;
                if (HWND cw = GetConsoleWindow())
                    ShowWindow(cw, consoleHidden ? SW_HIDE : SW_SHOW);
            }
        }

#ifndef NYX_EXTERNAL_ONLY
        // minexe 'Hybrid Mode': keep the in-process payload injected while
        // enabled; Active() watches its heartbeat on the shared channel
        {
            static DWORD hybridAt = 0;
            static bool hybridSeen = false, hybridLost = false;
            if (g_cfg.mxHybrid && g_mem.IsAttached() && !hybrid::Active() &&
                GetTickCount() - hybridAt > 8000)
            {
                hybridAt = GetTickCount();
                if (hybrid::Inject())
                    Log("[nyx] hybrid payload mapped");
            }
            bool hyb = hybrid::Active();
            if (hyb && !hybridSeen)
            {
                hybridSeen = true; hybridLost = false;
                Notify("hybrid mode active");
            }
            if (!hyb && hybridSeen) { hybridSeen = false; hybridLost = true; }
            // mode toggled off: close our end of the channel (the payload
            // stays resident - a manual map can't be unmapped from outside)
            if (!g_cfg.mxHybrid && g_mem.IsAttached()) hybrid::Detach();

            // dependents die with the mode: mxHybridWrites can't run without
            // a live payload, so force it off (config + runtime) the moment
            // Hybrid drops - whether user-toggled or the payload died.
            if (!hyb && g_cfg.mxHybridWrites)
            {
                g_cfg.mxHybridWrites = false;
                config::Save();
                Log("[nyx] hybrid writes disabled (payload %s)",
                    g_cfg.mxHybrid ? "heartbeat lost" : "mode toggled off");
                if (hybridLost) { Notify("hybrid lost - in-process writes off"); hybridLost = false; }
            }
        }

#endif
        bool focused = GameFocused();

        bool justRebound = g_nyxJustRebound;
        g_nyxJustRebound = false;
        static bool prevMenuKey = false, prevIns = false;
        // menu toggle needs focus only while attached - with no Roblox the
        // menu opens anywhere so settings can be configured before launching
        bool menuFocus = focused || !g_mem.IsAttached();
        bool menuKey = menuFocus && key_down(g_cfg.menuKey);
        bool insKey = menuFocus && key_down(VK_INSERT);
        if (!justRebound && ((menuKey && !prevMenuKey) || (insKey && !prevIns)))
            SetMenuVisible(!g_cfg.menuVisible);
        prevMenuKey = menuKey; prevIns = insKey;

        // offsets fetch on its own cadence (attach can invalidate via hint);
        // the HTTP chain runs on a worker so a slow host can't freeze frames
        static DWORD lastFetch = 0;
        static bool fetchWasReady = false;
        if (!offsets::Ready() && GetTickCount() - lastFetch > 15000)
        {
            lastFetch = GetTickCount();
            offsets::FetchAsync();
        }
        if (offsets::Ready() != fetchWasReady)
        {
            fetchWasReady = offsets::Ready();
            if (fetchWasReady)
                Log("[nyx] offsets ready: %s", offsets::ClientVersion().c_str());
        }

        // auto-attach
        static DWORD lastTry = 0;
        if (!g_mem.IsAttached() && GetTickCount() - lastTry > 1000)
        {
            lastTry = GetTickCount();
            g_resolveFailSince = 0;
            if (g_mem.Attach(L"RobloxPlayerBeta.exe") || g_mem.Attach(L"RobloxPlayer.exe"))
            {
                Log("[nyx] attached pid=%lu base=0x%llx", g_mem.pid, (unsigned long long)g_mem.base);
                std::string ips;
                for (wchar_t c : g_mem.imagePath) ips += c < 128 ? (char)c : '?';
                std::smatch vm;
                static const std::regex vre(R"rx(version-[0-9a-fA-F]+)rx");
                if (std::regex_search(ips, vm, vre))
                {
                    offsets::SetClientVersionHint(vm[0].str());
                    Log("[nyx] client build %s", vm[0].str().c_str());
                }
                if (!offsets::Ready()) offsets::FetchAsync();
                bool r = sdk::Resolve();
                auto& w = sdk::Get();
                Log("[nyx] resolve=%d stage=%d fdm=0x%llx dm=0x%llx ws=0x%llx pl=0x%llx lp=0x%llx cam=0x%llx offsets=%s",
                    (int)r, sdk::ResolveStage(), (unsigned long long)sdk::LastFdm(),
                    (unsigned long long)w.dataModel, (unsigned long long)w.workspace,
                    (unsigned long long)w.players, (unsigned long long)w.localPlayer,
                    (unsigned long long)w.camera, offsets::ClientVersion().c_str());
            }
            else Log("[nyx] attach attempt failed: %s", g_mem.AttachDiag());
        }
        else if (g_mem.IsAttached())
        {
            // dead/zombie process: drop the handle so the next tick picks a
            // live instance instead of reading zeros forever
            if (!g_mem.Alive())
            {
                Log("[nyx] attached process exited - re-attaching");
                g_mem.Detach();
                continue;
            }

            static DWORD lastResolve = 0;
            if (GetTickCount() - lastResolve > 1500)
            {
                lastResolve = GetTickCount();
                if (sdk::Resolve())
                {
                    if (g_resolveFailSince)
                    {
                        g_resolveFailSince = 0;
                        Log("[nyx] resolve recovered");
                    }
                }
                else
                {
                    // the old failure mode: attached fine but every read is
                    // null - say so instead of silently doing nothing
                    if (!g_resolveFailSince) g_resolveFailSince = GetTickCount();
                    else if (GetTickCount() - g_resolveFailSince > 10000)
                    {
                        g_resolveFailSince = GetTickCount(); // re-warn every 10s
                        Log("[nyx] resolve still failing: stage=%d fdm=0x%llx (reads may be blocked or game still loading)",
                            sdk::ResolveStage(), (unsigned long long)sdk::LastFdm());
                        Notify(sdk::ResolveStage() <= 1
                            ? "Attached but game reads are empty - still loading or blocked"
                            : "Attached, datamodel incomplete - features limited");
                    }
                }
            }

            // game detection: IsBedWars() refreshes g_lastPlaceId; a
            // change fires a notification and (optionally) auto-loads
            // the matching config\<placeid>.cfg
            if (g_cfg.gameDetect && sdk::Get().dataModel)
            {
                static uint64_t s_seenPlace = 0;
                IsBedWars(); // refreshes the cached place id
                uint64_t pid = g_lastPlaceId;
                if (pid && pid != s_seenPlace)
                {
                    s_seenPlace = pid;
                    char b[96];
                    std::snprintf(b, sizeof(b), "joined place %llu", (unsigned long long)pid);
                    Notify(b);
                    if (g_cfg.gameAutoLoad)
                    {
                        if (config::Load(config::ProfilePath(std::to_string(pid))))
                            Notify("auto-loaded place config");
                    }
                }
            }

            static DWORD lastCollect = 0;
            if (!focused) g_collectedAt = 0;
            if (focused && (GetTickCount() - lastCollect > 16 || !g_collectedAt))
            {
                lastCollect = GetTickCount();
                CollectPlayers();
                g_collectedAt = GetTickCount64();
            }

            if (focused && (g_cfg.objEsp || g_cfg.mxAutoCollect || g_cfg.mxBedAlarm ||
                             g_cfg.mxBedDefense || g_cfg.mxCyclerNotify || g_cfg.mxCounter))
            {
                static DWORD lastObjScan = 0, lastDropScan = 0;
                DWORD now = GetTickCount();
                if (now - lastObjScan > 4000) { lastObjScan = now; ScanObjectEsp(); }
                if (g_cfg.objEsp && g_cfg.espDrops && now - lastDropScan > 2500) { lastDropScan = now; ScanItemDrops(); }
            }

            static DWORD lastStat = 0;
            static bool loggedLocal = false;
            if (!loggedLocal && sdk::Get().localPlayer)
            {
                loggedLocal = true;
                Instance lp(sdk::Get().localPlayer);
                Log("[nyx] localplayer name='%s' class='%s'", lp.GetName().c_str(), lp.GetClassName().c_str());
                auto ch = lp.GetCharacter();
                if (ch)
                {
                    Log("[nyx] character class='%s' children=%zu", ch.GetClassName().c_str(), ch.GetChildren().size());
                    for (auto& c : ch.GetChildren())
                        Log("[nyx]   child '%s' (%s)", c.GetName().c_str(), c.GetClassName().c_str());
                }
                else Log("[nyx] no character yet");
            }
            if (GetTickCount() - lastStat > 5000)
            {
                lastStat = GetTickCount();
                Log("[nyx] players=%zu local=0x%llx esp=%zu focused=%d bedwars=%d",
                    sdk::GetPlayers().size(), (unsigned long long)sdk::Get().localPlayer,
                    g_players.size(), (int)focused, g_isBedWars);
            }
        }
        else
        {
            g_collectedAt = 0;
            g_players.clear();
            g_cache.clear();
            g_npcs.clear();
            g_objEsp.clear();
            g_itemDrops.clear();
            g_beds.clear();
            g_bedDef.clear();
            g_genEta.clear();
            g_myBed = 0;
            g_alarmChar = 0;
            g_litOrig.cap = false;
            hybrid::Detach();
            g_localHrpAddr = 0;
            g_hitboxActive = false;
            g_killauraActive = false;
            RestoreHitboxBursts();
            RestoreHitboxes();
        }

        if (focused && (g_cfg.aimbotWallCheck || g_cfg.aimbotRaycast || g_cfg.espVisCheck))
            UpdateOccluders();

        if (g_mem.IsAttached()) TickHitboxBursts(false);

        BlinkTick(GetTickCount64());
        g_kaStats.expire(GetTickCount64());
        if (!g_mem.IsAttached() || !g_cfg.killauraEnabled)
        {
            g_kaBind = {};
            g_kaWhy.clear();
            if (!g_mem.IsAttached() && (g_kaStats.sent || g_kaStats.failed || g_kaStats.next))
                g_kaStats = {};
        }
        if (!focused || g_cfg.menuVisible) g_killauraActive = false;
        if (focused)
        {
            RunHitbox();
            // input-moving features pause while the menu is open - the aim
            // assist would otherwise fight your cursor inside the GUI
            if (!g_cfg.menuVisible)
            {
                RunKillaura();
                RunAutoClicker();
                if (!g_killauraActive) RunAimbot();
                else { g_aimbotActive = g_aimbotHadTarget = g_aimRayValid = false; }
                RunHitfix();
                if (!g_killauraActive) RunTrigger();
            }
            RunMovement();
            RunCvMove();
            RunAntiAfk();
            RunAntiVoid();
            RunCvVelocity();
            RunExploits();
            RunPlayerActions();
            RunGameFeatures();
            // minexe-parity features
            ApplyWorldVisuals();
            RunFling();
            RunFreecam();
            RunHeadless();
            RunAutoCollect();
            RunBedAlarm();
            RunCyclerNotify();
            RunSpectate();

            // capture local root velocity - crosshair dynamic effects
            // (gap/thickness/color) scale off this each frame
            if (g_localHrpAddr)
            {
                uintptr_t prim = LocalHrpPrimitive();
                if (prim)
                {
                    g_moveVel = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"));
                    g_moveAngVel = g_mem.Read<Vec3>(prim + OFF("Primitive", "AssemblyAngularVelocity"));
                }
            }
            else { g_moveVel = {}; g_moveAngVel = {}; }
        }

        // theme / scale hot-reload
        {
            static int s_lastTheme = -1;
            static nyx::ui::Colors s_lastColors{};
            static float s_lastScale = -1.f;
            static bool s_lastOverride = false;
            static float s_lastAccent[3] = { -1.f, -1.f, -1.f };
            if (g_cfg.uiTheme != s_lastTheme || g_cfg.uiScale != s_lastScale ||
                g_cfg.uiColors != s_lastColors ||
                g_cfg.accentOverride != s_lastOverride ||
                g_cfg.accent[0] != s_lastAccent[0] || g_cfg.accent[1] != s_lastAccent[1] ||
                g_cfg.accent[2] != s_lastAccent[2])
            {
                ApplyNyxTheme(CurrentPalette());
                ImGui::GetIO().FontGlobalScale = g_cfg.uiScale;
                s_lastTheme = g_cfg.uiTheme;
                s_lastColors = g_cfg.uiColors;
                s_lastScale = g_cfg.uiScale;
                s_lastOverride = g_cfg.accentOverride;
                s_lastAccent[0] = g_cfg.accent[0];
                s_lastAccent[1] = g_cfg.accent[1];
                s_lastAccent[2] = g_cfg.accent[2];
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        if (g_mem.IsAttached() && focused)
        {
            DrawEsp(bg); DrawObjEsp(bg); DrawHitboxEsp(bg); DrawSkeletonEsp(bg);
            DrawValexEsp(bg); DrawLocalEsp(bg); DrawRadar(bg);
            DrawIntel(bg); DrawMxCounter(bg);
        }

        if (g_cfg.hudEnabled)
        {
            NyxPalette pal = CurrentPalette();
            DrawCrosshair(bg);
            // coords readout - bottom-left world position of our root
            if (g_cfg.coordsHud && g_mem.IsAttached() && focused)
            {
                Vec3 lp = CachedLocalPos();
                char cbuf[96];
                std::snprintf(cbuf, sizeof(cbuf), "X %.1f   Y %.1f   Z %.1f", lp.x, lp.y, lp.z);
                ImVec2 ts = ImGui::CalcTextSize(cbuf);
                float x = 12.f, y = (float)g_height - ts.y - 12.f;
                bg->AddRectFilled({ x - 6.f, y - 3.f }, { x + ts.x + 6.f, y + ts.y + 3.f },
                    IM_COL32(10, 10, 14, 150), 5.f);
                bg->AddText({ x, y }, IM_COL32(200, 200, 215, 255), cbuf);
            }
            DrawNotifications(bg);
            DrawCvHealth(bg);
            DrawWatermark(pal);
            if (g_cfg.aimbotEnabled && g_cfg.aimbotDrawFov && g_cfg.aimbotUseFov)
            {
                ImU32 fc = g_cfg.aimbotFovColor == 1 ? IM_COL32(255, 255, 255, 220)
                        : g_cfg.aimbotFovColor == 2 ? IM_COL32(0, 0, 0, 220)
                        : ImGui::ColorConvertFloat4ToU32(
                            { pal.accent.x, pal.accent.y, pal.accent.z, 0.60f });
                bg->AddCircle({ g_localX, g_localY }, g_cfg.aimbotFov, fc, 64, 1.5f);
            }
            if (g_cfg.aimbotRaycast && g_aimRayValid)
            {
                ImU32 rc = g_aimRayBlocked ? IM_COL32(255, 70, 70, 230) : IM_COL32(80, 255, 130, 230);
                bg->AddLine({ g_localX, g_localY }, { g_aimRayScreen.x, g_aimRayScreen.y }, rc, 2.f);
                bg->AddCircle({ g_aimRayScreen.x, g_aimRayScreen.y }, 4.f, rc, 12, 1.5f);
            }
        }

        const auto menuPalette = CurrentPalette();
        DrawMenu(menuPalette);
        if (!g_cfg.menuVisible || g_cfg.uiLayout == 0)
        {
            DrawKeybindList(menuPalette);
            DrawModuleList(bg, menuPalette);
            DrawInfoBar(bg);
        }

        ImGui::Render();
        if (!ctx || !rtv || !swapChain)
        {
            Log("[nyx] render skipped: missing dx11 resource");
            Sleep(50);
            continue;
        }
        const float clear[4] = { 0.f, 0.f, 0.f, 0.f };
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        HRESULT phr = swapChain->Present(g_cfg.vsync ? 1 : 0, 0);
        if (phr == DXGI_ERROR_DEVICE_REMOVED || phr == DXGI_ERROR_DEVICE_RESET)
        {
            Log("[nyx] d3d11 device lost hr=0x%lx", (unsigned long)phr);
            g_running = false;
            continue;
        }
        static DWORD s_lastPhrLog = 0;
        if ((FAILED(phr) || !ImGui::GetDrawData() || ImGui::GetDrawData()->TotalVtxCount == 0) &&
            GetTickCount() - s_lastPhrLog > 2000)
        {
            s_lastPhrLog = GetTickCount();
            auto* dd = ImGui::GetDrawData();
            Log("[nyx] present hr=0x%lx drawdata=%p vtx=%d cmd=%d", (unsigned long)phr,
                (void*)dd, dd ? dd->TotalVtxCount : -1, dd ? dd->CmdListsCount : -1);
        }

        // minexe 'Overlay FPS': cap while the menu is closed; 'Menu at
        // refresh rate' leaves it uncapped while the menu is open
        double capMs = (g_cfg.uiUncap || (g_cfg.menuVisible && g_cfg.mxMenuRefresh))
            ? 0.0 : 1000.0 / std::clamp(g_cfg.mxOverlayFps, 30, 500);
        if (capMs > 0.0)
        {
            static auto lastPresent = std::chrono::steady_clock::now();
            auto nowT = std::chrono::steady_clock::now();
            double el = std::chrono::duration<double, std::milli>(nowT - lastPresent).count();
            if (el < capMs) Sleep((DWORD)(capMs - el));
            lastPresent = std::chrono::steady_clock::now();
        }
        else Sleep(1);

        if (!focused && !g_cfg.menuVisible && !g_mem.IsAttached()) Sleep(8);
    }

    RestoreHitboxBursts();
    RestoreHitboxes();
    hybrid::Detach();
    g_mem.Detach();
}

void Overlay::Shutdown()
{
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    ReleaseDeviceResources();
    if (hwnd) { DestroyWindow(hwnd); hwnd = nullptr; }
}
