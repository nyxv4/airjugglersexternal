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
constexpr uintptr_t Primitive = 0x178;
constexpr uintptr_t Transparency = 0x118;
constexpr uintptr_t PrimPosition = 0xd4;
constexpr uintptr_t PrimSize = 0x1c4;
constexpr uintptr_t PrimRotation = 0xb0;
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
struct V3 { float x,y,z; };
int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    if (!dm) { printf("no dm\n"); return 0; }
    uintptr_t pl=0;
    for (auto c : kids(dm)) if (cls(c)=="Players") pl=c;
    uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
    std::string pn = name(lp);
    uintptr_t ch = g_mem.ReadPtr(lp + 0x2d0);
    printf("lp='%s' ch=%llx '%s'\n", pn.c_str(), (unsigned long long)ch, name(ch).c_str());
    for (auto c : kids(ch))
    {
        std::string cn = name(c), cc = cls(c);
        uintptr_t prim = g_mem.ReadPtr(c + O::Primitive);
        if (!prim) { printf("  %-24s [%s] no prim\n", cn.c_str(), cc.c_str()); continue; }
        V3 pos = g_mem.Read<V3>(prim + O::PrimPosition);
        V3 siz = g_mem.Read<V3>(prim + O::PrimSize);
        float rot[9]{}; g_mem.Read(prim + O::PrimRotation, rot, sizeof(rot));
        float tr = g_mem.Read<float>(c + O::Transparency);
        printf("  %-24s [%-10s] pos %8.2f %8.2f %8.2f  size %6.2f %6.2f %6.2f  transp %.2f\n",
            cn.c_str(), cc.c_str(), pos.x,pos.y,pos.z, siz.x,siz.y,siz.z, tr);
    }
    return 0;
}
