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
#include "offsets.h"
#include "sdk.h"
#include "settings.h"
#include "ui_theme.h"
#include "ui_widgets.h"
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

static void mouse_click()
{
    INPUT in[2]{};
    in[0].type = INPUT_MOUSE; in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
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
    cp.refreshAt = GetTickCount() + 500;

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

static bool LocalToolIsBow()
{
    static std::string tool;
    static DWORD toolAt = 0;
    DWORD now = GetTickCount();
    if (now >= toolAt)
    {
        toolAt = now + 500;
        tool.clear();
        auto& w = sdk::Get();
        if (w.localPlayer)
        {
            uintptr_t charAddr = g_mem.ReadPtr(w.localPlayer + OFF("Player", "ModelInstance"));
            if (charAddr)
                for (auto& c : Instance(charAddr).GetChildren())
                    if (c.GetClassName() == "Tool") { tool = ToLower(c.GetName()); break; }
        }
    }
    return tool.find("bow") != std::string::npos ||
           tool.find("crossbow") != std::string::npos ||
           tool.find("slingshot") != std::string::npos ||
           tool.find("musket") != std::string::npos;
}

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
            int st = g_mem.Read<int>(hum + OFF("Humanoid", "HumanoidStateID"));
            g_localKnocked = (st >= 0 && st <= 2);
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
                       const uintptr_t* skel) {
        if (!head || !hrp) return;
        // skip only when BOTH anchors are invisible (dead/respawn ghosts) -
        // v52 skipped on head transparency alone, which hid live players
        // whose head part was temporarily transparent.
        if (Instance::PartTransparency(head) > 0.9f && Instance::PartTransparency(hrp) > 0.9f) return;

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
                cp.kit, cp.kitCol, cp.kitAttr, cp.hitPrims, cp.espPrims, cp.skel);
    }

    if (now >= g_npcScanAt) { g_npcScanAt = now + 3000; ScanNpcs(); }
    for (auto& n : g_npcs)
        pushBox(n.name, n.head, n.hrp, n.humanoid, false, true, "", 0, false,
                n.hitPrims, n.espPrims, nullptr);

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
static void DrawEsp(ImDrawList* dl)
{
    bool visOn = g_cfg.espVisCheck, visRayOn = g_cfg.espVisRay;
    Vec3 visEye{};
    if (visOn || visRayOn)
    {
        Vec3 lp = CachedLocalPos();
        visEye = { lp.x, lp.y + 1.5f, lp.z };
    }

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
        float cx = (p.x1 + p.x2) / 2.f;

        if (g_cfg.espChams)
            dl->AddRectFilled({ p.x1, p.y1 }, { p.x2, p.y2 },
                              p.teammate ? IM_COL32(60, 200, 100, 35) : IM_COL32(255, 70, 70, 35));
        if (g_cfg.espBox)
            dl->AddRect({ p.x1, p.y1 }, { p.x2, p.y2 }, c, 0.f, 0, 1.5f);

        // name + kit on one centred line above the box
        if ((g_cfg.espName && !p.name.empty()) || (g_cfg.espKit && !p.isNpc))
        {
            char kbuf[64] = {};
            ImU32 kitDrawCol = p.kitCol ? p.kitCol : IM_COL32(130, 130, 145, 255);
            if (g_cfg.espKit && !p.isNpc)
            {
                if (p.kitAttr && !p.kit.empty())
                    snprintf(kbuf, sizeof(kbuf), " [%s]", p.kit.c_str());
                else if (!p.kit.empty())
                {
                    snprintf(kbuf, sizeof(kbuf), " [%s]", p.kit.c_str());
                    kitDrawCol = IM_COL32(130, 130, 145, 255);
                }
                else
                    snprintf(kbuf, sizeof(kbuf), " [UNKNOWN]");
            }
            bool hasName = g_cfg.espName && !p.name.empty();
            bool hasKit = kbuf[0] != 0;
            float nameW = hasName ? ImGui::CalcTextSize(p.name.c_str()).x : 0.f;
            float kitW = hasKit ? ImGui::CalcTextSize(kbuf).x : 0.f;
            float tx = cx - (nameW + kitW) / 2.f;
            float ty = p.y1 - ImGui::GetTextLineHeight() - 2.f;
            if (hasName) { dl->AddText({ tx, ty }, c, p.name.c_str()); tx += nameW; }
            if (hasKit) dl->AddText({ tx, ty }, kitDrawCol, kbuf);
        }
        if (g_cfg.espDistance)
        {
            char buf[32]; snprintf(buf, sizeof(buf), "%.0fm", p.dist);
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({ cx - ts.x / 2, p.y2 + 2 }, IM_COL32(200, 200, 200, 255), buf);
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
};

struct ObjEspEntry { uintptr_t part = 0; char label[32] = {}; ImU32 col = 0; };
static std::vector<ObjEspEntry> g_objEsp;
static std::vector<ObjEspEntry> g_itemDrops;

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
                        g_objEsp.push_back(e);
                    }
                    matched = true;
                    break;
                }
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
        g_itemDrops.push_back(e);
    }
}

static void DrawObjEntries(ImDrawList* dl, const std::vector<ObjEspEntry>& list)
{
    Vec3 lpos = CachedLocalPos();
    for (auto& e : list)
    {
        if (Instance::PartTransparency(e.part) > 0.9f) continue;
        Vec3 pos = Instance::PartPosition(e.part);
        if (pos.x == 0.f && pos.y == 0.f && pos.z == 0.f) continue;
        float dx = pos.x - lpos.x, dy = pos.y - lpos.y, dz = pos.z - lpos.z;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist > g_cfg.objEspDist || dist < 1.f) continue;
        Vec2 s;
        if (!sdk::WorldToScreen(pos, s) || s.x < 0.f) continue;
        dl->AddQuad({ s.x, s.y - 6.f }, { s.x + 6.f, s.y }, { s.x, s.y + 6.f }, { s.x - 6.f, s.y }, e.col, 1.5f);
        char buf[64];
        snprintf(buf, sizeof(buf), "%s %.0fm", e.label, dist);
        ImVec2 ts = ImGui::CalcTextSize(buf);
        dl->AddText({ s.x - ts.x / 2.f, s.y + 8.f }, e.col, buf);
    }
}

static void DrawObjEsp(ImDrawList* dl)
{
    if (!g_cfg.objEsp) return;
    DrawObjEntries(dl, g_objEsp);
    DrawObjEntries(dl, g_itemDrops);
}

// -------------------------------------------------------------- aimbot ----
static bool g_aimRayValid = false;
static Vec2 g_aimRayScreen{};
static bool g_aimRayBlocked = false;

