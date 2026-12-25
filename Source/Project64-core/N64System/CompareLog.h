#pragma once

#ifdef LUNA_JIT_COMPARE

#include <stdint.h>

class CRegisters;

/*
 * Development only. Writes one line of hashed CPU state per timer event, a
 * point that the interpreter and the recompiler reach in the same order. Two
 * logs of the same ROM can then be compared line by line.
 *
 *   LUNA_COMPARE_LOG     file to write, no logging when unset
 *   LUNA_COMPARE_EVENTS  exit after this many lines
 *   LUNA_COMPARE_CPU     "interpreter" or "recompiler", overrides the settings
 *   LUNA_COMPARE_BREAK   line at which one register bit is flipped, to check
 *                        that a difference is found
 */
namespace CompareLog
{
    enum class Cpu
    {
        FromSettings,
        Interpreter,
        Recompiler,
    };

    Cpu ForcedCpu();
    void Start();
    void TimerEvent(CRegisters & Reg, int32_t NextTimer, int32_t Timer);
}

#endif
