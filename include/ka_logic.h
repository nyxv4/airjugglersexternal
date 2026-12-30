#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string_view>

namespace nyx::ka
{
enum class Item { None, Other, Melee, Ranged };

// BedWars can expose the equipped model as an Accessory. Only accept
// weapon names, and prefer an actual Tool over a matching accessory.
struct Equipment
{
    Item tool = Item::None, accessory = Item::None;

    static Item classify(std::string_view name)
    {
        auto word = [name](std::string_view w) {
            if (name == w) return true;
            if (name.size() <= w.size() || !name.ends_with(w)) return false;
            const char c = name[name.size() - w.size() - 1];
            return c == '_' || c == '-' || c == ' ';
        };
        if (word("bow") || word("crossbow") || word("slingshot") || word("musket"))
            return Item::Ranged;
        if (word("sword") || word("dagger") || word("scythe") || word("blade") ||
            word("katana") || word("axe") || word("hammer") || word("mace"))
            return Item::Melee;
        return Item::Other;
    }

    void observe(std::string_view cls, std::string_view name)
    {
        const auto kind = classify(name);
        if (cls == "Tool")
        {
            if (tool != Item::Ranged) tool = kind;
        }
        else if (cls == "Accessory" && (kind == Item::Ranged ||
                 (kind == Item::Melee && accessory != Item::Ranged)))
            accessory = kind;
    }

    Item held() const { return tool != Item::None ? tool : accessory; }
};

struct Activation
{
    bool toggled = false, wasDown = false;
    int previousKey = -1, previousMode = -1;

    bool update(int key, int mode, bool down)
    {
        if (key != previousKey || mode != previousMode)
        {
            toggled = false;
            wasDown = false;
            previousKey = key;
            previousMode = mode;
        }
        if (mode == 1 && down && !wasDown) toggled = !toggled;
        wasDown = down;
        return mode == 2 || (key != 0 && (mode == 1 ? toggled : down));
    }
};

inline float distance(float dx, float dy, float dz)
{
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline bool inCone(float dx, float dz, float fx, float fz, float angle)
{
    const float len = std::sqrt(dx * dx + dz * dz);
    return angle >= 360.f || len < 1e-4f ||
           dx * fx + dz * fz >= len * std::cos(angle * 0.00872664626f);
}

inline bool onScreen(float x, float y, float width, float height)
{
    return width >= 2 && height >= 2 && x >= 0 && x < width && y >= 0 && y < height;
}

// Keep optional prediction inside the current torso. The acceptance test
// always uses the unpredicted center, independent of the requested lead.
inline float leadTime(float speed, float ms)
{
    return std::min(std::clamp(ms, 0.f, 400.f) * .001f,
                    .45f / std::max(.01f, speed));
}

inline float aimRadius(float height)
{
    return std::clamp(height * .16f, 5.f, 70.f);
}

struct Clicks
{
    std::deque<std::uint64_t> recent;
    std::uint64_t sent = 0, failed = 0, next = 0, last = 0, delay = 0;

    void expire(std::uint64_t now)
    {
        while (!recent.empty() && now - recent.front() >= 10000)
            recent.pop_front();
    }

    bool capped(int limit) const
    {
        return limit > 0 && recent.size() >= static_cast<size_t>(limit);
    }

    void schedule(std::uint64_t now, unsigned interval, float seconds)
    {
        next = now + std::max(interval, static_cast<unsigned>(std::round(
            std::clamp(seconds, 0.f, 2.f) * 1000.f)));
    }

    void record(std::uint64_t now, bool accepted)
    {
        if (!accepted) { ++failed; return; }
        delay = sent ? now - last : 0;
        last = now;
        ++sent;
        recent.push_back(now);
    }
};
}
