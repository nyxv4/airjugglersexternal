#include "memory.h"
#include <Windows.h>
#include <cstdio>
#include <string>
#include <vector>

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

static void tryMap(const char* tag, uintptr_t comp)
{
    int len = g_mem.Read<int>(comp + 8);
    printf("%s comp=%llx isMap=%d len@8=%d\n", tag, (unsigned long long)comp, g_mem.Read<int>(comp), len);
    for (int po = 0x10; po <= 0x28; po += 8)
    {
        uintptr_t entries = g_mem.ReadPtr(comp + po);
        if (entries < 0x10000 || entries > 0x7fffffffffffULL) continue;
        printf("  entries@+%02x = %llx\n", po, (unsigned long long)entries);
        for (int i = 0; i < (len > 0 && len < 20 ? len : 5); i++)
        {
            uintptr_t e = entries + (uintptr_t)i * 0x58;
            uintptr_t kp = g_mem.ReadPtr(e);
            std::string k = kp > 0x10000 ? g_mem.ReadString(kp, 64) : "";
            std::string v = robx(e + 0x18);
            printf("    [%d] e=%llx keyptr=%llx key='%s' val='%s'\n", i,
                   (unsigned long long)e, (unsigned long long)kp, k.c_str(), v.c_str());
        }
    }
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    uintptr_t pl=0; for (auto c : kids(dm)) if (cls(c)=="Players") pl=c;
    uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
    printf("lp='%s' %llx\n", name(lp).c_str(), (unsigned long long)lp);
    uintptr_t compMap = g_mem.ReadPtr(lp + 0x38);
    uintptr_t start = g_mem.ReadPtr(compMap), end = g_mem.ReadPtr(compMap + 8);
    for (uintptr_t e = start; e < end; e += 0x10)
    {
        uint16_t id = g_mem.Read<uint16_t>(e + 8);
        uintptr_t comp = g_mem.ReadPtr(e);
        char tag[32]; snprintf(tag, 32, "id=%u", (unsigned)id);
        tryMap(tag, comp);
    }
    return 0;
}
