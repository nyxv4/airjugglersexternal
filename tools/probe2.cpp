#include "memory.h"
#include <Windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <cmath>

namespace O {
constexpr uintptr_t FDM_Pointer = 0x9b1ef88;
constexpr uintptr_t FDM_RealDataModel = 0x1f8;
constexpr uintptr_t Instance_NameContainer = 0x68;
constexpr uintptr_t Instance_ClassDescriptor = 0x18;
constexpr uintptr_t Instance_ClassName = 0x8;
constexpr uintptr_t Instance_ChildrenStart = 0x70;
constexpr uintptr_t Instance_ChildrenEnd = 0x8;
constexpr uintptr_t Player_LocalPlayer = 0x118;
constexpr uintptr_t Workspace_CurrentCamera = 0x4b0;
constexpr uintptr_t Camera_Position = 0xe4;
constexpr uintptr_t Camera_Rotation = 0xc0;
constexpr uintptr_t Camera_FieldOfView = 0x39c;
constexpr uintptr_t Primitive_Position = 0xd4;
constexpr uintptr_t Primitive_Size = 0x1c4;
}

static bool printable(const std::string& s)
{
    if (s.empty() || s.size() > 80) return false;
    for (char c : s) if (c < 32 || c > 126) return false;
    return true;
}

static std::string robx(uintptr_t a)
{
    std::string s = g_mem.ReadRobloxString(a);
    if (printable(s)) return s;
    int len = g_mem.Read<int>(a + 0x10);
    int cap = g_mem.Read<int>(a + 0x18);
    uintptr_t ptr = cap >= 16 ? g_mem.ReadPtr(a) : a;
    if (len > 0 && len < 100 && ptr > 0x10000)
    {
        std::string out; out.resize(len);
        SIZE_T got = 0;
        ReadProcessMemory(g_mem.hProcess, (LPCVOID)ptr, out.data(), len, &got);
        out.resize(got);
        auto nul = out.find('\0'); if (nul != std::string::npos) out.resize(nul);
        if (printable(out)) return out;
    }
    return "";
}

static std::string name(uintptr_t inst)
{
    if (!inst) return "";
    uintptr_t nc = g_mem.ReadPtr(inst + O::Instance_NameContainer);
    if (nc) {
        std::string s = robx(nc);
        if (printable(s)) return s;
        uintptr_t p = g_mem.ReadPtr(nc);
        if (p) { s = robx(p); if (printable(s)) return s; }
    }
    return "";
}

static std::string cls(uintptr_t inst)
{
    if (!inst) return "";
    uintptr_t cd = g_mem.ReadPtr(inst + O::Instance_ClassDescriptor);
    if (!cd) return "";
    std::string s = robx(cd + O::Instance_ClassName);
    if (printable(s)) return s;
    uintptr_t p = g_mem.ReadPtr(cd + O::Instance_ClassName);
    if (p) { s = robx(p); if (printable(s)) return s; }
    return "";
}

static std::vector<uintptr_t> children(uintptr_t inst)
{
    std::vector<uintptr_t> out;
    uintptr_t container = g_mem.ReadPtr(inst + O::Instance_ChildrenStart);
    if (!container) return out;
    uintptr_t begin = g_mem.ReadPtr(container);
    uintptr_t end = g_mem.ReadPtr(container + O::Instance_ChildrenEnd);
    if (!begin || end <= begin || end - begin > 0x200000) return out;
    for (uintptr_t e = begin; e < end && out.size() < 500; e += 0x10)
    {
        uintptr_t c = g_mem.ReadPtr(e);
        if (c > 0x10000) out.push_back(c);
    }
    return out;
}

struct Vec3 { float x, y, z; };
struct Vec2 { float x, y; };

