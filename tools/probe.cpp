#include "memory.h"
#include <Windows.h>
#include <cstdio>
#include <string>
#include <vector>

// current rbxoffsets verified dump for 0.750 (version-70bb79661b974de9)
namespace O {
constexpr uintptr_t VE_Pointer = 0;          // not in current dump
constexpr uintptr_t FDM_Pointer = 0x9b1ef88;
constexpr uintptr_t FDM_RealDataModel = 0x1f8;
constexpr uintptr_t Instance_NameContainer = 0x68;
constexpr uintptr_t Instance_Name = 0x0;
constexpr uintptr_t Instance_ClassDescriptor = 0x18;
constexpr uintptr_t Instance_ClassName = 0x8;
constexpr uintptr_t Instance_ChildrenStart = 0x70;
constexpr uintptr_t Instance_ChildrenEnd = 0x8;
constexpr uintptr_t Player_ModelInstance = 0x0; // unknown from dump? check
constexpr uintptr_t Player_LocalPlayer = 0x118;
constexpr uintptr_t Workspace_CurrentCamera = 0x4b0;
constexpr uintptr_t Camera_Position = 0xe4;
constexpr uintptr_t Camera_Rotation = 0xc0;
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
    std::string s = robx(inst + O::Instance_Name);
    if (printable(s)) return s;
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
    printf("  children: container=%llx begin=%llx end=%llx\n",
        (unsigned long long)container, (unsigned long long)begin, (unsigned long long)end);
    if (!begin || end <= begin || end - begin > 0x200000) return out;
    for (uintptr_t e = begin; e < end && out.size() < 500; e += 0x10)
    {
        uintptr_t c = g_mem.ReadPtr(e);
        if (c > 0x10000) out.push_back(c);
    }
    return out;
}

