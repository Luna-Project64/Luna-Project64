#pragma once

#include <stdint.h>
#include <map>

/*
 * Recompiled code accesses N64 memory without checking for hardware registers,
 * those accesses fault. The table maps the host address of such an access to
 * the code that handles it, and the fault handler continues there.
 */
class CFaultTable
{
public:
    void Add(uintptr_t Access, uintptr_t ColdPath) { m_ColdPaths[Access] = ColdPath; }
    void RemoveRange(uintptr_t Start, uintptr_t End) { m_ColdPaths.erase(m_ColdPaths.lower_bound(Start), m_ColdPaths.lower_bound(End)); }
    void Clear() { m_ColdPaths.clear(); }

    bool Redirect(uint64_t & Rip) const
    {
        auto Entry = m_ColdPaths.find((uintptr_t)Rip);
        if (Entry == m_ColdPaths.end())
        {
            return false;
        }
        Rip = Entry->second;
        return true;
    }

private:
    std::map<uintptr_t, uintptr_t> m_ColdPaths;
};

extern CFaultTable g_FaultTable;

#ifdef LUNA_JIT_COMPARE
void SljitFaultSelfTest();
#endif