static HWND RobloxWindow(DWORD pid)
{
    struct Ctx { DWORD pid; HWND best; long area; } c{ pid, nullptr, 0 };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Ctx* c = (Ctx*)lp;
        DWORD p = 0; GetWindowThreadProcessId(h, &p);
        if (p != c->pid || !IsWindowVisible(h)) return TRUE;
        RECT r{}; if (!GetClientRect(h, &r)) return TRUE;
        long a = (r.right - r.left) * (r.bottom - r.top);
        if (a > c->area) { c->area = a; c->best = h; }
        return TRUE;
    }, (LPARAM)&c);
    return c.best;
}

struct Cam { Vec3 pos; float rot[9]; float fov; };

static bool ReadCam(uintptr_t cam, Cam& c)
{
    if (!cam) return false;
    c.pos = g_mem.Read<Vec3>(cam + O::Camera_Position);
    g_mem.Read(cam + O::Camera_Rotation, c.rot, sizeof(c.rot));
    c.fov = g_mem.Read<float>(cam + O::Camera_FieldOfView);
    if (c.fov < 1.f || c.fov > 179.f) c.fov = 70.f;
    float len0 = sqrtf(c.rot[0]*c.rot[0]+c.rot[1]*c.rot[1]+c.rot[2]*c.rot[2]);
    float len1 = sqrtf(c.rot[3]*c.rot[3]+c.rot[4]*c.rot[4]+c.rot[5]*c.rot[5]);
    return len0 > 0.8f && len0 < 1.2f && len1 > 0.8f && len1 < 1.2f;
}

