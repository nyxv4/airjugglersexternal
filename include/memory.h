#pragma once
#include <Windows.h>
#include <string>
#include <vector>
#include <cstdint>

class Memory
{
public:
    HANDLE hProcess = nullptr;
    DWORD pid = 0;
    uintptr_t base = 0;
    uintptr_t moduleSize = 0;
    std::wstring imagePath; // full exe path - bootstrappers encode the channel version in it

    bool Attach(const wchar_t* processName);
    void Detach();
    bool IsAttached() const { return hProcess != nullptr; }
    // STILL_ACTIVE while the attached process lives - false on a zombie so the
    // caller can detach and re-pick instead of reading a dead process forever
    bool Alive() const;
    // explains the last Attach failure for status/log output
    const char* AttachDiag() const { return diag; }

    template <typename T>
    T Read(uintptr_t address) const
    {
        T buf{};
        SIZE_T read = 0;
        ReadProcessMemory(hProcess, (LPCVOID)address, &buf, sizeof(T), &read);
        return buf;
    }

    // bulk read - one RPM for a whole struct region
    bool Read(uintptr_t address, void* buf, size_t size) const
    {
        SIZE_T read = 0;
        return ReadProcessMemory(hProcess, (LPCVOID)address, buf, size, &read) && read == size;
    }

    template <typename T>
    bool Write(uintptr_t address, const T& value) const
    {
        SIZE_T written = 0;
        return WriteProcessMemory(hProcess, (LPVOID)address, &value, sizeof(T), &written) && written == sizeof(T);
    }

    uintptr_t ReadPtr(uintptr_t address) const { return Read<uintptr_t>(address); }

    std::string ReadString(uintptr_t address, size_t maxLen = 128) const;

    // Roblox string layout: std::string-like; if capacity >= 16 the chars live at *address
    std::string ReadRobloxString(uintptr_t address) const;

private:
    const char* diag = "not attempted";
};

extern Memory g_mem;
