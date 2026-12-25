#pragma once

#include <stdint.h>

/*
 * Functions called by recompiled code. Those that return a value return
 * non-zero if the block has to be left.
 */
namespace SljitHelpers
{
    enum FALLBACK_FLAGS
    {
        InDelaySlot = 0x1,
        TestTimer = 0x2,
        ExactTimer = 0x4,
    };

    enum OVERFLOW_FLAGS
    {
        OverflowTestTimer = 0x1,
        OverflowPermLoop = 0x2,
        OverflowPermLoopAtBranch = 0x4,
    };

    intptr_t InterpretOpcode(uint32_t Opcode, uint32_t PC, uint32_t PendingCycles, uint32_t Flags);
    intptr_t CheckTimers();
    void PermLoop();
    void PermLoopAtBranch(int32_t PendingCycles);
    void OverflowDelaySlot(uint32_t PC, uint32_t PendingCycles, uint32_t TargetPC, uint32_t Flags);
    void ClearCache(uint32_t Address);
    void BreakPoint();
    void BreakPointDelaySlot();

    // To be called after anything else may have changed the rounding mode of the host
    void ForgetRounding();
    void Execute(void(*Block)());
}
