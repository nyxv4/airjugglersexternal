#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <sstream>
#include <string>

namespace nyx::ui
{
struct Tint
{
    bool enabled = false;
    std::array<float, 3> rgb{};
    bool operator==(const Tint&) const = default;
};

struct ColorRole
{
    const char* label;
    const char* key;
};

inline constexpr ColorRole roles[] = {
    {"Window",     "ui_color_window"},
    {"Panel",      "ui_color_panel"},
    {"Controls",   "ui_color_controls"},
    {"Header",     "ui_color_header"},
    {"Border",     "ui_color_border"},
    {"Text",       "ui_color_text"},
    {"Muted text", "ui_color_muted"},
};
using Colors = std::array<Tint, std::size(roles)>;

inline Tint ParseTint(const std::string& value)
{
    std::istringstream in(value);
    Tint t;
    for (float& c : t.rgb)
        if (!(in >> c) || !std::isfinite(c) || c < 0.f || c > 1.f) return {};
    in >> std::ws;
    if (!in.eof()) return {};
    t.enabled = true;
    return t;
}

inline float Position(const std::string& value)
{
    std::istringstream in(value);
    float pos;
    if (!(in >> pos) || !std::isfinite(pos)) return 0.f;
    in >> std::ws;
    return in.eof() && pos >= 0.f && pos <= 1.f ? pos : 0.f;
}
}
