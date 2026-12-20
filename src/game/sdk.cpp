#include "sdk.h"
#include "offsets.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

#define OFF(cls, field) offsets::Get(cls, field)

static bool printable(const std::string& s)
{
    if (s.empty() || s.size() > 128) return false;
    for (char c : s) if ((unsigned char)c < 32 || (unsigned char)c > 126) return false;
    return true;
}

std::string Instance::GetName() const
{
    if (!valid()) return "";
    // verified layout: NameContainer holds a pointer to a std::string-like
    // object; current clients also keep an inline short-string buffer
    uintptr_t nc = OFF("Instance", "NameContainer");
    if (nc)
    {
        uintptr_t nameObj = g_mem.ReadPtr(addr + nc);
        if (nameObj)
        {
            std::string s = g_mem.ReadRobloxString(nameObj);
            if (printable(s)) return s;
        }
    }
    uintptr_t nameOff = OFF("Instance", "Name");
    if (nameOff)
    {
        std::string s = g_mem.ReadRobloxString(addr + nameOff);
        if (printable(s)) return s;
        uintptr_t namePtr = g_mem.ReadPtr(addr + nameOff);
        if (namePtr) { s = g_mem.ReadRobloxString(namePtr); if (printable(s)) return s; }
    }
    return "";
}

std::string Instance::GetClassName() const
{
    if (!valid()) return "";
    uintptr_t classDesc = g_mem.ReadPtr(addr + OFF("Instance", "ClassDescriptor"));
    if (classDesc == 0) return "";
    uintptr_t off = OFF("Instance", "ClassName");
    std::string s = g_mem.ReadRobloxString(classDesc + off);
    if (printable(s)) return s;
    uintptr_t namePtr = g_mem.ReadPtr(classDesc + off);
    if (namePtr) { s = g_mem.ReadRobloxString(namePtr); if (printable(s)) return s; }
    return "";
}

std::vector<Instance> Instance::GetChildren() const
{
    std::vector<Instance> out;
    if (!valid()) return out;
    uintptr_t container = g_mem.ReadPtr(addr + OFF("Instance", "ChildrenStart"));
    if (container == 0) return out;
    // container points at a vector: begin@0, end@+8. The old code compared
    // the end element pointer against the container address (different heaps)
    // and rejected every instance, which made Resolve see zero children.
    uintptr_t begin = g_mem.ReadPtr(container);
    uintptr_t end   = g_mem.ReadPtr(container + OFF("Instance", "ChildrenEnd"));
    if (begin == 0 || end <= begin || end - begin > 0x400000) return out;
    for (uintptr_t entry = begin, n = 0;
         entry && entry < end && n < 2048; entry += 0x10, n++)
    {
        uintptr_t inst = g_mem.ReadPtr(entry);
        if (inst > 0x10000) out.emplace_back(inst);
    }
    return out;
}

Instance Instance::FindFirstChild(const std::string& name) const
{
    for (auto& c : GetChildren())
        if (c.GetName() == name) return c;
    return Instance(0);
}

Instance Instance::FindFirstChildOfClass(const std::string& cls) const
{
    for (auto& c : GetChildren())
        if (c.GetClassName() == cls) return c;
    return Instance(0);
}

Instance Instance::GetCharacter() const
{
    if (!valid()) return Instance(0);
    return Instance(g_mem.ReadPtr(addr + OFF("Player", "ModelInstance")));
}

Instance Instance::GetLocalPlayer() const
{
    if (!valid()) return Instance(0);
    return Instance(g_mem.ReadPtr(addr + OFF("Player", "LocalPlayer")));
}

Instance Instance::GetHumanoid() const
{
    return GetCharacter().FindFirstChildOfClass("Humanoid");
}

float Instance::GetHealth() const { return g_mem.Read<float>(GetHumanoid().addr + OFF("Humanoid", "Health")); }
float Instance::GetMaxHealth() const { return g_mem.Read<float>(GetHumanoid().addr + OFF("Humanoid", "MaxHealth")); }
uintptr_t Instance::GetTeam() const
{
    uintptr_t off = OFF("Player", "Team");
    return off ? g_mem.ReadPtr(addr + off) : 0;
}

