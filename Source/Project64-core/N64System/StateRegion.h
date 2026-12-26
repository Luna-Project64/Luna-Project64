#pragma once

#include <Project64-core/N64System/LowMemory.h>
#include <Project64-core/N64System/Mips/Register.h>

#if defined(LUNA_SLJIT) || (defined(_M_X64) && !defined(DOWS))
using TLB_MAP_ENTRY = uintptr_t;
#else
using TLB_MAP_ENTRY = uint32_t;
#endif

/*
 * One allocation for the N64 state used by recompiled code:
 *
 *   [ DoSomething, NextTimer, CRegisters ][ TLB read map ][ TLB write map ]
 *                                         ^ Base()
 *
 * Recompiled code keeps Base() in a register. CRegisters has to end at Base(),
 * its last members get the shortest instruction encodings.
 */
class CStateRegion
{
public:
    static constexpr size_t TlbMapEntries = 0x100000;
    static constexpr size_t TlbMapBytes = TlbMapEntries * sizeof(TLB_MAP_ENTRY);

    CStateRegion() :
        m_Storage((uint8_t *)AllocateLowPages(TotalBytes))
    {
        if (m_Storage == nullptr)
        {
            throw std::bad_alloc();
        }
    }

    ~CStateRegion()
    {
        if (m_Registers != nullptr)
        {
            m_Registers->~CRegisters();
        }
        FreeLowPages(m_Storage, TotalBytes);
    }

    CRegisters & CreateRegisters(CN64System * System, CSystemEvents * SystemEvents)
    {
        m_Registers = new (Base() - sizeof(CRegisters)) CRegisters(System, SystemEvents);
        return *m_Registers;
    }

    uint8_t * Base() const { return m_Storage + HeadBytes; }
    int32_t & NextTimer() const { return *(int32_t *)(Base() - sizeof(CRegisters) - 4); }
    int32_t & DoSomething() const { return *(int32_t *)(Base() - sizeof(CRegisters) - 8); }
    TLB_MAP_ENTRY * TlbReadMap() const { return (TLB_MAP_ENTRY *)Base(); }
    TLB_MAP_ENTRY * TlbWriteMap() const { return (TLB_MAP_ENTRY *)(Base() + TlbMapBytes); }

private:
    CStateRegion(const CStateRegion &);
    CStateRegion & operator=(const CStateRegion &);

    static constexpr size_t PageBytes = 0x1000;
    static constexpr size_t HeadBytes = (sizeof(CRegisters) + 8 + PageBytes - 1) & ~(PageBytes - 1);
    static constexpr size_t TotalBytes = HeadBytes + 2 * TlbMapBytes;

    static_assert(alignof(CRegisters) <= 8, "CRegisters is placed directly in front of the TLB maps");

    uint8_t * m_Storage;
    CRegisters * m_Registers = nullptr;
};
