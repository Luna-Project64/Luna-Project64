#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Memory faults of recompiled code, and of functions called by it, are handled
 * by the __except around the CPU loop. Windows on x64 only finds it if it can
 * walk the stack through recompiled code, which needs unwind information.
 *
 * All blocks have the same stack frame, so one entry describes all of them.
 */
namespace UnwindInfo
{
    // Bytes needed after the code, the information has to be close to it
    constexpr size_t Size = 0x1000;

    // Overwrites the start of Code. Size bytes of address space have to be reserved after CodeSize.
    bool Register(uint8_t * Code, size_t CodeSize);
    void Unregister(uint8_t * Code, size_t CodeSize);
}
