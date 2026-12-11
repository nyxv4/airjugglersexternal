#include "memory.h"
#include <TlHelp32.h>
#include <Psapi.h>

Memory g_mem;

bool Memory::Attach(const wchar_t* processName)
{
    Detach();

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32W pe{ sizeof(pe) };
    bool found = false;
    if (Process32FirstW(snap, &pe))
    {
        do {
            if (_wcsicmp(pe.szExeFile, processName) == 0) { pid = pe.th32ProcessID; found = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (!found) return false;

    hProcess = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!hProcess) return false;

    // exe path carries the client build for fishstrap/bloxstrap installs
    // (...\Versions\version-<hash>\RobloxPlayerBeta.exe)
    imagePath.clear();
    {
        wchar_t img[MAX_PATH * 2]; DWORD n = (DWORD)(sizeof(img) / sizeof(img[0]));
        if (QueryFullProcessImageNameW(hProcess, 0, img, &n)) imagePath.assign(img, n);
    }

    // module base
    HANDLE msnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (msnap != INVALID_HANDLE_VALUE)
    {
        MODULEENTRY32W me{ sizeof(me) };
        if (Module32FirstW(msnap, &me)) { base = (uintptr_t)me.modBaseAddr; moduleSize = me.modBaseSize; }
        CloseHandle(msnap);
    }
    if (base == 0)
    {
        HMODULE mods[1024]; DWORD needed = 0;
        if (EnumProcessModules(hProcess, mods, sizeof(mods), &needed))
        {
            base = (uintptr_t)mods[0];
            MODULEINFO mi{};
            if (GetModuleInformation(hProcess, mods[0], &mi, sizeof(mi))) moduleSize = mi.SizeOfImage;
        }
    }
    return base != 0;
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
