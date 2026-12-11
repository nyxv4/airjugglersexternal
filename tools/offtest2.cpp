#include "sdk.h"
#include "offsets.h"
#include "memory.h"
#include <cstdio>

void NyxAttrDebug(const char*, ...) {}

int main()
{
    if (!offsets::Fetch()) { printf("fetch failed\n"); return 1; }
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + offsets::Get("FakeDataModel", "Pointer"));
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + offsets::Get("FakeDataModel", "RealDataModel")) : 0;
    printf("base=0x%llx fdm=0x%llx dm=0x%llx\n",
        (unsigned long long)g_mem.base, (unsigned long long)fdm, (unsigned long long)dm);
    if (!dm) return 1;
    Instance dmI(dm);
    printf("dm name='%s' class='%s'\n", dmI.GetName().c_str(), dmI.GetClassName().c_str());
    auto kids = dmI.GetChildren();
    printf("dm children=%zu\n", kids.size());
    for (size_t i = 0; i < kids.size() && i < 10; ++i)
        printf("  #%zu name='%s' class='%s' addr=0x%llx\n", i,
            kids[i].GetName().c_str(), kids[i].GetClassName().c_str(),
            (unsigned long long)kids[i].addr);
    bool r = sdk::Resolve();
    auto& w = sdk::Get();
    printf("resolve=%d ws=0x%llx pl=0x%llx lp=0x%llx cam=0x%llx\n", (int)r,
        (unsigned long long)w.workspace, (unsigned long long)w.players,
        (unsigned long long)w.localPlayer, (unsigned long long)w.camera);
    if (w.localPlayer)
        printf("local name='%s'\n", Instance(w.localPlayer).GetName().c_str());
    return 0;
}
