// Pure C++20. Compile with assertions enabled and include/ on the include path.
#include "ka_logic.h"

#include <cassert>
#include <string_view>

void test_equipment() {
    using namespace nyx::ka;
    using namespace std::literals::string_view_literals;

    assert(Equipment{}.held() == Item::None);

    for (auto name : {"pal hair"sv, "sword_hat"sv, "rainbow_wings"sv}) {
        Equipment cosmetic{};
        cosmetic.observe("Accessory", name);
        assert(cosmetic.held() != Item::Melee);
        assert(cosmetic.held() != Item::Ranged);
    }

    for (bool accessoryFirst : {false, true}) {
        Equipment sword{};
        if (accessoryFirst) sword.observe("Accessory", "wood_sword");
        sword.observe("Accessory", "pal hair");
        if (!accessoryFirst) sword.observe("Accessory", "wood_sword");
        assert(sword.held() == Item::Melee);

        auto checkTool = [accessoryFirst](std::string_view accessory, std::string_view tool, Item expected) {
            Equipment equipment{};
            if (accessoryFirst) equipment.observe("Accessory", accessory);
            equipment.observe("Tool", tool);
            if (!accessoryFirst) equipment.observe("Accessory", accessory);
            assert(equipment.held() == expected);
        };
        checkTool("wood_sword", "bow", Item::Ranged);
        checkTool("wood_sword", "crossbow", Item::Ranged);
        checkTool("wood_sword", "wood_pickaxe", Item::Other);
        checkTool("wood_sword", "diamond_pickaxe", Item::Other);
        checkTool("bow", "wood_sword", Item::Melee);
    }

    Equipment unrelated{};
    unrelated.observe("Folder", "wood_sword");
    unrelated.observe("tool", "crossbow");
    assert(unrelated.held() == Item::None);
}
#include <cstdio>
#include <limits>

int main()
{
    using namespace nyx::ka;
    test_equipment();
    Equipment swapped;
    swapped.observe("Accessory", "wood_sword");
    swapped.observe("Accessory", "tactical_crossbow");
    assert(swapped.held() == Item::Ranged);

    Activation key;
    assert(!key.update('K', 1, false));
    assert(key.update('K', 1, true));
    assert(key.update('K', 1, true));
    assert(key.update('K', 1, false));
    assert(!key.update('K', 1, true));
    assert(key.update('J', 0, true) && !key.update('J', 0, false));
    assert(key.update(0, 2, false) && !key.update(0, 1, false));
    assert(distance(3, 4, 0) == 5);
    assert(distance(0, 15, 0) > 13);
    assert(inCone(0, -1, 0, -1, 90));
    assert(!inCone(1, 0, 0, -1, 90));
    assert(inCone(0, 1, 0, -1, 360));
    assert(onScreen(0, 0, 1280, 720));
    assert(!onScreen(1280, 20, 1280, 720));
    assert(!onScreen(40, -1, 1280, 720));
    assert(!onScreen(std::numeric_limits<float>::quiet_NaN(), 0, 1280, 720));
    assert(aimRadius(2) == 5 && aimRadius(100) == 16 && aimRadius(600) == 70);
    assert(leadTime(10, 0) == 0 && leadTime(80, 400)*80 <= .451f);

    Clicks h;
    constexpr std::uint64_t start = 4294967290ULL;
    h.schedule(start, 83, .125f);
    assert(h.next == start + 125);
    h.record(start, true);
    h.record(start + 125, false);
    assert(h.sent == 1 && h.failed == 1 && h.recent.size() == 1);
    h.record(start + 250, true);
    assert(h.sent == 2 && h.delay == 250 && h.capped(2));
    h.expire(start + 9999);
    assert(h.capped(2));
    h.expire(start + 10000);
    assert(!h.capped(2) && h.recent.size() == 1);
    h.expire(start + 10250);
    assert(h.recent.empty() && h.sent == 2);
    std::puts("PASS  equipment, activation, geometry, input accounting and timing");
}