static void RunAimbot()
{
    g_aimbotActive = false;
    if (!g_cfg.aimbotEnabled || !g_mem.IsAttached()) return;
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
    if (g_cfg.aimbotWallCheck || g_cfg.aimbotRaycast)
    {
        UpdateOccluders();
        Vec3 lp = CachedLocalPos();
        eye = { lp.x, lp.y + 1.5f, lp.z };
    }

    for (auto& p : g_players)
    {
        if (p.teammate && g_cfg.aimbotTeamCheck) continue;
        if (g_cfg.aimbotHealthCheck && p.health <= 0.f) continue;
        if (g_cfg.aimbotRangeCheck && p.dist > g_cfg.aimbotRange) continue;
        if (g_cfg.aimbotWallCheck && !g_occluders.empty() &&
            RayBlockedSamples(eye, { p.rootWorld.x, p.rootWorld.y + 1.f, p.rootWorld.z }) >= 2)
            continue;

        Vec3 aimWorld = p.headWorld;
        if (g_cfg.aimbotPrediction)
        {
            float t = g_cfg.aimbotPredMs / 1000.f;
            aimWorld.x += p.headVel.x * t;
            aimWorld.y += p.headVel.y * t;
            aimWorld.z += p.headVel.z * t;
        }
        Vec2 hs;
        if (!sdk::WorldToScreen(aimWorld, hs) || hs.x == -1.f) continue;
        float dx = hs.x - cx, dy = hs.y - cy;
        float d = sqrtf(dx * dx + dy * dy);
        if (g_cfg.aimbotUseFov && d >= g_cfg.aimbotFov) continue;
        float metric = (g_cfg.aimbotSort == 1) ? p.dist :
                       (g_cfg.aimbotSort == 2) ? p.health :
                       (g_cfg.aimbotSort == 3) ? 0.f : d;
        if (metric < bestMetric) { bestMetric = metric; bestD = d; best = &p; tx = hs.x; ty = hs.y; }
    }
    if (!best) { g_aimbotHadTarget = false; g_aimRayValid = false; return; }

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

    float dx = (tx + shX) - cx, dy = (ty + shY) - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist <= g_cfg.aimbotDeadzone) return; // close enough: don't jitter/spiral

    float mx, my;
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
        float fx = 1.f - std::pow(1.f - sX, dt * 60.f);
        float fy = 1.f - std::pow(1.f - sY, dt * 60.f);
        if (g_cfg.aimbotSmoothMode == 2 && g_cfg.aimbotSmoothing)
        {
            float scale = 0.35f + 0.65f * (dist / (dist + 120.f));
            fx *= scale;
            fy *= scale;
        }
        mx = dx * fx * g_cfg.aimbotSpeed;
        my = dy * fy * g_cfg.aimbotSpeed;
    }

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
    AimMove(mx, my);
}

// ------------------------------------------------------------- killaura ---
// External killaura: pick the best valid enemy in range + FOV, pull the
// crosshair onto them, and real-click via SendInput at the set CPS - but
// only once the crosshair is actually near the target, and never while a
// bow is drawn. (An external cannot fire the game's sword remote; the
// click travels through the exact same input path as your own mouse.)
static void RunKillaura()
{
    g_killauraActive = false;
    if (!g_cfg.killauraEnabled || !g_mem.IsAttached()) return;
    if (!IsBedWars()) return;
    if (LocalToolIsBow()) return;

    static bool toggled = false, wasDown = false;
    if (!ActKey(g_cfg.killauraKey, g_cfg.killauraMode, toggled, wasDown)) return;
    g_killauraActive = true;
    if (g_players.empty()) return;
    if (g_cfg.aimbotKnockCheck && g_localKnocked) return;

    float cx = g_localX, cy = g_localY;
    const PlayerBox* best = nullptr;
    float bestMetric = 1e9f;
    Vec2 bestScreen{};
    Vec3 eye{};
    bool wallOn = g_cfg.killauraWallCheck;
    if (wallOn)
    {
        UpdateOccluders();
        Vec3 lp = CachedLocalPos();
        eye = { lp.x, lp.y + 1.5f, lp.z };
    }

    for (auto& p : g_players)
    {
        if (p.teammate && g_cfg.killauraTeamCheck) continue;
        if (g_cfg.killauraHealthCheck && p.health <= 0.f) continue;
        if (p.dist > g_cfg.killauraRange) continue;

        // lead the target by its velocity: the click lands ~90ms after the
        // snap (input + ping), so aim where the head will be, not where it
        // was - clicking the stale position is what drops registered hits
        // against strafing targets
        Vec3 aimWorld{
            p.headWorld.x + p.headVel.x * 0.09f,
            p.headWorld.y + p.headVel.y * 0.09f,
            p.headWorld.z + p.headVel.z * 0.09f };
        if (g_cfg.aimbotPrediction)
        {
            float t = g_cfg.aimbotPredMs / 1000.f;
            aimWorld.x += p.headVel.x * t;
            aimWorld.y += p.headVel.y * t;
            aimWorld.z += p.headVel.z * t;
        }
        Vec2 hs;
        if (!sdk::WorldToScreen(aimWorld, hs) || hs.x == -1.f) continue;
        float dx = hs.x - cx, dy = hs.y - cy;
        float d = sqrtf(dx * dx + dy * dy);
        if (d > g_cfg.killauraFov) continue;
        if (wallOn && !g_occluders.empty() &&
            RayBlockedSamples(eye, { p.rootWorld.x, p.rootWorld.y + 1.f, p.rootWorld.z }) >= 2)
            continue;

        float metric = d + p.dist * 0.35f;
        if (metric < bestMetric) { bestMetric = metric; best = &p; bestScreen = hs; }
    }
    if (!best) return;

    float dx = bestScreen.x - cx, dy = bestScreen.y - cy;
    float aimDist = sqrtf(dx * dx + dy * dy);

    if (g_cfg.killauraAutoAim)
    {
        float dt = std::clamp(g_frameDt, 0.001f, 0.05f);
        float f = 1.f - std::exp(-dt * 26.f);
        if (aimDist > 1.5f) AimMove(dx * f, dy * f);
        if (aimDist > 28.f) return; // don't swing at air while still travelling
    }

    static DWORD lastClick = 0;
    DWORD now = GetTickCount();
    DWORD interval = (DWORD)(1000.f / std::max(1.f, g_cfg.killauraCps));
    if (now - lastClick < interval) return;
    lastClick = now;
    mouse_click();

    static DWORD lastLog = 0;
    if (now - lastLog > 3000)
    {
        lastLog = now;
        Log("[nyx] killaura target='%s' dist=%.1f st aim=%.1f px", best->name.c_str(), best->dist, aimDist);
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

static bool PrimSane(uintptr_t prim)
{
    return prim >= 0x10000 && prim <= 0x7FFFFFFFFFFF && (prim & 0xF) == 0;
}

static Vec3 HitboxExpected(const Vec3& orig)
{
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
                g_mem.Write<Vec3>(e.prim + OFF("Primitive", "Size"), e.orig);
    g_hitboxMap.clear();
}

struct HitboxBurst { Vec3 orig{}, expected{}, restore{}; DWORD restoreAt = 0, lastWrite = 0; };
static std::unordered_map<uintptr_t, HitboxBurst> g_hbBursts; // prim -> burst

static void RestoreHitboxBursts()
{
    if (g_mem.IsAttached())
        for (auto& [prim, b] : g_hbBursts)
            if (PrimSane(prim)) g_mem.Write<Vec3>(prim + OFF("Primitive", "Size"), b.restore);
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
                    g_mem.Write<Vec3>(prim + OFF("Primitive", "Size"), b.expected);
                    b.lastWrite = now;
                }
            }
            ++it;
            continue;
        }
        if (g_mem.IsAttached() && PrimSane(prim))
            g_mem.Write<Vec3>(prim + OFF("Primitive", "Size"), b.restore);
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
            if (cn.find("Hitbox") != std::string::npos) hbParts.push_back(c.addr);
            else if (cn == "Head" || cn == "HumanoidRootPart") fallbackParts.push_back(c.addr);
        }
        auto& use = hbParts.empty() ? fallbackParts : hbParts;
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
            g_mem.Write<Vec3>(e.prim + OFF("Primitive", "Size"), e.expected);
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
        g_mem.Write<Vec3>(prim + OFF("Primitive", "Size"), exp);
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
static float g_origSpeed = -1.f, g_origJump = -1.f;
static bool g_moveWasOn = false;

