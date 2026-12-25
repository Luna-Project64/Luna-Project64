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
    static constexpr size_t MaxSlots = 32;
    static constexpr size_t NoSlot = (size_t)-1;

    struct SLOT
    {
        uint8_t Reg; // 0: free, the N64 register 0 is never cached
        bool Dirty;  // Memory can have an old value
        uint32_t LastUse;
    };

    size_t FindGpr(uint32_t Reg) const
    {
        for (size_t Slot = 0; Slot < MaxSlots; Slot++)
        {
            if (m_Gpr[Slot].Reg == Reg)
            {
                return Slot;
            }
        }
        return NoSlot;
    }

    void Touch(size_t Slot) { m_Gpr[Slot].LastUse = ++m_UseCount; }

    SLOT m_Gpr[MaxSlots] = {};

private:
    uint32_t m_UseCount = 0;
};
