#pragma once

#include <stdint.h>

#include <functional>

struct sljit_compiler;
struct sljit_label;

/*
 * Recompiled code accesses N64 memory without checking for hardware registers,
 * those accesses fault. The cold path of an access handles it, and the fault
 * handler continues there. Everything it needs is read from the code itself:
 *
 *         cmp  tlb_entry, -1
 *         je   cold_path          missing for accesses through the stack pointer
 *         ...
 * access: mov  reg, [address]
 *         ...
 *         ud2 ...                 marker, never runs
 *         jmp  access
 * cold_path:
 *
 * On ARM64 SLJIT can split an access into several instructions, the last one is
 * the one that faults. The access label is right after it there.
 *
 * A fault goes through the kernel, which is too slow for games that poll a
 * register. An access that keeps faulting is patched to skip the fault.
 */
namespace FaultRedirect
{
    // The patched access is slow for RDRAM too, so a few faults are not enough
    constexpr uint32_t FaultsBeforePatch = 64;

    // Emit has to emit a single load or store. Returns its label for EmitMarker()
    sljit_label * EmitAccess(sljit_compiler * Compiler, const std::function<void()> & Emit);

    // Goes right before the cold path of the access, one for each instruction that can fault
    void EmitMarker(sljit_compiler * Compiler, sljit_label * Access);

    // Moves Rip from a faulting access to its cold path, false if there is none before CodeEnd
    bool Redirect(uint64_t & Rip, const uint8_t * CodeStart, const uint8_t * CodeEnd);

#ifdef LUNA_JIT_COMPARE
    void SelfTest();
#endif
}
