#pragma once
#include <cstdint>
#include <Windows.h>

// external side of the hybrid channel (see hybrid_proto.h).
// Inject() manual-maps NyxInternal.dll into the attached process;
// Active() reports whether the payload's heartbeat is ticking;
// Call() runs an opcode on a free job slot (SpinLock-style, short timeout).
namespace hybrid
{
    bool Inject();   // ManualMap(g_mem.pid, <exe dir>\NyxInternal.dll)
    bool Active();   // shared section open + heartbeat < 3s old
    void Detach();   // unmap the channel (on roblox detach)

    // run an opcode inside the game process. returns false when no free
    // slot or the payload didn't answer in time.
    bool Call(int op, uintptr_t a1, uintptr_t a2,
              double f1, double f2, double f3,
              uintptr_t& out, int timeoutMs = 200);
}
