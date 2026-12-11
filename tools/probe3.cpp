#include "memory.h"
#include <Windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <cstdint>

namespace O {
constexpr uintptr_t FDM_Pointer = 0x9b1ef88;
constexpr uintptr_t FDM_RealDataModel = 0x1f8;
constexpr uintptr_t NameContainer = 0x68;
constexpr uintptr_t ClassDescriptor = 0x18;
constexpr uintptr_t ClassName = 0x8;
constexpr uintptr_t ChildrenStart = 0x70;
constexpr uintptr_t ChildrenEnd = 0x8;
constexpr uintptr_t Player_LocalPlayer = 0x118;
}

static bool printable(const std::string& s)
{
    if (s.empty() || s.size() > 200) return false;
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
    if (len > 0 && len < 200 && ptr > 0x10000)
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
    for (uintptr_t p = b; p < e && out.size() < 500; p += 0x10)
    { uintptr_t v = g_mem.ReadPtr(p); if (v > 0x10000) out.push_back(v); }
    return out;
}

// attribute layout from sdk.cpp
static void dumpAttrs(const char* tag, uintptr_t inst)
{
    printf("attrs %s inst=%llx '%s' [%s]\n", tag, (unsigned long long)inst, name(inst).c_str(), cls(inst).c_str());
    uintptr_t compMap = g_mem.ReadPtr(inst + 0x38);
    printf("  compMap=%llx\n", (unsigned long long)compMap);
    if (!compMap) return;
    uintptr_t start = g_mem.ReadPtr(compMap);
    uintptr_t end = g_mem.ReadPtr(compMap + 8);
    printf("  comp vec=%llx..%llx\n", (unsigned long long)start, (unsigned long long)end);
    if (!start || end <= start || end - start > 0x10000) return;
    uintptr_t attrs = 0;
    for (uintptr_t e = start; e < end; e += 0x10)
    {
        uint16_t id = g_mem.Read<uint16_t>(e + 8);
        uintptr_t comp = g_mem.ReadPtr(e);
        printf("  comp entry %llx -> %llx id=%u\n", (unsigned long long)e, (unsigned long long)comp, (unsigned)id);
        if (id == 9) attrs = comp;
    }
    if (!attrs) { printf("  no attrs component\n"); return; }
    bool isMap = g_mem.Read<uint8_t>(attrs) != 0;
    uintptr_t entries; int len;
    if (isMap) { entries = g_mem.ReadPtr(attrs + 0x18); len = g_mem.Read<int>(attrs + 0x8); }
    else { entries = g_mem.ReadPtr(attrs + 0x8); len = g_mem.Read<int>(attrs + 0x10); }
    printf("  attrComp=%llx isMap=%d len=%d entries=%llx\n", (unsigned long long)attrs, isMap, len, (unsigned long long)entries);
    if (!entries || len <= 0 || len > 64) return;
    for (int i = 0; i < len; i++)
    {
        uintptr_t e = entries + (uintptr_t)i * 0x58;
        uintptr_t kp = g_mem.ReadPtr(e);
        std::string k = kp > 0x10000 ? g_mem.ReadString(kp, 64) : "";
        std::string v = robx(e + 0x18);
        printf("  attr[%d] key='%s' value='%s'\n", i, k.c_str(), v.c_str());
    }
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    if (!dm) { printf("no dm\n"); return 0; }

    uintptr_t ws = 0, pl = 0, teams = 0;
    for (auto c : kids(dm))
    {
        std::string cl = cls(c);
        printf("DM child '%s' [%s]\n", name(c).c_str(), cl.c_str());
        if (cl == "Workspace") ws = c;
        if (cl == "Players") pl = c;
        if (cl == "Teams") teams = c;
    }
    uintptr_t lp = pl ? g_mem.ReadPtr(pl + O::Player_LocalPlayer) : 0;
    printf("lp=%llx '%s'\n", (unsigned long long)lp, name(lp).c_str());

    if (teams)
    {
        printf("Teams service %llx:\n", (unsigned long long)teams);
        for (auto t : kids(teams)) printf("  team '%s' [%s]\n", name(t).c_str(), cls(t).c_str());
    }

    printf("player children:\n");
    for (auto c : kids(lp)) printf("  p '%s' [%s]\n", name(c).c_str(), cls(c).c_str());
    dumpAttrs("local", lp);

    int n = 0;
    for (auto p : kids(pl))
    {
        if (cls(p) != "Player" || p == lp || n >= 4) continue;
        printf("---- enemy '%s'\n", name(p).c_str());
        for (auto c : kids(p)) printf("  p '%s' [%s]\n", name(c).c_str(), cls(c).c_str());
        dumpAttrs("enemy", p);
        n++;
    }
    return 0;
}
