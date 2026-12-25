#pragma once

#include <stdint.h>
#include <map>

/*
 * Recompiled code accesses N64 memory without checking for hardware registers,
 * those accesses fault. The table maps the host address of such an access to
 * the code that handles it, and the fault handler continues there.
 *
 * A fault goes through the kernel, which is too slow for games that poll a
 * register. An access that keeps faulting is patched to skip the fault.
 */
class CFaultTable
{
public:
    // BranchEnd is the end of a conditional jump to ColdPath that runs before the access, or 0
    void Add(uintptr_t Access, uintptr_t ColdPath, uintptr_t BranchEnd = 0) { m_ColdPaths[Access] = { ColdPath, BranchEnd, 0 }; }
    void RemoveRange(uintptr_t Start, uintptr_t End) { m_ColdPaths.erase(m_ColdPaths.lower_bound(Start), m_ColdPaths.lower_bound(End)); }
    void Clear() { m_ColdPaths.clear(); }

    bool Redirect(uint64_t & Rip) const
    {
        auto Entry = m_ColdPaths.find((uintptr_t)Rip);
        if (Entry == m_ColdPaths.end())
        {
            return false;
        }
        Rip = Entry->second.ColdPath;
        return true;
    }

    void HardwareFault(uintptr_t Access);

    // The patched access is slow for RDRAM too, so a few faults are not enough
    static constexpr uint32_t FaultsBeforePatch = 64;

private:
    struct Entry
    {
        uintptr_t ColdPath;
        uintptr_t BranchEnd;
        uint32_t Faults;
    };

    std::map<uintptr_t, Entry> m_ColdPaths;
};

extern CFaultTable g_FaultTable;

#ifdef LUNA_JIT_COMPARE
void SljitFaultSelfTest();
#endif
