#include "memory.h"
#include <Windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <unordered_set>

namespace O {
constexpr uintptr_t FDM_Pointer = 0x9b1ef88;
constexpr uintptr_t FDM_RealDataModel = 0x1f8;
constexpr uintptr_t NameContainer = 0x68;
constexpr uintptr_t ClassDescriptor = 0x18;
constexpr uintptr_t ClassName = 0x8;
constexpr uintptr_t ChildrenStart = 0x70;
constexpr uintptr_t ChildrenEnd = 0x8;
constexpr uintptr_t Player_LocalPlayer = 0x118;
constexpr uintptr_t ComponentMap = 0x38;
constexpr uintptr_t Workspace_CurrentCamera = 0x4b0;
constexpr uintptr_t Player_TeamColor = 0x3ec;
constexpr uintptr_t Player_Neutral = 0x409;
constexpr uintptr_t Player_FOV = 0x39c;
}
static bool printable(const std::string& s)
{
    if (s.empty() || s.size() > 300) return false;
    for (char c : s) if ((unsigned char)c < 32 || (unsigned char)c > 126) return false;
    return true;
}
static std::string robx(uintptr_t a)
{
    std::string s = g_mem.ReadRobloxString(a);
    if (printable(s)) return s;
    int len = g_mem.Read<int>(a + 0x10);
    int cap = g_mem.Read<int>(a + 0x18);
    uintptr_t ptr = cap >= 16 ? g_mem.ReadPtr(a) : a;
    if (len > 0 && len < 300 && ptr > 0x10000)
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
static std::string name(uintptr_t a)
{
    uintptr_t nc = g_mem.ReadPtr(a + O::NameContainer);
    if (nc) { std::string s = robx(nc); if (printable(s)) return s; uintptr_t p = g_mem.ReadPtr(nc); if (p) { s = robx(p); if (printable(s)) return s; } }
    return "";
}
static std::string cls(uintptr_t a)
{
    uintptr_t cd = g_mem.ReadPtr(a + O::ClassDescriptor);
    if (!cd) return "";
    std::string s = robx(cd + O::ClassName);
    if (printable(s)) return s;
    uintptr_t p = g_mem.ReadPtr(cd + O::ClassName);
    if (p) { s = robx(p); if (printable(s)) return s; }
    return "";
}
static std::vector<uintptr_t> kids(uintptr_t a)
{
    std::vector<uintptr_t> out;
    uintptr_t c = g_mem.ReadPtr(a + O::ChildrenStart);
    if (!c) return out;
    uintptr_t b = g_mem.ReadPtr(c), e = g_mem.ReadPtr(c + O::ChildrenEnd);
    if (!b || e <= b || e - b > 0x200000) return out;
    for (uintptr_t p = b; p < e && out.size() < 2000; p += 0x10)
    { uintptr_t v = g_mem.ReadPtr(p); if (v > 0x10000) out.push_back(v); }
    return out;
}
static void hexdump(const unsigned char* buf, int n)
{
    for (int i = 0; i < n; i += 16)
    {
        printf("      +%02x:", i);
        for (int j = 0; j < 16 && i+j < n; j++) printf(" %02x", buf[i+j]);
        printf("  |");
        for (int j = 0; j < 16 && i+j < n; j++) { unsigned char c=buf[i+j]; printf("%c", c>=32&&c<127?c:'.'); }
        printf("|\n");
    }
}
static void dumpAttrs(uintptr_t inst, bool verbose)
{
    uintptr_t compMap = g_mem.ReadPtr(inst + O::ComponentMap);
    if (!compMap) return;
    uintptr_t start = g_mem.ReadPtr(compMap), end = g_mem.ReadPtr(compMap + 8);
    if (!start || end <= start || end - start > 0x10000) return;
    for (uintptr_t e = start; e < end; e += 0x10)
    {
        uint16_t id = g_mem.Read<uint16_t>(e + 8);
        if (id != 0xB) continue;
        uintptr_t attrs = g_mem.ReadPtr(e);
        bool isMap = g_mem.Read<uint8_t>(attrs) != 0;
        uintptr_t entries = 0; int len = 0;
        if (isMap) { len = g_mem.Read<int>(attrs + 8); entries = g_mem.ReadPtr(attrs + 0x28); }
        else { len = g_mem.Read<int>(attrs + 0x10); entries = g_mem.ReadPtr(attrs + 8); }
        printf("  ATTRS '%s' [%s] isMap=%d len=%d entries=%llx\n", name(inst).c_str(), cls(inst).c_str(),
            (int)isMap, len, (unsigned long long)entries);
        if (!entries || len <= 0 || len > 64) return;
        for (int i = 0; i < len; i++)
        {
            uintptr_t ep = entries + (uintptr_t)i * 0x58;
            unsigned char buf[0x58];
            if (!g_mem.Read(ep, buf, sizeof(buf))) continue;
            uintptr_t kp = *(uintptr_t*)buf;
            std::string k = kp > 0x10000 ? g_mem.ReadString(kp, 96) : "";
            if (!printable(k)) continue;
            std::string lk;
            for (char c : k) lk += (char)tolower((unsigned char)c);
            bool interesting = verbose || lk.find("kit") != std::string::npos ||
                lk.find("team") != std::string::npos || lk.find("class") != std::string::npos ||
                lk.find("weapon") != std::string::npos || lk.find("sword") != std::string::npos ||
                lk.find("level") != std::string::npos || lk.find("role") != std::string::npos;
            if (!interesting) continue;
            printf("    ENTRY %d key='%s'\n", i, k.c_str());
            std::string v = robx(ep + 0x18);
            printf("      as-string='%s'  qword18=%llx qword20=%llx qword28=%llx dbl20=%.3f int20=%d\n",
                v.c_str(), (unsigned long long)(*(uint64_t*)(buf+0x18)),
                (unsigned long long)(*(uint64_t*)(buf+0x20)),
                (unsigned long long)(*(uint64_t*)(buf+0x28)),
                *(double*)(buf+0x20), *(int*)(buf+0x20));
            if (verbose) hexdump(buf, sizeof(buf));
        }
    }
}
static bool isInstance(uintptr_t p)
{
    if (p < 0x10000 || p > 0x7FFFFFFFFFFF) return false;
    std::string c = cls(p);
    return !c.empty() && c.size() < 48;
}
int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    if (!dm) { printf("no dm\n"); return 0; }
    printf("DM children:\n");
    uintptr_t ws=0, pl=0, rs=0, teams=0;
    for (auto c : kids(dm))
    {
        std::string cl = cls(c), nm = name(c);
        printf("  '%s' [%s] %llx\n", nm.c_str(), cl.c_str(), (unsigned long long)c);
        if (cl=="Workspace") ws=c;
        if (cl=="Players") pl=c;
        if (cl=="ReplicatedStorage") rs=c;
        if (cl=="Teams") teams=c;
    }
    uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
    uintptr_t cam = g_mem.ReadPtr(ws + O::Workspace_CurrentCamera);
    printf("\nlp='%s' teamColor=%d neutral=%d fov(lp+39c)=%.4f\n", name(lp).c_str(),
        (int)g_mem.Read<uint32_t>(lp + O::Player_TeamColor),
        (int)g_mem.Read<uint8_t>(lp + O::Player_Neutral),
        g_mem.Read<float>(lp + O::Player_FOV));
    printf("camera='%s' pos=(%.1f %.1f %.1f) fov39c=%.4f fov128=%.4f\n", name(cam).c_str(),
        g_mem.Read<float>(cam+0xe4), g_mem.Read<float>(cam+0xe8), g_mem.Read<float>(cam+0xec),
        g_mem.Read<float>(cam+0x39c), g_mem.Read<float>(cam+0x128));
    printf("camera floats 0x100..0x180 in [0.5,2.5]:");
    for (uintptr_t off = 0x100; off <= 0x180; off += 4)
    {
        float f = g_mem.Read<float>(cam + off);
        if (f >= 0.5f && f <= 2.5f) printf(" %x=%.4f", (unsigned)off, f);
    }
    printf("\n\nTeams service: %llx\n", (unsigned long long)teams);
    if (teams)
        for (auto t : kids(teams)) printf("  team '%s' [%s] %llx\n", name(t).c_str(), cls(t).c_str(), (unsigned long long)t);

    printf("\nlocal player attrs (verbose):\n");
    dumpAttrs(lp, true);
    printf("\nenemy players (interesting only):\n");
    int n=0;
    for (auto p : kids(pl))
    {
        if (cls(p) != "Player" || p == lp || n >= 6) continue;
        printf("player '%s' teamColor=%d neutral=%d\n", name(p).c_str(),
            (int)g_mem.Read<uint32_t>(p + O::Player_TeamColor),
            (int)g_mem.Read<uint8_t>(p + O::Player_Neutral));
        dumpAttrs(p, false);
        n++;
    }
    printf("\nscan player+0x100..0x4f0 pointers for class 'Team':\n");
    for (auto p : kids(pl))
    {
        if (cls(p) != "Player") continue;
        for (uintptr_t off = 0x100; off <= 0x4f0; off += 8)
        {
            uintptr_t v = g_mem.ReadPtr(p + off);
            if (!isInstance(v)) continue;
            std::string cl = cls(v);
            if (cl == "Team" || cl == "TeamColors")
                printf("  '%s' +%x -> %llx [%s] name='%s'\n", name(p).c_str(), (unsigned)off,
                    (unsigned long long)v, cl.c_str(), name(v).c_str());
        }
    }
    printf("\nworkspace roots of interest:\n");
    for (auto c : kids(ws))
    {
        std::string nm = name(c), cl = cls(c);
        if (nm.find("Kit") != std::string::npos || nm.find("Team") != std::string::npos ||
            cl == "Folder" || cl == "Model")
            printf("  '%s' [%s] %llx children=%zu\n", nm.c_str(), cl.c_str(), (unsigned long long)c, kids(c).size());
    }
    printf("\nReplicatedStorage children:\n");
    for (auto c : kids(rs))
        printf("  '%s' [%s]\n", name(c).c_str(), cls(c).c_str());
    return 0;
}