// ---- replicated attributes ----
// Entry layout verified live on version-70bb79661b974de9:
//   key   @ +0x00 (C++ string view / std::string)
//   value @ +0x18 (std::string for string attrs; variant bits otherwise)
//   size  = +0x58
namespace AttrOff {
    constexpr uintptr_t ComponentMap       = 0x38;
    constexpr uint16_t  ComponentIdAttrs   = 11; // 0xB on current clients
    constexpr size_t    EntrySize          = 0x10;
    constexpr uintptr_t IsMap              = 0x0;
    constexpr uintptr_t MapLength          = 0x8;
    constexpr uintptr_t MapAttributes      = 0x28;
    constexpr uintptr_t ArrAttributes      = 0x8;
    constexpr uintptr_t ArrLength          = 0x10;
    constexpr uintptr_t AttrSize           = 0x58;
    constexpr uintptr_t AttrKey            = 0x0;
    constexpr uintptr_t AttrValue          = 0x18;
    constexpr int       MaxAttrs           = 96;
}

static bool AttrPrintable(const std::string& s)
{
    if (s.empty() || s.size() > 200) return false;
    for (char c : s) if ((unsigned char)c < 32 || (unsigned char)c > 126) return false;
    return true;
}

// Read a replicated attribute value. Strings use the normal C++ string
// layout; numbers are encoded in the same 8 bytes at AttrValue (doubles for
// Level/GroupRank, small ints for TeamID, bools as 0/1).
static std::string ReadAttrValue(uintptr_t addr)
{
    std::string s = g_mem.ReadRobloxString(addr);
    if (AttrPrintable(s)) return s;

    uint64_t u = g_mem.Read<uint64_t>(addr);
    if (u <= 0xFFFFFFFFull)
    {
        // bool / integer attribute
        return std::to_string((unsigned)u);
    }

    double d = g_mem.Read<double>(addr);
    if (std::isfinite(d) && std::fabs(d) >= 1e-9 && std::fabs(d) <= 1e12)
    {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.6g", d);
        return buf;
    }
    return "";
}

void NyxAttrDebug(const char* fmt, ...);

// Try to parse one component as the replicated-attributes store.
// v53: the component id for attributes keeps moving between client builds
// (11 on older clients, 9 on version-70bb79661b974de9 - verified live), so
// hardcoding it silently returned zero attributes, which killed kit ESP,
// TeamID team checks and Bedwars content detection all at once. Instead we
// try the known ids first, then every component, and keep whichever parse
// yields the most printable keys. The winning id is cached for the session.
static int s_attrCompId = -1;

static bool TryParseAttrComp(uintptr_t comp, bool mapLayout,
                             std::vector<std::pair<std::string, std::string>>& out)
{
    if (!comp || comp < 0x10000) return false;
    uintptr_t entries;
    int len;
    if (mapLayout)
    {
        entries = g_mem.ReadPtr(comp + AttrOff::MapAttributes);
        len     = (int)g_mem.Read<uint32_t>(comp + AttrOff::MapLength);
    }
    else
    {
        entries = g_mem.ReadPtr(comp + AttrOff::ArrAttributes);
        len     = (int)g_mem.Read<uint32_t>(comp + AttrOff::ArrLength);
    }
    if (!entries || entries < 0x10000 || len <= 0 || len > AttrOff::MaxAttrs) return false;

    std::vector<std::pair<std::string, std::string>> cand;
    for (int i = 0; i < len; i++)
    {
        uintptr_t e = entries + (uintptr_t)i * AttrOff::AttrSize;
        uintptr_t keyPtr = g_mem.ReadPtr(e + AttrOff::AttrKey);
        if (keyPtr < 0x10000) continue;
        std::string key = g_mem.ReadString(keyPtr, 96);
        if (!AttrPrintable(key)) continue;
        cand.emplace_back(key, ReadAttrValue(e + AttrOff::AttrValue));
    }
    if (cand.size() < 2) return false;
    out = std::move(cand);
    return true;
}