static void RunMovement()
{
    bool want = (g_cfg.moveSpeedOn || g_cfg.jumpPowerOn || g_cfg.flyOn || g_cfg.spinOn)
                && g_mem.IsAttached() && GameFocused();
    uintptr_t wsO = offsets::Get("Humanoid", "Walkspeed");
    if (!wsO) wsO = offsets::Get("Humanoid", "WalkSpeed");
    uintptr_t jpO = offsets::Get("Humanoid", "JumpPower");

    if (!want)
    {
        if (g_moveWasOn && g_moveHum && g_moveChar)
        {
            bool alive = g_mem.ReadPtr(g_moveHum + OFF("Instance", "Parent")) == g_moveChar;
            if (alive)
            {
                if (g_origSpeed >= 0.f && wsO) g_mem.Write<float>(g_moveHum + wsO, g_origSpeed);
                if (g_origJump >= 0.f && jpO) g_mem.Write<float>(g_moveHum + jpO, g_origJump);
            }
        }
        g_moveWasOn = false;
        g_origSpeed = g_origJump = -1.f;
        return;
    }
    g_moveWasOn = true;
    uintptr_t hum = LocalHumanoid();
    if (!hum || !g_moveChar) return;
    if (g_mem.ReadPtr(hum + OFF("Instance", "Parent")) != g_moveChar)
    { g_moveHum = 0; return; }

    if (g_cfg.moveSpeedOn && wsO)
    {
        if (g_origSpeed < 0.f) g_origSpeed = g_mem.Read<float>(hum + wsO);
        g_mem.Write<float>(hum + wsO, g_cfg.moveSpeed);
    }
    else if (g_origSpeed >= 0.f && wsO)
    {
        g_mem.Write<float>(hum + wsO, g_origSpeed);
        g_origSpeed = -1.f;
    }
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

    // fly: hold key -> velocity along HRP look vector (experimental)
    static bool flyWas = false;
    bool flyHeld = g_cfg.flyOn && key_down(g_cfg.flyKey);
    uintptr_t fprim = flyHeld ? LocalHrpPrimitive() : 0;
    if (flyHeld && fprim)
    {
        float rot[9]{};
        g_mem.Read(fprim + OFF("Primitive", "Rotation"), rot, sizeof(rot));
        float lx = -rot[2], ly = -rot[5], lz = -rot[8];
        float ll = sqrtf(lx * lx + ly * ly + lz * lz);
        if (ll > 0.01f)
            g_mem.Write<Vec3>(fprim + OFF("Primitive", "AssemblyLinearVelocity"),
                              { lx / ll * g_cfg.flySpeed, ly / ll * g_cfg.flySpeed, lz / ll * g_cfg.flySpeed });
        else flyHeld = false;
    }
    else if (flyWas && fprim)
        g_mem.Write<Vec3>(fprim + OFF("Primitive", "AssemblyLinearVelocity"), { 0.f, 0.f, 0.f });
    flyWas = flyHeld;

    // spin: hold key -> angular velocity around Y (experimental)
    static bool spinWas = false;
    bool spinHeld = g_cfg.spinOn && key_down(g_cfg.spinKey);
    uintptr_t sprim = spinHeld ? LocalHrpPrimitive() : 0;
    if (sprim)
        g_mem.Write<Vec3>(sprim + OFF("Primitive", "AssemblyAngularVelocity"),
                          { 0.f, g_cfg.spinSpeed / 57.2958f, 0.f });
    else if (spinWas && fprim)
        g_mem.Write<Vec3>(fprim + OFF("Primitive", "AssemblyAngularVelocity"), { 0.f, 0.f, 0.f });
    spinWas = spinHeld;
}

// --------------------------------------------------------------- trigger --
static void RunTrigger()
{
    if (!g_cfg.triggerAssist || !g_mem.IsAttached() || !GameFocused()) return;
    static DWORD lastClick = 0;
    DWORD now = GetTickCount();
    if (now - lastClick < 120) return;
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
        if (p.teammate) continue;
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
        Vec3 np{ pos.x, g_voidPeakY - 2.f, pos.z };
        g_mem.Write<Vec3>(prim + OFF("Primitive", "Position"), np);
        g_mem.Write<Vec3>(prim + OFF("Primitive", "AssemblyLinearVelocity"), { 0.f, 0.f, 0.f });
        static DWORD lastLog = 0;
        if (now - lastLog > 2000)
        {
            lastLog = now;
            Log("[nyx] anti-void rescue y=%.1f -> %.1f", pos.y, np.y);
        }
    }
}

