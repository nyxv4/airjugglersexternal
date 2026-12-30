#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>

// Runtime Roblox offset loader.
//
// Primary source: rbxoffsets verified offsets.hpp for the current client
// version. The .hpp is namespace + `inline constexpr uintptr_t` fields, which
// is both easier to validate and more current than the old .cs dumps.
//
// Fields rbxoffsets does not publish (Player.ModelInstance, Player.Team) are
// discovered at runtime by sdk::Resolve() and installed with SetOverride().
namespace offsets
{
    bool Fetch();                 // fetch verified dump, fall back to cache
    void FetchAsync();            // Fetch() on a worker - never blocks the render loop
    void Invalidate();            // drop the in-memory table so Fetch retries
    // tell the fetcher which build the attached client actually is
    // (fishstrap/bloxstrap can pin non-LIVE channels)
    void SetClientVersionHint(const std::string& v);
    uintptr_t Get(const char* cls, const char* field);
    void SetOverride(const char* cls, const char* field, uintptr_t value);
    bool Ready();
    const std::string& ClientVersion();
}
