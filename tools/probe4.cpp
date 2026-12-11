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
static void dumpTree(uintptr_t inst, int depth, int maxDepth)
{
    std::string cl = cls(inst);
    std::string n = name(inst);
    std::string val;
    if (cl == "StringValue") val = robx(inst + 0xa0);
    else if (cl == "IntValue" || cl == "NumberValue") { int v = g_mem.Read<int>(inst + 0xa0); val = std::to_string(v); }
    else if (cl == "BoolValue") { bool v = g_mem.Read<uint8_t>(inst + 0xa0) != 0; val = v ? "true" : "false"; }
    printf("%*s'%s' [%s]%s%s\n", depth*2, "", n.c_str(), cl.c_str(),
           val.empty()?"":" value=", val.c_str());
    if (depth >= maxDepth) return;
    for (auto c : kids(inst)) dumpTree(c, depth+1, maxDepth);
}

int main()
{
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + O::FDM_Pointer);
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + O::FDM_RealDataModel) : 0;
    if (!dm) { printf("no dm\n"); return 0; }
    uintptr_t ws=0, pl=0;
    for (auto c : kids(dm)) { std::string cl = cls(c); if (cl=="Workspace") ws=c; if (cl=="Players") pl=c; }
    uintptr_t lp = g_mem.ReadPtr(pl + O::Player_LocalPlayer);
    printf("LOCAL '%s' tree:\n", name(lp).c_str());
    dumpTree(lp, 1, 3);

    // find local character model offset dynamically
    std::string pn = name(lp);
    uintptr_t ch = 0;
    for (int off = 0x100; off <= 0x500; off += 8)
    {
        uintptr_t v = g_mem.ReadPtr(lp + off);
        if (v < 0x10000 || v == lp) continue;
        if (cls(v) == "Model" && name(v) == pn) { ch = v; printf("char offset 0x%x -> %llx\n", off, (unsigned long long)v); break; }
    }
    if (ch) { printf("CHARACTER tree:\n"); dumpTree(ch, 1, 2); }

    int n = 0;
    for (auto p : kids(pl))
    {
        if (cls(p) != "Player" || p == lp || n >= 5) continue;
        printf("ENEMY '%s' tree:\n", name(p).c_str());
        dumpTree(p, 1, 2);
        n++;
    }
    return 0;
}
