#include "offsets.h"
#include "http.h"
#include "memory.h"
#include <regex>
#include <mutex>
#include <fstream>
#include <sstream>
#include <cstring>
#include <atomic>
#include <thread>

namespace offsets
{
    using ClassTable = std::unordered_map<std::string, std::unordered_map<std::string, uintptr_t>>;

    static ClassTable table;
    static ClassTable overrides;
    static std::string version = "unknown";
    static std::string fetchedVersion;
    static std::string clientHint; // version-xxx of the attached client, if known
    static bool ready = false;
    static std::mutex mtx;

    // new cache name: the old v50 config/offsets_cache.cs is a stale .cs dump
    // that parsed but resolved null pointers on current clients.
    static const char* kCacheHpp = "config\\offsets_cache.hpp";
    static const char* kCacheVer = "config\\offsets_cache.version";
    static const char* kLegacyCache = "config\\offsets_cache.cs";

    static uintptr_t parseNum(const std::string& s)
    {
        if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0)
            return (uintptr_t)std::stoull(s.substr(2), nullptr, 16);
        return (uintptr_t)std::stoull(s, nullptr, 10);
    }

    // Parse either the rbxoffsets .hpp layout:
    //   namespace Camera { inline constexpr uintptr_t Position = 0xe4; }
    // or the legacy .cs layout, so offline caches from older builds still work.
    static void parseInto(ClassTable& out, std::string& outVersion, const std::string& data)
    {
        std::smatch vm;
        static const std::regex verRe(R"rx(ClientVersion\s*=\s*"([^"]+)")rx");
        if (std::regex_search(data, vm, verRe)) outVersion = vm[1].str();

        if (data.find("inline constexpr") != std::string::npos)
        {
            static const std::regex nsRe(R"rx(namespace\s+(\w+)\s*\{([^}]*)\})rx");
            static const std::regex hppFieldRe(
                R"rx(inline\s+constexpr\s+uintptr_t\s+(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+)\s*;)rx");
            for (std::sregex_iterator it(data.begin(), data.end(), nsRe), end; it != end; ++it)
            {
                std::string cls = (*it)[1].str();
                std::string body = (*it)[2].str();
                if (cls == "Offsets") continue; // root wrapper, fields belong to children
                for (std::sregex_iterator fit(body.begin(), body.end(), hppFieldRe), fend;
                     fit != fend; ++fit)
                    out[cls][(*fit)[1].str()] = parseNum((*fit)[2].str());
            }
        }

        // legacy C# dumps
        static const std::regex classRe(R"rx(public\s+static\s+class\s+(\w+)\s*\{([\s\S]*?)\})rx");
        static const std::regex csFieldRe(
            R"rx(public\s+const\s+(?:long|int|uint|ulong|short|ushort|uintptr_t)\s+(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+);)rx");
        for (std::sregex_iterator it(data.begin(), data.end(), classRe), end; it != end; ++it)
        {
            std::string cls = (*it)[1].str();
            std::string body = (*it)[2].str();
            for (std::sregex_iterator fit(body.begin(), body.end(), csFieldRe), fend; fit != fend; ++fit)
                out[cls][(*fit)[1].str()] = parseNum((*fit)[2].str());
        }
    }

    static bool has(const ClassTable& t, const char* cls, const char* field)
    {
        auto ci = t.find(cls);
        if (ci == t.end()) return false;
        auto fi = ci->second.find(field);
        return fi != ci->second.end() && fi->second != 0;
    }

    // Do not require VisualEngine, ViewMatrix, Player.ModelInstance or
    // Player.Team here. None are present in current rbxoffsets dumps and
    // requiring them was why every fetch was rejected as "incomplete".
    static bool essentialsPresent(const ClassTable& t)
    {
        static const char* need[][2] = {
            { "FakeDataModel", "Pointer" }, { "FakeDataModel", "RealDataModel" },
            { "Instance", "NameContainer" }, { "Instance", "ClassDescriptor" },
            { "Instance", "ClassName" }, { "Instance", "ChildrenStart" },
            { "Instance", "ChildrenEnd" },
            { "Player", "LocalPlayer" }, { "Workspace", "CurrentCamera" },
            { "Humanoid", "MaxHealth" },
            { "BasePart", "Primitive" }, { "Primitive", "Position" },
            { "Primitive", "Rotation" }, { "Primitive", "Size" },
        };
        for (auto& n : need)
            if (!has(t, n[0], n[1])) return false;

        // Health is named Health_XML in current dumps. Accept either.
        if (!has(t, "Humanoid", "Health") && !has(t, "Humanoid", "Health_XML"))
            return false;
        return true;
    }

    void SetClientVersionHint(const std::string& v)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (v == clientHint) return;
        clientHint = v;
        // a dump for a different build is already loaded - drop it so the
        // next fetch resolves the attached client's actual version
        if (ready && !v.empty() && version != v)
        {
            ready = false;
            table.clear();
            overrides.clear();
            version = "unknown";
        }
    }

    static bool isCacheVersionStale()
    {
        std::ifstream vf(kCacheVer);
        if (!vf) return false;
        std::string cached;
        std::getline(vf, cached);
        if (cached.empty()) return false;

        // the attached client always wins over the dump host's "latest"
        if (!clientHint.empty()) return cached != clientHint;
        if (!fetchedVersion.empty()) return cached != fetchedVersion;
        return false;
    }

    // `want` is both the fallback version for dumps that carry no version
    // string and, when non-empty, an exact-match gate. A mismatched dump is
    // worse than none: it produces plausible-looking wrong offsets.
    static bool tryData(const std::string& data, const std::string& want = "")
    {
        if (data.empty() || data.size() < 1024) return false;
        if (data.find("inline constexpr") == std::string::npos &&
            data.find("public static class") == std::string::npos) return false;

        ClassTable cand;
        std::string candVer = want;
        parseInto(cand, candVer, data);
        if (!essentialsPresent(cand)) return false;
        if (!want.empty() && candVer != want) return false;

        table = std::move(cand);
        overrides.clear();
        version = candVer.empty() ? "unknown" : candVer;
        ready = true;

        // Persist last-good dump. We deliberately write the version beside it
        // so a stale cache can be recognised on the next online launch.
        std::ofstream f(kCacheHpp, std::ios::trunc);
        if (f) f << data;
        std::ofstream v(kCacheVer, std::ios::trunc);
        if (v) v << version;
        return true;
    }

    // Network reads must run with the mutex released - holding it across a
    // multi-second timeout froze the render thread in Get() every fetch.
    static std::string getUnlocked(std::unique_lock<std::mutex>& lock, const std::string& url)
    {
        lock.unlock();
        std::string out = http::Get(url);
        lock.lock();
        return out;
    }

    static bool fetchExact(std::unique_lock<std::mutex>& lock, const std::string v)
    {
        if (tryData(getUnlocked(lock, "https://rbxoffsets.com/api/v1/windows/offsets/" + v + "/verified/offsets.hpp"), v)) return true;
        if (tryData(getUnlocked(lock, "https://rbxoffsets.com/api/v1/windows/offsets/" + v + "/final/offsets.hpp"), v)) return true;
        if (tryData(getUnlocked(lock, "https://offsets.imtheo.lol/" + v + "/offsets.hpp"), v)) return true;
        if (tryData(getUnlocked(lock, "https://offsets.imtheo.lol/" + v + "/Offsets.cs"), v)) return true;
        return false;
    }

    static bool fetchInner(std::unique_lock<std::mutex>& lock)
    {
        if (ready) return true;

        // bootstrapper-pinned channels run a different build than LIVE - when
        // the client's version is known, only exact-match dumps are usable
        if (!clientHint.empty())
        {
            // cached dump for this exact build is instant and offline-safe
            if (!isCacheVersionStale())
            {
                std::ifstream f(kCacheHpp);
                if (f)
                {
                    std::ostringstream ss;
                    ss << f.rdbuf();
                    if (tryData(ss.str(), clientHint)) return true;
                }
            }

            if (fetchExact(lock, clientHint)) return true;
            if (tryData(getUnlocked(lock, "https://raw.githubusercontent.com/nyxv4/airjugglersexternal/main/Offsets.cs"), clientHint)) return true;
            return false;
        }

        // Resolve the current verified version first. This is the only source
        // we trust for the essentials; the old code accepted a stale cached
        // dump before even asking which client version it was for.
        fetchedVersion.clear();
        std::string latest = getUnlocked(lock, "https://rbxoffsets.com/api/v1/windows/offsets");
        if (!latest.empty())
        {
            std::smatch vm;
            static const std::regex latestRe(
                R"rx("latestVerified"\s*:\s*"(version-[^"]+)")rx");
            static const std::regex latestAnyRe(
                R"rx("latest"\s*:\s*"(version-[^"]+)")rx");
            if (std::regex_search(latest, vm, latestRe)) fetchedVersion = vm[1].str();
            else if (std::regex_search(latest, vm, latestAnyRe)) fetchedVersion = vm[1].str();
        }

        if (!fetchedVersion.empty())
        {
            // verified tier is the rbxoffsets dump the API advertises
            if (tryData(getUnlocked(lock,
                    "https://rbxoffsets.com/api/v1/windows/offsets/" + fetchedVersion +
                    "/verified/offsets.hpp"), fetchedVersion))
                return true;
            // some versions only expose the "final" alias
            if (tryData(getUnlocked(lock,
                    "https://rbxoffsets.com/api/v1/windows/offsets/" + fetchedVersion +
                    "/final/offsets.hpp"), fetchedVersion))
                return true;
        }

        // Static alias, useful when the JSON list is blocked but the dump is not
        if (tryData(getUnlocked(lock,
                "https://rbxoffsets.com/api/v1/windows/offsets/latest/verified/offsets.hpp"),
                fetchedVersion))
            return true;

        // Offline / host outage fallback. Skip the cache if we know the
        // current version and the cache was written for a different one.
        if (!isCacheVersionStale())
        {
            std::ifstream f(kCacheHpp);
            if (f)
            {
                std::ostringstream ss;
                ss << f.rdbuf();
                std::string cachedVer;
                {
                    std::ifstream vf(kCacheVer);
                    if (vf) std::getline(vf, cachedVer);
                }
                if (tryData(ss.str(), cachedVer)) return true;
            }
        }

        // Version mirror -> theo archive for that exact version. Useful when
        // the rbxoffsets JSON list is blocked but the archive is not.
        {
            std::string raw = getUnlocked(lock, "https://raw.githubusercontent.com/NtReadVirtualMemory/Roblox-Offsets-Website/main/version");
            std::string v;
            for (char c : raw) if (c >= 33 && c <= 126) v += c;
            if (v.rfind("version-", 0) == 0 && fetchExact(lock, v)) return true;
        }

        // Legacy .cs cache from the old loader. Last resort only - it may be
        // stale but it is better than having no table at all.
        {
            std::ifstream f(kLegacyCache);
            if (f)
            {
                std::ostringstream ss;
                ss << f.rdbuf();
                if (tryData(ss.str(), "")) return true;
            }
        }

        // Last resort: snapshot vendored in the repo - survives every
        // upstream source being down at once.
        if (tryData(getUnlocked(lock, "https://raw.githubusercontent.com/nyxv4/airjugglersexternal/main/Offsets.cs")))
            return true;

        return false;
    }

    bool Fetch()
    {
        std::unique_lock<std::mutex> lock(mtx);
        bool ok = fetchInner(lock);
        // the lock is dropped around each request, so a late client hint can
        // land mid-fetch - never keep a dump that mismatches the attached build
        if (ok && !clientHint.empty() && version != clientHint)
        {
            ready = false;
            table.clear();
            overrides.clear();
            version = "unknown";
            return false;
        }
        return ok;
    }

    void Invalidate()
    {
        std::lock_guard<std::mutex> lock(mtx);
        ready = false;
        table.clear();
        overrides.clear();
    }

    static std::atomic<bool> fetching{ false };

    // Fetch() walks up to ~8 sequential HTTP sources at 5s timeouts each -
    // called directly it froze the render loop for tens of seconds on slow
    // or offline hosts. A detached worker does the chain while callers poll
    // Ready(). One worker at a time; a stale version is discarded and the
    // caller's cadence simply kicks another pass.
    void FetchAsync()
    {
        if (ready || fetching.exchange(true)) return;
        std::thread([] {
            try
            {
                for (int pass = 0; pass < 2 && Fetch(); ++pass)
                {
                    // a client hint that landed mid-fetch wins over the
                    // "latest" dump just resolved - drop and retry exact
                    std::lock_guard<std::mutex> lock(mtx);
                    if (clientHint.empty() || version == clientHint) break;
                    ready = false;
                    table.clear();
                }
            }
            catch (...) {}
            fetching = false;
        }).detach();
    }

    uintptr_t Get(const char* cls, const char* field)
    {
        std::lock_guard<std::mutex> lock(mtx);

        // runtime-discovered fields (Player.ModelInstance / Player.Team)
        {
            auto ci = overrides.find(cls);
            if (ci != overrides.end())
            {
                auto fi = ci->second.find(field);
                if (fi != ci->second.end() && fi->second != 0) return fi->second;
            }
        }

        auto ci = table.find(cls);
        if (ci != table.end())
        {
            auto fi = ci->second.find(field);
            if (fi != ci->second.end() && fi->second != 0) return fi->second;
        }

        // ---- aliases for fields renamed/missing in current dumps ----
        if (std::strcmp(cls, "Humanoid") == 0 && std::strcmp(field, "Health") == 0)
        {
            auto ali = table.find("Humanoid");
            if (ali != table.end())
            {
                auto fi = ali->second.find("Health_XML");
                if (fi != ali->second.end()) return fi->second;
            }
            return 0x184; // verified live fallback
        }
        if (std::strcmp(cls, "Humanoid") == 0 && std::strcmp(field, "HumanoidStateID") == 0)
            return 0x20; // verified live fallback
        if (std::strcmp(cls, "Primitive") == 0 && std::strcmp(field, "AssemblyLinearVelocity") == 0)
            return 0xe0; // verified live fallback
        if (std::strcmp(cls, "Primitive") == 0 && std::strcmp(field, "AssemblyAngularVelocity") == 0)
            return 0xec; // verified live fallback
        return 0;
    }

    void SetOverride(const char* cls, const char* field, uintptr_t value)
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (value) overrides[cls][field] = value;
        else
        {
            auto ci = overrides.find(cls);
            if (ci != overrides.end()) ci->second.erase(field);
        }
    }

    bool Ready() { return ready; }
    const std::string& ClientVersion() { return version; }
}