// ------------------------------------------------------------------ HUD ---
// Everything drawn on screen outside the menu is gated by the master
// hudEnabled switch (Config tab -> ON-SCREEN HUD), then by its own toggle.
static NyxPalette CurrentPalette()
{
    NyxPalette pal = GetPalette(g_cfg.uiTheme);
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
    ImU32 acc = ImGui::ColorConvertFloat4ToU32(p.accent);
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
        { "KA ", dim }, { kaOn ? "ON" : "OFF", kaOn ? grn : dim },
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
    if (!g_cfg.hudEnabled || !g_cfg.keybindList || g_cfg.menuVisible) return;

    struct Row { const char* name; int vk; const char* mode; bool active; bool show; };
    Row rows[] = {
        { "Aimbot", g_cfg.aimbotKey, kActModes[g_cfg.aimbotMode], g_aimbotActive, g_cfg.aimbotEnabled },
        { "Killaura", g_cfg.killauraKey, kActModes[g_cfg.killauraMode], g_killauraActive, g_cfg.killauraEnabled },
        { "Hitbox", g_cfg.hitboxKey, kActModes[g_cfg.hitboxMode], g_hitboxActive, g_cfg.hitboxEnabled },
        { "Fly",    g_cfg.flyKey,    "Hold", g_cfg.flyOn && key_down(g_cfg.flyKey), g_cfg.flyOn },
        { "Spin",   g_cfg.spinKey,   "Hold", g_cfg.spinOn && key_down(g_cfg.spinKey), g_cfg.spinOn },
        { "Menu",   g_cfg.menuKey,   "Toggle", false, true },
    };
    char texts[6][64];
    int n = 0;
    float maxW = 0.f;
    for (auto& r : rows)
    {
        if (!r.show) continue;
        std::snprintf(texts[n], sizeof(texts[n]), "%s [%s] %s", r.name, VkName(r.vk), r.mode);
        maxW = std::max(maxW, ImGui::CalcTextSize(texts[n]).x);
        ++n;
    }
    if (n == 0) return;

    const float lh = ImGui::GetTextLineHeight();
    const float padX = 12.f;
    const float rowH = std::max(22.f, lh + 5.f), gap = 3.f;
    float bw = maxW + padX * 2.f + 16.f;
    float bh = n * rowH + (n - 1) * gap + 16.f;
    float bx = 10.f, by = 10.f;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec4 bgc = p.bg2; bgc.w = 0.85f;
    dl->AddRectFilled({ bx, by }, { bx + bw, by + bh }, ImGui::ColorConvertFloat4ToU32(bgc), 7.f);
    dl->AddRect({ bx, by }, { bx + bw, by + bh }, ImGui::ColorConvertFloat4ToU32(p.border), 7.f, 0, 1.f);

    ImU32 dim = ImGui::ColorConvertFloat4ToU32(p.textDim);
    ImU32 pri = ImGui::ColorConvertFloat4ToU32(p.text);
    ImU32 acc = ImGui::ColorConvertFloat4ToU32(p.accent);
    float ty = by + 8.f;
    int idx = 0;
    for (auto& r : rows)
    {
        if (!r.show) continue;
        float cy = ty + rowH * 0.5f;
        dl->AddCircleFilled({ bx + padX + 3.f, cy }, 3.5f, r.active ? acc : dim);
        dl->AddText({ bx + padX + 14.f, ty + (rowH - lh) * 0.5f }, r.active ? pri : dim, texts[idx]);
        ty += rowH + gap;
        ++idx;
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

static void DrawAimbotTab(const NyxPalette& p)
{
    NyxSection("ACTIVATION", &p);
    NyxToggle("Aimbot enabled", &g_cfg.aimbotEnabled, p);
    ImGui::Indent(12.f);
    if (NyxKeyRow("Key", "aim_key", &g_cfg.aimbotKey, VkName, p)) config::Save();
    NyxCombo("Mode##aimmode", &g_cfg.aimbotMode, kActModes, 3);
    if (g_cfg.aimbotMode == 1)
        ImGui::TextDisabled("Press %s to toggle aimbot", VkName(g_cfg.aimbotKey));
    ImGui::Unindent(12.f);

    NyxSection("KILLAURA", &p);
    NyxToggle("Killaura", &g_cfg.killauraEnabled, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.killauraEnabled);
    if (NyxKeyRow("Key", "ka_key", &g_cfg.killauraKey, VkName, p)) config::Save();
    NyxCombo("Mode##kamode", &g_cfg.killauraMode, kActModes, 3);
    NyxSliderFloat("Hitreg range##ka", &g_cfg.killauraRange, 5.f, 60.f, "%.0f st");
    NyxSliderFloat("FOV##ka", &g_cfg.killauraFov, 40.f, 900.f, "%.0f px");
    NyxSliderFloat("CPS##ka", &g_cfg.killauraCps, 1.f, 20.f, "%.0f");
    NyxToggle("Auto aim", &g_cfg.killauraAutoAim, p);
    NyxToggle("Team check (ka)", &g_cfg.killauraTeamCheck, p);
    NyxToggle("Health check (ka)", &g_cfg.killauraHealthCheck, p);
    NyxToggle("Wall check (ka)", &g_cfg.killauraWallCheck, p);
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    ImGui::TextDisabled("Snaps to the best target in range/FOV and clicks");
    ImGui::TextDisabled("only once the crosshair is actually on them.");

    NyxSection("TARGETING", &p);
    NyxToggle("Use FOV", &g_cfg.aimbotUseFov, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.aimbotUseFov);
    NyxSliderFloat("FOV##aim", &g_cfg.aimbotFov, 10.f, 500.f, "%.0f px");
    ImGui::EndDisabled();
    NyxToggle("Draw FOV circle", &g_cfg.aimbotDrawFov, p);
    ImGui::TextDisabled("Off = no circle on screen (FOV limit still applies).");
    const char* fcols[] = { "Accent", "White", "Black" };
    ImGui::BeginDisabled(!g_cfg.aimbotDrawFov);
    NyxCombo("FOV color##fc", &g_cfg.aimbotFovColor, fcols, 3);
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxSliderFloat("Range##aim", &g_cfg.aimbotRange, 5.f, 200.f, "%.0f st");
    const char* sortModes[] = { "Crosshair FOV", "Nearest", "Lowest HP", "None" };
    NyxCombo("Priority##sort", &g_cfg.aimbotSort, sortModes, 4);

    NyxSection("SMOOTHING", &p);
    NyxToggle("Smoothing", &g_cfg.aimbotSmoothing, p);
    ImGui::Indent(12.f);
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
    ImGui::TextDisabled("Deadzone: stop moving when within this many px of target.");
    ImGui::Unindent(12.f);

    NyxSection("HUMANIZATION", &p);
    NyxToggle("Humanized aim", &g_cfg.aimbotHuman, p);
    NyxToggle("Shake", &g_cfg.aimbotShake, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.aimbotShake);
    const char* shakeModes[] = { "Figure-8", "Random", "Drift" };
    NyxCombo("Shake mode##shmode", &g_cfg.aimbotShakeMode, shakeModes, 3);
    NyxSliderFloat("Shake X", &g_cfg.aimbotShakeX, 0.f, 10.f, "%.1f");
    NyxSliderFloat("Shake Y", &g_cfg.aimbotShakeY, 0.f, 10.f, "%.1f");
    NyxSliderFloat("Shake speed##shspeed", &g_cfg.aimbotShakeSpeed, 0.1f, 4.f, "%.1fx");
    NyxSliderFloat("Shake smoothing##shsmooth", &g_cfg.aimbotShakeSmooth, 0.f, 0.95f, "%.2f");
    ImGui::EndDisabled();
    ImGui::TextDisabled("Shake smoothing filters the shake (Random mode wanders smoothly).");
    ImGui::Unindent(12.f);
    NyxToggle("Prediction", &g_cfg.aimbotPrediction, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.aimbotPrediction);
    NyxSliderFloat("Lead ms", &g_cfg.aimbotPredMs, 0.f, 400.f, "%.0f ms");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxToggle("Raycast debug ray", &g_cfg.aimbotRaycast, p);

    NyxSection("FILTERS", &p);
    NyxToggle("Team check (aim)", &g_cfg.aimbotTeamCheck, p);
    NyxToggle("Knock check", &g_cfg.aimbotKnockCheck, p);
    NyxToggle("Health check", &g_cfg.aimbotHealthCheck, p);
    NyxToggle("Range check", &g_cfg.aimbotRangeCheck, p);
    NyxToggle("Wall check", &g_cfg.aimbotWallCheck, p);
    NyxToggle("Trigger assist", &g_cfg.triggerAssist, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.triggerAssist);
    NyxToggle("Trigger wall", &g_cfg.triggerWall, p);
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
}

static void DrawVisualsTab(const NyxPalette& p)
{
    NyxSection("PREVIEW", &p);
    DrawEspPreview(p);

    NyxSection("PLAYERS", &p);
    NyxToggle("Box ESP", &g_cfg.espBox, p);
    NyxToggle("Name", &g_cfg.espName, p);
    NyxToggle("Distance", &g_cfg.espDistance, p);
    NyxToggle("Health bar", &g_cfg.espHealth, p);
    NyxToggle("Snaplines", &g_cfg.espSnaplines, p);
    NyxToggle("Team check", &g_cfg.espTeamCheck, p);
    NyxToggle("Show teammates", &g_cfg.espShowTeammates, p);

    NyxSection("KIT & HITBOX", &p);
    NyxToggle("Kit label", &g_cfg.espKit, p);
    NyxToggle("Hitbox ESP", &g_cfg.espHitbox, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.espHitbox);
    NyxSliderFloat("Dist##hb", &g_cfg.espHitboxDist, 10.f, 500.f, "%.0f st");
    const char* hbCols[] = { "Red", "Accent", "White" };
    NyxCombo("Color##hbcol", &g_cfg.espHitboxColor, hbCols, 3);
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    ImGui::TextDisabled("Kit names come from each player's");
    ImGui::TextDisabled("PlayingAsKit(s) attribute when readable.");

    NyxSection("OBJECTS", &p);
    NyxToggle("Object ESP", &g_cfg.objEsp, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.objEsp);
    NyxSliderFloat("Dist##obj", &g_cfg.objEspDist, 10.f, 1000.f, "%.0f st");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);

    NyxSection("EXTRA", &p);
    NyxToggle("Visible only", &g_cfg.espVisCheck, p);
    NyxToggle("Vis rays", &g_cfg.espVisRay, p);
    NyxToggle("Chams", &g_cfg.espChams, p);
    NyxToggle("Skeleton", &g_cfg.espSkeleton, p);
}

static void DrawHitboxTab(const NyxPalette& p)
{
    NyxSection("EXPANDER", &p);
    NyxToggle("Hitbox expander", &g_cfg.hitboxEnabled, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.hitboxEnabled);
    if (NyxKeyRow("Key", "hbx_key", &g_cfg.hitboxKey, VkName, p)) config::Save();
    NyxCombo("Mode##hbxmode", &g_cfg.hitboxMode, kActModes, 3);
    NyxSliderFloat("Multiplier", &g_cfg.hitboxMult, 1.f, 10.f, "%.1fx");
    NyxSliderFloat("Max studs", &g_cfg.hitboxMaxStuds, 0.f, 50.f, "%.1f st");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    ImGui::TextDisabled("Expands the game's own HitboxHead /");
    ImGui::TextDisabled("HitboxBody parts; originals are restored");
    ImGui::TextDisabled("when you toggle this off.");

    NyxSection("HIT FIX", &p);
    NyxToggle("Hit fix", &g_cfg.hitfixEnabled, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.hitfixEnabled);
    NyxSliderFloat("Freeze ms", &g_cfg.hitfixMs, 40.f, 250.f, "%.0f ms");
    NyxSliderFloat("Target burst", &g_cfg.hitfixMult, 1.f, 5.f, "%.1fx");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    ImGui::TextDisabled("On each click: plants your character and");
    ImGui::TextDisabled("briefly expands the closest enemy's hitbox");
    ImGui::TextDisabled("parts for the swing window.");
}

static void DrawMovementTab(const NyxPalette& p)
{
    NyxSection("SAFETY", &p);
    NyxToggle("Anti-void", &g_cfg.antiVoid, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.antiVoid);
    NyxSliderFloat("Dist##av", &g_cfg.antiVoidDist, 5.f, 200.f, "%.0f st");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);

    NyxSection("MOVEMENT", &p);
    NyxToggle("Speed", &g_cfg.moveSpeedOn, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.moveSpeedOn);
    NyxSliderFloat("Walkspeed", &g_cfg.moveSpeed, 16.f, 100.f, "%.0f");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxToggle("Jump", &g_cfg.jumpPowerOn, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.jumpPowerOn);
    NyxSliderFloat("Jump power", &g_cfg.jumpPower, 0.f, 300.f, "%.0f");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxToggle("Fly", &g_cfg.flyOn, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.flyOn);
    if (NyxKeyRow("Key", "fly_key", &g_cfg.flyKey, VkName, p)) config::Save();
    NyxSliderFloat("Fly speed", &g_cfg.flySpeed, 5.f, 200.f, "%.0f");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxToggle("Spin", &g_cfg.spinOn, p);
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.spinOn);
    if (NyxKeyRow("Key", "spin_key", &g_cfg.spinKey, VkName, p)) config::Save();
    NyxSliderFloat("Spin deg/s", &g_cfg.spinSpeed, 0.f, 2000.f, "%.0f");
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);
    NyxToggle("Anti-AFK", &g_cfg.antiAfk, p);
}

