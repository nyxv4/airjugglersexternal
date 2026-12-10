#include "offsets.h"
#include "http.h"
#include <regex>
#include <mutex>
#include <fstream>
#include <sstream>

namespace offsets
{
    static std::unordered_map<std::string, std::unordered_map<std::string, uintptr_t>> table;
    static std::string version = "unknown";
    static bool ready = false;
    static std::mutex mtx;

    static const char* kCachePath = "config\\offsets_cache.cs";

    static void parseInto(std::unordered_map<std::string, std::unordered_map<std::string, uintptr_t>>& out,
                          std::string& outVersion, const std::string& data)
    {
        std::smatch vm;
        static const std::regex verRe(R"rx(ClientVersion\s*=\s*"([^"]+)")rx");
        if (std::regex_search(data, vm, verRe)) outVersion = vm[1].str();

        static const std::regex classRe(R"rx(public\s+static\s+class\s+(\w+)\s*\{([\s\S]*?)\})rx");
        static const std::regex fieldRe(R"rx(public\s+const\s+(?:long|int|uint|ulong|short|ushort)\s+(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+);)rx");

        for (std::sregex_iterator it(data.begin(), data.end(), classRe), end; it != end; ++it)
        {
            std::string cls = (*it)[1].str();
            std::string body = (*it)[2].str();
            for (std::sregex_iterator fit(body.begin(), body.end(), fieldRe), fend; fit != fend; ++fit)
            {
                std::string name = (*fit)[1].str();
                std::string val = (*fit)[2].str();
                uintptr_t v = val.rfind("0x", 0) == 0 ? std::stoull(val, nullptr, 16) : std::stoull(val);
                out[cls][name] = v;
            }
        }
    }

    // A dump is only usable if every offset the SDK dereferences is present and
    // non-zero. Partial dumps (or a host error page that happened to parse)
    // must not mark us ready - Resolve() would then chase null pointers.
    static bool essentialsPresent(const std::unordered_map<std::string, std::unordered_map<std::string, uintptr_t>>& t)
    {
        static const char* need[][2] = {
            { "VisualEngine", "Pointer" }, { "VisualEngine", "FakeDataModel" },
            { "VisualEngine", "ViewMatrix" }, { "FakeDataModel", "RealDataModel" },
            { "Instance", "NameContainer" }, { "Instance", "ClassDescriptor" },
            { "Instance", "ClassName" }, { "Instance", "ChildrenStart" },
            { "Instance", "ChildrenEnd" }, { "Player", "ModelInstance" },
            { "Player", "LocalPlayer" }, { "Humanoid", "Health" },
            { "Humanoid", "MaxHealth" }, { "BasePart", "Primitive" },
            { "Primitive", "Position" }, { "Primitive", "Size" },
        };
        for (auto& n : need)
        {
            auto ci = t.find(n[0]);
            if (ci == t.end()) return false;
            auto fi = ci->second.find(n[1]);
            if (fi == ci->second.end() || fi->second == 0) return false;
        }
        return true;
    }

    static std::string clientHint; // version-xxx of the attached client, if known

    void SetClientVersionHint(const std::string& v)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (v == clientHint) return;
        clientHint = v;
        // a dump for a different build is already loaded - drop it so the
        // next fetch resolves the attached client's actual version
        if (ready && !v.empty() && version != v)
        {
            ready = false; table.clear(); version = "unknown";
        }
    }

    static bool tryData(const std::string& data, const std::string& want = "")
    {
        if (data.empty() || data.size() < 1024) return false;
        if (data.find("class VisualEngine") == std::string::npos) return false;
        std::unordered_map<std::string, std::unordered_map<std::string, uintptr_t>> cand;
        std::string candVer = version;
        parseInto(cand, candVer, data);
        if (!essentialsPresent(cand)) return false;
        // when the client build is known, a dump for any other version is
        // worse than none - wrong offsets are what silently break everything
        if (!want.empty() && candVer != want) return false;
        table = std::move(cand);
        version = candVer;
        ready = true;
        // persist last-good dump so the next launch works offline / before a
        // dumper host comes back (hosts lag Roblox updates by hours-days)
        std::ofstream f(kCachePath, std::ios::trunc);
        if (f) f << data;
        return true;
    }

    bool Fetch()
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (ready) return true;

        // 1) disk cache from the last successful fetch - instant, offline-safe
        //    (gated to the client build when a hint is set)
        {
            std::ifstream f(kCachePath);
            if (f)
            {
                std::ostringstream ss;
                ss << f.rdbuf();
                std::string cached = ss.str();
                if (tryData(cached, clientHint)) return true;
            }
        }

        // bootstrapper-pinned channels run a different build than LIVE - when
        // the client's version is known, only exact-match dumps are usable
        if (!clientHint.empty())
        {
            const std::string& v = clientHint;
            if (tryData(http::Get("https://rbxoffsets.com/api/v1/windows/offsets/" + v + "/final/offsets.cs"), v)) return true;
            if (tryData(http::Get("https://offsets.imtheo.lol/" + v + "/offsets.cs"), v)) return true;
            if (tryData(http::Get("https://offsets.imtheo.lol/" + v + "/offsets.hpp"), v)) return true;
            if (tryData(http::Get("https://offsets.imtheo.lol/" + v + "/Offsets.cs"), v)) return true;
            if (tryData(http::Get("https://raw.githubusercontent.com/nyxv4/airjugglersexternal/main/Offsets.cs"), v)) return true;
            return false;
        }

        // 2) theo's dumper (primary)
        if (tryData(http::Get("https://offsets.imtheo.lol/Offsets.cs"))) return true;

        // 3) rbxoffsets: resolve the current version, then fetch its .cs dump
        {
            std::string list = http::Get("https://rbxoffsets.com/api/v1/windows/offsets");
            std::smatch vm;
            static const std::regex latestRe(R"rx("latest"\s*:\s*"(version-[^"]+)")rx");
            if (std::regex_search(list, vm, latestRe))
            {
                std::string ver = vm[1].str();
                if (tryData(http::Get("https://rbxoffsets.com/api/v1/windows/offsets/" + ver + "/final/offsets.cs")))
                    return true;
            }
            // direct "latest" alias as a fallback if the list shape changes
            if (tryData(http::Get("https://rbxoffsets.com/api/v1/windows/offsets/latest/final/offsets.cs")))
                return true;
        }

        // 4) version file mirror -> theo archive for that exact version (.hpp parses
        //    the same way: namespace + const fields; fall back graceful if not)
        {
            std::string ver = http::Get("https://raw.githubusercontent.com/NtReadVirtualMemory/Roblox-Offsets-Website/main/version");
            // trim whitespace/newlines around the version token
            std::string v;
            for (char c : ver) if (c >= 33 && c <= 126) v += c;
            if (v.rfind("version-", 0) == 0)
            {
                if (tryData(http::Get("https://offsets.imtheo.lol/" + v + "/offsets.hpp"))) return true;
                if (tryData(http::Get("https://offsets.imtheo.lol/" + v + "/Offsets.cs"))) return true;
            }
        }

        // 5) last resort: snapshot vendored in the repo - survives every
        // upstream source being down at once
        if (tryData(http::Get("https://raw.githubusercontent.com/nyxv4/airjugglersexternal/main/Offsets.cs")))
            return true;

        return false;
    }

    uintptr_t Get(const char* cls, const char* field)
    {
        std::lock_guard<std::mutex> lock(mtx);
        auto ci = table.find(cls);
        if (ci == table.end()) return 0;
        auto fi = ci->second.find(field);
        return fi == ci->second.end() ? 0 : fi->second;
    }

    bool Ready() { return ready; }
    const std::string& ClientVersion() { return version; }
}