static void dumpInst(const char* label, uintptr_t a)
{
    printf("%s %llx name='%s' class='%s'\n", label, (unsigned long long)a,
           name(a).c_str(), cls(a).c_str());
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    printf("pid=%lu base=%llx size=%llx\n", g_mem.pid,
           (unsigned long long)g_mem.base, (unsigned long long)g_mem.moduleSize);

    uintptr_t fdmGlobal = g_mem.base + O::FDM_Pointer;
    uintptr_t fdm = g_mem.ReadPtr(fdmGlobal);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    printf("FDM global=%llx fdm=%llx dm=%llx\n",
           (unsigned long long)fdmGlobal, (unsigned long long)fdm, (unsigned long long)dm);

    if (!dm)
    {
        // try nearby candidates around the expected global and RealDataModel offsets
        for (int d = -0x40; d <= 0x40; d += 8)
        {
            uintptr_t p = g_mem.ReadPtr(fdmGlobal + d);
            if (p < 0x10000 || p > 0x7fffffffffffULL) continue;
            for (int r = 0x100; r <= 0x400; r += 8)
            {
                uintptr_t cand = g_mem.ReadPtr(p + r);
                if (cand < 0x10000 || cand > 0x7fffffffffffULL) continue;
                std::string n = name(cand), c = cls(cand);
                if (c == "DataModel" || n == "Game" || c == "Workspace") {
                    printf("CAND global%+d fdm=%llx off=%x dm=%llx name='%s' class='%s'\n",
                           d, (unsigned long long)p, r, (unsigned long long)cand, n.c_str(), c.c_str());
                }
            }
        }
        return 0;
    }

    dumpInst("dm:", dm);
    printf("raw qwords around dm:\n");
    for (int off = 0x40; off <= 0xa0; off += 8)
    {
        uintptr_t q = g_mem.ReadPtr(dm + off);
        printf("  +%03x: %llx\n", off, (unsigned long long)q);
    }
    printf("try vector at 0x70: begin=%llx end=%llx cap=%llx\n",
        (unsigned long long)g_mem.ReadPtr(dm + 0x70),
        (unsigned long long)g_mem.ReadPtr(dm + 0x78),
        (unsigned long long)g_mem.ReadPtr(dm + 0x80));
    {
        uintptr_t st = g_mem.ReadPtr(dm + 0x70);
        printf("try container at *(0x70): begin=%llx end=%llx cap=%llx\n",
            (unsigned long long)g_mem.ReadPtr(st + 0),
            (unsigned long long)g_mem.ReadPtr(st + 0x8),
            (unsigned long long)g_mem.ReadPtr(st + 0x10));
        uintptr_t st2 = g_mem.ReadPtr(dm + 0x78);
        printf("try container at *(0x78): +0=%llx +8=%llx +10=%llx\n",
            (unsigned long long)g_mem.ReadPtr(st2 + 0),
            (unsigned long long)g_mem.ReadPtr(st2 + 0x8),
            (unsigned long long)g_mem.ReadPtr(st2 + 0x10));
    }
    auto kids = children(dm);
    printf("dm children=%zu\n", kids.size());
    uintptr_t ws = 0, pl = 0;
    for (auto c : kids)
    {
        std::string n = name(c), cl = cls(c);
        printf("  child %llx '%s' [%s]\n", (unsigned long long)c, n.c_str(), cl.c_str());
        if (cl == "Workspace") ws = c;
        if (cl == "Players") pl = c;
    }

    if (ws)
    {
        dumpInst("workspace:", ws);
        uintptr_t cam = g_mem.ReadPtr(ws + O::Workspace_CurrentCamera);
        printf("camera ptr=%llx\n", (unsigned long long)cam);
        if (cam)
        {
            dumpInst("camera:", cam);
            float pos[3]{}, rot[9]{};
            ReadProcessMemory(g_mem.hProcess, (LPCVOID)(cam + O::Camera_Position), pos, sizeof(pos), nullptr);
            ReadProcessMemory(g_mem.hProcess, (LPCVOID)(cam + O::Camera_Rotation), rot, sizeof(rot), nullptr);
            printf("camera pos %.2f %.2f %.2f rot %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f\n",
                   pos[0],pos[1],pos[2], rot[0],rot[1],rot[2],rot[3],rot[4],rot[5],rot[6],rot[7],rot[8]);
            printf("camera raw around 0xe0..0x120:\n");
            for (int off = 0xa0; off <= 0x1a0; off += 0x10)
            {
                float vals[4]{};
                ReadProcessMemory(g_mem.hProcess, (LPCVOID)(cam + off), vals, sizeof(vals), nullptr);
                printf("  +%03x: %10.4f %10.4f %10.4f %10.4f\n", off, vals[0], vals[1], vals[2], vals[3]);
            }
        }
    }

    if (pl)
    {
        dumpInst("players:", pl);
        uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
        printf("localplayer ptr=%llx\n", (unsigned long long)lp);
        if (lp) dumpInst("  lp:", lp);
        auto pcs = children(pl);
        printf("player children=%zu\n", pcs.size());
        for (auto c : pcs)
            printf("  player %llx '%s' [%s]\n", (unsigned long long)c, name(c).c_str(), cls(c).c_str());

        if (lp)
        {
            float fov = g_mem.Read<float>(lp + 0x39c);
            printf("lp CameraFieldOfView=%.2f\n", fov);
            printf("scan lp fields for model pointers:\n");
            std::string lpName = name(lp);
            for (int off = 0; off < 0x500; off += 8)
            {
                uintptr_t q = g_mem.ReadPtr(lp + off);
                if (q < 0x10000 || q > 0x7fffffffffffULL) continue;
                std::string c = cls(q);
                if (c == "Model" || c == "Humanoid" || c == "Player")
                {
                    printf("  lp+%03x -> %llx '%s' [%s]\n", off, (unsigned long long)q,
                           name(q).c_str(), c.c_str());
                }
            }
            (void)lpName;

            if (ws)
            {
                auto wkids = children(ws);
                printf("workspace children=%zu\n", wkids.size());
                for (auto c : wkids)
                {
                    std::string cname = name(c), ccls = cls(c);
                    printf("  ws %llx '%s' [%s]\n", (unsigned long long)c, cname.c_str(), ccls.c_str());
                }
            }
        }
    }
    return 0;
}
