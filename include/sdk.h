#pragma once
#include "memory.h"
#include <string>
#include <vector>
#include <cstdint>

struct Vec3 { float x = 0, y = 0, z = 0; };
struct Vec2 { float x = -1, y = -1; };
struct Matrix4 { float m[16]; };

class Instance
{
public:
    uintptr_t addr = 0;
    Instance() = default;
    explicit Instance(uintptr_t a) : addr(a) {}
    bool valid() const { return addr > 0x10000; }
    explicit operator bool() const { return valid(); }

    std::string GetName() const;
    std::string GetClassName() const;
    std::vector<Instance> GetChildren() const;
    Instance FindFirstChild(const std::string& name) const;
    Instance FindFirstChildOfClass(const std::string& cls) const;

    Instance GetCharacter() const;      // Player -> ModelInstance
    Instance GetLocalPlayer() const;    // Players -> LocalPlayer
    Instance GetHumanoid() const;       // Character -> Humanoid

    float GetHealth() const;
    float GetMaxHealth() const;
    uintptr_t GetTeam() const;

    // replicated attributes (name -> displayable value); used for kit ESP,
    // TeamID detection and the BedWars content check
    std::vector<std::pair<std::string, std::string>> GetAttributes(bool debug = false) const;

    // BasePart helpers
    static Vec3 PartPosition(uintptr_t partAddr);
    static Vec3 PartSize(uintptr_t partAddr);
    static float PartTransparency(uintptr_t partAddr);
};

namespace sdk
{
    // resolved once per attach / refreshed every ~1.5s
    struct World
    {
        uintptr_t dataModel = 0;
        uintptr_t workspace = 0;
        uintptr_t players = 0;
        uintptr_t camera = 0;
        uintptr_t localPlayer = 0;
        uintptr_t localCharacter = 0;
    };

    bool Resolve();          // call after attach + offsets fetch
    const World& Get();
    std::vector<Instance> GetPlayers();
    // diagnostics: raw fake-datamodel value + how far the last Resolve got
    // (0 none, 1 fdm read, 2 dm, 3 ws/pl, 4 lp, 5 full)
    uintptr_t LastFdm();
    int ResolveStage();
    HWND RobloxWindow();     // PID-based, cached; title is the game name

    // Snapshot of the camera + Roblox client rect. Build once per ESP frame,
    // then project any number of points without extra RPM calls.
    struct Projector
    {
        Vec3 camPos{};
        float rot[9]{};
        float fov = 70.f;
        float rw = 0.f, rh = 0.f, ox = 0.f, oy = 0.f;
        bool valid = false;

        bool Init();
        bool Project(const Vec3& world, Vec2& out) const;
    };

    bool WorldToScreen(const Vec3& world, Vec2& out);
    Vec3 LocalPlayerPos();
}