std::vector<std::pair<std::string, std::string>> Instance::GetAttributes(bool debug) const
{
    std::vector<std::pair<std::string, std::string>> out;
    if (!valid()) return out;

    uintptr_t compMap = g_mem.ReadPtr(addr + AttrOff::ComponentMap);
    if (debug) NyxAttrDebug("inst=%llx compmap=%llx", (unsigned long long)addr, (unsigned long long)compMap);
    if (!compMap) return out;
    uintptr_t start = g_mem.ReadPtr(compMap);
    uintptr_t end   = g_mem.ReadPtr(compMap + 8);
    if (debug) NyxAttrDebug("  vec start=%llx end=%llx", (unsigned long long)start, (unsigned long long)end);
    if (!start || end <= start || end - start > 0x10000) return out;

    struct CompRef { uint16_t id; uintptr_t comp; };
    CompRef comps[32];
    int nComp = 0;
    for (uintptr_t e = start; e < end && nComp < 32; e += AttrOff::EntrySize)
    {
        uint16_t id = g_mem.Read<uint16_t>(e + 8);
        uintptr_t comp = g_mem.ReadPtr(e);
        if (debug) NyxAttrDebug("  entry=%llx comp=%llx id=%u", (unsigned long long)e, (unsigned long long)comp, (unsigned)id);
        comps[nComp++] = { id, comp };
    }

    auto tryComp = [&](uintptr_t comp) -> bool {
        if (TryParseAttrComp(comp, true, out)) return true;
        return TryParseAttrComp(comp, false, out);
    };

    // 1) cached winning id, then historically-known ids - fast path
    const uint16_t preferred[] = { 9, 11 };
    if (s_attrCompId >= 0)
        for (auto& c : comps)
            if ((int)c.id == s_attrCompId && tryComp(c.comp)) return out;
    for (uint16_t pid : preferred)
        for (auto& c : comps)
            if (c.id == pid && tryComp(c.comp))
            {
                s_attrCompId = pid;
                return out;
            }

    // 2) full scan: whichever component parses as attributes with the
    //    most keys wins (and becomes the cached id if it has one)
    std::vector<std::pair<std::string, std::string>> best;
    int bestId = -1;
    for (auto& c : comps)
    {
        std::vector<std::pair<std::string, std::string>> cand;
        bool ok = TryParseAttrComp(c.comp, true, cand) || TryParseAttrComp(c.comp, false, cand);
        if (ok && cand.size() > best.size())
        {
            best = std::move(cand);
            bestId = c.id;
        }
    }
    if (!best.empty())
    {
        if (bestId >= 0) s_attrCompId = bestId;
        if (debug) NyxAttrDebug("attrcomp id=%d keys=%zu (autodetected)", bestId, best.size());
        return best;
    }
    return out;
}

static uintptr_t PartPrimitive(uintptr_t part)
{
    return part ? g_mem.ReadPtr(part + OFF("BasePart", "Primitive")) : 0;
}

Vec3 Instance::PartPosition(uintptr_t part)
{
    uintptr_t prim = PartPrimitive(part);
    return prim ? g_mem.Read<Vec3>(prim + OFF("Primitive", "Position")) : Vec3{};
}

Vec3 Instance::PartSize(uintptr_t part)
{
    uintptr_t prim = PartPrimitive(part);
    return prim ? g_mem.Read<Vec3>(prim + OFF("Primitive", "Size")) : Vec3{};
}

float Instance::PartTransparency(uintptr_t part)
{
    return part ? g_mem.Read<float>(part + OFF("BasePart", "Transparency")) : 1.f;
}

// ---------------- sdk ----------------

namespace sdk
{
    static World w;
    static uintptr_t s_modelOff = 0;
    static uintptr_t s_teamOff = 0;
    static uintptr_t s_modelPlayer = 0;
    static uintptr_t s_lastFdm = 0;   // raw fake-datamodel read - diagnostics
    static int s_resolveStage = 0;    // 0 none 1 fdm 2 dm 3 ws/pl 4 lp 5 ok
    uintptr_t LastFdm() { return s_lastFdm; }
    int ResolveStage() { return s_resolveStage; }

