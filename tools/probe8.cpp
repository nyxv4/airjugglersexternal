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
constexpr uintptr_t Player_TeamColor = 0x3ec;
constexpr uintptr_t Player_Neutral = 0x409;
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
    for (uintptr_t p = b; p < e && out.size() < 1000; p += 0x10)
    { uintptr_t v = g_mem.ReadPtr(p); if (v > 0x10000) out.push_back(v); }
    return out;
}

static void dumpAttrs(uintptr_t inst)
{
    uintptr_t compMap = g_mem.ReadPtr(inst + O::ComponentMap);
    if (!compMap) return;
    uintptr_t start = g_mem.ReadPtr(compMap), end = g_mem.ReadPtr(compMap + 8);
    if (!start || end <= start || end - start > 0x10000) return;
    for (uintptr_t e = start; e < end; e += 0x10)
    {
        uint16_t id = g_mem.Read<uint16_t>(e + 8);
        if (id != 9) continue;
        uintptr_t attrs = g_mem.ReadPtr(e);
        bool isMap = g_mem.Read<uint8_t>(attrs) != 0;
        uintptr_t entries = 0; int len = 0;
        if (isMap) { len = g_mem.Read<int>(attrs + 8); entries = g_mem.ReadPtr(attrs + 0x18); }
        else { len = g_mem.Read<int>(attrs + 0x10); entries = g_mem.ReadPtr(attrs + 8); }
        printf("  ATTRS inst=%llx '%s' [%s] isMap=%d len=%d entries=%llx\n",
            (unsigned long long)inst, name(inst).c_str(), cls(inst).c_str(), isMap, len, (unsigned long long)entries);
        if (!entries || len <= 0 || len > 64) return;
        for (int i = 0; i < len; i++)
        {
            uintptr_t ep = entries + (uintptr_t)i * 0x58;
            uintptr_t kp = g_mem.ReadPtr(ep);
            std::string k = kp > 0x10000 ? g_mem.ReadString(kp, 96) : "";
            std::string v = robx(ep + 0x18);
            printf("    attr[%d] key='%s' val='%s'\n", i, k.c_str(), v.c_str());
        }
    }
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    if (!dm) { printf("no dm\n"); return 0; }
    uintptr_t ws=0, pl=0, rs=0;
    for (auto c : kids(dm))
    {
        std::string cl = cls(c);
        if (cl=="Workspace") ws=c;
        if (cl=="Players") pl=c;
        if (cl=="ReplicatedStorage") rs=c;
    }
    uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
    printf("lp='%s' teamColor=%d neutral=%d\n", name(lp).c_str(),
        (int)g_mem.Read<uint32_t>(lp + O::Player_TeamColor),
        (int)g_mem.Read<uint8_t>(lp + O::Player_Neutral));
    int shown = 0;
    for (auto p : kids(pl))
    {
        if (cls(p) != "Player") continue;
        printf("player '%s' teamColor=%d neutral=%d\n", name(p).c_str(),
            (int)g_mem.Read<uint32_t>(p + O::Player_TeamColor),
            (int)g_mem.Read<uint8_t>(p + O::Player_Neutral));
        dumpAttrs(p);
        if (++shown >= 6) break;
    }

    printf("scan workspace + replicatedstorage for attributes...\n");
    for (uintptr_t root : { ws, rs })
    {
        if (!root) continue;
        struct F { uintptr_t inst; int d; };
        std::vector<F> st{ {root, 0} };
        std::unordered_set<uintptr_t> seen;
        int budget = 6000, found = 0;
        while (!st.empty() && budget-- > 0)
        {
            F f = st.back(); st.pop_back();
            if (!seen.insert(f.inst).second) continue;
            dumpAttrs(f.inst);
            if (f.d < 5)
                for (auto c : kids(f.inst)) st.push_back({c, f.d+1});
            if (++found > 4000) break;
        }
    }
    printf("done\n");
    return 0;
}
