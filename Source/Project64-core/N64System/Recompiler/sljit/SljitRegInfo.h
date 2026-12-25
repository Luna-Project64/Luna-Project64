#pragma once
#include <Project64-core/N64System/Recompiler/RegBase.h>

#include <stddef.h>

/*
 * Which N64 registers the host registers hold at one point of the code. The
 * backend decides which host register a slot stands for.
 */
class CSljitRegInfo :
    public CRegBase
{
public:
    enum Bank
    {
        Gpr,
        Fpr,
        BankCount,
    };

    // Not an N64 register: the host address that register 29 points to
    static constexpr uint32_t StackPointer = 32;

    static constexpr size_t MaxSlots = 32;
    static constexpr size_t NoSlot = (size_t)-1;

    struct SLOT
    {
        uint8_t Reg; // 0: free, the N64 register 0 is never cached
        bool Dirty;  // Memory can have an old value
        uint32_t LastUse;
    };

    /*
     * A floating point register is cached either as single or as double. Which
     * of them share memory depends on the FR bit, so two registers of a pair
     * are never cached at once if one of them is a double.
     */
    static uint8_t FprId(uint32_t Reg, bool Double) { return (uint8_t)(1 + Reg + (Double ? 32 : 0)); }
    static uint32_t FprNumber(uint32_t Id) { return (Id - 1) & 31; }
    static bool FprIsDouble(uint32_t Id) { return Id > 32; }
    static bool FprConflict(uint32_t Id1, uint32_t Id2)
    {
        return Id1 != Id2 && (FprIsDouble(Id1) || FprIsDouble(Id2)) && FprNumber(Id1) >> 1 == FprNumber(Id2) >> 1;
    }

    size_t Find(Bank Type, uint32_t Reg) const
    {
        for (size_t Slot = 0; Slot < MaxSlots; Slot++)
        {
            if (m_Slots[Type][Slot].Reg == Reg)
            {
                return Slot;
            }
        }
        return NoSlot;
    }

    void Touch(Bank Type, size_t Slot) { m_Slots[Type][Slot].LastUse = ++m_UseCount; }

    SLOT m_Slots[BankCount][MaxSlots] = {};

private:
    uint32_t m_UseCount = 0;
};