static bool Project(const Cam& c, const Vec3& w, float rw, float rh, Vec2& out)
{
    float dx = w.x - c.pos.x, dy = w.y - c.pos.y, dz = w.z - c.pos.z;
    // Roblox CFrame rotation is column-major: columns are right, up, back
    float x = dx*c.rot[0] + dy*c.rot[3] + dz*c.rot[6];
    float y = dx*c.rot[1] + dy*c.rot[4] + dz*c.rot[7];
    float z = -(dx*c.rot[2] + dy*c.rot[5] + dz*c.rot[8]);
    if (z <= 0.01f) return false;
    float tanY = tanf(c.fov * 3.14159265f / 360.f);
    float aspect = rw / rh;
    float nx = (x / z) / (tanY * aspect);
    float ny = (y / z) / tanY;
    out.x = rw * 0.5f + nx * rw * 0.5f;
    out.y = rh * 0.5f - ny * rh * 0.5f;
    return true;
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    printf("pid=%lu base=%llx\n", g_mem.pid, (unsigned long long)g_mem.base);

    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    printf("fdm=%llx dm=%llx name='%s' class='%s'\n",
           (unsigned long long)fdm, (unsigned long long)dm, name(dm).c_str(), cls(dm).c_str());
    if (!dm) return 0;

    uintptr_t ws = 0, pl = 0;
    for (auto c : children(dm))
    {
        std::string cl = cls(c);
        if (cl == "Workspace") ws = c;
        if (cl == "Players") pl = c;
    }
    uintptr_t cam = ws ? g_mem.ReadPtr(ws + O::Workspace_CurrentCamera) : 0;
    uintptr_t lp = pl ? g_mem.ReadPtr(pl + O::Player_LocalPlayer) : 0;
    printf("ws=%llx pl=%llx cam=%llx lp=%llx '%s'\n",
           (unsigned long long)ws, (unsigned long long)pl,
           (unsigned long long)cam, (unsigned long long)lp, name(lp).c_str());

    printf("scan lp pointers [0x100..0x500] class Model/Team:\n");
    for (int off = 0x100; off <= 0x500; off += 8)
    {
        uintptr_t v = g_mem.ReadPtr(lp + off);
        if (v < 0x10000 || v > 0x7fffffffffffULL || v == lp) continue;
        std::string cl = cls(v);
        if (cl == "Model" || cl == "Team" || cl == "Humanoid")
            printf("  lp+%03x -> %llx '%s' [%s]\n", off, (unsigned long long)v,
                   name(v).c_str(), cl.c_str());
    }

    // scan a sample enemy player for Team/Model offsets too
    int scanned = 0;
    for (auto p : children(pl))
    {
        if (cls(p) != "Player" || p == lp) continue;
        if (scanned++ >= 2) break;
        printf("enemy '%s' scan:\n", name(p).c_str());
        for (int off = 0x100; off <= 0x500; off += 8)
        {
            uintptr_t v = g_mem.ReadPtr(p + off);
            if (v < 0x10000 || v > 0x7fffffffffffULL || v == p) continue;
            std::string cl = cls(v);
            if (cl == "Model" || cl == "Team" || cl == "Humanoid")
                printf("  p+%03x -> %llx '%s' [%s]\n", off, (unsigned long long)v,
                       name(v).c_str(), cl.c_str());
        }
    }

    HWND hwnd = RobloxWindow(g_mem.pid);
    RECT rc{}; POINT pt{};
    GetClientRect(hwnd, &rc); ClientToScreen(hwnd, &pt);
    float rw = (float)(rc.right - rc.left), rh = (float)(rc.bottom - rc.top);
    printf("hwnd=%p client=%0.fx%0.f at %ld,%ld title='%ls'\n",
           hwnd, rw, rh, pt.x, pt.y, L"");

    Cam c{};
    if (!ReadCam(cam, c)) { printf("camera read failed\n"); return 0; }
    printf("cam pos %.2f %.2f %.2f fov %.1f\n", c.pos.x, c.pos.y, c.pos.z, c.fov);
    printf("rot %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f\n",
           c.rot[0],c.rot[1],c.rot[2],c.rot[3],c.rot[4],c.rot[5],c.rot[6],c.rot[7],c.rot[8]);

    // project local HRP
    auto charOf = [&](uintptr_t p) -> uintptr_t {
        std::string pn = name(p);
        for (int off = 0x100; off <= 0x500; off += 8)
        {
            uintptr_t v = g_mem.ReadPtr(p + off);
            if (v < 0x10000 || v > 0x7fffffffffffULL || v == p) continue;
            if (cls(v) == "Model" && (name(v) == pn || pn.empty())) return v;
        }
        return 0;
    };
    auto partPos = [&](uintptr_t part) -> Vec3 {
        uintptr_t prim = g_mem.ReadPtr(part + 0x178);
        return prim ? g_mem.Read<Vec3>(prim + O::Primitive_Position) : Vec3{};
    };
    auto findPart = [&](uintptr_t ch, const char* n) -> uintptr_t {
        for (auto c : children(ch)) if (name(c) == n) return c;
        return 0;
    };

    uintptr_t lch = charOf(lp);
    printf("local char=%llx '%s' [%s]\n", (unsigned long long)lch, name(lch).c_str(), cls(lch).c_str());
    if (lch)
    {
        uintptr_t hrp = findPart(lch, "HumanoidRootPart");
        Vec3 p = partPos(hrp);
        Vec2 s{};
        bool ok = Project(c, p, rw, rh, s);
        printf("local HRP pos %.1f %.1f %.1f -> screen %.1f %.1f ok=%d (center %.1f %.1f)\n",
               p.x,p.y,p.z, s.x,s.y, ok, rw*0.5f, rh*0.5f);
    }

    int shown = 0;
    for (auto p : children(pl))
    {
        if (cls(p) != "Player" || p == lp || shown >= 8) continue;
        uintptr_t ch = charOf(p);
        if (!ch) continue;
        uintptr_t head = findPart(ch, "Head");
        uintptr_t hrp = findPart(ch, "HumanoidRootPart");
        if (!head || !hrp) continue;
        Vec3 hp = partPos(head), rp = partPos(hrp);
        Vec2 hs{}, rs{};
        bool hok = Project(c, hp, rw, rh, hs);
        bool rok = Project(c, rp, rw, rh, rs);
        printf("enemy %-18s ch=%llx head %.1f %.1f %.1f -> %d (%.1f,%.1f) root -> %d (%.1f,%.1f)\n",
               name(p).c_str(), (unsigned long long)ch, hp.x,hp.y,hp.z, hok, hs.x,hs.y, rok, rs.x,rs.y);
        shown++;
    }
    return 0;
}