    // Player.ModelInstance is not in rbxoffsets. Find the self-pointer by
    // looking for a Model whose name matches the player and that owns a
    // Humanoid + root part. The offset is stable per client build, so cache it.
    static uintptr_t DetectModelOffset(uintptr_t player)
    {
        std::string pname = Instance(player).GetName();
        for (uintptr_t off = 0x1f0; off <= 0x430; off += 8)
        {
            uintptr_t c = g_mem.ReadPtr(player + off);
            if (c < 0x10000) continue;
            Instance ci(c);
            if (ci.GetClassName() != "Model") continue;
            if (!pname.empty() && ci.GetName() != pname) continue;
            auto kids = ci.GetChildren();
            bool hum = false, root = false;
            for (auto& k : kids)
            {
                std::string cn = k.GetName();
                if (k.GetClassName() == "Humanoid") hum = true;
                if (cn == "HumanoidRootPart" || cn == "Head") root = true;
            }
            if (hum && root) return off;
        }
        return 0;
    }

    // Player.Team vanished from current dumps. Scan for a pointer to a Team
    // instance; when the client is in a lobby there are no Team objects yet,
    // so this quietly returns 0 and the ESP falls back to TeamColor/TeamID.
    static uintptr_t DetectTeamOffset(uintptr_t player)
    {
        for (uintptr_t off = 0x100; off <= 0x500; off += 8)
        {
            uintptr_t t = g_mem.ReadPtr(player + off);
            if (t < 0x10000) continue;
            if (Instance(t).GetClassName() == "Team") return off;
        }
        return 0;
    }

    bool Resolve()
    {
        s_resolveStage = 0;
        if (!g_mem.IsAttached() || !offsets::Ready()) return false;

        uintptr_t fdm = g_mem.ReadPtr(g_mem.base + OFF("FakeDataModel", "Pointer"));
        s_lastFdm = fdm;
        s_resolveStage = 1;
        uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + OFF("FakeDataModel", "RealDataModel")) : 0;
        if (!dm) return false;
        s_resolveStage = 2;

        uintptr_t ws = 0, pl = 0;
        Instance dmI(dm);
        for (auto& c : dmI.GetChildren())
        {
            std::string cl = c.GetClassName();
            if (cl == "Workspace") ws = c.addr;
            else if (cl == "Players") pl = c.addr;
        }
        if (!ws || !pl) return false;
        s_resolveStage = 3;

        uintptr_t cam = g_mem.ReadPtr(ws + OFF("Workspace", "CurrentCamera"));
        uintptr_t lp = g_mem.ReadPtr(pl + OFF("Player", "LocalPlayer"));
        if (!lp) return false;
        s_resolveStage = 4;

        // Dynamic offsets. Once found, install overrides so every existing
        // OFF("Player","ModelInstance") / OFF("Player","Team") call works.
        if (!s_modelOff || s_modelPlayer != lp)
        {
            uintptr_t found = DetectModelOffset(lp);
            if (found) { s_modelOff = found; s_modelPlayer = lp; }
        }
        if (s_modelOff)
            offsets::SetOverride("Player", "ModelInstance", s_modelOff);
        else
        {
            // Known current-version fallback. Record the player we tried it
            // on so Resolve doesn't redo the expensive offset scan (72
            // candidates x child walks) every 1.5s; a real re-attach or a
            // new local player re-runs detection.
            s_modelOff = 0x2d0;
            s_modelPlayer = lp;
            offsets::SetOverride("Player", "ModelInstance", s_modelOff);
        }

        if (!s_teamOff)
        {
            uintptr_t found = DetectTeamOffset(lp);
            // cache the result (the old code never stored it, so the scan
            // re-ran on every Resolve - 1.5s - forever)
            if (found) { s_teamOff = found; offsets::SetOverride("Player", "Team", found); }
        }