static void DrawKeybindsTab(const NyxPalette& p)
{
    NyxSection("COMBAT BINDS", &p);
    if (NyxKeyRow("Aimbot", "binds_aim", &g_cfg.aimbotKey, VkName, p)) config::Save();
    NyxCombo("Aimbot mode##binds_aimmode", &g_cfg.aimbotMode, kActModes, 3);
    if (NyxKeyRow("Killaura", "binds_ka", &g_cfg.killauraKey, VkName, p)) config::Save();
    NyxCombo("Killaura mode##binds_kamode", &g_cfg.killauraMode, kActModes, 3);
    if (NyxKeyRow("Hitbox", "binds_hbx", &g_cfg.hitboxKey, VkName, p)) config::Save();
    NyxCombo("Hitbox mode##binds_hbxmode", &g_cfg.hitboxMode, kActModes, 3);

    NyxSection("MOVEMENT BINDS", &p);
    if (NyxKeyRow("Fly", "binds_fly", &g_cfg.flyKey, VkName, p)) config::Save();
    if (NyxKeyRow("Spin", "binds_spin", &g_cfg.spinKey, VkName, p)) config::Save();

    NyxSection("MENU", &p);
    if (NyxKeyRow("Menu key", "binds_menu", &g_cfg.menuKey, VkName, p)) config::Save();
    ImGui::TextDisabled("INSERT always toggles the menu too");
    ImGui::Spacing();
    ImGui::TextDisabled("Click a bind, then press a key. Esc cancels, Del clears.");

    const struct { const char* name; int vk; } binds[] = {
        { "Aimbot", g_cfg.aimbotKey }, { "Killaura", g_cfg.killauraKey },
        { "Hitbox", g_cfg.hitboxKey }, { "Fly", g_cfg.flyKey },
        { "Spin", g_cfg.spinKey }, { "Menu", g_cfg.menuKey },
    };
    for (int i = 0; i < 6; ++i)
    {
        if (binds[i].vk == 0) continue;
        for (int j = i + 1; j < 6; ++j)
        {
            if (binds[j].vk == binds[i].vk)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, p.red);
                ImGui::Text("%s and %s share key [%s]", binds[i].name, binds[j].name, VkName(binds[i].vk));
                ImGui::PopStyleColor();
            }
        }
    }
}

