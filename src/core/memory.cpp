#include "memory.h"
#include <TlHelp32.h>
#include <Psapi.h>

Memory g_mem;

// every RobloxPlayerBeta.exe in the snapshot gets probed - attaching to the
// first match broke attach whenever a stale duplicate instance existed
struct AttachCandidate
{
    DWORD pid;
    bool hasWindow;
};

static bool CandidateHasWindow(DWORD pid)
{
    struct Ctx { DWORD pid; bool found; };
    Ctx ctx{ pid, false };
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        DWORD p = 0;
        GetWindowThreadProcessId(hwnd, &p);
        if (p == c->pid && IsWindowVisible(hwnd)) { c->found = true; return FALSE; }
        return TRUE;
    }, (LPARAM)&ctx);
    return ctx.found;
}

// OpenProcess + module base for one candidate. Returns 0 on failure.
static uintptr_t CandidateBase(HANDLE h, DWORD pid)
{
    HANDLE msnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (msnap != INVALID_HANDLE_VALUE)
    {
        MODULEENTRY32W me{ sizeof(me) };
        uintptr_t b = 0;
        if (Module32FirstW(msnap, &me)) b = (uintptr_t)me.modBaseAddr;
        CloseHandle(msnap);
        if (b) return b;
    }
    HMODULE mods[64]; DWORD needed = 0;
    if (EnumProcessModules(h, mods, sizeof(mods), &needed) && needed)
        return (uintptr_t)mods[0];
    return 0;
}

// 2-byte MZ probe - distinguishes "process exists but reads are blocked"
// (anti-tamper or dead handle) from "attached, game still loading"
static bool ProbeReadable(HANDLE h, uintptr_t base)
{
    if (!base) return false;
    char mz[2]{}; SIZE_T got = 0;
    return ReadProcessMemory(h, (LPCVOID)base, mz, 2, &got) && got == 2 && mz[0] == 'M' && mz[1] == 'Z';
}

bool Memory::Attach(const wchar_t* processName)
{
    Detach();
    diag = "no process";

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    std::vector<AttachCandidate> cands;
    PROCESSENTRY32W pe{ sizeof(pe) };
    if (Process32FirstW(snap, &pe))
    {
        do {
            if (_wcsicmp(pe.szExeFile, processName) == 0)
                cands.push_back({ pe.th32ProcessID, false });
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (cands.empty()) return false;

    // probe every candidate; a windowed readable client beats a headless
    // one, which beats one we can open but not read
    HANDLE bestNoWindow = nullptr; DWORD bestNoWindowPid = 0; uintptr_t bestNoWindowBase = 0;
    bool openedAny = false, readableAny = false;
    for (auto& c : cands)
    {
        HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, c.pid);
        if (!h) continue;
        openedAny = true;
        uintptr_t b = CandidateBase(h, c.pid);
        if (!ProbeReadable(h, b)) { CloseHandle(h); continue; }
        readableAny = true;
        if (CandidateHasWindow(c.pid)) { hProcess = h; pid = c.pid; base = b; break; }
        if (!bestNoWindow) { bestNoWindow = h; bestNoWindowPid = c.pid; bestNoWindowBase = b; }
        else CloseHandle(h);
    }
    if (!hProcess && bestNoWindow)
    {
        hProcess = bestNoWindow; pid = bestNoWindowPid; base = bestNoWindowBase;
        bestNoWindow = nullptr;
    }
    if (bestNoWindow) CloseHandle(bestNoWindow);

    if (!hProcess)
    {
        diag = openedAny ? (readableAny ? "no module" : "reads blocked")
                         : "OpenProcess denied";
        return false;
    }

    // module size (best effort - base already probed readable)
    HANDLE msnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (msnap != INVALID_HANDLE_VALUE)
    {
        MODULEENTRY32W me{ sizeof(me) };
        if (Module32FirstW(msnap, &me)) moduleSize = me.modBaseSize;
        CloseHandle(msnap);
    }
    if (!moduleSize)
    {
        MODULEINFO mi{};
        if (GetModuleInformation(hProcess, (HMODULE)base, &mi, sizeof(mi))) moduleSize = mi.SizeOfImage;
    }

    // exe path carries the client build for fishstrap/bloxstrap installs
    // (...\Versions\version-<hash>\RobloxPlayerBeta.exe)
    imagePath.clear();
    {
        wchar_t img[MAX_PATH * 2]; DWORD n = (DWORD)(sizeof(img) / sizeof(img[0]));
        if (QueryFullProcessImageNameW(hProcess, 0, img, &n)) imagePath.assign(img, n);
    }
    diag = "ok";
    return true;
}

void Memory::Detach()
{
    if (hProcess) { CloseHandle(hProcess); hProcess = nullptr; }
    pid = 0; base = 0; moduleSize = 0; imagePath.clear();
}

std::string Memory::ReadString(uintptr_t address, size_t maxLen) const
{
    if (address == 0 || maxLen == 0 || !hProcess) return "";
    // one bounded read then scan locally - the old byte-at-a-time loop cost a
    // ReadProcessMemory call per char, and GetName runs hundreds of times/frame
    char buf[256];
    size_t want = maxLen < sizeof(buf) - 1 ? maxLen : sizeof(buf) - 1;
    SIZE_T got = 0;
    if (!ReadProcessMemory(hProcess, (LPCVOID)address, buf, want, &got) || got == 0)
        return "";
    buf[got] = '\0';
    return std::string(buf);
}

bool Memory::Alive() const
{
    if (!hProcess) return false;
    DWORD code = 0;
    return GetExitCodeProcess(hProcess, &code) && code == STILL_ACTIVE;
}

std::string Memory::ReadRobloxString(uintptr_t address) const
{
    if (address == 0) return "";
    // MSVC std::string layout: inline buffer[16] at +0, size@0x10,
    // capacity@0x18. The old reader used capacity as the length, which
    // worked accidentally for 1-2 char names and failed everything longer.
    int len = Read<int>(address + 0x10);
    int cap = Read<int>(address + 0x18);
    uintptr_t ptr = (cap >= 16) ? ReadPtr(address) : address;
    if (ptr == 0 || len <= 0 || len > 200) return "";
    std::string out;
    out.resize(len);
    SIZE_T got = 0;
    ReadProcessMemory(hProcess, (LPCVOID)ptr, out.data(), len, &got);
    out.resize(got);
    auto nul = out.find('\0');
    if (nul != std::string::npos) out.resize(nul);
    return out;
}
