#include "stdafx.h"

#if defined(_M_ARM64)

#include <Common/MemoryManagement.h>
#include <Project64-core/N64System/Mips/MemoryVirtualMem.h>
#include <Project64-core/N64System/N64System.h>
#include <Project64-core/N64System/Recompiler/Recompiler.h>
#include <Project64-core/N64System/SystemGlobals.h>

namespace
{
    constexpr uint32_t ZeroRegister = 31;

    struct ACCESS
    {
        bool Store;
        bool SignExtend;
        bool To64Bit;      // Of a sign extended load
        uint32_t Bytes;
        uint32_t Count;    // 2 for a pair
        uint32_t Reg[2];
        uint32_t BaseReg;
        int64_t WriteBack; // Added to the base register
    };

    // Loads and stores of general purpose registers, as compilers create them for *(T *)Address
    bool Decode(uint32_t Code, ACCESS & Access)
    {
        const bool Vector = (Code & (1 << 26)) != 0;
        if (Vector)
        {
            return false;
        }

        Access = {};
        Access.Count = 1;
        Access.Reg[0] = Code & 31;
        Access.BaseReg = (Code >> 5) & 31;

        if ((Code & 0x3A000000) == 0x28000000)
        {
            const uint32_t Size = Code >> 30;
            const uint32_t Mode = (Code >> 23) & 3;
            if (Size == 3)
            {
                return false;
            }
            Access.Store = (Code & (1 << 22)) == 0;
            Access.SignExtend = Access.To64Bit = Size == 1;
            Access.Bytes = Size == 2 ? 8 : 4;
            Access.Count = 2;
            Access.Reg[1] = (Code >> 10) & 31;
            if (Mode == 1 || Mode == 3)
            {
                Access.WriteBack = ((int32_t)(Code << 10) >> 25) * (int64_t)Access.Bytes;
            }
            return true;
        }

        const bool UnsignedOffset = (Code & 0x3B000000) == 0x39000000;
        if (!UnsignedOffset)
        {
            const bool RegisterOffset = (Code & (1 << 21)) != 0;
            const uint32_t Mode = (Code >> 10) & 3;
            if ((Code & 0x3B000000) != 0x38000000 || (RegisterOffset ? Mode != 2 : Mode == 2))
            {
                return false;
            }
            if (!RegisterOffset && Mode != 0)
            {
                Access.WriteBack = (int32_t)(Code << 11) >> 23;
            }
        }

        const uint32_t Size = Code >> 30;
        const uint32_t Operation = (Code >> 22) & 3;
        if (Operation >= 2 && Size + (Operation & 1) >= 3)
        {
            return false;
        }
        Access.Store = Operation == 0;
        Access.SignExtend = Operation >= 2;
        Access.To64Bit = Operation == 2;
        Access.Bytes = 1 << Size;
        return true;
    }

    bool LoadHardware(uint32_t Address, const ACCESS & Access, uint64_t & Value)
    {
        uint32_t Low = 0, High = 0;
        bool Loaded = false;
        switch (Access.Bytes)
        {
        case 1: Loaded = g_MMU->LB_NonMemory(Address, &Low, Access.SignExtend); break;
        case 2: Loaded = g_MMU->LH_NonMemory(Address, &Low, Access.SignExtend); break;
        case 4: Loaded = g_MMU->LW_NonMemory(Address, &Low); break;
        case 8: Loaded = g_MMU->LW_NonMemory(Address, &Low) && g_MMU->LW_NonMemory(Address + 4, &High); break;
        }

        Value = Low | ((uint64_t)High << 32);
        if (Access.SignExtend)
        {
            const uint32_t Unused = 64 - 8 * Access.Bytes;
            Value = (uint64_t)((int64_t)(Value << Unused) >> Unused);
            if (!Access.To64Bit)
            {
                Value = (uint32_t)Value;
            }
        }
        return Loaded;
    }

    bool StoreHardware(uint32_t Address, const ACCESS & Access, uint64_t Value)
    {
        switch (Access.Bytes)
        {
        case 1: return g_MMU->SB_NonMemory(Address, (uint8_t)Value);
        case 2: return g_MMU->SH_NonMemory(Address, (uint16_t)Value);
        case 4: return g_MMU->SW_NonMemory(Address, (uint32_t)Value);
        case 8: return g_MMU->SW_NonMemory(Address, (uint32_t)Value) && g_MMU->SW_NonMemory(Address + 4, (uint32_t)(Value >> 32));
        }
        return false;
    }
}

bool CMipsMemoryVM::FilterArm64Exception(uint64_t MemAddress, struct _ARM64_NT_CONTEXT * Context)
{
    WriteTrace(TraceExceptionHandler, TraceVerbose, "MemAddress: %X", (uint32_t)MemAddress);
    if (g_MMU == nullptr || MemAddress > 0x1FFFFFFF)
    {
        WriteTrace(TraceExceptionHandler, TraceError, "Invalid memory address: %X", (uint32_t)MemAddress);
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    // RDRAM only faults on writes to pages protected because of recompiled code
    if (MemAddress < g_MMU->RdramSize())
    {
        if (g_Recompiler == nullptr)
        {
            return false;
        }
        g_Recompiler->ClearRecompCode_Phys((uint32_t)(MemAddress & ~(uint64_t)(HostPageSize - 1)), HostPageSize, CRecompiler::Remove_ProtectedMem);
        return true;
    }

    ACCESS Access;
    if (!Decode(*(const uint32_t *)Context->Pc, Access))
    {
        if (HaveDebugger())
        {
            g_Notify->BreakPoint(__FILE__, __LINE__);
        }
        return false;
    }

    for (uint32_t i = 0; i < Access.Count; i++)
    {
        const uint32_t Address = (uint32_t)MemAddress + i * Access.Bytes;
        const uint32_t Reg = Access.Reg[i];
        uint64_t Value = 0;
        bool Done;
        if (Access.Store)
        {
            Value = Reg == ZeroRegister ? 0 : Context->X[Reg];
            Done = StoreHardware(Address, Access, Value);
        }
        else
        {
            Done = LoadHardware(Address, Access, Value);
            if (Reg != ZeroRegister)
            {
                Context->X[Reg] = Value;
            }
        }
        if (!Done && ShowUnhandledMemory())
        {
            g_Notify->DisplayError(stdstr_f("Failed to %s\n\nMIPS address: %08X\nARM64 address: %p", Access.Store ? "store" : "load", Address, (void *)Context->Pc).c_str());
        }
    }

    (Access.BaseReg == 31 ? Context->Sp : Context->X[Access.BaseReg]) += Access.WriteBack;
    Context->Pc += 4;
    return true;
}

#endif