static void DrawConfigTab(const NyxPalette& p)
{
    static char s_msg[160] = {};
    static double s_msgUntil = 0.0;
    static bool s_msgErr = false;
    auto setMsg = [](const char* m, bool err) {
        std::snprintf(s_msg, sizeof(s_msg), "%s", m);
        s_msgUntil = ImGui::GetTime() + 4.0;
        s_msgErr = err;
    };

    // ── on-screen HUD first: this is the stuff drawn over the game ──
    NyxSection("ON-SCREEN HUD", &p);
    NyxToggle("Show HUD on screen", &g_cfg.hudEnabled, p);
    ImGui::TextDisabled("Master switch for the watermark, keybind list,");
    ImGui::TextDisabled("FOV circle and debug ray drawn over the game.");
    ImGui::Indent(12.f);
    ImGui::BeginDisabled(!g_cfg.hudEnabled);
    NyxToggle("Watermark (top-right)", &g_cfg.watermark, p);
    NyxToggle("Keybind list (top-left)", &g_cfg.keybindList, p);
    ImGui::EndDisabled();
    ImGui::Unindent(12.f);

    NyxSection("APPEARANCE", &p);
    {
        static const char* themeNames[] = {
            "Midnight", "Incognito", "Neon", "Light", "Vape", "Nyx", "Cherry", "Ocean"
        };
        ImGui::TextUnformatted("Theme");
        float avail = ImGui::GetContentRegionAvail().x;
        float bw = (avail - ImGui::GetStyle().ItemSpacing.x * 3.f) / 4.f;
        for (int i = 0; i < 8; ++i)
        {
            NyxPalette tp = GetPalette(i);
            ImGui::PushStyleColor(ImGuiCol_Button, tp.bg2);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tp.headerHov);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, tp.headerHov);
            ImGui::PushStyleColor(ImGuiCol_Text, tp.text);
            ImGui::PushID(i);
            if (ImGui::Button(themeNames[i], { bw, 30.f }))
            {
                g_cfg.uiTheme = i;
                if (!g_cfg.accentOverride) config::Save();
            }
            ImGui::PopID();
            ImGui::PopStyleColor(4);
            if (g_cfg.uiTheme == i)
            {
                ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRect(mn, mx,
                    ImGui::ColorConvertFloat4ToU32(p.accent), 5.f, 0, 2.f);
            }
            if ((i % 4) != 3) ImGui::SameLine();
        }
    }
    NyxToggle("Animations", &g_cfg.uiAnimations, p);
    NyxSliderFloat("Opacity", &g_cfg.uiOpacity, 0.55f, 1.f, "%.2f");
    NyxSliderFloat("Scale##ui", &g_cfg.uiScale, 0.85f, 1.3f, "%.2f");
    NyxToggle("Custom accent", &g_cfg.accentOverride, p);
    ImGui::Indent(12.f);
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
    ImGui::Unindent(12.f);

    NyxSection("INTERFACE", &p);
    if (NyxToggle("Streamproof", &g_cfg.streamproof, p))
        g_overlay.ApplyStreamproof();
    NyxToggle("Bedwars only (gate combat)", &g_cfg.bedwarsOnly, p);
    if (NyxKeyRow("Menu key", "cfg_menu", &g_cfg.menuKey, VkName, p)) config::Save();
    ImGui::TextDisabled("INSERT still toggles this menu");

    NyxSection("SAVE / LOAD", &p);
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
            char pth[MAX_PATH];
            std::snprintf(pth, sizeof(pth), "config\\%s.cfg", clean);
            setMsg(config::Save(pth) ? "Saved named config" : "Save failed", false);
        }
        ImGui::SameLine();
        if (NyxButton("Load named", { half, 28.f }))
        {
            char clean[32]; sanitize(cfgName, clean, sizeof(clean));
            char pth[MAX_PATH];
            std::snprintf(pth, sizeof(pth), "config\\%s.cfg", clean);
            bool ok = config::Load(pth);
            setMsg(ok ? "Loaded named config" : "Named config not found - settings kept", !ok);
        }
    }

    NyxSection("EXISTING CONFIGS", &p);
    {
        std::vector<std::string> files;
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator("config", ec))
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
            ImGui::SameLine();
            float avail = ImGui::GetContentRegionAvail().x;
            float delW = 56.f, loadW = 64.f;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - delW - ImGui::GetStyle().ItemSpacing.x - loadW - ImGui::GetStyle().ItemSpacing.x);
            char pth[MAX_PATH];
            std::snprintf(pth, sizeof(pth), "config\\%s", fn.c_str());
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
                    std::filesystem::remove(pth, rec);
                    s_armedDelete.clear();
                    setMsg("Config deleted", false);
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
    }

    NyxSection("STATUS", &p);
    ImGui::TextDisabled("PID %lu   placeId %llu   gameId %llu", g_mem.pid,
                        (unsigned long long)g_lastPlaceId, (unsigned long long)g_lastGameId);
    ImGui::TextDisabled("Offsets: %s",
        offsets::Ready() ? offsets::ClientVersion().c_str() : "fetching...");
    ImGui::TextDisabled("BedWars: %s",
        g_isBedWars == 1 ? "yes" : (g_isBedWars == 0 ? "NO" : "unknown"));
    ImGui::TextDisabled("Players cached: %zu   ESP targets: %zu", g_cache.size(), g_players.size());
    ImGui::TextDisabled("NYX v%s  |  ImGui %s", NYX_VERSION, IMGUI_VERSION);

    NyxSection("DANGER ZONE", &p);
    {
        static bool s_armedReset = false;
        static bool s_armedDestroy = false;
        float avail = ImGui::GetContentRegionAvail().x;
        float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (NyxButton(s_armedReset ? "Click again to reset" : "Reset settings",
                      { half, 28.f }, s_armedReset, &p))
        {
            if (!s_armedReset) { s_armedReset = true; s_armedDestroy = false; }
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
        ImGui::SameLine();
        if (NyxButton(s_armedDestroy ? "Click again to unload" : "Destroy / Unload",
                      { half, 28.f }, true, &p))
        {
            if (!s_armedDestroy) { s_armedDestroy = true; s_armedReset = false; }
            else g_running = false;
        }
    }
}