        uintptr_t localChar = g_mem.ReadPtr(lp + s_modelOff);
        w = { dm, ws, pl, cam, lp, localChar };
        bool ok = w.workspace && w.players && w.localPlayer && w.camera;
        if (ok) s_resolveStage = 5;
        return ok;
    }

    const World& Get() { return w; }

    std::vector<Instance> GetPlayers()
    {
        std::vector<Instance> out;
        if (!w.players) return out;
        for (auto& c : Instance(w.players).GetChildren())
            if (c.GetClassName() == "Player") out.push_back(c);
        return out;
    }

    HWND RobloxWindow()
    {
        static HWND cached = nullptr;
        static DWORD cachedPid = 0;
        if (cached && IsWindow(cached) && cachedPid == g_mem.pid) return cached;

        struct EnumCtx { DWORD pid; HWND best; long bestArea; };
        EnumCtx ctx{ g_mem.pid, nullptr, 0 };
        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = (EnumCtx*)lp;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid != c->pid || !IsWindowVisible(hwnd)) return TRUE;
            RECT rc{};
            if (!GetClientRect(hwnd, &rc)) return TRUE;
            long area = (rc.right - rc.left) * (rc.bottom - rc.top);
            if (area > c->bestArea) { c->bestArea = area; c->best = hwnd; }
            return TRUE;
        }, (LPARAM)&ctx);
        cached = ctx.best;
        cachedPid = g_mem.pid;
        return cached;
    }

    bool Projector::Init()
    {
        valid = false;
        HWND hwnd = RobloxWindow();
        if (!hwnd || !w.camera) return false;
        RECT rc{}; POINT pt{};
        if (!GetClientRect(hwnd, &rc) || !ClientToScreen(hwnd, &pt)) return false;
        rw = (float)(rc.right - rc.left);
        rh = (float)(rc.bottom - rc.top);
        ox = (float)pt.x; oy = (float)pt.y;
        if (rw < 2.f || rh < 2.f) return false;

        camPos = g_mem.Read<Vec3>(w.camera + OFF("Camera", "Position"));
        g_mem.Read(w.camera + OFF("Camera", "Rotation"), rot, sizeof(rot));

        // Player.CameraFieldOfView is a replicated float property (70 default)
        uintptr_t fovOff = OFF("Player", "CameraFieldOfView");
        float f = fovOff ? g_mem.Read<float>(w.localPlayer + fovOff) : 70.f;
        if (!(f >= 10.f && f <= 130.f)) f = 70.f;
        fov = f;
        valid = true;
        return true;
    }

    bool Projector::Project(const Vec3& world, Vec2& out) const
    {
        if (!valid) { out = { -1, -1 }; return false; }
        Vec3 d{ world.x - camPos.x, world.y - camPos.y, world.z - camPos.z };
        // CFrame is stored column-major; rows are the camera basis vectors.
        float right = d.x * rot[0] + d.y * rot[3] + d.z * rot[6];
        float up    = d.x * rot[1] + d.y * rot[4] + d.z * rot[7];
        float fwd   = -(d.x * rot[2] + d.y * rot[5] + d.z * rot[8]);
        if (fwd <= 0.05f) { out = { -1, -1 }; return false; }

        float tanY = std::tan(fov * 3.14159265358979323846f / 360.f);
        float aspect = rw / rh;
        float ndcX = right / (fwd * tanY * aspect);
        float ndcY = up / (fwd * tanY);
        out.x = (ndcX * 0.5f + 0.5f) * rw + ox;
        out.y = (-ndcY * 0.5f + 0.5f) * rh + oy;
        return true;
    }

    bool WorldToScreen(const Vec3& world, Vec2& out)
    {
        // Aim/aimbot calls this a handful of times per frame. Snapshot the
        // camera ~120hz so a 16ms ESP frame reuses one projection.
        static Projector pj;
        static DWORD tick = 0;
        DWORD now = GetTickCount();
        if (!pj.valid || now - tick > 8)
        {
            tick = now;
            pj.Init();
        }
        return pj.Project(world, out);
    }

    Vec3 LocalPlayerPos()
    {
        if (!w.localPlayer) return {};
        auto ch = Instance(w.localPlayer).GetCharacter();
        if (!ch) return {};
        auto hrp = ch.FindFirstChild("HumanoidRootPart");
        if (!hrp) hrp = ch.FindFirstChild("Torso");
        return hrp ? Instance::PartPosition(hrp.addr) : Vec3{};
    }
}
