// external side of the hybrid channel - opens the named section the
// payload created, watches its heartbeat, and runs opcodes through the
// job array (minexe 'Orion' equivalent)
#include "hybrid.h"
#include "hybrid_proto.h"
#include "memory.h"

bool ManualMap(DWORD pid, const wchar_t* dllPath); // internal/manualmap.cpp

namespace hybrid
{
static HANDLE g_map = nullptr;
static HybridShared* g_sh = nullptr;
static DWORD g_lastAlive = 0;
static DWORD g_lastAliveAt = 0;

static bool OpenChannel()
{
    if (g_sh) return true;
    HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, NYX_HYBRID_MAP);
    if (!m) return false;
    auto* s = (HybridShared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HybridShared));
    if (!s || s->magic != kHybridMagic)
    {
        if (s) UnmapViewOfFile(s);
        CloseHandle(m);
        return false;
    }
    g_map = m;
    g_sh = s;
    g_lastAlive = 0;
    g_lastAliveAt = 0;
    return true;
}

// drop the embedded payload resource next to the exe (manual map wants a
// file path - minexe embeds its own payload the same way)
static bool ExtractPayload(const std::wstring& outPath)
{
    HRSRC r = FindResourceW(nullptr, L"NYX_INTERNAL_DLL", RT_RCDATA);
    if (!r) return false;
    HGLOBAL h = LoadResource(nullptr, r);
    if (!h) return false;
    void* data = LockResource(h);
    DWORD size = SizeofResource(nullptr, r);
    if (!data || !size) return false;
    HANDLE f = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    WriteFile(f, data, size, &wr, nullptr);
    CloseHandle(f);
    return wr == size;
}

bool Inject()
{
    if (!g_mem.pid) return false;
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
    std::wstring path(exe);
    path = path.substr(0, path.find_last_of(L"\\/")) + L"\\NyxInternal.dll";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
        !ExtractPayload(path)) return false;
    return ManualMap(g_mem.pid, path.c_str());
}

bool Active()
{
    if (!OpenChannel()) return false;
    DWORD a = (DWORD)g_sh->alive;
    DWORD now = GetTickCount();
    if (a != g_lastAlive) { g_lastAlive = a; g_lastAliveAt = now; }
    return now - g_lastAliveAt < 3000;
}

void Detach()
{
    if (g_sh) { UnmapViewOfFile(g_sh); g_sh = nullptr; }
    if (g_map) { CloseHandle(g_map); g_map = nullptr; }
    g_lastAlive = 0;
    g_lastAliveAt = 0;
}

bool Call(int op, uintptr_t a1, uintptr_t a2,
          double f1, double f2, double f3,
          uintptr_t& out, int timeoutMs)
{
    if (!Active()) return false;
    for (auto& j : g_sh->jobs)
    {
        if (InterlockedCompareExchange(&j.state, kJobClaimed, kJobFree) != kJobFree)
            continue;
        j.op = op; j.a1 = a1; j.a2 = a2;
        j.f1 = f1; j.f2 = f2; j.f3 = f3;
        j.result = 0;
        MemoryBarrier();
        InterlockedExchange(&j.state, kJobPending);

        DWORD until = GetTickCount() + (DWORD)timeoutMs;
        while (GetTickCount() < until)
        {
            if (j.state == kJobDone)
            {
                out = j.result;
                InterlockedExchange(&j.state, kJobFree);
                return true;
            }
            Sleep(0);
        }
        InterlockedExchange(&j.state, kJobFree);
        return false;
    }
    return false;
}
}