static void DrawMenu(const NyxPalette& p)
{
    static float s_alpha = 0.f;
    if (!g_cfg.menuVisible) { s_alpha = 0.f; return; }
    if (g_cfg.uiAnimations)
        s_alpha += (g_cfg.uiOpacity - s_alpha) * ImGui::GetIO().DeltaTime * 10.f;
    else
        s_alpha = g_cfg.uiOpacity;
    if (s_alpha < 0.02f) s_alpha = 0.02f;

    ImGuiWindowFlags wf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse;
    const float lh = ImGui::GetTextLineHeight();
    const float titleH = lh * 2.f + 26.f; // two text lines + padding, font-relative
    const float sideW = 184.f;

    // Size once per launch, clamped to the screen. v52's fixed 880x680 with
    // a 700x500 minimum could exceed small-scaled displays and slice the
    // right/bottom edges (letters cropped at the border).
    static bool s_placed = false;
    float maxW = std::max(320.f, (float)g_width - 24.f);
    float maxH = std::max(320.f, (float)g_height - 24.f);
    float menuW = std::min(std::min(920.f, (float)g_width * 0.66f), maxW);
    float menuH = std::min(std::min(700.f, (float)g_height * 0.84f), maxH);
    menuW = std::max(menuW, std::min(720.f * g_cfg.uiScale, maxW));
    menuH = std::max(menuH, std::min(540.f * g_cfg.uiScale, maxH));
    if (!s_placed)
    {
        s_placed = true;
        ImGui::SetNextWindowSize({ menuW, menuH }, ImGuiCond_Always);
        ImGui::SetNextWindowPos(
            { (g_width - menuW) * 0.5f, std::max(12.f, (g_height - menuH) * 0.5f) },
            ImGuiCond_Always);
    }
    ImGui::SetNextWindowSizeConstraints(
        { std::min(720.f * g_cfg.uiScale, maxW), std::min(540.f * g_cfg.uiScale, maxH) },
        { maxW, maxH });
    ImGui::SetNextWindowBgAlpha(s_alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.f, 0.f });
    ImGui::Begin("##nyx_menu", nullptr, wf);
    ImGui::PopStyleVar();

    ImVec2 wp = ImGui::GetWindowPos();
    float ww = ImGui::GetWindowWidth();
    float wh = ImGui::GetWindowHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 acc = ImGui::ColorConvertFloat4ToU32(p.accent);
    ImU32 brd = ImGui::ColorConvertFloat4ToU32(p.border);
    ImU32 txt = ImGui::ColorConvertFloat4ToU32(p.text);
    ImU32 dim = ImGui::ColorConvertFloat4ToU32(p.textDim);

    dl->AddRectFilled({ wp.x + 5.f, wp.y + 7.f }, { wp.x + ww + 5.f, wp.y + wh + 7.f },
                      IM_COL32(0, 0, 0, 70), 12.f);

    // drag handle across the title bar
    {
        ImGui::SetCursorScreenPos(wp);
        ImGui::InvisibleButton("##hdrdrag", { ww - 160.f, titleH });
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            ImGui::SetWindowPos({ wp.x + d.x, wp.y + d.y });
        }
    }

    // ── title bar ──
    {
        dl->AddRectFilled(wp, { wp.x + ww, wp.y + titleH },
                          ImGui::ColorConvertFloat4ToU32(p.bg2), 0.f);
        dl->AddRectFilled({ wp.x, wp.y }, { wp.x + 4.f, wp.y + titleH }, acc, 0.f);
        dl->AddLine({ wp.x, wp.y + titleH }, { wp.x + ww, wp.y + titleH }, brd, 1.f);

        if (g_nyxFontBold) ImGui::PushFont(g_nyxFontBold);
        dl->AddText({ wp.x + 16.f, wp.y + 9.f }, txt, "NYX");
        if (g_nyxFontBold) ImGui::PopFont();
        char sub[64];
        std::snprintf(sub, sizeof(sub), "v%s  -  BEDWARS EXTERNAL", NYX_VERSION);
        // second line sits a full line-height below the first - v52 put it
        // at a fixed +26px, slicing its descenders at font scale > 1
        dl->AddText({ wp.x + 16.f, wp.y + 9.f + lh + 2.f }, dim, sub);

        const char* spTxt = g_cfg.streamproof ? "STREAMPROOF" : "LIVE";
        ImU32 spCol = g_cfg.streamproof
            ? ImGui::ColorConvertFloat4ToU32(p.yellow)
            : ImGui::ColorConvertFloat4ToU32(p.green);
        ImVec2 spSz = ImGui::CalcTextSize(spTxt);
        float pillW = spSz.x + 20.f, pillH = lh + 8.f;
        float pillX = wp.x + ww - 42.f - pillW, pillY = wp.y + (titleH - pillH) * 0.5f;
        dl->AddRectFilled({ pillX, pillY }, { pillX + pillW, pillY + pillH },
                          IM_COL32(0, 0, 0, 90), 11.f);
        dl->AddRect({ pillX, pillY }, { pillX + pillW, pillY + pillH }, spCol, 11.f, 0, 1.f);
        dl->AddText({ pillX + 10.f, pillY + (pillH - lh) * 0.5f }, spCol, spTxt);
        ImGui::SetCursorScreenPos({ pillX, pillY });
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0, 0, 0, 0));
        if (ImGui::InvisibleButton("##strmpill", { pillW, pillH }))
        {
            g_cfg.streamproof = !g_cfg.streamproof;
            g_overlay.ApplyStreamproof();
            config::Save();
        }
        ImGui::PopStyleColor(3);

        ImGui::SetCursorScreenPos({ wp.x + ww - 34.f, wp.y + (titleH - 22.f) * 0.5f });
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.2f, 0.2f, 0.9f));
        if (ImGui::SmallButton("X")) g_cfg.menuVisible = false;
        ImGui::PopStyleColor(2);
    }

    // ── sidebar ──
    static int s_tab = 0;
    static const char* kTabs[] = { "Aimbot", "Visuals", "Hitbox", "Movement", "Keybinds", "Config" };
    ImGui::SetCursorScreenPos({ wp.x, wp.y + titleH });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12.f, 12.f });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.sidebar);
    ImGui::BeginChild("##side", { sideW, wh - titleH }, false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 10.f, 6.f });
    ImGui::InputTextWithHint("##search", "Search features...", g_nyxSearch, sizeof(g_nyxSearch));
    ImGui::PopStyleVar();
    ImGui::Dummy({ 0.f, 6.f });

    float tabW = std::max(80.f, ImGui::GetContentRegionAvail().x);
    float tabH = std::max(34.f, lh + 18.f);
    for (int i = 0; i < 6; ++i)
    {
        bool sel = (s_tab == i);
        if (ImGui::Selectable(kTabs[i], sel, 0, { tabW, tabH }))
            s_tab = i;
        if (sel)
        {
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRectFilled(
                { mn.x - 12.f, mn.y + 4.f }, { mn.x - 9.f, mx.y - 4.f }, acc, 1.5f);
        }
        ImGui::Dummy({ 0.f, 2.f });
    }

    // sidebar footer status, anchored by line heights (not fixed pixels)
    {
        float footerH = lh * 4.f + 22.f + ImGui::GetStyle().ItemSpacing.y * 4.f;
        // anchor to the child's bottom edge (local coords) so the last
        // line can never spill past the window border when tabs are tall
        float targetY = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - footerH;
        if (ImGui::GetCursorPosY() < targetY) ImGui::SetCursorPosY(targetY);
        bool att = g_mem.IsAttached();
        ImDrawList* sdl = ImGui::GetWindowDrawList();
        ImVec2 cur = ImGui::GetCursorScreenPos();
        ImU32 dot = att ? ImGui::ColorConvertFloat4ToU32(p.green)
                        : ImGui::ColorConvertFloat4ToU32(p.red);
        sdl->AddCircleFilled({ cur.x + 5.f, cur.y + lh * 0.5f }, 4.f, dot);
        ImGui::SetCursorScreenPos({ cur.x + 16.f, cur.y });
        ImGui::TextUnformatted(att ? "Attached" : "Detached");
        ImGui::SetCursorScreenPos(cur);
        ImGui::Dummy({ 0.f, lh + 2.f });
        char fpsBuf[32];
        std::snprintf(fpsBuf, sizeof(fpsBuf), "%.0f FPS", ImGui::GetIO().Framerate);
        ImGui::TextDisabled("%s", fpsBuf);
        ImGui::TextDisabled("BedWars: %s",
            g_isBedWars == 1 ? "yes" : (g_isBedWars == 0 ? "no" : "unknown"));
        ImGui::TextDisabled("%s", offsets::Ready() ? offsets::ClientVersion().c_str() : "Offsets: fetching");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(); // sidebar WindowPadding

    // ── content ──
    ImGui::SetCursorScreenPos({ wp.x + sideW, wp.y + titleH });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 18.f, 16.f });
    ImGui::BeginChild("##content", { ww - sideW, wh - titleH }, false);
    bool searching = NyxSearchActive();
    auto runTab = [&](int idx, const char* title, void (*fn)(const NyxPalette&)) {
        if (searching)
        {
            NyxSection(title, &p);
            fn(p);
            ImGui::Dummy({ 0.f, 10.f });
        }
        else if (s_tab == idx)
        {
            fn(p);
        }
    };
    runTab(0, "AIMBOT", DrawAimbotTab);
    runTab(1, "VISUALS", DrawVisualsTab);
    runTab(2, "HITBOX", DrawHitboxTab);
    runTab(3, "MOVEMENT", DrawMovementTab);
    runTab(4, "KEYBINDS", DrawKeybindsTab);
    runTab(5, "CONFIG", DrawConfigTab);
    ImGui::EndChild();
    ImGui::PopStyleVar(); // content WindowPadding

    ImGui::End();
}

