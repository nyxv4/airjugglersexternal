#include "sdk.h"
#include "offsets.h"
#include "memory.h"
#include <cstdio>

void NyxAttrDebug(const char*, ...) {}

int main()
{
    if (!offsets::Fetch()) { printf("fetch failed\n"); return 1; }
    if (!g_mem.Attach(L"RobloxPlayerBeta.exe")) { printf("attach failed\n"); return 1; }
    if (!sdk::Resolve()) { printf("resolve failed\n"); return 1; }
    auto& w = sdk::Get();
    printf("lp=0x%llx cam=0x%llx\n", (unsigned long long)w.localPlayer, (unsigned long long)w.camera);
    printf("hwnd=0x%llx\n", (unsigned long long)sdk::RobloxWindow());

    sdk::Projector pj;
    bool pok = pj.Init();
    printf("proj init=%d rw=%.0f rh=%.0f origin=%.0f,%.0f fov=%.1f campos=%.1f,%.1f,%.1f\n",
        (int)pok, pj.rw, pj.rh, pj.ox, pj.oy, pj.fov, pj.camPos.x, pj.camPos.y, pj.camPos.z);
    auto lch = Instance(w.localPlayer).GetCharacter();
    if (lch)
    {
        auto lh = lch.FindFirstChild("Head");
        auto lr = lch.FindFirstChild("HumanoidRootPart");
        Vec3 hp = lh ? Instance::PartPosition(lh.addr) : Vec3{};
        Vec3 rp = lr ? Instance::PartPosition(lr.addr) : Vec3{};
        Vec2 hs, rs;
        bool hok = pj.Project(hp, hs), rok = pj.Project(rp, rs);
        printf("local head %.1f,%.1f,%.1f -> %d (%.1f,%.1f)  hrp %.1f,%.1f,%.1f -> %d (%.1f,%.1f)\n",
            hp.x, hp.y, hp.z, (int)hok, hs.x, hs.y, rp.x, rp.y, rp.z, (int)rok, rs.x, rs.y);
    }

    printf("local team=0x%llx color=%u neutral=%d attrs:", (unsigned long long)Instance(w.localPlayer).GetTeam(),
        (unsigned)g_mem.Read<uint32_t>(w.localPlayer + offsets::Get("Player", "TeamColor")),
        (int)g_mem.Read<uint8_t>(w.localPlayer + offsets::Get("Player", "Neutral")));
    for (auto& kv : Instance(w.localPlayer).GetAttributes(false)) printf(" %s=%s", kv.first.c_str(), kv.second.c_str());
    printf("\n");

    int shown = 0;
    for (auto& p : sdk::GetPlayers())
    {
        if (p.addr == w.localPlayer) continue;
        auto ch = p.GetCharacter();
        auto nm = p.GetName();
        if (!ch) { if (shown < 3) printf("  '%s' no character\n", nm.c_str()); ++shown; continue; }
        auto head = ch.FindFirstChild("Head");
        auto hrp = ch.FindFirstChild("HumanoidRootPart");
        auto hum = ch.FindFirstChildOfClass("Humanoid");
        float th = head ? Instance::PartTransparency(head.addr) : -1.f;
        Vec3 hp = head ? Instance::PartPosition(head.addr) : Vec3{};
        Vec2 hs;
        bool ok = pj.Project({ hp.x, hp.y + 0.4f, hp.z }, hs);
        printf("  '%s' char=0x%llx head=0x%llx hrp=0x%llx hum=0x%llx trans=%.2f team=0x%llx color=%u neutral=%d hpos=%.1f,%.1f,%.1f proj=%d (%.1f,%.1f)\n",
            nm.c_str(), (unsigned long long)ch.addr, (unsigned long long)head.addr,
            (unsigned long long)hrp.addr, (unsigned long long)hum.addr, th,
            (unsigned long long)p.GetTeam(),
            (unsigned)g_mem.Read<uint32_t>(p.addr + offsets::Get("Player", "TeamColor")),
            (int)g_mem.Read<uint8_t>(p.addr + offsets::Get("Player", "Neutral")),
            hp.x, hp.y, hp.z, (int)ok, hs.x, hs.y);
        if (++shown >= 8) break;
    }
    return 0;
}
