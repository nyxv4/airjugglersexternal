#include "offsets.h"
#include "memory.h"
#include <cstdio>

int main()
{
    if (!offsets::Fetch()) { printf("fetch failed\n"); return 1; }
    printf("ver=%s\n", offsets::ClientVersion().c_str());
    printf("fdm=0x%llx rdm=0x%llx lp=0x%llx cam=0x%llx\n",
        (unsigned long long)offsets::Get("FakeDataModel", "Pointer"),
        (unsigned long long)offsets::Get("FakeDataModel", "RealDataModel"),
        (unsigned long long)offsets::Get("Player", "LocalPlayer"),
        (unsigned long long)offsets::Get("Workspace", "CurrentCamera"));
    printf("instance name=0x%llx cls=0x%llx kids=0x%llx/0x%llx\n",
        (unsigned long long)offsets::Get("Instance", "NameContainer"),
        (unsigned long long)offsets::Get("Instance", "ClassDescriptor"),
        (unsigned long long)offsets::Get("Instance", "ChildrenStart"),
        (unsigned long long)offsets::Get("Instance", "ChildrenEnd"));
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    uintptr_t fdm = g_mem.ReadPtr(g_mem.base + offsets::Get("FakeDataModel", "Pointer"));
    uintptr_t dm = fdm ? g_mem.ReadPtr(fdm + offsets::Get("FakeDataModel", "RealDataModel")) : 0;
    printf("base=0x%llx fdm=0x%llx dm=0x%llx\n",
        (unsigned long long)g_mem.base, (unsigned long long)fdm, (unsigned long long)dm);
    return 0;
}