// ------------------------------------------------------------- dx11 host --
static LRESULT WINAPI WndProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return true;
    switch (msg)
    {
    case WM_DESTROY: g_running = false; PostQuitMessage(0); return 0;
    case WM_SIZE:
        if (g_overlay.device && msg != SIZE_MINIMIZED && w != SIZE_MINIMIZED)
        {
            if (g_overlay.rtv) { g_overlay.rtv->Release(); g_overlay.rtv = nullptr; }
            g_overlay.swapChain->ResizeBuffers(0, LOWORD(l), HIWORD(l), DXGI_FORMAT_UNKNOWN, 0);
            ID3D11Texture2D* back = nullptr;
            g_overlay.swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
            if (back) { g_overlay.device->CreateRenderTargetView(back, nullptr, &g_overlay.rtv); back->Release(); }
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
    wc.lpszClassName = L"NYXOverlay";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        wc.lpszClassName, L"NYX", WS_POPUP,
        0, 0, sw, sh, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;

    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    MARGINS m{ -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &m);
    ShowWindow(hwnd, SW_SHOW);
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
    if (FAILED(hr)) return false;

    ID3D11Texture2D* back = nullptr;
    swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    device->CreateRenderTargetView(back, nullptr, &rtv);
    back->Release();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    {
        ImGuiIO& io0 = ImGui::GetIO();
        ImFont* mainFont = io0.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.0f);
        if (!mainFont) io0.Fonts->AddFontDefault();
        g_nyxFontBold = io0.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 16.0f);
        io0.Fonts->Build();
    }
    ApplyNyxTheme(CurrentPalette());
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(device, ctx);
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

void Overlay::SetClickThrough(bool clickThrough)
{
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (clickThrough) ex |= WS_EX_TRANSPARENT;
    else ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongW(hwnd, GWL_EXSTYLE, ex);
}

void Overlay::Run()
{
    Log("[nyx] === v%s starting ===", NYX_VERSION);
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

        bool focused = GameFocused();

        bool justRebound = g_nyxJustRebound;
        g_nyxJustRebound = false;
        static bool prevMenuKey = false, prevIns = false;
        bool menuKey = focused && key_down(g_cfg.menuKey);
        bool insKey = focused && key_down(VK_INSERT);
        if (!justRebound && ((menuKey && !prevMenuKey) || (insKey && !prevIns)))
        {
            g_cfg.menuVisible = !g_cfg.menuVisible;
            SetClickThrough(!g_cfg.menuVisible);
        }
        prevMenuKey = menuKey; prevIns = insKey;

        // offsets fetch on its own cadence (attach can invalidate via hint)
        static DWORD lastFetch = 0;
        if (!offsets::Ready() && GetTickCount() - lastFetch > 15000)
        {
            lastFetch = GetTickCount();
            Log("[nyx] offsets fetch: %s", offsets::Fetch() ? "ok" : "FAILED");
        }

        // auto-attach
        static DWORD lastTry = 0;
        if (!g_mem.IsAttached() && GetTickCount() - lastTry > 1000)
        {
            lastTry = GetTickCount();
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
                if (!offsets::Ready()) offsets::Fetch();
                bool r = sdk::Resolve();
                auto& w = sdk::Get();
                Log("[nyx] resolve=%d dm=0x%llx ws=0x%llx pl=0x%llx lp=0x%llx cam=0x%llx offsets=%s",
                    (int)r, (unsigned long long)w.dataModel, (unsigned long long)w.workspace,
                    (unsigned long long)w.players, (unsigned long long)w.localPlayer,
                    (unsigned long long)w.camera, offsets::ClientVersion().c_str());
            }
        }
        else if (g_mem.IsAttached())
        {
            static DWORD lastResolve = 0;
            if (GetTickCount() - lastResolve > 1500) { lastResolve = GetTickCount(); sdk::Resolve(); }

            static DWORD lastCollect = 0;
            if (focused && GetTickCount() - lastCollect > 16)
            {
                lastCollect = GetTickCount();
                CollectPlayers();
            }

            if (focused && g_cfg.objEsp)
            {
                static DWORD lastObjScan = 0, lastDropScan = 0;
                DWORD now = GetTickCount();
                if (now - lastObjScan > 4000) { lastObjScan = now; ScanObjectEsp(); }
                if (now - lastDropScan > 2500) { lastDropScan = now; ScanItemDrops(); }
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
            g_players.clear();
            g_cache.clear();
            g_npcs.clear();
            g_objEsp.clear();
            g_itemDrops.clear();
            g_localHrpAddr = 0;
            g_hitboxActive = false;
            g_killauraActive = false;
            RestoreHitboxBursts();
            RestoreHitboxes();
        }

        if (focused && (g_cfg.aimbotWallCheck || g_cfg.aimbotRaycast || g_cfg.espVisCheck))
            UpdateOccluders();

        if (g_mem.IsAttached()) TickHitboxBursts(false);

        if (focused)
        {
            RunHitbox();
            // input-moving features pause while the menu is open - the aim
            // assist would otherwise fight your cursor inside the GUI
            if (!g_cfg.menuVisible)
            {
                RunKillaura();
                if (!g_killauraActive) RunAimbot();
                RunHitfix();
                RunTrigger();
            }
            RunMovement();
            RunAntiAfk();
            RunAntiVoid();
        }

        // theme / scale hot-reload
        {
            static int s_lastTheme = -1;
            static float s_lastScale = -1.f;
            static bool s_lastOverride = false;
            static float s_lastAccent[3] = { -1.f, -1.f, -1.f };
            if (g_cfg.uiTheme != s_lastTheme || g_cfg.uiScale != s_lastScale ||
                g_cfg.accentOverride != s_lastOverride ||
                g_cfg.accent[0] != s_lastAccent[0] || g_cfg.accent[1] != s_lastAccent[1] ||
                g_cfg.accent[2] != s_lastAccent[2])
            {
                ApplyNyxTheme(CurrentPalette());
                ImGui::GetIO().FontGlobalScale = g_cfg.uiScale;
                s_lastTheme = g_cfg.uiTheme;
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
        if (g_mem.IsAttached() && focused) { DrawEsp(bg); DrawObjEsp(bg); DrawHitboxEsp(bg); DrawSkeletonEsp(bg); }

        if (g_cfg.hudEnabled)
        {
            NyxPalette pal = CurrentPalette();
            DrawWatermark(pal);
            DrawKeybindList(pal);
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

        DrawMenu(CurrentPalette());

        ImGui::Render();
        const float clear[4] = { 0.f, 0.f, 0.f, 0.f };
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swapChain->Present(0, 0);
        Sleep(1);

        if (!focused && !g_cfg.menuVisible && !g_mem.IsAttached()) Sleep(8);
    }

    RestoreHitboxBursts();
    RestoreHitboxes();
    g_mem.Detach();
}

void Overlay::Shutdown()
{
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (rtv) rtv->Release();
    if (swapChain) swapChain->Release();
    if (ctx) ctx->Release();
    if (device) device->Release();
    if (hwnd) DestroyWindow(hwnd);
}
