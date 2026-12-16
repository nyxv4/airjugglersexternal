#pragma once
#include <cstdint>
#include <Windows.h>

// external <-> internal channel (minexe 'Orion'-equivalent).
// Both sides map the same named section; NyxInternal.dll creates it,
// NyxExternal.exe opens it. The payload polls slots for pending jobs and
// posts results - no remote calls needed after injection.
#define NYX_HYBRID_MAP L"Local\\NyxHybrid"
constexpr ULONG kHybridMagic = 'NYXH';
constexpr LONG kHybridPayloadVer = 1;

enum HybridJobState : LONG {
    kJobFree = 0,    // slot available
    kJobClaimed = 1, // external is filling args
    kJobPending = 2, // ready for the payload
    kJobWorking = 3, // payload is executing
    kJobDone = 4     // result posted
};

enum HybridOp : int {
    kOpNone = 0,
    kOpPing = 1,     // result = 0x600D
    kOpWriteF32 = 2, // *(float*)a1 = (float)f1
    kOpWriteF64 = 3, // *(double*)a1 = f1
    kOpReadF64 = 4,  // result = bits of *(double*)a1
    kOpWritePtr = 5, // *(uintptr_t*)a1 = a2
    kOpWriteU8 = 6,  // *(uint8_t*)a1 = (uint8_t)a2
};

struct HybridJob {
    volatile LONG state;
    int op;
    uintptr_t a1, a2;
    double f1, f2, f3;
    uintptr_t result;
};

struct HybridShared {
    volatile LONG magic;
    volatile LONG alive;   // payload heartbeat - increments while it runs
    LONG payloadVer;
    HybridJob jobs[32];
};
